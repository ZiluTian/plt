# 04 — The matching engine: a limit-order book in ~200 lines

> *Stage 3. Files: `include/plt/order.hpp`, `include/plt/matching_engine.hpp`,
> `tests/test_matching.cpp` (7 tests).*

**Learning goals.** By the end of this chapter you should be able to:

- state the six LOB invariants the tests pin down (passive-price fills,
  resting non-crossers, FIFO per level, IOC remainder, market-walks-through
  a rest, partial-cancel retention);
- explain price-time priority and why the alternative rules (random,
  pro-rata, display-based) get gamed;
- explain taker/maker economics: where the spread goes, what a rebate is,
  what adverse selection is, and why passive execution is a legitimate
  cost tool;
- name the order types and TIFs the engine supports (LIMIT/MARKET,
  GTC/IOC) and the ones it documents as missing (FOK, DAY, post-only,
  iceberg).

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

## Q&A: C++

**Q: Why `std::map<Cents, std::deque<Rest>, std::greater<Cents>>` for the
bids — and not `std::multimap` or `std::unordered_map`?**
Levels must be *ordered*, because matching walks in price order: the best
bid is the *largest* key (hence `std::greater` — `begin()` is the top of
book, one `begin()` and you have the touch), the best ask the *smallest*
(default order), and the crossing loop consumes levels in that order. An
ordered container keyed by price gives the top of book for free at
O(log L) per level operation, L = distinct price levels (ch. 14.1's second
question). `std::multimap<price, order>` conflates the two orderings —
price order *and* arrival order in one key, so you cannot get FIFO within
a price without scanning; `std::unordered_map` throws away the price order
you match against entirely. Within a level, FIFO priority is exactly a
queue: `std::deque` gives O(1) `push_back`/`pop_front` with stable access
to the front (the order being filled).

