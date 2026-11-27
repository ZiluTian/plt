#include "harness.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include "plt/matching_engine.hpp"

// Helper shared by the matching tests.
namespace {

plt::Instrument inst() { return plt::Instrument{"SYNT", "test", 1, 1}; }

void snapshot(plt::MatchingEngine& e, plt::Cents bid, plt::Cents ask,
              plt::Cents last, plt::Shares bidD, plt::Shares askD) {
  plt::MarketSnapshot s;
  s.symbol = "SYNT";
  s.bid = bid;
  s.ask = ask;
  s.last = last;
  s.bidDepth = bidD;
  s.askDepth = askD;
  s.tick = 1;
  s.day = 1;
  e.onSnapshot(s);
}

plt::Order mkOrder(plt::OrderId id, plt::Side side, plt::OrderType type,
                   plt::Shares qty, plt::Cents px,
                   plt::TimeInForce tif = plt::TimeInForce::GTC) {
  plt::Order o;
  o.id = id;
  o.symbol = "SYNT";
  o.side = side;
  o.type = type;
  o.qty = qty;
  o.limitPrice = px;
  o.tif = tif;
  return o;
}

}  // namespace

PLT_TEST(limit_buy_crosses_and_fills_at_passive_price) {
  plt::EventBus bus;
  plt::MatchingEngine e("SYNT", inst(), bus, 1);
  snapshot(e, 9990, 10010, 10000, 500, 500);
  e.submit(mkOrder(1, plt::Side::BUY, plt::OrderType::LIMIT, 100, 10020));
  const auto* o = e.find(1);
  PLT_CHECK(o->state == plt::OrderState::FILLED);
  PLT_CHECK_EQ(o->filledQty, 100);
  PLT_CHECK_EQ(o->avgFillPrice, 10010);  // fills at the (passive) market ask
  PLT_CHECK_EQ(o->fees, 100);            // 1 cent/share
}

PLT_TEST(limit_buy_that_does_not_cross_rests) {
  plt::EventBus bus;
  plt::MatchingEngine e("SYNT", inst(), bus, 1);
  snapshot(e, 9990, 10010, 10000, 500, 500);
  e.submit(mkOrder(1, plt::Side::BUY, plt::OrderType::LIMIT, 100, 9980));
  PLT_CHECK(e.find(1)->state == plt::OrderState::WORKING);
  PLT_CHECK_EQ(e.bestBid(), 9980);
  PLT_CHECK(e.cancel(1));
  PLT_CHECK(e.find(1)->state == plt::OrderState::CANCELLED);
  PLT_CHECK_EQ(e.bestBid(), 0);
}

PLT_TEST(price_time_priority) {
  plt::EventBus bus;
  plt::MatchingEngine e("SYNT", inst(), bus, 1);
  snapshot(e, 9900, 10000, 9950, 10, 10);
  e.submit(mkOrder(1, plt::Side::BUY, plt::OrderType::LIMIT, 50, 9900));  // rests
  e.submit(mkOrder(2, plt::Side::BUY, plt::OrderType::LIMIT, 50, 9900));  // behind 1
  // A market sell of 60 must fill order 1 first (50), then order 2 (10).
  e.submit(mkOrder(3, plt::Side::SELL, plt::OrderType::MARKET, 60, 0));
  PLT_CHECK(e.find(1)->state == plt::OrderState::FILLED);
  PLT_CHECK_EQ(e.find(2)->filledQty, 10);
  PLT_CHECK(e.find(3)->state == plt::OrderState::FILLED);
  PLT_CHECK_EQ(e.find(3)->avgFillPrice, 9900);  // both at the bid
  PLT_CHECK_EQ(e.find(3)->fees, 60);
}

PLT_TEST(ioc_remainder_is_cancelled) {
  plt::EventBus bus;
  plt::MatchingEngine e("SYNT", inst(), bus, 1);
  snapshot(e, 9990, 10010, 10000, 100, 100);  // market ask depth only 100
  e.submit(mkOrder(1, plt::Side::BUY, plt::OrderType::LIMIT, 150, 10020,
                   plt::TimeInForce::IOC));
  PLT_CHECK(e.find(1)->state == plt::OrderState::CANCELLED);
  PLT_CHECK_EQ(e.find(1)->filledQty, 100);
  PLT_CHECK_EQ(e.find(1)->avgFillPrice, 10010);
  PLT_CHECK_EQ(e.find(1)->note.size(), std::string("IOC remainder cancelled").size());
}

PLT_TEST(resting_order_fills_when_market_walks_through_it) {
  plt::EventBus bus;
  plt::MatchingEngine e("SYNT", inst(), bus, 1);
  snapshot(e, 10000, 10020, 10010, 100, 100);
  e.submit(mkOrder(1, plt::Side::BUY, plt::OrderType::LIMIT, 100, 10005));  // rests
  PLT_CHECK(e.find(1)->state == plt::OrderState::WORKING);
  snapshot(e, 10003, 10005, 10004, 100, 100);  // ask drops to our bid
  PLT_CHECK(e.find(1)->state == plt::OrderState::FILLED);
  PLT_CHECK_EQ(e.find(1)->avgFillPrice, 10005);  // passive price
}

PLT_TEST(cancel_partially_filled_resting_order) {
  plt::EventBus bus;
  plt::MatchingEngine e("SYNT", inst(), bus, 1);
  snapshot(e, 9900, 10000, 9950, 10, 10);
  e.submit(mkOrder(1, plt::Side::BUY, plt::OrderType::LIMIT, 50, 9900));  // rests
  e.submit(mkOrder(2, plt::Side::SELL, plt::OrderType::MARKET, 20, 0));   // takes 20
  PLT_CHECK_EQ(e.find(1)->filledQty, 20);
  PLT_CHECK(e.find(1)->state == plt::OrderState::PARTIALLY_FILLED);
  PLT_CHECK(e.cancel(1));
  PLT_CHECK(e.find(1)->state == plt::OrderState::CANCELLED);
  PLT_CHECK_EQ(e.bestBid(), 0);
  PLT_CHECK(!e.cancel(2));  // already terminal
}

PLT_TEST(market_sell_fills_at_passive_bid) {
  plt::EventBus bus;
  plt::MatchingEngine e("SYNT", inst(), bus, 1);
  snapshot(e, 9995, 10005, 10000, 300, 300);
  e.submit(mkOrder(1, plt::Side::SELL, plt::OrderType::MARKET, 100, 0));
  PLT_CHECK(e.find(1)->state == plt::OrderState::FILLED);
  PLT_CHECK_EQ(e.find(1)->avgFillPrice, 9995);
  PLT_CHECK_EQ(e.find(1)->fees, 100);
}
