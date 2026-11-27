#include "harness.hpp"
#include "plt/risk_manager.hpp"

using namespace plt;

namespace {

struct Harness {
  explicit Harness(RiskManager::Limits l =
                       RiskManager::Limits{100, dollars(50000), dollars(100)})
      : lim(std::move(l)), risk(pf, lim, bus, insts) {}
  EventBus bus;
  std::map<std::string, Instrument> insts{{"A", Instrument{"A", "", 1, 1}}};
  Portfolio pf{dollars(100000)};
  RiskManager::Limits lim;
  RiskManager risk;

  Order o(OrderId id, Side s, OrderType t, Shares q, Cents px) {
    Order o;
    o.id = id;
    o.symbol = "A";
    o.side = s;
    o.type = t;
    o.qty = q;
    o.limitPrice = px;
    return o;
  }

  MarketSnapshot snap(int64_t day, int64_t tick, Cents last) {
    MarketSnapshot s;
    s.symbol = "A";
    s.bid = last - 1;
    s.ask = last + 1;
    s.last = last;
    s.bidDepth = 100;
    s.askDepth = 100;
    s.tick = tick;
    s.day = day;
    return s;
  }
};

}  // namespace

PLT_TEST(position_limit) {
  Harness h;
  std::string r;
  h.risk.onSnapshot(h.snap(1, 0, 10000), 10000000);
  // Flat book: an order that would reach exactly the limit is fine...
  PLT_CHECK(h.risk.check(h.o(1, Side::BUY, OrderType::LIMIT, 100, 10000), r));
  // ...but one that would exceed it is not.
  PLT_CHECK(!h.risk.check(h.o(2, Side::BUY, OrderType::LIMIT, 101, 10000), r));
  // Suppose the first order actually filled: position is now +100.
  h.pf.applyFill("A", Side::BUY, 100, 10000, 0);
  PLT_CHECK(h.risk.check(h.o(3, Side::SELL, OrderType::LIMIT, 100, 10000), r));
  PLT_CHECK(!h.risk.check(h.o(4, Side::BUY, OrderType::LIMIT, 1, 10000), r));
  // Shorts count toward the limit too.
  h.pf.applyFill("A", Side::SELL, 200, 10000, 0);  // now -100
  PLT_CHECK(!h.risk.check(h.o(5, Side::SELL, OrderType::LIMIT, 1, 10000), r));
}

PLT_TEST(notional_limit_includes_market_orders) {
  // Big position limit so only the notional check can fire.
  Harness h{RiskManager::Limits{10000, dollars(50000), dollars(100)}};
  std::string r;
  h.risk.onSnapshot(h.snap(1, 0, 10000), 10000000);
  // 400 * 10000 = 4,000,000 cents = $40,000 < $50,000 limit
  PLT_CHECK(h.risk.check(h.o(1, Side::BUY, OrderType::LIMIT, 400, 10000), r));
  // 501 * 10000 = 5,010,000 cents > limit
  PLT_CHECK(!h.risk.check(h.o(2, Side::BUY, OrderType::LIMIT, 501, 10000), r));
  // market orders are checked at the last price
  PLT_CHECK(!h.risk.check(h.o(3, Side::BUY, OrderType::MARKET, 501, 0), r));
  // unknown symbol is always rejected
  Order bad = h.o(4, Side::SELL, OrderType::LIMIT, 1, 0);
  bad.symbol = "B";
  PLT_CHECK(!h.risk.check(bad, r));
}

PLT_TEST(daily_loss_halt_and_next_day_resume) {
  Harness h;
  std::string r;
  int halts = 0, resumes = 0;
  h.bus.subscribe<TradingHalted>([&](const TradingHalted&) { halts++; });
  h.bus.subscribe<TradingResumed>([&](const TradingResumed&) { resumes++; });
  h.risk.onSnapshot(h.snap(1, 0, 10000), 10000000);
  // equity falls $100.01 (10,001 cents), 1 cent beyond the $100 daily-loss limit
  h.risk.onSnapshot(h.snap(1, 1, 9900), 10000000 - 10001);
  PLT_CHECK(h.risk.halted());
  PLT_CHECK(!h.risk.check(h.o(1, Side::BUY, OrderType::LIMIT, 10, 9900), r));
  // new day: reset, halt lifted
  h.risk.onSnapshot(h.snap(2, 0, 9900), 9999900);
  PLT_CHECK(!h.risk.halted());
  PLT_CHECK(h.risk.check(h.o(2, Side::BUY, OrderType::LIMIT, 10, 9900), r));
  PLT_CHECK_EQ(halts, 1);
  PLT_CHECK_EQ(resumes, 1);
}
