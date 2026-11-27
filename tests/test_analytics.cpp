#include "harness.hpp"
#include <cmath>
#include "plt/analytics.hpp"

using namespace plt;

PLT_TEST(stats_on_deterministic_equity_curve) {
  // 2 sessions x 100 ticks: +0.1% per tick on day 1, -0.2% per tick on day 2.
  std::vector<Cents> eq;
  eq.reserve(201);
  double e = 1000000.0;
  eq.push_back(static_cast<Cents>(std::llround(e)));
  for (int t = 0; t < 100; ++t) { e *= 1.001; eq.push_back(static_cast<Cents>(std::llround(e))); }
  for (int t = 0; t < 100; ++t) { e *= 0.998; eq.push_back(static_cast<Cents>(std::llround(e))); }
  const PerformanceStats st = analyze(eq, 100);
  const double expectedTotal = (std::pow(1.001, 100) * std::pow(0.998, 100) - 1.0) * 100.0;
  PLT_CHECK_NEAR(st.totalReturnPct, expectedTotal, 0.01);
  // The peak is at the end of day 1; the trough at the very end.
  const double expectedDd = (1.0 - std::pow(0.998, 100)) * 100.0;
  PLT_CHECK_NEAR(st.maxDrawdownPct, expectedDd, 0.01);
  PLT_CHECK(st.sharpe < 0.0);          // net negative over the window
  PLT_CHECK(st.var95Pct > 0.0);        // the worst 5% is the day-2 ticks
  PLT_CHECK_NEAR(st.var95Pct, 0.2, 0.01);
}

PLT_TEST(trade_level_stats) {
  std::vector<Cents> eq{1000000, 1001000};
  const PerformanceStats st = analyze(eq, 1, {100, -50, 200, -100});
  PLT_CHECK_EQ(st.nTrades, 4);
  PLT_CHECK_NEAR(st.profitFactor, 2.0, 1e-9);   // 300 / 150
  PLT_CHECK_NEAR(st.winRatePct, 50.0, 1e-9);
  PLT_CHECK_NEAR(st.avgWinCents, 150.0, 1e-9);
  PLT_CHECK_NEAR(st.avgLossCents, 75.0, 1e-9);  // stored as a positive magnitude
}

PLT_TEST(empty_and_tiny_curves_are_safe) {
  PLT_CHECK(analyze({}, 100).sharpe == 0.0);
  std::vector<Cents> one{1000000};
  PLT_CHECK(analyze(one, 100).totalReturnPct == 0.0);
}
