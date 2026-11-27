#pragma once
#include <numeric>
#include <memory>
#include <string>
#include <vector>
#include "analytics.hpp"
#include "event_bus.hpp"
#include "instrument.hpp"
#include "matching_engine.hpp"
#include "oms.hpp"
#include "portfolio.hpp"
#include "risk_manager.hpp"
#include "strategy.hpp"
#include "synthetic_feed.hpp"
#include "types.hpp"

namespace plt {

struct BacktestConfig {
  std::int64_t seed = 42;
  std::int64_t days = 250;
  std::int64_t ticksPerDay = 4680;  // 5-second ticks over a 6.5h session
  Cents initialCapital = plt::dollars(100000);
  double s0 = 100.0;         // starting spot, dollars
  double dailyVol = 0.008;   // 0.8% per session
  double arphi = 0.35;       // intraday momentum (AR(1)) coefficient
  int fastWindow = 240;      // 20 minutes
  int slowWindow = 960;      // 80 minutes
  Shares strategyShares = 200;
  Cents feePerShare = 1;     // 1 cent per share, taker
  RiskManager::Limits limits{10000, plt::dollars(100000), plt::dollars(5000)};
};

struct BacktestResult {
  std::vector<Cents> equity;          // per tick
  std::vector<Shares> position;       // per tick
  std::vector<Cents> cash;            // per tick
  std::vector<Cents> realizedPerFill; // realized P&L delta per fill (0 for opens)
  std::int64_t fills = 0;
  std::int64_t ordersSent = 0;
  Cents realized = 0;
  PerformanceStats stats;
};

// The backtest driver. Same wiring as the paper driver — replayed ticks
// instead of fresh ones. The per-tick sequence is the contract:
//
//   1. engine.onSnapshot  market moves; resting orders may fill
//   2. bus.publish(s)     strategy sees the tick and may place orders,
//                         which fill synchronously (same quote)
//   3. portfolio.mark     update the mark-to-market price
//   4. risk.onSnapshot    post-trade checks; may raise the kill switch
//   5. record equity
//
// No event may look at data from a later tick (no look-ahead). See
// docs/book/09-backtesting-and-data.md.
class Backtester {
 public:
  explicit Backtester(BacktestConfig cfg) : cfg_(std::move(cfg)) { wire(); }

  BacktestResult run() {
    BacktestResult res;
    const std::int64_t total = cfg_.days * cfg_.ticksPerDay;
    res.equity.reserve(static_cast<std::size_t>(total));
    res.position.reserve(static_cast<std::size_t>(total));
    res.cash.reserve(static_cast<std::size_t>(total));
    for (std::int64_t t = 0; t < total; ++t) {
      const MarketSnapshot s = feed_->next();
      engine_->onSnapshot(s);          // 1
      bus_.publish(s);                 // 2 (strategy trades synchronously)
      pf_->mark(s.symbol, s.last);     // 3
      risk_->onSnapshot(s, pf_->equity());  // 4
      res.equity.push_back(pf_->equity());  // 5
      res.position.push_back(pf_->position("SYNT"));  // "SYNT": the prototype's single symbol
      res.cash.push_back(pf_->cash());
    }
    res.realizedPerFill = realized_;
    res.fills = engine_->fillCount();
    res.ordersSent = oms_->numOrders();
    res.realized = std::accumulate(realized_.begin(), realized_.end(), Cents{0});
    res.stats = analyze(res.equity, cfg_.ticksPerDay, res.realizedPerFill);
    return res;
  }

  const BacktestConfig& config() const { return cfg_; }

 private:
  // Wiring order is load-bearing (ch. 03/09): the OMS subscribes to Fill in
  // its own constructor, so its handler runs before the realized-delta
  // capture registered below, which runs before the strategy's handlers.
  void wire() {
    auto inst = Instrument{"SYNT", "Synthetic index equity", 1, 1};
    instruments_["SYNT"] = inst;
    feed_ = std::make_unique<SyntheticFeed>(cfg_.seed, "SYNT", cfg_.s0,
                                            cfg_.dailyVol, cfg_.ticksPerDay,
                                            cfg_.arphi);
    engine_ = std::make_unique<MatchingEngine>("SYNT", inst, bus_, cfg_.feePerShare);
    pf_ = std::make_unique<Portfolio>(cfg_.initialCapital);
    risk_ = std::make_unique<RiskManager>(*pf_, cfg_.limits, bus_, instruments_);
    oms_ = std::make_unique<OMS>(bus_, *engine_, *pf_, *risk_, instruments_);
    // Capture the realized-P&L delta per fill. Registered AFTER the OMS's
    // Fill handler, so the OMS has already applied the fill and can hand us
    // the realized delta.
    bus_.subscribe<Fill>([this](const Fill&) {
      realized_.push_back(oms_->takeRealizedDelta());
    });
    strat_ = std::make_unique<SmaCrossStrategy>(bus_, *oms_, *pf_, "SYNT",
                                                cfg_.fastWindow, cfg_.slowWindow,
                                                cfg_.strategyShares);
  }

  BacktestConfig cfg_;
  EventBus bus_;
  std::map<std::string, Instrument> instruments_;
  std::unique_ptr<SyntheticFeed> feed_;
  std::unique_ptr<MatchingEngine> engine_;
  std::unique_ptr<Portfolio> pf_;
  std::unique_ptr<RiskManager> risk_;
  std::unique_ptr<OMS> oms_;
  std::unique_ptr<SmaCrossStrategy> strat_;
  std::vector<Cents> realized_;
};

}  // namespace plt
