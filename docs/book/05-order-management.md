# 05 — The OMS: order lifecycle, ids, and the risk gate

> *Stage 4 (part 1). Files: `include/plt/oms.hpp`.*

**Learning goals.** By the end of this chapter you should be able to:

- state the order lifecycle as a state machine, and the exact set of
  terminal states (`{FILLED, CANCELLED, REJECTED}`);
- explain where the risk gate sits (between the strategy and the engine,
  in the OMS — never in the strategy) and why the strategy never talks to
  the engine;
- state the "one writer of cash" rule and name the component it applies to
  (the OMS, via `Portfolio::applyFill`);
- explain why a cancel can carry partial fills, and what accounting must
  do about it (sum the fills; never read the state).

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

## Q&A: C++

**Q: Why does `order()` return `std::pair<OrderId, bool>` instead of
throwing on a rejected order?**
A rejection is *data*, not an *exceptional condition*: risk rejects are an
expected, high-frequency outcome (the gate exists to reject), and the
strategy must react to the rejection (log, re-size, back off) without
unwinding a stack. Returning `{id, false}` keeps the rejection in-band —
the id is still assigned, still in the client table with state
`REJECTED`, and still published as an `OrderUpdate` — so a rejected order
is auditable exactly like a filled one (ch. 05's lifecycle). Throwing
would force every call site into a try/catch for the *common* case, and
it would put the id (which the strategy needs to join on later) out of
band. The rule: model expected control flow as return values; reserve
exceptions for states the caller cannot recover from (ch. 14.1's
"error handling" answer).

**Q: Why a `std::map<OrderId, Order>` client table — and not a
`std::vector` or `std::unordered_map`?**
Ids are monotonically increasing and *queried by id* (a fill arrives with
an id; look up the order, update its state): O(log n) by key, with the
bonus that iterating the map gives you the open orders *in id order* —
the natural order for reconciliation and for the flatten loop (cancel in
the order you sent them). `std::vector` gives O(1) append but O(n) lookup
by id (you would need an index to recover the map's behavior).
`std::unordered_map` gives O(1) lookup but loses the ordering and pays
pointer-chasing per operation. At the order rates of a prototype strategy
(tens of orders a day), none of this matters; the map is chosen because
its cost profile (order-by-id lookup + ordered iteration) matches the two
actual accesses, and it makes "the client table" a single obvious
structure (ch. 14.1's "name the complexity of the structure you chose").

**Q: The OMS's `Fill` handler is registered in the constructor — what does
that buy, versus subscribing in the driver?**
Ordering *by construction* (ch. 05's "the two handler subtleties"): the
driver cannot forget to wire the OMS before the realized-delta capture,
because the OMS's subscription is not in the driver at all — it is baked
into the object. The only thing the driver controls is the *remaining*
order (the capture must come after, and the backtest driver's comment
pins that at the exact line). The general principle (ch. 14.1): when a
wiring order is load-bearing, make as much of it as possible
*un-wirable-wrong* — move the constraint into the constructor instead of
the call site, and pin the rest with a comment where a reordering would
break.

**Q: `peekNextId()` is safe only under a precondition. What is it, and how
does the code enforce it?**
The precondition: *no handler may submit another order between the peek
and the submit* (the comment at `peekNextId` states it). It holds because
the system is single-threaded (ch. 03) and the strategy's pattern is
peek → insert → `order()` with no event published in between — the
`open_.insert(id)` is not a bus operation, it is local state. The moment
a strategy publishes an event *between* the peek and the submit (or a
second strategy thread starts), the invariant is void: a nested handler's
order would consume the peeked id. The enforcement is the same as
everywhere else in the book: named precondition + single-threaded
guarantee + a test of the *pattern* (the strategy's open-order set, ch.
08), not of the method in isolation (ch. 14.1's follow-up).

## Q&A: Finance & economics

**Q: Why does the firm assign client ids rather than letting the venue's
order id do the work?**
Three reasons, all about *surviving a failure*: (1) a venue can change or
lose its id space (a disconnect + re-send gets a *new* venue id; your
client id is the stable join key across the re-send, ch. 11.7's
reconciliation); (2) you have orders in *more than one place* (your
table, the venue, the fill report, the log) — the client id is the key
every one of them shares (ch. 05: "a fill without a client id is an
incident"); (3) it is assigned *before* the order exists anywhere else,
so the id is available at the moment of decision, not after the venue
acknowledges (the `peekNextId` pattern, ch. 08). The venue id is the
venue's; the client id is the *firm's* audit key.

**Q: A cancel can carry partial fills. Why does that make "read the state"
a wrong accounting rule?**
Because `CANCELLED` means "no more will fill," not "never filled" (ch.
05's lifecycle box): an order that filled 120 of 200 and was then
cancelled has *two truths* — the state (`CANCELLED`) and the history
(120 shares filled at two prices). Position and P&L live in the history;
the state only tells you the door is closed. Accounting that branches on
state ("if CANCELLED, ignore") silently drops the 120 shares; accounting
that sums the fills (`takeRealizedDelta`, ch. 06's capture) gets both
right. The test `cancel_partially_filled_resting_order` (ch. 04) pins the
matching half; the "sum the fills, never read the state" rule pins the
accounting half.

**Q: Where should order validation live — the strategy, the OMS, the risk
manager, or the venue?**
Layered, with each layer catching what only it can see (ch. 07's
taxonomy): *strategy-level* validation (is this order consistent with my
position, ch. 08's "one order at a time") lives in the strategy because
only the strategy knows its intent; *firm-level* limits (position cap,
notional cap, daily loss — ch. 07's gate) live in the risk manager,
called by the OMS, because they are *policy*, owned by risk, and must
apply to every strategy uniformly (a check inside one strategy is
bypassable by the next); *venue-level* validation (tick size, lot size,
price band, ch. 02's instrument data) lives on the venue in production
and, in this prototype, is approximated by the instrument table the risk
gate reads. The OMS is the *composition point* — the one place where all
three layers agree an order is legal before it touches the market
(ch. 01's pipeline, made structural).

**Q: What is a "kill switch," and what does this platform's version do
that a real one must do more of?**
A kill switch is the actuation path from *decision* (risk: stop trading)
to *effect* (no new orders, open orders cancelled, position flattened).
This platform's version (ch. 07): risk publishes `TradingHalted`; the
strategy cancels its open orders and sends a flatten; the OMS rejects
everything new while the halted flag is set. The real one (ch. 11.8,
ch. 13's O4) must additionally: halt *all* strategies and *all* symbols
from one action (here it is per-driver), escalate (alert → flatten →
halt, ch. 07's ladder), survive the halt persisting across a restart
(state, not memory), and have its own independent test path (you cannot
test the switch by turning it off — the test is "does the *other* side
of the switch still work?").

## Try it yourself

1. **The rejected-order audit.** Add a test that submits an order the risk
   gate rejects (position limit), and asserts the *full* client-table
   record: id assigned, state `REJECTED`, a non-empty reason, and — the
   load-bearing part — the portfolio and cash *untouched*. This is ch.
   05's "a rejected order is auditable exactly like a filled one," made
   into a check.
2. **The cancel-with-fills invariant.** In the matching harness (ch. 04),
   rest a limit buy, fill 120 of 200, cancel the remainder, then assert
   on the *client table* (not just the book): the order's `filledQty`
   sums to 120, its state is `CANCELLED`, and `takeRealizedDelta()`
   reflects exactly those 120 shares at their fill prices. Name the rule
   in the test name ("sum the fills, never read the state").
3. **Make the ordering un-wirable-wrong.** The guide's Part 4.4 exercise
   asks you to confirm the wiring order by eye. Go one step further: add
   `EventBus::handlerCount(type)` (two lines) and a test that, after the
   full `Backtester` wiring, asserts the `Fill` handler count is 2 and
   that index 0 belongs to the OMS (a tagged lambda, or a
   `set<int>`-side-channel the OMS's handler touches). A reviewer who
   reorders the wiring now breaks a *test*, not a comment.

## Where to go next

Chapter 06: the other consumer of `Fill` — the portfolio.
