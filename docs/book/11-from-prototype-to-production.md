# 11 — From prototype to production: the gap, and its order

> *No new code — a design-notes chapter. Everything here is a deliberate
> omission from the prototype, ranked in the order a real team would add
> it, with the reason each one matters.*

**Learning goals.** By the end of this chapter you should be able to:

- state the nine gaps in *order*, and say why the order is the content
  (time first, because everything keys on it; reconciliation, because
  it is the most underrated component);
- explain the concurrency plan (hot path single-threaded per venue;
  SPSC fan-out; accounting never threaded) and the "total order on
  fills" reason;
- state the reconciliation directions (venue / broker / strategy
  belief) and what a mismatch in each means;
- explain why the deployment drain uses the kill switch, and which
  chapter's split (halt = policy, flatten = execution) makes it
  possible;
- state the chapter's thesis: production adds time, threads,
  protocols, and reconciliation *around* the prototype's contracts,
  not *instead of* them.

A prototype earns its keep by answering **"does this architecture hold?"**
This chapter answers **"what does holding actually require?"** The answer
is a list, and the order of the list is the real content: production
systems are not built by adding features in random order, they are built
by closing the gaps that most recently killed someone.

## The gap list

### 1. Time, clocks, and the session calendar (add first, because everything else keys on it)

The prototype uses integer ticks and 1-based session numbers, and the
driver decides when a session ends. A production system must answer,
without ambiguity and without a race:

- **What is "now"?** The wall clock is a *suggestion*; the venue's
  timestamps are the *fact*. Every event is stamped with the *venue
  time* (the timestamp on the feed message), not the local clock —
  because logs from three machines must merge into one consistent
  timeline, and local clocks disagree by milliseconds that matter at
  the 2 ms latency budget.
- **What session are we in?** Sessions are defined per *venue* (each
  exchange has its own pre-open, continuous, and close times), and
  "today" for P&L purposes is the venue's session, not the local
  calendar day. The daily-loss reset (chapter 07) keys on *venue
  session rollover*, delivered by a session-calendar service, not on
  `localtime()` returning a new date.
- **What if a session is short?** Half-days, early closes, and skipped
  sessions mean "252 trading days" is not "365 − weekends". Annualized
  statistics (chapter 10) must use the *actual* session count, or every
  annualized number is wrong on the day the exchange closes early.

### 2. The real feed: sequence, staleness, and recovery

Chapter 03's knowledge box listed this; here is the implementation
shape:

