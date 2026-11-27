#pragma once
#include <map>
#include <string>
#include <utility>
#include "event_bus.hpp"
#include "events.hpp"
#include "matching_engine.hpp"
#include "order.hpp"
#include "portfolio.hpp"
#include "risk_manager.hpp"

namespace plt {

// Order Management System: the client-side gateway for orders.
//
// Responsibilities (docs/book/05-order-management.md):
//  - assign client order ids
//  - route through the risk gate BEFORE the exchange (pre-trade)
//  - keep a client-side order table (display, reconciliation, audit)
//  - apply fills to the portfolio (the OMS is the only writer of cash)
//
// The matching engine is authoritative for the book; the OMS table is the
// client view. In a real system they are reconciled continuously.
class OMS {
 public:
  OMS(EventBus& bus, MatchingEngine& engine, Portfolio& portfolio,
      RiskManager& risk, const std::map<std::string, Instrument>& instruments)
      : bus_(bus), engine_(engine), pf_(portfolio), risk_(risk),
        instruments_(instruments) {
    // NOTE: subscription order matters. This handler must run BEFORE any
    // subscriber that reads the post-fill portfolio state.
    bus_.subscribe<Fill>([this](const Fill& f) {
      auto apply = [&](OrderId oid, Side side, Cents fee) {
        auto it = table_.find(oid);
        if (it == table_.end()) return;
        it->second.filledQty += f.qty;
        it->second.fees += fee;
        if (it->second.filledQty >= it->second.qty)
          it->second.state = OrderState::FILLED;
        realizedDelta_ += pf_.applyFill(f.symbol, side, f.qty, f.price, fee);
      };
      apply(f.orderId, f.side, f.fee);
      // If our own resting order was the counterparty, apply that leg too
      // (self-trade: net position change zero, net cash change -fee).
      if (f.counterOrderId != 0) {
        const Side cside = (f.side == Side::BUY) ? Side::SELL : Side::BUY;
        apply(f.counterOrderId, cside, 0);
      }
    });
    bus_.subscribe<OrderUpdate>([this](const OrderUpdate& u) {
      auto it = table_.find(u.orderId);
      if (it == table_.end()) return;
      it->second.state = u.state;
      if (!u.reason.empty()) it->second.note = u.reason;
    });
  }

  // Returns {orderId, accepted}. Rejections still return the id; the table
  // carries the reason.
  std::pair<OrderId, bool> order(const std::string& sym, Side side, OrderType type,
                                 Shares qty, Cents limitPrice, TimeInForce tif) {
    const OrderId id = ++seq_;
    Order o;
    o.id = id; o.symbol = sym; o.side = side; o.type = type;
    o.qty = qty; o.limitPrice = limitPrice; o.tif = tif;
    std::string reason;
    if (!risk_.check(o, reason)) {
      o.state = OrderState::REJECTED;
      o.note = reason;
      table_[id] = o;
      bus_.publish(OrderUpdate{id, OrderState::REJECTED, reason});
      return {id, false};
    }
    o.state = OrderState::ACCEPTED;
    table_[id] = o;
    engine_.submit(o);
    return {id, true};
  }

  bool cancel(OrderId id) { return engine_.cancel(id); }

  // Realized-P&L delta accumulated by fills since the last call. Subscribers
  // to Fill that are registered AFTER the OMS's own handler can pick this up
  // (the OMS handler has already run by the time they do).
  Cents takeRealizedDelta() {
    Cents d = realizedDelta_;
    realizedDelta_ = 0;
    return d;
  }

  const Order* find(OrderId id) const {
    auto it = table_.find(id);
    return it == table_.end() ? nullptr : &it->second;
  }
  const std::map<OrderId, Order>& table() const { return table_; }

  // The id the next order() call will assign. A strategy may peek this to
  // track an order BEFORE submitting it, because order() fills (and thus
  // emits terminal events) synchronously. Safe under the platform's
  // single-threaded model: no event handler may submit another order while
  // we are between the peek and the call.
  OrderId peekNextId() const { return seq_ + 1; }
  std::int64_t numOrders() const { return seq_; }

 private:
  EventBus& bus_;
  MatchingEngine& engine_;
  Portfolio& pf_;
  RiskManager& risk_;
  const std::map<std::string, Instrument>& instruments_;
  std::map<OrderId, Order> table_;
  OrderId seq_ = 0;
  Cents realizedDelta_ = 0;
};

}  // namespace plt