**Q: What is the actual cost of this book, and what does a production
engine do instead?**
Two documented costs (ch. 04's "honest costs," ch. 14.1): (1) `std::map`
is a pointer-chasing red-black tree — a cache miss per level operation
(levels are scattered nodes, not contiguous). Production engines use a
sorted vector of levels or a B-tree-like structure for the *level* axis,
trading O(L) level insertion for cache locality at the level count a real
book has (thousands, not the prototype's handful). (2) Cancel is O(n)
within a level — the deque scan in `removeFrom` (ch. 14.1 names it).
Production engines keep an id→position index per level (or an order
*list* with O(1) unlink) so cancel is O(1). The prototype pays the
simpler structure and *names the cost* — the cost is documented, not
hidden (ch. 14.1's "the cost of the one you didn't").

**Q: Why store the resting orders in a `std::deque` rather than a
`std::list` (or a `std::vector`)?**
FIFO with O(1) at *both* ends, in contiguous memory: `std::deque` is
chunked (each chunk flat) — no per-order heap node, no allocation per
resting order, and the hot path touches exactly the two ends (fills pop
the front, new rests push the back). `std::list` is a node per order
(one allocation per order, a cache miss per `pop_front` — correct, slower,
and the allocation is on the *resting* path, which is the path a
high-frequency flow hammers). `std::vector` is O(1) at the back but O(n)
at the front (a pop from the front moves the whole level) — the wrong end
for the fill side. The deque is the container whose cost profile matches
the access pattern: both ends hot, the middle cold (it is only scanned by
cancel, which is the documented O(n), above).

**Q: What does `front().qty -= fill` accomplish that replacing the order
with a new one would not?**
Partial-fill retention (ch. 04's "what the real engine also does"): after
a partial fill, the remainder stays at the *original price* with the
*original time* — its *queue position* (invariant 6; the test
`cancel_partially_filled_resting_order` pins the cancel half). A new order
object (or an erase-and-reinsert) would take a *new* time — jumping the
queue — or would require copying the old time into the new object, which
is a bug source (the time is the second half of the price-time key, ch. 02's
queue-discipline argument). Mutating the `Rest` in place — the quantity
down, the time untouched — is the implementation of the rule: the order
did not leave the level, so its place in the line did not change.

## Q&A: Finance & economics

**Q: Why price-time priority? Why not random, pro-rata, or
display-based?**
Price-time is the unique rule that is *time-stable* — you cannot improve
your queue position by cancelling and resubmitting (the queue is a line,
and resubmitting puts you at the back of it) — and *observable*: you can
compute your own queue position from public L2 data (ch. 04's knowledge
box). Any other rule is inferable and therefore gameable by rational
participants: random lets a fast canceller re-roll; pro-rata rewards size
at the expense of the small order and distorts the visible depth;
display-based rules on what is *shown* rather than what is *queued* (the
display is manipulable — post a small display, hide the size). Venues add
pro-rata and random *variants on top of* price-time for large block
liquidity (ch. 02's book box) — price-time is the substrate, the
time-stable, observable floor.

**Q: A maker earns the spread but loses to adverse selection. State the
trade in one sentence.**
The orders that fill *fastest* are the ones where the price was about to
move against you — informed flow shows up first (ch. 04's taker/maker box)
— so the spread and any rebate the maker collects must cover the expected
loss to the informed traders who pick the maker off; that balance — rebate
vs. getting picked off — is *the* economic decision in market making, and
it is why passive execution (resting limit orders, "post and cancel") is
a legitimate cost-reduction tool for large institutional orders (ch. 11.4's
passive execution) at the price of inventory risk and the pick-off.

**Q: What is a maker rebate, and how can a market maker profit from a flat
market?**
A maker rebate is a small per-share payment the venue pays the *maker*
for supplying liquidity — the taker's fee often funds it, so the flow is
taker → venue → maker (ch. 04's fee box: "real venues often charge takers
and rebate makers"). In a flat market, the MM earns spread + rebate on
each side it fills, *minus* inventory risk (the position it accumulated
waiting) and the adverse-selection losses (the fills where the market
moved against it, above). The net is the market-making edge — positive
when the pick-off rate is low enough — and it is the *only* reason a
market maker can be flat-market profitable: the rebate converts "waiting
is free" into "waiting is paid, but the paid fills are the bad ones."

**Q: When is an IOC the right order type, and when is a GTC resting
order right?**
IOC ("now or nothing") when you want *certainty of no residual*: fill
what you can at this price, cancel the rest — no queue risk, no stale
rest, no "what is still on the book" state to reconcile (ch. 04's
invariant 4; the strategy's flatten orders are GTC here, but a
time-constrained flatten would be IOC). GTC (resting) when you want
*price discipline over time*: rest at your price and let the market come
to you — you accept queue risk (ch. 02's queue position) and adverse
selection (ch. 04) in exchange for the maker economics (the spread, the
rebate). The engine's MARKET order is "IOC with no price" (it never rests;
leftover cancels — ch. 04's TIF table). The documented additions — FOK
(all-or-nothing, atomic), DAY (cancel at session end), post-only (reject
if it would cross), iceberg (display less than size) — are the roadmap
items (ch. 13's P0.5), each with an acceptance test.

## Try it yourself

1. **Multi-level walking.** The current engine has a single pseudo-level
   (ch. 13's M3). Add a *second* ask level to the simulated market (a
   `ask2_` price + depth, one tick worse than `ask_`) and make a market
   sell that exceeds the top level's depth consume the *next* level at a
   weighted-average fill price. The test: a market sell of 150 against
   (100 @ 100.10, 100 @ 100.15) fills 100 @ 100.10 and 50 @ 100.15, and
   the fill event's price is the weighted average (100.13, to the cent).
   This is ch. 11.4's "fill-price realism" seed, made real.
2. **Post-only.** Add `OrderType::POST_ONLY`: a limit order that *would*
   cross is *rejected* (with a reason), never filled. Tests: a post-only
   buy at the ask price is rejected (it would print immediately); a
   post-only buy one tick below the ask rests; a post-only buy that rests
   and then gets walked through by the market *does* fill (it is a resting
   order once it has rested — the reject is at submission only). This is
   ch. 13's P0.5, one of the three.
3. **Self-trade prevention (STP).** The engine currently *allows* a match
   where both legs are our own (ch. 04's "what the real engine also does";
   ch. 13's O2): the OMS applies both legs (ch. 05's self-trade note).
   Implement the venue rule instead: `submit` refuses (or self-cancels,
   per a named policy) a match where the counterparty is our own resting
   order. The test: two of our orders that would match → zero fills, one
   order cancels, both states consistent. Then answer the question the
   existing test suite poses: *which existing test's premise breaks, and
   why is that the correct break* (the self-trade leg in
   `test_matching.cpp` is modeling the simplification, not the venue).

## Where to go next

Chapter 05 wraps this engine in the **OMS** — the client-side order
lifecycle, ids, and the pre-trade risk gate. Chapter 06 is the accounting
that consumes `Fill`s: positions, average cost, cash.
