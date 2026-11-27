#pragma once
#include <cstdlib>
#include <map>
#include <string>
#include "event_bus.hpp"
#include "events.hpp"
#include "instrument.hpp"
#include "order.hpp"
#include "portfolio.hpp"
#include "types.hpp"

namespace plt {

// Pre-trade and post-trade risk gate.
//
// In a real firm this is a standalone system with its own limits database,
// its own mark-to-market, and an audit log, and no trading code may bypass
// it. Here it is a class, but the contract is the same: the OMS asks "may
// this order go out?" and risk says yes or no. See
// docs/book/07-risk-management.md.
//
//  - pre-trade: position limit, order-notional limit, halted flag
//  - post-trade: daily loss limit on mark-to-market equity (kill switch)
class RiskManager {
 public:
  struct Limits {
    Shares maxPositionPerSymbol = 10000; // cap on |position|
    Cents  maxOrderNotional     = 0;     // 0 = no limit
    Cents  maxDailyLoss         = 0;     // 0 = no limit; on MTM equity
  };

  RiskManager(Portfolio& portfolio, Limits limits, EventBus& bus,
              const std::map<std::string, Instrument>& instruments)
      : pf_(portfolio), lim_(limits), bus_(bus), instruments_(instruments) {}

  // Pre-trade check. Returns true if the order may be routed.
  bool check(const Order& o, std::string& reason) const {
    if (halted_) { reason = "trading halted by risk"; return false; }
    auto it = instruments_.find(o.symbol);
    if (it == instruments_.end()) { reason = "unknown symbol"; return false; }
    if (o.qty <= 0) { reason = "non-positive quantity"; return false; }
    const Shares cur = pf_.position(o.symbol);
    const Shares next = (o.side == Side::BUY) ? cur + o.qty : cur - o.qty;
    // llabs: |.| for long long. Strict >: a position of EXACTLY the limit
    // passes (pinned by tests/test_risk.cpp).
    if (std::llabs(next) > lim_.maxPositionPerSymbol) {
      reason = "position limit would be breached";
      return false;
    }
    if (lim_.maxOrderNotional > 0) {
      // notional = qty * price: the order's dollar size.
      // Market orders are sized at the last traded price (best available).
      const Cents px = (o.type == OrderType::LIMIT) ? o.limitPrice : lastPrice_;
      if (px > 0 && o.qty * px > lim_.maxOrderNotional) {
        reason = "order notional exceeds limit";
        return false;
      }
    }
    return true;
  }

  // Post-trade: call on every snapshot, after fills have been applied.
  void onSnapshot(const MarketSnapshot& s, Cents equity) {
    lastPrice_ = s.last;
    if (s.day != curDay_) {
      curDay_ = s.day;
      dayStartEquity_ = equity;
      if (halted_) {
        halted_ = false;
        bus_.publish(TradingResumed{"new trading day", s.tick});
      }
    }
    // Inclusive <=: a loss of exactly the limit already halts — the
    // boundary belongs to the risk side (contrast the strict > position
    // check above; both choices are pinned by tests).
    if (lim_.maxDailyLoss > 0 && !halted_ &&
        equity <= dayStartEquity_ - lim_.maxDailyLoss) {
      halted_ = true;
      bus_.publish(TradingHalted{"daily loss limit breached", s.tick});
    }
  }

  bool halted() const { return halted_; }
  Cents dayStartEquity() const { return dayStartEquity_; }

 private:
  Portfolio& pf_;
  Limits     lim_;
  EventBus&  bus_;
  const std::map<std::string, Instrument>& instruments_;
  std::int64_t curDay_ = 0;
  Cents dayStartEquity_ = 0;
  Cents lastPrice_ = 0;
  bool  halted_ = false;
};

}  // namespace plt
