# 11 — From prototype to production: the gap, and its order

> *No new code — a design-notes chapter. Everything here is a deliberate
> omission from the prototype, ranked in the order a real team would add
> it, with the reason each one matters.*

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

## The one-line version

**The prototype's architecture — events, one OMS, one risk gate, one
writer of cash, one code path for backtest and live — is the
production architecture; production adds time, threads, protocols, and
reconciliation *around* it, not *instead of* it.** Every gap above
extends a contract this book already wrote down; none of them
rewrites one. That is what "the architecture holds" means.
