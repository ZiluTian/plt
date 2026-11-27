#include "harness.hpp"
#include "plt/synthetic_feed.hpp"

using namespace plt;

PLT_TEST(feed_is_deterministic_and_positive) {
  SyntheticFeed a(123, "SYNT", 100.0, 0.008, 100, 0.35);
  SyntheticFeed b(123, "SYNT", 100.0, 0.008, 100, 0.35);
  for (int t = 0; t < 500; ++t) {
    const MarketSnapshot sa = a.next();
    const MarketSnapshot sb = b.next();
    PLT_CHECK_EQ(sa.last, sb.last);
    PLT_CHECK_EQ(sa.bid, sb.bid);
    PLT_CHECK_EQ(sa.ask, sb.ask);
    PLT_CHECK(sa.last > 0);
    PLT_CHECK(sa.bid <= sa.last && sa.last <= sa.ask);
    PLT_CHECK_EQ(sa.tick, t);
    PLT_CHECK_EQ(sa.day, t / 100 + 1);
  }
}

PLT_TEST(feed_spread_is_at_least_one_tick) {
  SyntheticFeed f(7, "SYNT", 100.0, 0.008, 100, 0.35);
  for (int t = 0; t < 200; ++t) {
    const MarketSnapshot s = f.next();
    PLT_CHECK(s.ask - s.bid >= 2);  // half-spread of 1..3 cents each side
  }
}
