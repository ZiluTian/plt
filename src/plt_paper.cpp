// plt_paper: a "paper trading" session. Identical platform wiring to the
// backtest, but the ticks are generated fresh and every order/fill/risk
// event is logged as it happens. Usage:
//   plt_paper [sessions] [seed]
#include <cstdio>
#include <vector>
#include "plt/analytics.hpp"
#include "plt/event_bus.hpp"
#include "plt/instrument.hpp"
#include "plt/matching_engine.hpp"
#include "plt/oms.hpp"
#include "plt/portfolio.hpp"
#include "plt/risk_manager.hpp"
#include "plt/strategy.hpp"
#include "plt/synthetic_feed.hpp"
#include "plt/backtest.hpp"  // BacktestConfig

using namespace plt;

int main(int argc, char** argv) {
  std::int64_t sessions = 3;
  std::int64_t seed = 7;
  if (argc > 1) sessions = std::stoll(argv[1]);
  if (argc > 2) seed = std::stoll(argv[2]);

  BacktestConfig cfg;   // reuse the shared parameter block
  cfg.days = sessions;
  cfg.seed = seed;

  Instrument inst{"SYNT", "Synthetic index equity", 1, 1};
  std::map<std::string, Instrument> instruments{{"SYNT", inst}};
  EventBus bus;
  SyntheticFeed feed(cfg.seed, "SYNT", cfg.s0, cfg.dailyVol, cfg.ticksPerDay, cfg.arphi);
  MatchingEngine engine("SYNT", inst, bus, cfg.feePerShare);
  Portfolio pf(cfg.initialCapital);
  RiskManager risk(pf, cfg.limits, bus, instruments);
  OMS oms(bus, engine, pf, risk, instruments);

  // --- session logging (registered before the strategy; all independent) ---
  bus.subscribe<Fill>([&](const Fill& f) {
    std::printf("  [fill ] id=%lld %s %lld x SYNT @ %s fee=%s%s\n",
                (long long)f.orderId, (f.side == Side::BUY ? "BUY " : "SELL"),
                (long long)f.qty, fmt(f.price).c_str(), fmt(f.fee).c_str(),
                f.counterOrderId != 0 ? " (vs resting order)" : "");
  });
  bus.subscribe<OrderUpdate>([&](const OrderUpdate& u) {
    if (u.state == OrderState::REJECTED || u.state == OrderState::CANCELLED)
      std::printf("  [order] id=%lld %s: %s\n", (long long)u.orderId,
                  stateName(u.state), u.reason.c_str());
  });
  bus.subscribe<TradingHalted>([&](const TradingHalted& h) {
    std::printf("[RISK ] trading HALTED at tick %lld: %s (strategy flattening)\n",
                (long long)h.tick, h.reason.c_str());
  });
  bus.subscribe<TradingResumed>([&](const TradingResumed& r) {
    std::printf("[RISK ] trading resumed: %s\n", r.reason.c_str());
  });
  // Realized P&L per fill, for the trade-level stats at the end.
  std::vector<Cents> tradePnl;
  bus.subscribe<Fill>([&](const Fill&) {
    const Cents d = oms.takeRealizedDelta();
    if (d != 0) tradePnl.push_back(d);
  });

  SmaCrossStrategy strat(bus, oms, pf, "SYNT", cfg.fastWindow, cfg.slowWindow,
                         cfg.strategyShares);

  std::printf("=== PLT paper session: %lld session(s), seed=%lld ===\n",
              (long long)sessions, (long long)seed);
  std::printf("strategy: SMA cross fast=%d slow=%d size=%lld | risk: daily loss limit %s\n",
              cfg.fastWindow, cfg.slowWindow, (long long)cfg.strategyShares,
              fmt(cfg.limits.maxDailyLoss).c_str());

  std::vector<Cents> equity;
  equity.reserve(static_cast<std::size_t>(sessions * cfg.ticksPerDay));
  Cents prevDayEquity = cfg.initialCapital;

  for (std::int64_t t = 0; t < sessions * cfg.ticksPerDay; ++t) {
    const MarketSnapshot s = feed.next();
    engine.onSnapshot(s);
    bus.publish(s);
    pf.mark(s.symbol, s.last);
    risk.onSnapshot(s, pf.equity());
    equity.push_back(pf.equity());

    if (s.tick % 600 == 0 && s.tick > 0)  // status line every 50 minutes
      std::printf("[%2lld:%4lld] bid=%s ask=%s last=%s | pos=%5lld | equity=%s | realized=%s\n",
                  (long long)s.day, (long long)s.tick, fmt(s.bid).c_str(),
                  fmt(s.ask).c_str(), fmt(s.last).c_str(),
                  (long long)pf.position("SYNT"), fmt(pf.equity()).c_str(),
                  fmt(pf.totalRealized()).c_str());
    if (s.tick == cfg.ticksPerDay - 1)
      std::printf("  [day end %lld] equity=%s  day P&L=%s\n", (long long)s.day,
                  fmt(pf.equity()).c_str(),
                  fmt(pf.equity() - prevDayEquity).c_str());
    prevDayEquity = pf.equity();
  }

  const PerformanceStats st = analyze(equity, cfg.ticksPerDay, tradePnl);
  std::printf("\n--- session summary ---\n");
  std::printf("final equity : %s  (start %s)\n", fmt(pf.equity()).c_str(),
              fmt(cfg.initialCapital).c_str());
  std::printf("position     : %lld  (avg cost %s)\n", (long long)pf.position("SYNT"),
              fmt(pf.avgCost("SYNT")).c_str());
  std::printf("cash         : %s\n", fmt(pf.cash()).c_str());
  std::printf("realized     : %s   unrealized: %s\n", fmt(pf.totalRealized()).c_str(),
              fmt(pf.totalUnrealized()).c_str());
  std::printf("trades       : %lld   win rate %5.1f %%   profit factor %5.2f\n",
              (long long)st.nTrades, st.winRatePct, st.profitFactor);
  std::printf("max drawdown : %5.2f %%   Sharpe %5.2f\n", st.maxDrawdownPct, st.sharpe);
  return 0;
}
