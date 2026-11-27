# 05 — The OMS: order lifecycle, ids, and the risk gate

> *Stage 4 (part 1). Files: `include/plt/oms.hpp`.*

## What this stage builds

The **Order Management System** is the client's front door to the market.
It owns four things:

1. **Client order ids.** Every order gets a monotonically increasing
   `OrderId` *before* it is submitted. Ids are what logs, fills, and
   reconciliations join on — a fill without a client id is an incident.
2. **The risk gate, in the right place.** `OMS::order()` asks
   `RiskManager::check()` *before* `engine_.submit()`. The strategy never
   talks to the engine directly; there is exactly one path to the market,
   and it passes through risk.
3. **The client-side order table.** A `std::map<OrderId, Order>` updated
   from `Fill` and `OrderUpdate` events — the view the (human or machine)
   client sees, and the audit trail.
4. **The application of fills to the portfolio.** The OMS is the *only*
   component that calls `Portfolio::applyFill`. One writer of cash.

```cpp
std::pair<OrderId, bool> order(symbol, side, type, qty, limitPrice, tif) {
  const OrderId id = ++seq_;
  ...
  if (!risk_.check(o, reason)) {            // pre-trade
    o.state = REJECTED; table_[id] = o;
    bus_.publish(OrderUpdate{id, REJECTED, reason});
    return {id, false};
  }
  o.state = ACCEPTED; table_[id] = o;
  engine_.submit(o);                         // synchronous; fills now
  return {id, true};
}
```

### Knowledge box: the order lifecycle (as a state machine)

```
 PENDING --risk ok--> ACCEPTED --submit--> WORKING (resting)
    |                     |                  |  |
    +---risk no--> REJECTED (terminal)   partial  terminal
                                               fills    FILLED
 WORKING --cancel--> CANCELLED (terminal; may carry partial fills)
 IOC remainder / market no-liquidity --> CANCELLED
```

Two properties that matter in production and are visible here:

- **Terminal states are exactly** `{FILLED, CANCELLED, REJECTED}`.
  Everything a monitoring system needs ("is this order still a
  liability?") is a membership test in that set.
- **A cancel can carry partial fills.** `CANCELLED` does not mean "never
  filled"; it means "no more will fill". Accounting must sum the fills,
  not read the state. (The matching test
  `cancel_partially_filled_resting_order` pins this down.)

### Knowledge box: why a client-side table *and* an engine table?

The engine's `orders_` map is authoritative for *the book*; the OMS table
is authoritative for *the client*. In a real deployment these are on
different machines (your OMS, their venue) and they **reconcile**
continuously: compare your open orders to the venue's snapshot, your fills
to the venue's fill report, and page a human on any mismatch. Duplicating
the table in the prototype is deliberate: it makes the reconciliation
pattern concrete instead of abstract.

## The two handler subtleties

**Fills apply to *both* legs when the counterparty is our own resting
order** (self-trade). The `Fill` event names the aggressor; the OMS
re-derives the counterparty's side and applies a second `applyFill` with
zero fee (the taker already paid). Net effect of a self-trade: position
unchanged, cash down by the fee. (In production you would not *want*
self-trades; chapter 11's STP note.)

**Subscription order is load-bearing.** The OMS constructs its `Fill`
handler first; any component that reads post-fill portfolio state (the
backtester's realized-P&L capture, chapter 09) must subscribe *after* the
OMS. The bus guarantees registration order; the *design* must still keep
"OMS before readers" true, and the backtest driver's comments say so at
the exact line where it would otherwise break.

## The trap we hit (stage 4)

`nextId()` returned `seq_`, but `order()` assigns `++seq_` — so a
"peek the next id, then submit" pattern (which the strategy needs,
chapter 08) would track id N while the order got id N+1. The fix is
`peekNextId() { return seq_ + 1; }` with a comment stating the invariant
that makes it safe (single-threaded; no handler may submit another order
between peek and submit). General lesson: **id-assignment is a
synchronization primitive**; whenever "reserve an id before the action"
matters, the reservation must be a method, with its preconditions
documented, not an arithmetic accident.

## Where to go next

Chapter 06: the other consumer of `Fill` — the portfolio.
