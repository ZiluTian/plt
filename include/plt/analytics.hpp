#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include "types.hpp"

namespace plt {

// Performance statistics for a mark-to-market equity curve.
//
// Definitions (docs/book/10-performance-analytics.md):
//  - totalReturn:  (end/start - 1)
//  - CAGR:         (end/start)^(252/days) - 1
//  - annVol:       stdev of per-tick returns * sqrt(ticksPerDay * 252)
//  - Sharpe:       mean(r) / stdev(r) * sqrt(ticksPerDay * 252), rf = 0
//  - Sortino:      mean(r) / stdev(negative r only) * sqrt(ticksPerDay*252)
//  - maxDrawdown:  max over time of (peak - equity) / peak
//  - VaR95:        loss at the 5th percentile of per-tick returns (historical)
//  - CVaR95:       mean loss conditional on being in the worst 5%
//  - profitFactor: gross wins / gross losses over realized per-trade P&L
struct PerformanceStats {
  double totalReturnPct = 0;
  double cagrPct = 0;
  double annVolPct = 0;
  double sharpe = 0;
  double sortino = 0;
  double maxDrawdownPct = 0;
  double var95Pct = 0;
  double cvar95Pct = 0;
  double profitFactor = 0;
  std::int64_t nTrades = 0;
  double winRatePct = 0;
  double avgWinCents = 0;
  double avgLossCents = 0;
};

// `equity`: MTM equity per tick (index 0 = first tick, already post-tick).
// `tradePnl`: realized P&L (cents) of each closing fill; may be empty.
inline PerformanceStats analyze(const std::vector<Cents>& equity,
                                std::int64_t ticksPerDay,
                                const std::vector<Cents>& tradePnl = {}) {
  PerformanceStats st;
  const std::size_t n = equity.size();
  if (n < 2) return st;
  const double start = cents(equity.front());
  const double end = cents(equity.back());
  st.totalReturnPct = (end / start - 1.0) * 100.0;

  const double days = static_cast<double>(n - 1) / static_cast<double>(ticksPerDay);
  if (days > 0 && start > 0 && end > 0)
    st.cagrPct = (std::pow(end / start, 252.0 / days) - 1.0) * 100.0;  // 252 = trading days per year: compound the total return to one year

  std::vector<double> r;
  r.reserve(n - 1);
  double mean = 0.0, peak = cents(equity[0]), maxDd = 0.0;
  for (std::size_t i = 1; i < n; ++i) {
    const double e = cents(equity[i]);
    r.push_back(e / cents(equity[i - 1]) - 1.0);
    mean += r.back();
    if (e > peak) peak = e;
    const double dd = (peak - e) / peak;
    if (dd > maxDd) maxDd = dd;
  }
  mean /= static_cast<double>(n - 1);
  double var = 0.0, downside = 0.0;
  int nd = 0;
  for (double x : r) {
    var += (x - mean) * (x - mean);
    if (x < 0.0) { downside += x * x; nd++; }
  }
  const double sd = std::sqrt(var / static_cast<double>(n - 1));
  const double ann = std::sqrt(static_cast<double>(ticksPerDay) * 252.0);  // sqrt-time scaling: per-tick stdev * sqrt(ticks per year); assumes iid returns
  st.annVolPct = sd * ann * 100.0;
  if (sd > 0.0) st.sharpe = mean / sd * ann;
  if (nd > 1) {  // Sortino divides by nd (the downside sample size, not n-1); guard the all-positive case
    const double dstd = std::sqrt(downside / static_cast<double>(nd));
    if (dstd > 0.0) st.sortino = mean / dstd * ann;
  }
  st.maxDrawdownPct = maxDd * 100.0;

  std::vector<double> sorted = r;
  std::sort(sorted.begin(), sorted.end());
  // VaR95 as an order statistic: k = 5% of samples, k-1 indexes the sorted
  // array; sign convention: positive = loss.
  const std::size_t k = std::max<std::size_t>(1, static_cast<std::size_t>(0.05 * sorted.size()));
  st.var95Pct = std::max(0.0, -sorted[k - 1]) * 100.0;
  double tail = 0.0;
  for (std::size_t i = 0; i < k; ++i) tail += std::max(0.0, -sorted[i]);
  st.cvar95Pct = (tail / static_cast<double>(k)) * 100.0;  // CVaR95: mean of the worst k (expected loss conditional on the tail)

  double win = 0.0, loss = 0.0;
  std::int64_t wins = 0;
  for (Cents t : tradePnl) {
    if (t > 0) { win += cents(t); wins++; st.avgWinCents += static_cast<double>(t); }
    else if (t < 0) { loss += -cents(t); st.avgLossCents += static_cast<double>(-t); }
  }
  st.nTrades = static_cast<std::int64_t>(tradePnl.size());
  if (st.nTrades > 0)
    st.winRatePct = 100.0 * static_cast<double>(wins) / static_cast<double>(st.nTrades);
  if (loss > 0.0) st.profitFactor = win / loss;
  else if (win > 0.0) st.profitFactor = 999.0;  // sentinel: "no losing trades"
  if (wins > 0) st.avgWinCents /= static_cast<double>(wins);
  const std::int64_t nloss = st.nTrades - wins;
  if (nloss > 0) st.avgLossCents /= static_cast<double>(nloss);
  return st;
}

}  // namespace plt