- **Sequence numbers.** The feed delivers a monotonically increasing
  `seq`. The consumer tracks `expected_seq`; a gap means a message was
  lost. Action on a gap: mark the book *stale*, request a re-snapshot
  from the vendor (or reconstruct from the venue's snapshot stream), and
  **do not trade on a stale book**. Trading on a stale book is the
  single most common way a production system loses money while
  looking healthy.
- **Stale detection.** A heartbeat timeout (e.g. no update for 500 ms on
  an actively-trading instrument) raises a *data-quality halt* —
  distinct from the risk halt, with its own recovery path. The risk
  halt says "stop, we are losing too much"; the data-quality halt says
  "stop, we don't know what the world looks like".
- **Reconnect and resync.** Feeds drop. The reconnect path must:
  re-establish, detect how far behind it is (via sequence numbers),
  fast-forward through the missed stream, verify the book state against
  a snapshot, and *then* clear the stale flag. There is no shortcut
  version of this that is not a bug.
- **Snapshot + delta.** Real L1 feeds are a snapshot stream and a delta
  stream interleaved. The consumer must handle a snapshot arriving in
  the middle of deltas (it replaces, not merges, the book state — the
  deltas that arrived between the snapshot's timestamp and its
  reception are already reflected *in* the snapshot, and must not be
  applied on top).

### 3. Concurrency: where the threads go (and where they don't)

The single-threaded bus (chapter 03) is the correct *starting point*;
the upgrade is structured, not a rewrite:

- **The hot path stays single-threaded per venue.** One thread owns
  one venue's order book, order table, and fill handling. This thread
  is latency-critical: no locks, no heap allocation in the steady
  state (pre-allocated order objects, fixed-size event rings), no
  syscalls between receipt and decision. The whole strategy → risk →
  order path for one venue runs in *this* thread, which is exactly
  what the prototype's event sequence already does — production just
  adds a real timer and a real network stack to it.
- **Fan-out via SPSC ring buffers.** Cross-thread communication (venue
  thread → analytics thread, → persistence thread, → risk-reporting
  thread) uses single-producer/single-consumer lock-free rings, one per
  event type. The *contract* between components (the event vocabulary,
  the "OMS before readers" ordering) is unchanged from the prototype —
  only the transport changed, as chapter 03 predicted.
- **What never gets a thread.** The accounting (chapter 06) stays on
  the venue thread, in the same order as fills arrive. Reconcilable
  accounting requires a total order on fills; introducing a thread
  that applies fills concurrently is how a system develops
  "reconciliation mismatches" that are actually *accounting races*.
  The tempting fix — "just lock the portfolio" — converts the race
  into a latency spike on the hot path, which is strictly worse.

### 4. Execution quality: from "fills at the snapshot" to real cost models

Chapter 09's gap list, in implementation order:

- **Fill-price realism.** Replace "market order fills at `last`" with
  fills at *bid for sells, ask for buys*, consuming the depth level by
  level (the prototype's pseudo-level is the seed of exactly this
  logic — the real book has many levels). A market order that walks the
  book fills at the *weighted average* of the levels it consumed, not
  the top of book.
- **Impact model.** Add an impact term to the cost of size: empirically
  the cost of trading quantity Q against daily volume V on an
  instrument with volatility σ scales as `k · σ · √(Q/V)` (the
  square-root law, the most robust result in execution analytics).
  The backtest must charge it; the strategy's optimal size then
  *emerges* from the cost model instead of being a free parameter.
- **Passive execution.** The matching engine already supports resting
  orders; a production execution layer uses them deliberately —
  post limit orders near *the touch* (the best bid/ask), harvest maker
  rebates, and cancel
  before the market moves through you (managing the adverse-selection
  tradeoff, chapter 04). The *platform* was designed so this only
  requires a better strategy plus the same engine.
- **Order-slice and schedule models.** For large size, the cost of
  "send it all now" vs. "slice over 30 minutes" is the whole field of
  algorithmic execution (benchmarks: the *arrival price* — the price at
  the moment the decision was made; *VWAP* — volume-weighted average
  price; *implementation shortfall* — decision price minus actual
  average fill). Out of scope for
  this book; the point is that the platform's OMS is where such an algo
  plugs in — it generates orders, the OMS manages their lifecycle.

### 5. The venue protocol and the order-wire format

Everything so far is "one venue, in-process, same language". Real:

- **A wire protocol per venue** (FIX for equities in the US,
 OUCH/ITCH for US equities at the speed this platform would need,
  bincode-style binary protocols for crypto, CME MDP for futures).
  The protocol layer's job: encode/decode orders and fills, maintain
  the session, detect protocol-level disconnects (a broken session
  looks different from a stale feed — the feed keeps working, the
  orders stop).
- **The client order id on the wire.** Every order sent carries the
  client id (the OMS's `seq_`, chapter 05); every fill report that
  arrives is matched back to it. The venue may also assign its own
  id (an *order key*); production systems track both and reconcile on
  the pair.
- **Idempotency and retransmit.** If an order's ack is lost, the
  venue may already have it. Blindly resending creates double orders.
  The protocol must support "I am re-sending order N" (a retransmit
  flag) so the venue can deduplicate. The prototype's `OrderId`
  sequence is exactly the ingredient for this.

### 6. Persistence and the 4 a.m. problem

The prototype prints; a production system *writes*, because someone
will need the answer at 4 a.m. when the session is half over and
something is wrong:

- **Durable logs of everything**: every event (snapshot digests at a
  reduced rate, every order, every fill, every risk decision) in an
  append-only log with the venue timestamp. This log *is* the
  backtest's data source — chapter 09's "one code path" pays off
  here: the live event stream and the replay stream are the same
  format, so the day's live session can be re-run through the
  backtester after the fact to verify the numbers.
- **State snapshots.** Positions and cash are not recomputed from the
  event log at startup (that is, they are recomputed, and then
  *verified against* a snapshot taken at the last safe point —
  replay-then-verify is the reconciliation pattern made
  operational).
- **The blotter.** A human-readable, real-time view of every open
  order and the latest fills. The prototype's `plt_paper` logging is
  the blotter's ancestor; the production version is a persistent,
  queryable database that survives restarts and that the risk
  function reads from directly (not from memory).

### 7. Reconciliation, in three directions

The most underrated component in any trading system:

- **vs. the venue.** Your open orders vs. the venue's order status
  query; your fills vs. the venue's fill report. Run continuously, and
  hard-stop on mismatch (a mismatch means a fill report was lost, an
  order was cancelled without us knowing, or the protocol layer is
  corrupting messages — all of which are *stop trading* events).
- **vs. the broker/clearing.** End of session: your positions and cash
  vs. the broker's statement. This is where the prototype's
  "one writer of cash" (chapter 05) becomes load-bearing: because the
  OMS is the only component that moves cash, the reconciliation is a
  single-number check per component boundary, not a search through a
  web of writers.
- **vs. the strategy's belief.** The strategy's internal state (its
  `open_` set, its `wasLong_`, its running sums) vs. the OMS's
  table. A strategy that believes it is flat when the OMS says it is
  long 200 shares will send a *second* entry order. The prototype's
  kill switch (chapter 07) is the emergency version of this check;
  production runs it continuously and treats a mismatch as a halt,
  not a log line.

### 8. The risk stack grows a spine

Chapter 07's taxonomy, filled in for production:

- **Price collars** (the fat-finger guard, called out in chapter 07) on
  every limit order: reject if the price is more than ±N% from the
  current mid, where N is per-instrument. This is the cheapest limit
  in the system and stops the most expensive failures.
- **Gross and net exposure limits** across the book, not per symbol:
  a desk can be within every per-symbol limit and still be 4× too
  long on "tech" in aggregate.
- **Stress tests as limits, not reports.** "If this instrument gaps
  5% at the open, what is the loss?" computed on the *current*
  positions, every session, with a limit and an action. The
  prototype's VaR/CVaR (chapter 10) are the descriptive cousins;
  the stress test is the *prescriptive* limit.
- **The human in the loop, with a defined interface.** Limits that
  trigger an *alert* (vs. auto-reject, auto-flatten, auto-halt) need
  a path to a human with a deadline: if nobody acknowledges the alert
  in 30 seconds, the alert *escalates* to the next stronger action.
  An alert with no escalation is a suggestion, and suggestions do not
  protect anyone.

### 9. Operations: the things that are not code but kill code

- **Latency budget and measurement.** Define the budget (e.g. 50 µs
  from feed decode to order decision on the hot path), and *measure it
  in production continuously* — the 99.9th percentile, not the mean,
  because a mean of 40 µs with a 99.9th of 4 ms is a broken system
  that looks fine on a dashboard.
- **Configuration as data.** Every limit, every window, every fee in
  this prototype is a constructor argument; in production they are a
  versioned configuration store with a change-approval path. A limit
  changed by a 2 a.m. hotfix without a review path is a future
  incident with a start time.
- **Deployment.** The venue thread cannot be stopped for a deploy
  while orders are live. Production deploys are: drain (halt new
  orders via the kill switch, let resting orders finish or cancel
  them), swap the process, resume. The prototype's kill switch is
  already the drain primitive — chapter 07's separation of *halt*
  (policy) from *flatten* (execution) was the design that made this
  possible.
- **Chaos drills.** Kill the feed. Lose the session. Corrupt a fill
  report. Watch what the system does. The prototype's value is that
  every one of these drills is a one-line change to the driver
  (`feed.next()` returns garbage / the OMS applies a fill the strategy
  didn't expect / etc.) — the failure modes are *rehearsable* at
  prototype scale, which is the whole point of chapter 01's
  "prototype buys you".

## What this prototype deliberately did not build

| Gap | Prototype stand-in | Production reality | Chapter |
|---|---|---|---|
| Real market data | synthetic GBM+AR(1) feed | venue feed: seq numbers, snapshots+delta, staleness | 03, 11.2 |
| Real matching | in-process pseudo-LOB | venue wire protocol, order keys, idempotency | 04, 11.5 |
| Real concurrency | single thread, synchronous bus | per-venue hot threads + SPSC rings | 03, 11.3 |
| Real costs | flat fee + random spread | impact model, passive execution, algo execution | 04, 09, 11.4 |
| Real accounting | in-memory, one writer | durable logs, snapshots, 3-way reconciliation | 05, 06, 11.6–7 |
| Real risk | 3 limits + kill switch | limit matrix, stress limits, human escalation | 07, 11.8 |
| Real time | integer ticks, driver-owned sessions | venue timestamps, session calendar, early closes | 11.1 |
| Real operations | `printf` | persistent blotter, latency SLOs (service-level objectives), config store, drills | 11.9 |

## Q&A: C++ (and systems)

**Q: Why is the hot path single-threaded *per venue*, and what would a
second thread on the venue break?**
The total order on one venue's events is what makes three things
guarantees: the no-look-ahead sequence (ch. 09), the
single-writer-of-cash rule (ch. 05), and a reconciliation that compares
against a total order rather than a race (ch. 11.7). A second thread on
the venue breaks all three at once — fills applied in a different order
than they arrived (accounting races; ch. 11.3's "just lock the
portfolio" converts the race into a hot-path latency spike, which is
strictly worse), a strategy seeing tick T+1 while the book is still at
T (look-ahead), and a reconciliation that "mismatches" on a system that
is actually consistent (the false alarm that stops trading). The
*fan-out* (analytics, persistence, reporting) goes cross-thread because
those consumers do not write state the venue thread reads — the SPSC
ring (ch. 11.3) is the boundary: one writer, many readers, and the
contract between them (the event vocabulary, "OMS before readers") is
unchanged from the prototype (ch. 03: only the transport changed).

**Q: The event log is "the backtest's data source." Walk the payoff.**
Live and replay use the *same format*, so when a live number disagrees
with the report you do not *reconstruct* the day (impossible — the feed
is gone, ch. 11.2); you *replay* it through the backtester with the same
strategy object (ch. 03's one-code-path property, paid out at 4 a.m.).
The startup version of the same idea is replay-then-verify: recompute
positions and cash from the log, then *verify against* a snapshot taken
at the last safe point (ch. 11.6) — the log is the source, the snapshot
the checkpoint, their agreement the invariant (ch. 14.3, run at
startup instead of in CI). The prototype's contribution is the *format*
(the `MarketSnapshot`/`Fill`/`OrderUpdate` vocabulary, ch. 03): the log
is a new transport for an existing contract — ch. 11's thesis at the
persistence layer.

**Q: Why SPSC rings for the fan-out, and what failure do they make
worse than a lock would?**
SPSC fixes the producers (one venue thread) and the consumers (one
thread per event type), so the hot side is lock-free: the only shared
state is the index pair, synchronized by acquire/release (ch. 11.3). A
mutex on the hot path is a *contention* problem whose cost shows up in
the p99.9, not the mean — exactly the failure ch. 11.9 warns about
("a mean of 40 µs with a 99.9th of 4 ms is a broken system that looks
fine on a dashboard"). The failure the ring makes *worse*: a *full*
ring back-pressures the producer, and a blocked venue thread is a stale
feed (ch. 11.2's staleness, at the interconnect level). The answer is a
drop-and-mark policy — fine for analytics (a dropped sample), fatal for
accounting (which is why accounting never sits on a ring, ch. 11.3:
rings are for fan-out, not state).

**Q: "Configuration as data" — what does the change-approval path buy
that a constructor argument does not?**
A constructor argument is *code*: it changes with the binary, and its
audit trail is git history. A configuration store is *data*: it changes
when the *policy* changes (a limit raised at 2 a.m. for a regime shift),
and its audit trail is a change log (who approved, before/after values,
reason — ch. 07's "limits are configured, and their units are part of
the config," at the policy level). The approval path is the second set
of eyes that code review gives a constructor argument but a config store
does not give automatically — which is why ch. 11.9 makes it a
requirement: "a limit changed by a 2 a.m. hotfix without a review path
is a future incident with a start time." `BacktestConfig` (ch. 09) is
already the *shape* of the production store (fields, defaults, unit
doc-comments); production adds *approval and versioning* — a process
addition, not a data-structure one (ch. 11's thesis again).

## Q&A: Finance & economics

**Q: Why is reconciliation "the most underrated component," and what
does "three directions" mean operationally?**
The other components are *designed* to be correct (code, tests, review —
ch. 14.3); reconciliation is the assumption that they *are*, made
checkable. The three directions are the three independent sources of
truth the state can diverge from: (1) **vs. the venue** — open orders
and fills against the venue's status and fill reports; a mismatch is a
lost fill report, an unknown cancel, or a protocol corruption — all
stop-trading events (ch. 11.7, run continuously); (2) **vs. the
broker/clearing** — end-of-session positions and cash against the
broker's statement, where "one writer of cash" (ch. 05) becomes
load-bearing: the check is a single number per boundary, not a search
through a web of writers; (3) **vs. the strategy's belief** — the
strategy's `open_`/`wasLong_`/running sums against the OMS table; a
strategy that believes it is flat while long 200 sends a *second* entry
(ch. 08's trap, at the belief level; ch. 11.7 runs this continuously and
treats a mismatch as a halt, not a log line). It is underrated
institutionally because it *finds* the bugs in the other components while
*never being* the bug itself — so it is funded last (the chaos drills,
ch. 11.9, are the rehearsal of its failures).

**Q: A price collar is "the cheapest limit in the system and stops the
most expensive failures." Make the case with the math.**
Cost: one comparison against state the system already has (the mid,
ch. 06) — O(1) per order, no new state, no new thread (ch. 07's gate).
The failure it stops is the fat finger, which has *two axes*: size
(10×) and price (10% off). The notional limit covers the size axis
alone; it catches a 10× at the right price, misses a 1× at 10% off (only
1.1× notional), and catches a 10× at 10% off (11×) only by luck
(ch. 07: "a notional limit tuned to the 10× case catches the
10%-off-price accident only by luck"). The collar covers the price
axis; together they bound the product. The expense of the failure it
stops is a firm-level blowup in one print (ch. 07's taxonomy, "firm"
row) — so the cheapest limit in the system stops the most expensive
failure, which is why it leads ch. 11.8's list and is the last thing the
prototype implements (ch. 07: "deliberately left as an exercise").

**Q: Why must the daily-loss reset key on *venue session rollover*, not
the local calendar day?**
The limit is on the loss taken *in this venue's session*, and the
session is the venue's (each exchange has its own pre-open/continuous/
close, ch. 11.1). A local-calendar reset fails three ways: (1)
*half-days and early closes* — the local day rolls at midnight, but the
venue's session may still be open (the position is still open, the mark
still moving; the limit must *not* reset); (2) *time zones* — a desk in
New York trading London has a different "today" than the venue; (3)
*annualization* — "252 trading days" is the venue's actual session
count, not "365 − weekends" (ch. 10's annualization). The
session-calendar service (ch. 11.1) is the single source of truth, and
it is a *service* because the answer is *external* (the venue's) — the
same fact/belief split as ch. 11.7's venue reconciliation.

**Q: The deployment drain uses the kill switch. Why does the
halt/flatten split make the drain possible?**
The drain: halt new orders (risk's policy — ch. 07's `TradingHalted`,
the hard stop that "even a hand-entered order would die" in), let
resting orders finish or cancel them (the strategy's execution — its
`onHalt`, ch. 08), swap the process, resume (risk lifts the halt —
`TradingResumed`). The split (ch. 07: halt is *policy*, owned by risk;
flatten is *execution*, owned by the strategy) makes the drain
composable: the halt is a single action that does not depend on the
strategy working (ch. 07: "in a real incident the strategy can be dead,
buggy, or mid-rewrite"), while the flatten is per-strategy (only the
strategy knows what "flat" means for *its* positions — ch. 07's Q&A on
why a monolithic risk-flattens cannot). A monolithic flatten would make
the drain uncancellable and turn the drain into a rewrite of risk —
violating ch. 11's thesis. Ch. 11.9's summary, verbatim: "the
prototype's kill switch is already the drain primitive — chapter 07's
separation of *halt* (policy) from *flatten* (execution) was the design
that made this possible."

## Try it yourself (design exercises)

1. **One gap, as a one-pager.** Pick one of the nine gaps and write a
   one-page design note: (a) the contract the prototype already wrote
   (the event, the state, the invariant — ch. 11's thesis: "every gap
   above extends a contract this book already wrote down"); (b) the
   production shape (threads, protocol, state — the gap in
   implementation detail); (c) the first test that pins the contract
   (ch. 14.3: the tests are the executable invariants). The deliverable
   is the *mapping* (contract → production → test), and the point is to
   see which contracts the gap *extends* versus which it *introduces* —
   the introduced contracts are the ones to worry about.
2. **Reconciliation, as a table.** For each of the three directions
   (venue / broker / strategy belief), fill in: the check (comparison,
   inputs, frequency — "continuously" for the venue and the strategy
   belief, "end of session" for the broker), the mismatch (what it
   means, ch. 11.7), and the action (a halt, not a log line — ch. 11.7).
   The point: the three directions are three *different* invariants
   (ch. 14.3: state the invariant before protecting it), and the action
   for each is the kill switch (ch. 07), not a log line.
3. **The break-even, instantiated.** Take ch. 12.6's inequality (the
   P&L term the latency buys, or the research-throughput term, must
   exceed NRE + ops + verification burden, at the workload's actual
   stability) and fill it in for *this* platform's SMA cross: the
   `edge(Δt)` term (ch. 12's rule zero: a 100 µs loop and a 1 ms loop
   produce the identical order stream, so `edge(Δt) = 0`), the NRE
   (10⁵–10⁶ $ for an FPGA), and the verification burden (ch. 12.4's
   co-simulation — the same vectors the CPU must pass). The exercise is
   the *number*, and the point is that the "no FPGA" decision is a
   calculation (0 < NRE + ops + verification), not a taste — ch. 12.6's
   "the only document that keeps the silicon purchase an engineering
   decision instead of a status upgrade."

## The one-line version

**The prototype's architecture — events, one OMS, one risk gate, one
writer of cash, one code path for backtest and live — is the
production architecture; production adds time, threads, protocols, and
reconciliation *around* it, not *instead of* it.** Every gap above
extends a contract this book already wrote down; none of them
rewrites one. That is what "the architecture holds" means.

## Where to go next

Chapter 12: what custom hardware buys — and where it buys you
nothing. Rule zero (the strategy's horizon sets the latency budget,
not the hardware's datasheet) decides whether any of the gaps above
are worth silicon at all; for this platform's SMA cross, the answer
is no, and the chapter shows the calculation.
