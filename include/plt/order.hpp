#pragma once
#include <cstdint>
#include <string>
#include "types.hpp"

namespace plt {

using OrderId = std::int64_t;

enum class Side        { BUY, SELL };
enum class OrderType   { LIMIT, MARKET };
enum class TimeInForce { GTC, IOC };
enum class OrderState  {
  PENDING,          // created, not yet risk-checked
  ACCEPTED,         // passed risk, routed to the exchange
  WORKING,          // resting on the book
  PARTIALLY_FILLED, // informational: some quantity has filled
  FILLED,           // terminal: fully filled
  CANCELLED,       // terminal: cancelled (possibly with partial fills)
  REJECTED          // terminal: failed the risk gate
};

inline const char* stateName(OrderState s) {
  switch (s) {
    case OrderState::PENDING:          return "PENDING";
    case OrderState::ACCEPTED:         return "ACCEPTED";
    case OrderState::WORKING:          return "WORKING";
    case OrderState::PARTIALLY_FILLED: return "PARTIALLY_FILLED";
    case OrderState::FILLED:           return "FILLED";
    case OrderState::CANCELLED:        return "CANCELLED";
    case OrderState::REJECTED:         return "REJECTED";
  }
  return "?";
}

struct Order {
  OrderId     id         = 0;
  std::string symbol;
  Side        side       = Side::BUY;
  OrderType   type       = OrderType::LIMIT;
  Shares      qty        = 0;
  Cents       limitPrice = 0;  // required for LIMIT
  TimeInForce tif        = TimeInForce::GTC;
  OrderState  state      = OrderState::PENDING;
  Shares      filledQty  = 0;
  Cents       avgFillPrice = 0;
  Cents       fees       = 0;
  std::string note;           // reject reason / cancel reason
};

}  // namespace plt
