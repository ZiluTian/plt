#pragma once
#include <cstdint>
#include <string>
#include "order.hpp"
#include "types.hpp"

namespace plt {

// One market-data snapshot (Level 1). The Stage 4 matching engine treats
// the top of book as "market liquidity"; a real L2 feed carries N price
// levels per side. See docs/book/02-money-and-markets.md.
struct MarketSnapshot {
  std::string symbol;
  Cents  bid;        // best (highest) price someone will pay
  Cents  ask;        // best (lowest) price someone will sell at
  Cents  last;       // last traded price
  Shares bidDepth;   // shares resting at the best bid
  Shares askDepth;   // shares resting at the best ask
  std::int64_t tick; // absolute tick index (day 1 tick 0 => 0)
  std::int64_t day;  // 1-based session number
};

// A fill of one order. `orderId` is the aggressor (the order that crossed
// the spread); `counterOrderId` is the resting order it matched, 0 if the
// counterparty was the simulated market.
struct Fill {
  OrderId     orderId;
  OrderId     counterOrderId = 0;
  std::string symbol;
  Side        side;      // side of the aggressor order
  Shares      qty;
  Cents       price;
  Cents       fee;
  std::int64_t tick;
};

// Order-lifecycle notification from the matching engine (or a reject from
// the OMS risk gate).
struct OrderUpdate {
  OrderId     orderId;
  OrderState  state;
  std::string reason;
};

// Risk kill-switch signals.
struct TradingHalted  { std::string reason; std::int64_t tick; };
struct TradingResumed { std::string reason; std::int64_t tick; };

}  // namespace plt
