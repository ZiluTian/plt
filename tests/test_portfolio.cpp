#include "harness.hpp"
#include "plt/portfolio.hpp"

using namespace plt;

PLT_TEST(long_roundtrip_and_average_cost) {
  Portfolio pf(dollars(100000));
  pf.applyFill("A", Side::BUY, 100, 10000, 100);
  PLT_CHECK_EQ(pf.cash(), 10000000 - 1000000 - 100);
  PLT_CHECK_EQ(pf.position("A"), 100);
  PLT_CHECK_EQ(pf.avgCost("A"), 10000);

  pf.applyFill("A", Side::BUY, 100, 11000, 100);
  PLT_CHECK_EQ(pf.avgCost("A"), 10500);
  PLT_CHECK_EQ(pf.position("A"), 200);

  pf.applyFill("A", Side::SELL, 100, 11000, 100);
  PLT_CHECK_EQ(pf.realizedPnl("A"), 100 * (11000 - 10500));
  PLT_CHECK_EQ(pf.position("A"), 100);
  PLT_CHECK_EQ(pf.avgCost("A"), 10500);  // partial close keeps the average

  pf.mark("A", 12000);
  PLT_CHECK_EQ(pf.equity(), pf.cash() + 100 * 12000);
  PLT_CHECK_EQ(pf.totalUnrealized(), 100 * (12000 - 10500));
}

PLT_TEST(flip_long_to_short_realizes_pnl) {
  Portfolio pf(dollars(100000));
  pf.applyFill("A", Side::BUY, 100, 10000, 100);
  pf.applyFill("A", Side::SELL, 300, 10000, 300);  // close 100, open short 200
  PLT_CHECK_EQ(pf.position("A"), -200);
  PLT_CHECK_EQ(pf.avgCost("A"), 10000);
  // The 100 long shares closed at 10000 against a 10000 basis: zero.
  PLT_CHECK_EQ(pf.realizedPnl("A"), 0);

  pf.applyFill("A", Side::BUY, 200, 9000, 200);  // close the short at 9000
  PLT_CHECK_EQ(pf.position("A"), 0);
  // Short P&L: (basis - exit) * closed = (10000 - 9000) * 200
  PLT_CHECK_EQ(pf.realizedPnl("A"), 200 * (10000 - 9000));
  // Final cash invariant: initial - fees - net cash flow.
  // net flow: +100*10000 - 300*10000 + 200*9000 = -200000 (i.e. we spent 200k? no:
  // buy 100 @10000: -1,000,000; sell 300 @10000: +3,000,000; buy 200 @9000: -1,800,000
  // => net +200,000 into cash)
  const Cents fees = 100 + 300 + 200;
  PLT_CHECK_EQ(pf.cash(), 10000000 + 200000 - fees);
  // equity = initial + realized - fees (flat position)
  PLT_CHECK_EQ(pf.equity(), 10000000 + 200 * (10000 - 9000) - fees);
}

PLT_TEST(multiple_symbols_are_independent) {
  Portfolio pf(dollars(10000));
  pf.applyFill("X", Side::BUY, 10, 5000, 10);
  pf.applyFill("Y", Side::BUY, 20, 2500, 10);
  PLT_CHECK_EQ(pf.position("X"), 10);
  PLT_CHECK_EQ(pf.position("Y"), 20);
  PLT_CHECK_EQ(pf.realizedPnl("X"), 0);
  pf.mark("X", 6000);
  pf.mark("Y", 2400);
  PLT_CHECK_EQ(pf.totalUnrealized(), 10 * (6000 - 5000) + 20 * (2400 - 2500));
}
