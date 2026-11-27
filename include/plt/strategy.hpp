#pragma once
#include <cstdlib>
#include <deque>
#include <set>
#include <string>
#include "event_bus.hpp"
#include "events.hpp"
#include "oms.hpp"
#include "portfolio.hpp"
#include "types.hpp"

namespace plt {

// Base class: a strategy observes market events and talks to the world only
// through the OMS (never the matching engine directly). See
// docs/book/08-alpha-and-strategies.md.
class Strategy {
 public:
  virtual ~Strategy() = default;
  virtual void onSnapshot(const MarketSnapshot&) {}
  virtual void onFill(const Fill&) {}
  virtual void onOrderUpdate(const OrderUpdate&) {}
  virtual void onHalt(const TradingHalted&) {}
  virtual void onResume(const TradingResumed&) {}
};

// SMA (simple moving average) crossover, long/flat.
//
// A trend-following baseline: when the fast average crosses above the slow
// one, go long `shares`; when it crosses below, go flat. Deliberately simple
// and transparent: it has almost no parameters to overfit (two windows, one
// size), so the backtest shows a realistic cost-vs-signal tradeoff rather
// than a tuned magic number.
//
// Execution: target-position style. On a signal we compute the desired
// position and send ONE market order for the delta, and no more while an
// order is outstanding (no pyramiding on a stale signal).
class SmaCrossStrategy : public Strategy {
 public:
  SmaCrossStrategy(EventBus& bus, OMS& oms, Portfolio& pf, const std::string& symbol,
                   int fast, int slow, Shares shares)
      : bus_(bus), oms_(oms), pf_(pf), symbol_(symbol),
        fast_(fast), slow_(slow), shares_(shares) {
    bus_.subscribe<MarketSnapshot>([this](const MarketSnapshot& s) { onSnapshot(s); });
    bus_.subscribe<OrderUpdate>([this](const OrderUpdate& u) { onOrderUpdate(u); });
    bus_.subscribe<TradingHalted>([this](const TradingHalted& h) { onHalt(h); });
    bus_.subscribe<TradingResumed>([this](const TradingResumed& r) { onResume(r); });
  }

  void onSnapshot(const MarketSnapshot& s) override {
    if (s.symbol != symbol_ || halted_) return;
    // Running sums keep the averages O(1) per tick.
    histFast_.push_back(s.last); sumFast_ += s.last;
    histSlow_.push_back(s.last); sumSlow_ += s.last;
    if (histFast_.size() > static_cast<std::size_t>(fast_)) { sumFast_ -= histFast_.front(); histFast_.pop_front(); }
    if (histSlow_.size() > static_cast<std::size_t>(slow_)) { sumSlow_ -= histSlow_.front(); histSlow_.pop_front(); }
    if (histSlow_.size() < static_cast<std::size_t>(slow_)) return;  // warm-up

    // Indicators may use doubles; money never does.
    const double f  = static_cast<double>(sumFast_) / fast_;
    const double sl = static_cast<double>(sumSlow_) / slow_;
    if (prevFast_ > 0.0) {
      const bool longNow = (f > sl);
      // A CHANGE of the boolean is the cross: we trade on the cross, not
      // on the level (a level would fire every tick while f > sl).
      if (longNow != wasLong_) {
        wasLong_ = longNow;
        const Shares target = longNow ? shares_ : 0;
        const Shares delta = target - pf_.position(symbol_);
        // One order at a time: no pyramiding on a stale signal.
        if (delta != 0 && open_.empty()) {
          // Reserve the order id BEFORE submitting: the order can fill
          // (or be rejected) synchronously inside oms_.order(), so its
          // terminal OrderUpdate arrives before the line below would run.
          // Tracking the id up front keeps open_ consistent.
          const OrderId id = oms_.peekNextId();
          open_.insert(id);
          oms_.order(symbol_, delta > 0 ? Side::BUY : Side::SELL,
                     OrderType::MARKET, std::llabs(delta), 0, TimeInForce::GTC);
        }
      }
    }
    prevFast_ = f;
    prevSlow_ = sl;
  }

  void onOrderUpdate(const OrderUpdate& u) override {
    switch (u.state) {
      case OrderState::FILLED:
      case OrderState::CANCELLED:
      case OrderState::REJECTED:
        open_.erase(u.orderId);
        break;
      default:
        break;
    }
  }

  // Kill switch: stop taking new signals, cancel open orders, flatten.
  void onHalt(const TradingHalted&) override {
    halted_ = true;
    for (OrderId id : open_) oms_.cancel(id);
    open_.clear();
    const Shares pos = pf_.position(symbol_);
    if (pos != 0) {
      const OrderId id = oms_.peekNextId();  // reserve before the (synchronous) fill
      open_.insert(id);
      oms_.order(symbol_, pos > 0 ? Side::SELL : Side::BUY,
                 OrderType::MARKET, std::llabs(pos), 0, TimeInForce::GTC);
    }
  }

  void onResume(const TradingResumed&) override { halted_ = false; }

 private:
  EventBus& bus_;
  OMS& oms_;
  Portfolio& pf_;
  std::string symbol_;
  int fast_, slow_;
  Shares shares_;
  std::deque<Cents> histFast_, histSlow_;
  Cents sumFast_ = 0, sumSlow_ = 0;
  double prevFast_ = 0.0, prevSlow_ = 0.0;
  bool wasLong_ = false;
  bool halted_ = false;
  std::set<OrderId> open_;
};

}  // namespace plt
