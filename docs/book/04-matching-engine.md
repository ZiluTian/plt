# 04 — The matching engine: a limit-order book in ~200 lines

> *Stage 3. Files: `include/plt/order.hpp`, `include/plt/matching_engine.hpp`,
> `tests/test_matching.cpp` (7 tests).*

## What this stage builds

A **limit-order book (LOB)**: the data structure every exchange runs,
reduced to the parts a trading *client* needs to reason about.

```cpp
class MatchingEngine {
  // bids: highest price first; asks: lowest price first
  std::map<Cents, std::deque<Rest>, std::greater<Cents>> bids_;
  std::map<Cents, std::deque<Rest>> asks_;
  std::map<OrderId, Order> orders_;
  // the simulated "market" (top-of-book liquidity):
  Cents bid_, ask_, last_;  Shares bidDepth_, askDepth_;
};
```

- **Resting orders** live in the two maps: one deque per price level,
  FIFO within a level → **price-time priority**.
- **The market itself** is a pseudo-level at the snapshot's bid/ask with
  finite depth. Aggressive orders fill against it. This is the honest way
  to model "the other side": in a real book *someone* is always resting;
  here that someone is the feed's top-of-book depth.
- **Fees**: flat `feePerShare` (default 1 cent) charged to the aggressor
  (the *taker*). Real venues often charge takers and rebate makers — a
  *rebate* is a small payment to the maker for supplying liquidity,
  which is how a market maker can profit from a flat market; the
  direction of that flow is part of the cost model of every strategy.

### Knowledge box: takers and makers

- A **taker** (aggressor) crosses the spread: a market order, or a limit
  order that prints immediately against the opposite side. The taker pays
  the spread *plus* fees — immediacy has a price.
- A **maker** (passive) rests an order on the book and waits. The maker
  *earns* the spread (and, on many venues, a rebate) but faces
  **adverse selection**: the orders that fill fastest are the ones where
  the price was about to move against you (informed flow shows up first).
  That tradeoff — rebate vs. getting picked off — is *the* economic
  decision in market making, and it is why passive execution (resting
  limit orders, "post and cancel") is a legitimate cost-reduction tool
  for large institutional orders.

### Knowledge box: why price-time priority

Given a bid at 99.90 (order A, 10:00:01) and a bid at 99.90 (order B,
10:00:02), a sell *printing* against that level must hit A first. (A
*print* is an executed trade: a price "prints at 99.90" when a trade
executes there.) Any other rule (random, pro-rata — fill in proportion
to size at the level — or display-based) would let later orders jump the
queue, and rational participants would infer the rule and game it;
price-time is the unique rule that is *time-stable* (you cannot improve
your position by resubmitting) and *observable* (you can compute your own
queue position from the public data). Venues add *pro-rata* and *random*
variants for large block liquidity, but price-time is the substrate.

## The four entry points, and the invariants

```cpp
void onSnapshot(const MarketSnapshot& s);  // market moved; maybe fill rests
void submit(const Order& o);               // new order (id already assigned)
bool cancel(OrderId id);                   // cancel a resting order
const Order* find(OrderId id) const;
```

The invariants the tests pin down:

1. **A crossing order fills at the *passive* price.** A limit buy at
   100.20 against an ask of 100.10 fills at **100.10** — you never pay
   more than the resting order's price (tests:
   `limit_buy_crosses_and_fills_at_passive_price`,
   `market_sell_fills_at_passive_bid`).
2. **Non-crossing limits rest; cancels remove them from the book.**
   (`limit_buy_that_does_not_cross_rests`)
3. **Price-time priority is FIFO per level.** Two bids at 99.00, a market
   sell of 60: the first bid takes 50, the second takes 10.
   (`price_time_priority`)
4. **IOC leaves no remainder.** A limit buy of 150 against 100 shares of
   market ask depth fills 100 and cancels the rest. (`ioc_remainder_is_cancelled`)
5. **Resting orders fill when the *market* walks through them** — the
   inverse of (1): your resting bid at 100.05 prints when the ask drops
   to 100.05. (`resting_order_fills_when_market_walks_through_it`)
6. **Partially-filled resting orders can be cancelled** with the remainder
   gone from the book. (`cancel_partially_filled_resting_order`)

### Knowledge box: order types and time-in-force

| Type | Behavior in this engine |
|---|---|
| `LIMIT` | fills at ≤ limit (buy) / ≥ limit (sell); remainder rests |
| `MARKET` | fills against whatever is there; **never rests** — leftover cancels |
| TIF `GTC` | good 'til cancelled (default) |
| TIF `IOC` | immediate-or-cancel: fill what you can now, cancel the rest |

Real venues add `FOK` (fill-or-kill: all or nothing, atomically),
`DAY` (cancel at session end), post-only (reject if it would cross),
iceberg (display less than size), and exchange-specific extensions.
`LIMIT` + `MARKET` with `GTC`/`IOC` cover the execution styles this
platform's strategy and risk actually use.

### Knowledge box: what the *real* matching engine also does

- **Self-trade prevention (STP)**: never match your order against your
  own. Here we *allow* self-trades (the OMS applies both legs; see
  chapter 05) — a deliberate, documented simplification, and a good
  exercise to close the gap.
- **Partial-fill retention**: after a partial fill, the remainder stays
  at the *original price* with *original time* (queue position).
  Implemented (`front.qty -= fill`).
- **Order validation** (price band checks, max-size, session state):
  lives in the OMS/risk here, on the venue in reality.
- **Atomicity of a single order against a level**: a real engine decides
  fills in an all-or-nothing loop *before* notifying; ours notifies per
  fill, which is fine single-threaded and would need batching under
  concurrency (chapter 11).

## The trap we hit (stage 3)

The first draft of `doFill(aggressor, counter)` updated the aggressor's
`filledQty` but **forgot to update the counterparty's** — a resting order
that got taken never advanced toward `FILLED`, so price-time priority
looked broken (the second bid at the same price was never reached). The
test that caught it (`price_time_priority`) is one of the two tests whose
*only* job is to watch the counter side of a fill. General lesson:
**every event that moves one party's state moves a second party's
state** — fills, cancels, day-end cancels, expiries. When you write the
state machine, enumerate the *pairs*, not the orders.

A second, quieter trap: a limit order that crosses *its own* limit price
after the market moved is easy to implement as "always rest" or "always
cross". The correct rule is *re-evaluate on every snapshot*
(`passiveMatching()` runs at the top of `onSnapshot`), which is what makes
invariant 5 hold.

## Where to go next

Chapter 05 wraps this engine in the **OMS** — the client-side order
lifecycle, ids, and the pre-trade risk gate. Chapter 06 is the accounting
that consumes `Fill`s: positions, average cost, cash.
