#pragma once
#include <algorithm>
#include <cstdint>
#include <deque>
#include <limits>
#include <map>
#include <string>
#include "event_bus.hpp"
#include "events.hpp"
#include "instrument.hpp"
#include "order.hpp"
#include "types.hpp"

namespace plt {

// A simplified limit-order-book (LOB) matching engine.
//
// Model (deliberately simple; the full story and the simplifications are in
// docs/book/04-matching-engine.md):
//  - Two books: one deque of resting limit orders per price level, per side.
//    Within a level, priority is FIFO (price-time priority).
//  - The "market" itself is one pseudo level per side: the current
//    snapshot's bid/ask with finite depth. Aggressive orders fill against it.
//  - Fees: a flat fee per share, charged to the aggressor (taker). Real
//    venues charge takers, sometimes makers, and often rebate makers.
//  - A resting order whose price is now crossed by the market quote fills
//    against the market at its own (passive) price.
class MatchingEngine {
 public:
  MatchingEngine(std::string symbol, Instrument inst, EventBus& bus, Cents feePerShare)
      : symbol_(std::move(symbol)), inst_(inst), bus_(bus), fee_(feePerShare) {}

  const Instrument& instrument() const { return inst_; }

  // Update market liquidity. Also fills resting orders the new quote crossed.
  void onSnapshot(const MarketSnapshot& s) {
    bid_ = s.bid; ask_ = s.ask; last_ = s.last;
    bidDepth_ = s.bidDepth; askDepth_ = s.askDepth;
    tick_ = s.tick; haveSnap_ = true;
    passiveMatching();
  }

  // Submit an order (its id must already be assigned by the OMS).
  // Synchronous: every fill it causes has happened when this returns.
  void submit(const Order& o) {
    orders_[o.id] = o;
    if (o.side == Side::BUY) crossAsBuyer(o);
    else                     crossAsSeller(o);
  }

  // Cancel a resting (working or partially filled) order.
  bool cancel(OrderId id) {
    auto it = orders_.find(id);
    if (it == orders_.end()) return false;
    if (it->second.state != OrderState::WORKING &&
        it->second.state != OrderState::PARTIALLY_FILLED)
      return false;
    const Order& o = it->second;
    if (o.side == Side::BUY) removeFrom(bids_, o.limitPrice, id);
    else                     removeFrom(asks_, o.limitPrice, id);
    it->second.state = OrderState::CANCELLED;
    it->second.note = "cancelled by client";
    bus_.publish(OrderUpdate{id, OrderState::CANCELLED, it->second.note});
    return true;
  }

  const Order* find(OrderId id) const {
    auto it = orders_.find(id);
    return it == orders_.end() ? nullptr : &it->second;
  }

  Cents bestBid() const { return bids_.empty() ? 0 : bids_.begin()->first; }
  Cents bestAsk() const { return asks_.empty() ? 0 : asks_.begin()->first; }
  Cents last()      const { return last_; }
  std::int64_t fillCount() const { return fills_; }

 private:
  struct Rest { OrderId id; Shares qty; };  // one resting order; the price is the map key, so Rest needs only id + qty

  // O(n) linear scan within the level — the documented cost of cancel.
  // (An id->index map would make it O(1), but it must be rebuilt on every
  // fill; at this scale the scan wins.)
  template <typename BookT>
  static void removeFrom(BookT& book, Cents price, OrderId id) {
    auto level = book.find(price);
    if (level == book.end()) return;
    for (auto rit = level->second.begin(); rit != level->second.end(); ++rit)
      if (rit->id == id) { level->second.erase(rit); break; }
    if (level->second.empty()) book.erase(level);
  }

  void passiveMatching() {
    // A resting bid at or above the market ask now crosses.
    while (haveSnap_ && !bids_.empty() && bids_.begin()->first >= ask_ && askDepth_ > 0)
      takeFromBids();
    while (haveSnap_ && !asks_.empty() && asks_.begin()->first <= bid_ && bidDepth_ > 0)
      takeFromAsks();
  }

  // The market (snapshot liquidity) takes from the best resting level.
  // The resting order fills at its own price (it is passive).
  void takeFromBids() {
    auto levelIt = bids_.begin();
    auto& level = levelIt->second;
    auto& front = level.front();
    const Cents price = levelIt->first;
    const Shares fill = std::min(front.qty, askDepth_);
    askDepth_ -= fill;
    doFill(front.id, 0, price, fill);
    noteFill(front.id);  // resting order filled by the market
    front.qty -= fill;
    if (front.qty == 0) level.pop_front();
    if (level.empty()) bids_.erase(levelIt);
  }

  void takeFromAsks() {
    auto levelIt = asks_.begin();
    auto& level = levelIt->second;
    auto& front = level.front();
    const Cents price = levelIt->first;
    const Shares fill = std::min(front.qty, bidDepth_);
    bidDepth_ -= fill;
    doFill(front.id, 0, price, fill);
    noteFill(front.id);  // resting order filled by the market
    front.qty -= fill;
    if (front.qty == 0) level.pop_front();
    if (level.empty()) asks_.erase(levelIt);
  }

