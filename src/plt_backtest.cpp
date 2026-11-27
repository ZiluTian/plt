// plt_backtest: replay a synthetic feed through the full platform and
// print performance. Usage:
//   plt_backtest [seed] [days] [initialCapitalDollars]
#include <cstdio>
#include <fstream>
#include <iomanip>
#include "plt/backtest.hpp"

using namespace plt;

int main(int argc, char** argv) {
  BacktestConfig cfg;
  if (argc > 1) cfg.seed = std::stoll(argv[1]);
  if (argc > 2) cfg.days = std::stoll(argv[2]);
  if (argc > 3) cfg.initialCapital = dollars(std::stod(argv[3]));

  std::printf("=== PLT backtest ===\n");
  std::printf("seed=%lld  days=%lld  ticks/day=%lld  capital=%s\n",
              (long long)cfg.seed, (long long)cfg.days,
              (long long)cfg.ticksPerDay, fmt(cfg.initialCapital).c_str());
  std::printf("strategy: SMA cross fast=%d slow=%d size=%lld fee=%s/share\n",
              cfg.fastWindow, cfg.slowWindow, (long long)cfg.strategyShares,
              fmt(cfg.feePerShare).c_str());
  std::printf("risk limits: maxPosition=%lld maxOrderNotional=%s maxDailyLoss=%s\n",
              (long long)cfg.limits.maxPositionPerSymbol,
              fmt(cfg.limits.maxOrderNotional).c_str(),
              fmt(cfg.limits.maxDailyLoss).c_str());

  Backtester bt(cfg);
  const BacktestResult r = bt.run();
  const PerformanceStats& st = r.stats;

  std::printf("\n--- performance ---\n");
  std::printf("total return : %8.2f %%\n", st.totalReturnPct);
  std::printf("CAGR         : %8.2f %%\n", st.cagrPct);
  std::printf("ann. vol     : %8.2f %%\n", st.annVolPct);
  std::printf("Sharpe       : %8.2f\n", st.sharpe);
  std::printf("Sortino      : %8.2f\n", st.sortino);
  std::printf("max drawdown : %8.2f %%\n", st.maxDrawdownPct);
  std::printf("VaR 95 (tick): %8.4f %%\n", st.var95Pct);
  std::printf("CVaR 95      : %8.4f %%\n", st.cvar95Pct);
  std::printf("trades       : %lld   win rate %5.1f %%   profit factor %5.2f\n",
              (long long)st.nTrades, st.winRatePct, st.profitFactor);
  std::printf("fills        : %lld   orders sent: %lld\n",
              (long long)r.fills, (long long)r.ordersSent);
  std::printf("final equity : %s   realized %s   cash %s   position %lld\n",
              fmt(r.equity.back()).c_str(), fmt(r.realized).c_str(),
              fmt(r.cash.back()).c_str(), (long long)r.position.back());

  std::printf("\n--- equity, every 25 sessions ---\n");
  std::printf("%6s %14s %10s\n", "day", "equity", "position");
  for (std::int64_t day = 25; day <= cfg.days; day += 25) {
    const std::size_t i = static_cast<std::size_t>(day * cfg.ticksPerDay - 1);
    std::printf("%6lld %14s %10lld\n", (long long)day,
                fmt(r.equity[i]).c_str(), (long long)r.position[i]);
  }

  std::ofstream csv("equity_curve.csv");
  csv << "tick,day,tickOfDay,equity_dollars,cash_dollars,position\n";
  for (std::int64_t i = 0; i < static_cast<std::int64_t>(r.equity.size()); ++i) {
    csv << i << ',' << (i / cfg.ticksPerDay + 1) << ',' << (i % cfg.ticksPerDay)
        << ',' << std::fixed << std::setprecision(2) << cents(r.equity[i])
        << ',' << cents(r.cash[i]) << ',' << r.position[i] << '\n';
  }
  std::printf("\nequity curve written to equity_curve.csv (%lld rows)\n",
              (long long)r.equity.size());
  return 0;
}