  void crossAsBuyer(const Order& o) {
    auto& rec = orders_.at(o.id);
    // A market order has no price cap: any fill price is acceptable (hence
    // the sentinel). A limit order never fills beyond its limit.
    const Cents cap = (o.type == OrderType::LIMIT) ? o.limitPrice
                                                   : std::numeric_limits<Cents>::max();
    while (rec.filledQty < o.qty) {
      const Shares rem = o.qty - rec.filledQty;
      // 1) resting asks (price-time priority: lowest price first)
      if (!asks_.empty() && asks_.begin()->first <= cap) {
        auto levelIt = asks_.begin();
        auto& level = levelIt->second;
        auto& front = level.front();
        const Cents price = levelIt->first;
        const Shares fill = std::min(front.qty, rem);
        doFill(o.id, front.id, price, fill);
        front.qty -= fill;
        if (front.qty == 0) level.pop_front();
        if (level.empty()) asks_.erase(levelIt);
        continue;
      }
      // 2) market ask
      if (haveSnap_ && ask_ > 0 && ask_ <= cap && askDepth_ > 0) {
        const Shares fill = std::min(askDepth_, rem);
        doFill(o.id, 0, ask_, fill);
        askDepth_ -= fill;
        continue;
      }
      break;
    }
    settle(o);
  }

  void crossAsSeller(const Order& o) {
    auto& rec = orders_.at(o.id);
    const Cents floor = (o.type == OrderType::LIMIT) ? o.limitPrice : 0;
    while (rec.filledQty < o.qty) {
      const Shares rem = o.qty - rec.filledQty;
      // 1) resting bids (highest price first)
      if (!bids_.empty() && bids_.begin()->first >= floor) {
        auto levelIt = bids_.begin();
        auto& level = levelIt->second;
        auto& front = level.front();
        const Cents price = levelIt->first;
        const Shares fill = std::min(front.qty, rem);
        doFill(o.id, front.id, price, fill);
        front.qty -= fill;
        if (front.qty == 0) level.pop_front();
        if (level.empty()) bids_.erase(levelIt);
        continue;
      }
      // 2) market bid
      if (haveSnap_ && bid_ > 0 && bid_ >= floor && bidDepth_ > 0) {
        const Shares fill = std::min(bidDepth_, rem);
        doFill(o.id, 0, bid_, fill);
        bidDepth_ -= fill;
        continue;
      }
      break;
    }
    settle(o);
  }

  // Record one fill of aggressor `id` at `price`; fee = fee_ * qty, charged
  // to the aggressor only. A resting counterparty (counterId != 0) gets its
  // state updated too.
  void doFill(OrderId id, OrderId counterId, Cents price, Shares qty) {
    auto& rec = orders_.at(id);
    const Shares before = rec.filledQty;
    rec.filledQty += qty;
    rec.avgFillPrice = (rec.avgFillPrice * before + price * qty) / rec.filledQty;  // running VWAP of fills; integer division truncates (< 1 cent)
    const Cents fee = fee_ * qty;
    rec.fees += fee;
    fills_++;
    bus_.publish(Fill{id, counterId, symbol_, rec.side, qty, price, fee, tick_});
    if (counterId != 0) {
      orders_.at(counterId).filledQty += qty;  // resting leg of the same trade
      noteFill(counterId);
    }
  }

  // Update state (and notify) for an order whose filledQty just changed.
  void noteFill(OrderId id) {
    auto& c = orders_.at(id);
    const bool done = c.filledQty >= c.qty;
    c.state = done ? OrderState::FILLED : OrderState::PARTIALLY_FILLED;
    bus_.publish(OrderUpdate{id, c.state, done ? "fully filled" : "partial fill"});
  }

  // Terminal handling for the aggressor after its consumption loop.
  void settle(const Order& o) {
    auto& rec = orders_.at(o.id);
    if (rec.filledQty >= o.qty) {
      rec.state = OrderState::FILLED;
      bus_.publish(OrderUpdate{o.id, OrderState::FILLED, "fully filled"});
    } else if (o.tif == TimeInForce::IOC || o.type == OrderType::MARKET) {
      rec.state = OrderState::CANCELLED;
      rec.note = (o.type == OrderType::MARKET) ? "no liquidity"
                                               : "IOC remainder cancelled";
      bus_.publish(OrderUpdate{o.id, OrderState::CANCELLED, rec.note});
    } else {
      // Rest on the book at the limit price. Re-add the remainder at the
      // BACK of the level: nothing else can have entered this level during
      // the synchronous consumption loop, so the back IS its original time
      // position (price-time priority preserved).
      rec.state = OrderState::WORKING;
      if (o.side == Side::BUY)
        bids_[o.limitPrice].push_back(Rest{o.id, o.qty - rec.filledQty});
      else
        asks_[o.limitPrice].push_back(Rest{o.id, o.qty - rec.filledQty});
      bus_.publish(OrderUpdate{o.id, OrderState::WORKING, "resting on book"});
    }
  }

  std::string symbol_;
  Instrument  inst_;
  EventBus&   bus_;
  Cents       fee_;

  // Bids: highest price first (std::greater) so begin() is the best bid;
  // asks: lowest first so begin() is the best ask. Top of book is O(1);
  // level insert/find is O(log L), L = distinct price levels.
  std::map<Cents, std::deque<Rest>, std::greater<Cents>> bids_;
  std::map<Cents, std::deque<Rest>> asks_;
  std::map<OrderId, Order> orders_;

  Cents  bid_ = 0, ask_ = 0, last_ = 0;
  Shares bidDepth_ = 0, askDepth_ = 0;
  std::int64_t tick_ = 0;
  bool   haveSnap_ = false;
  std::int64_t fills_ = 0;
};

}  // namespace plt
