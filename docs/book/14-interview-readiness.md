# 14 — From this book to the interview room

> *Design-notes chapter, like 11–13. No new code. The book has taught you
> a machine; this chapter teaches you to explain that machine the way a
> trading-firm C++ interview expects to hear it — and to recognize, when
> a whiteboard problem comes around, that you have already built a
> reference solution.*

**Learning goals.** By the end of this chapter you should be able to:

- state the three layers a trading-firm C++ interview tests (language
  depth, system design, domain "why") and the answer shape that works in
  all three (invariants → structures → complexity → edge cases → what
  breaks at scale);
- answer the C++ questions §14.1 collects, *with the numbers* (the range
  argument, the container costs, the re-entrancy rule);
- solve the ten whiteboard problems in §14.3 with the invariants stated
  *before* the structures and the edge cases named *before being asked*;
- quote the §14.5 confidence-layer numbers (252, Sharpe 1–3, −50%→+100%,
  1–3 bps, `k·σ·√(Q/V)`, int64's 9.2×10¹⁸) from memory;
- run the §14.6 60-second pitch and its five rules, and tell one of the
  book's seven trap stories with symptom, fix, and general rule.

## What a trading-firm C++ interview actually tests

Three layers, in order of how much they discriminate:

1. **Language depth.** C++ specifics: value semantics, ownership,
   containers and their actual complexities, memory layout, the standard
   library. Most candidates are competent; few are precise.
2. **System design.** "Design a matching engine / an event system / a
   risk gate." This is not a box-drawing test; it is a test of whether
   you can state *invariants before structures* and name what breaks
   when scale arrives.
3. **Domain "why."** The questions that separate people who have *built*
   one from people who have *read about* one: why money is integer, why
   matching is price-time, why the backtest is trustworthy, when a
   microsecond pays for itself. This is the layer the book exists for —
   every chapter is an answer, and each "trap we hit" section is a story
   you can tell with "it actually happened" credibility.

The shape of a good answer is the same in all three layers, and it is
the shape of this book's chapters: **invariants → data structures →
complexity → edge cases → what breaks at scale.** If you can produce
that shape on the whiteboard, you are ahead of most candidates whatever
the specific problem is.

## 14.1 C++ questions this codebase answers

**Q: Why is money integer cents? Where are doubles allowed?**
Money is a *liability*, not a *measurement*: accounting must be exactly
reproducible (reconciliation is a bit-exact comparison against the
exchange's books), IEEE-754 cannot represent most decimal currency
values exactly, and errors invisible in one add accumulate over
millions of fills and diverge across platforms. `int64` covers the
worst realistic value — 10⁶ shares × $10⁴ = 10¹² cents; the worst
intermediate P&L product is ~10¹⁴; the type's bound is 9.2×10¹⁸ — and
*you show that arithmetic in your answer; that is what they are
listening for*. Performance (exact comparisons, no epsilon, faster
arithmetic) is a *side benefit*, and you say so: "I am not choosing
integers for speed, I am choosing them for auditability." Doubles are
allowed *inside indicators* (a measurement, not a liability), and the
conversion happens exactly once, at the compare; the moment a double
would touch cash, fee, or position, it goes back to `int64`. (Ch. 02, 08)
Follow-up: "Where does rounding happen?" → only at the price→cents
boundary (`llround`); everything downstream is exact integer
arithmetic. "What if `price × qty` overflowed?" → it cannot in the
realistic range (show the 10¹⁴ bound); the general answer is checked
arithmetic or `__int128`, but the *range argument* is the answer they
want.

**Q: Why `std::map<price, std::deque<order>>` for the book? Why not
`std::multimap` or `std::unordered_map`?**
Levels must be *ordered* — matching walks in price order (best bid is
the largest key, best ask the smallest, and the crossing loop consumes
levels in that order) — so an ordered container keyed by price gives
the top of book for free (one `begin()` under `std::greater` / default
order) and O(log L) level insert/find, with L = distinct price levels.
Within a level, FIFO priority is exactly a queue: `std::deque` gives
O(1) `push_back`/`pop_front` and stable references to the front.
`std::multimap<price, order>` conflates the two orderings (you cannot
get FIFO within a price without scanning), and `std::unordered_map`
throws away the price order you match against.
Depth: the honest costs — `std::map` is a pointer-chasing tree (a
cache miss per level operation), and cancel here is *O(n) within a
level* (the deque scan in `removeFrom`). Production engines either pay
that or keep an id→position index per level; at prototype scale the
simpler structure wins, and the cost is *documented*, not hidden.
(Ch. 04)

**Q: What does the event bus cost? How would you make it faster?**
The bus type-erases handlers into `std::function`s held by
`shared_ptr` (the `Fn&&`/`std::forward` mechanics: ch. 03's knowledge
box): one heap allocation per subscription (once, at wiring —
the hot path pays dispatch, not allocation), a virtual-like dispatch
per event, and no inlining across the handler boundary. The contract
(registration order, synchronous, to-completion) is the load-bearing
part, not the transport: the chapter-11 upgrade keeps the contract and
swaps the transport for per-event-type SPSC rings (power-of-two size,
head/tail atomics, a mask for wrap, sequence numbers on every message
so a dropped message is a *missing sequence*, not a race). The first
win is not in the queue at all, it is in the *event*: payloads carry
`std::string symbol` by value (a copy per event); production events
carry a symbol *index* (a `uint32`), and the string lives in the
reference table.
Follow-up: "What happens if a handler subscribes to its *own* event
type while it is being published?" → the honest answer about the
prototype: `publish()` iterates by reference into the handler
`std::vector`; a nested subscribe to the same type could reallocate it
mid-iteration. The wiring discipline (everything subscribes before the
loop starts) is what keeps this latent; a production bus would snapshot
the handler list per publish or use a grow-only generation scheme.
(Ch. 03, 11.3)

**Q: You have 16 cores. Why is the hot path single-threaded?**
Because determinism is a *correctness* property of the backtest, not a
performance choice. The same code path in replay and live; a total
order on events; "the OMS applied the fill before risk saw the new
equity" as a *guarantee* rather than a race; bit-reproducible runs
(re-run, same numbers) — which is what makes the unit tests possible
and what a reconciliation diff relies on. The multi-threaded
alternative (fills arriving asynchronously from a brokerage thread)
buys throughput at the price of that reproducibility — an open,
documented tradeoff (LEAN makes it; ch. 13).
The scaling story, in one breath: the hot path stays single-threaded
*per venue* — one thread owns one venue's book, order table, and fill
handling; fan-out to cold consumers (persistence, analytics,
risk-reporting) goes over SPSC rings; and accounting *never* leaves
the venue thread, because reconcilable books require a total order on
fills — "just lock the portfolio" converts the race into a latency
spike on the hot path, which is strictly worse. (Ch. 03, 11.3)

**Q: Walk me through `applyFill`. What are the edge cases?**
Four cases: *open* (basis = fill price), *add* (re-average:
`(avg·qty + price·d) / (qty + d)`), *reduce* (realize on the closed
shares: `closed·(price − avg)` for longs, the mirror
`closed·(avg − price)` for shorts; keep the old average), *flip*
(realize on the closed leg, and the surviving leg takes a *fresh*
basis at the fill price). The design detail worth naming: the function
*returns the realized delta of this leg* rather than exposing a global
before/after diff — so the OMS can sum the legs of a self-trade and
the backtester gets per-trade P&L without diffing global state across
a synchronous event boundary (the trap the first draft fell into;
ch. 06).
Edge cases to enumerate out loud: exact close (basis resets to zero);
flips in both directions; short opens (*add* cash — funding is
unmodeled, ch. 06); partial closes keep the old average; and the
integer division in the re-average (truncates; error is bounded under
one cent per add — say so; the alternative is to store the *total*
cost and derive the average, a good follow-up answer).
Invariants: cash conservation `cash_end = cash_start − fees −
Σ(Δqty·price)`, and the equity identity `equity = initial + realized −
fees` when flat; the tests assert both by hand. (Ch. 06)

**Q: Why does the strategy reserve the order id before submitting?**
Because `oms_.order()` can *complete inside the call*: the engine fills
a market order synchronously, publishes the terminal `OrderUpdate`, and
the strategy's own handler runs — erasing an id that has not been
inserted yet. Register interest in the outcome *before* the operation,
not after; `peekNextId()` is a method with documented preconditions
(single-threaded; no handler may submit between peek and call), not an
arithmetic accident. This is the book's central re-entrancy rule, and
it generalizes to any API with synchronous side effects. (Ch. 05, 08)

**Q: Where does this codebase use move semantics — and where does it
deliberately refuse?**
Moves at wiring boundaries: the bus `std::forward`s the handler into
its `shared_ptr` holder (the forwarding-reference mechanics: ch. 03's
knowledge box); the OMS moves the symbol into the `Order`.
Refusals at ownership boundaries: `orders_[o.id] = o` copies the order
into the engine's table, and `table_[id] = o` copies it into the client
table — *both* tables must own their copy because they are the two
authoritative views (venue-side, client-side) that reconcile against
each other; a move would make one of them a dangling alias. Events
pass to handlers by const reference (no copy on the hot path); the
payload's `std::string` member is constructed once per event, and that
is the documented hot-path cost (a symbol index in production — 14.1,
third question). The rule: copy where ownership *branches*, move where
ownership *transfers*. (Ch. 03, 04, 05)

**Q: Give me a C++ bug class that only appears in trading systems.**
Synchronous re-entrancy: the call returns only after its *consequences*
have already run. The strategy's open-order set (ch. 08's trap) is the
cleanest example: unit tests with a fake OMS never see it (the fake
returns without filling), and the backtest looks fine *until you watch
it trade* — the symptom was exactly one order over 250 sessions. The
general rules: enumerate the *pairs* of state that move together (a
fill moves both parties — ch. 04's trap), and register interest in the
outcome before the operation that can complete synchronously.

## 14.2 System design questions (the whiteboard, with skeletons)

**"Design a matching engine."**
Invariants first (the six from ch. 04): a crossing order fills at the
*passive* price; non-crossing limits rest; price-time priority is FIFO
per level; the IOC remainder cancels; a resting order fills when the
*market* walks through it; a partially filled resting order keeps its
original price *and* time and can be cancelled. Then structures:
`std::map<price, deque>` per side, an order table keyed by id, the
state machine (ch. 05's lifecycle; terminal states exactly
{FILLED, CANCELLED, REJECTED}). Complexity: O(log L) per level
operation, O(1) per share at the deque ends, cancel O(n) within a
level — say the cost out loud. Then the honesty paragraph: a real
engine adds L2 walking with weighted-average fills, self-trade
prevention, order validation, and per-order atomicity; the prototype
models the top of book as a pseudo-level, and that is a *documented*
simplification, not an oversight.

**"Design an event system for a trading platform."**
The vocabulary (four event types; who publishes; who cares), why
events instead of direct calls (dependency inversion: the *driver*
decides wiring; the backtest swaps the tick source, not the code), the
contract (registration order, synchronous, to-completion; a handler
may publish; it must not block on I/O or hold the payload after
return), and the scale answer (SPSC rings; the contract survives, the
transport changes). The killer detail to volunteer: subscription order
is *load-bearing* — the OMS's Fill handler must run before any handler
that reads post-fill state. That is the kind of fact that separates
"I built one" from "I read about one." (Ch. 03, 05, 11.3)

**"Design a risk gate."**
Two faces: pre-trade (synchronous, in the order path: position,
notional, halted) and post-trade (daily loss on *marked* equity — say
*why*: an open position can be down $50k on paper with zero losing
fills). Where it sits: *between* the strategy and the engine, a
separate component, a separate team in a real firm (the org-chart
argument, ch. 07). The kill-switch split: halt (policy, owned by risk)
vs. flatten (execution, owned by the strategy) — the halt must not
depend on the strategy working. Then the taxonomy (order → position →
portfolio → daily P&L → firm) and what is missing: price collars (the
cheapest limit, stops the most catastrophic failure), stress limits as
*prescriptive* limits, and human escalation with deadlines. (Ch. 07,
11.8)

**"How do you make a backtest trustworthy?"**
The five-step per-tick sequence, and *why that order* — each
reordering is a different, wrong system (a one-tick look-ahead in
either direction, or a stale mark at the halt decision). No look-ahead
as a *structural* property, not a discipline. The cost model: fee +
half-spread + square-root-law impact `k·σ·√(Q/V)`; a backtest that
does not charge these under-costs everything (the default run's
impressive Sharpe is exactly this — ch. 09/10). The feed's gap list
(order-flow interaction, market impact, spread dynamics,
discontinuities, cross-section). The statistics discipline: multi-seed
(a single seed is a *point* of a distribution), walk-forward (the
held-out window is the only one you are allowed to believe),
trade-level distributions (win rate + payoff + profit factor; Sharpe >
5 is a bug-or-leak signature). (Ch. 09, 10)

**"Scale it from 1 symbol to 1,000."**
The partition: per-venue hot threads (no locks, no steady-state
allocation, no syscall between receipt and decision); SPSC fan-out to
cold consumers; accounting stays on the venue thread (total order on
fills). Around the partition: the time/session calendar *first*
(everything keys on it), venue-stamped time, the actual session count
in annualization; latency SLOs measured at the p99.9, not the mean;
configuration as versioned data with an approval path. (Ch. 11.1,
11.3, 11.9)

**"Take it live. In what order, and why?"**
Chapter 11's gap list *is* the answer, and the order is the content:
(1) time/session calendar — everything else keys on it; (2) the real
feed — sequence numbers, stale flag, resync; trading on a stale book
is the single most common way to lose money while looking healthy;
(3) the wire layer — client ids on the wire, idempotent retransmit;
(4) durable logs + snapshots — replay-then-verify; the live day
becomes re-runnable; (5) three-way reconciliation (venue, broker,
strategy belief) — mismatch = stop; (6) the risk spine — collars,
gross exposure, stress limits, escalation; (7) operations —
drain-deploy, chaos drills. Close with the one-liner: the prototype's
architecture *is* the production architecture; production adds time,
threads, protocols, and reconciliation *around* it, not *instead of*
it.

**"When do you use an FPGA?"**
Rule zero: the strategy's horizon sets the latency budget, not the
hardware's datasheet (µs–ms alpha → FPGA for everything; ms → FPGA for
feed/risk/encode; a 20–80-minute horizon → nothing). The CPU/FPGA
partition follows existing seams: stateless deterministic stages (feed
decode, SMA accumulators, the pre-trade comparator tree, protocol
encode) to the FPGA; state and policy (the OMS table, the portfolio,
the halt decision — which needs the marked equity the FPGA does not
own) to the CPU; the interface is the SPSC ring with sequence numbers.
The dividend is *determinism*: co-simulation — the C++ model and the
FPGA logic are one specification in two substrates, and the synthetic
feed is the test-vector generator; a divergence is a spec bug found in
CI, not a timing bug at 4 a.m. The cost: NRE plus a new failure
domain; write the break-even inequality before buying. (Ch. 12)

## 14.3 Whiteboard coding problems this codebase is a reference solution for

| # | Problem (one-line spec) | Invariants to state before coding | Edge cases that separate A from B | Reference |
|---|---|---|---|---|
| 1 | Price-time LOB: LIMIT/MARKET, GTC/IOC, cancel | fills at the passive price; FIFO per level; terminal states exactly {FILLED, CANCELLED, REJECTED} | IOC remainder; cancelling a partial (keep price *and* time); a resting order the market walks through; the O(n) level scan in cancel | ch. 04, `tests/test_matching.cpp` (7 tests) |
| 2 | Event bus: subscribe/publish, registration order, synchronous, nested publish | order = registration; to-completion; a handler may publish | subscribing to the *same* type mid-publish (the prototype's latent hazard, 14.1); a handler reading state another handler just mutated | ch. 03 |
| 3 | `applyFill`: average-cost accounting with flips | cash conservation; realized locks in on close, not on mark | exact close; flips both ways; a short open *adds* cash; the integer truncation in the re-average | ch. 06, `tests/test_portfolio.cpp` (3 tests) |
| 4 | Pre-trade risk gate | the boundary is a *policy*: `\|next\| > limit` rejects; `equity <= dayStart − limit` halts | exactly at the limit (position: passes; daily loss: halts); market orders checked at the last price; the unit trap (`dollars()` vs. cents) | ch. 07, `tests/test_risk.cpp` (3 tests) |
| 5 | SMA-cross strategy, target-position execution | trade on the *cross*, not the level; one order at a time; reserve the id before the submit | warm-up; the synchronous fill (the trap); halt → cancel-all + flatten with the same id reservation | ch. 08 |
| 6 | Per-tick backtest driver | the five-step sequence; no event sees a later tick | reordering any two steps (each is a different, wrong system); resting fills *before* the strategy's tick | ch. 09 |
| 7 | Percentile + CVaR from a return series | k = ceil(0.05·n) order statistic; CVaR = the mean of the worst k | empty/one-point series (the 4 a.m. crash); the sign convention (positive = loss) | ch. 10, `tests/test_analytics.cpp` (3 tests) |
| 8 | SPSC lock-free ring | one producer, one consumer; full/empty distinction; power-of-two size + mask | the release/acquire pairing on head/tail; why SPSC avoids ABA; what the sequence number buys you | ch. 11.3 |
| 9 | Feed sequence-gap detector | `expected_seq`; a gap ⇒ stale; no trading on a stale book | a snapshot arriving mid-deltas (it *replaces*, not merges); the resync state machine; clearing stale only after verification | ch. 11.2 |
| 10 | Fixed-point money type | the unit is part of the name; checked arithmetic; the range argument | the `dollars()`-vs-cents confusion (ch. 02's trap); the overflow bound on the worst product (10¹⁴); one rounding at the price→cents boundary | ch. 02 |

What the interviewer is listening for, in order: (1) you state
invariants *before* data structures; (2) you name the complexity of
the structure you chose, and the cost of the one you didn't; (3) you
enumerate edge cases *before being asked* — the flip, the partial
cancel, the `≤`-vs-`<` boundary, the synchronous re-entry, the empty
series; (4) you name units before doing money arithmetic. The 18 tests
in `tests/` are the executable version of that listening list: if you
can explain which test pins which invariant, you can explain any of
the ten problems above.

## 14.4 "Why" questions about this design (the fastest way to prove you built it)

- **Why integer cents?** Correctness/auditability first (bit-exact
  reconciliation), the range argument second, performance third — and
  *say the order out loud*; the order is the answer.
- **Why single-threaded when the machine has 16 cores?** Determinism is
  a correctness property of the backtest; the scale-up is structured
  (per-venue hot threads + SPSC fan-out), not a rewrite; the contract
  survives, the transport changes.
- **Why does the OMS reserve the order id before submitting?**
  Synchronous fills: the terminal event fires *inside* the call.
  General rule: register interest in the outcome *before* the
  operation.
- **Why does the strategy flatten but risk halts?** Halting is *policy*
  (it must work even if the strategy is dead); flattening is
  *execution* (only the strategy knows what "flat" means for its
  positions). The split is the incident plan.
- **Why average cost over FIFO?** O(1) per position; the state is fully
  reconstructable from fills (a reconciliation superpower); the tax
  nuance (FIFO for exact tax lots) is a known simplification, not a
  gap.
- **Why price-time over pro-rata?** Time-stability (you cannot improve
  queue position by resubmitting) plus observability (you can compute
  your own queue position from public data); any other rule gets gamed
  by the participants who infer it.
- **Why does the kill switch watch marked equity, not realized P&L?**
  The open position at the top of a crash has *zero* losing fills and
  a 50k unrealized hole; a realized-only limit means something
  different from what you thought.
- **What would you add first to go live?** Time (the session calendar)
  — everything keys on it; then the feed (sequence/stale/resync) —
  trading on a stale book is the #1 way to lose money while looking
  healthy.
- **What is the biggest backtest self-deception?** Under-modeled costs
  (spread + fee + impact), then single-seed results, then look-ahead.
  The discipline: multi-seed + walk-forward + cost realism +
  trade-level distributions.
- **If you could add one thing to this platform?** The price collar
  (the cheapest limit; stops the most catastrophic failure) or the
  sandbox mode (live feed, simulated execution — the missing rung
  between backtest and real money, ch. 13). Either is defensible; the
  *reasoning* is what gets graded.

## 14.5 Numbers to memorize (the confidence layer)

- **252** trading days a year; √t annualization assumes iid returns,
  which held positions violate — the per-tick Sharpe is an honest
  approximation, and the honest horizons are daily and trade-level.
- A **realistic out-of-sample Sharpe is 1–3**; above 5 is a
  bug-or-leak signature (this book's own 18.46 is the too-easy-feed
  signature, ch. 09/10).
- **Recovery asymmetry**: −50% needs +100%; −70% needs +300%. A 70%
  historical drawdown is usually dead on arrival at institutional
  size.
- A **liquid-equity spread is ~1–3 bps per side** (a basis point is
  0.01%); a round trip ≈ spread + 2×fees + impact; impact ≈
  `k·σ·√(Q/V)` — the square-root law, the most robust result in
  execution analytics.
- The **trend profile**: win rate ~20–30%, payoff ratio ~3 or more
  (the default run: 20.1% / 3.03); a "trend strategy" with a 60% win
  rate is usually a mean-reversion strategy with a name change.
- The **daily-loss limit** is on MTM equity; the boundary is a policy
  choice (`<=` puts the boundary on the risk side).
- The three checklists: the **five-step per-tick sequence**, the
  **six LOB invariants**, the **three-way reconciliation**.
- **int64**: ±9.2×10¹⁸; the worst realistic notional is 10¹² cents;
  the worst intermediate product is ~10¹⁴ — the range argument, from
  memory.

## 14.6 Interview-day technique

**The 60-second pitch** (know it cold; it is the whole book
compressed):

> "A single-threaded, event-driven trading platform: a typed event bus
> with a registration-order contract; a limit-order book with
> price-time priority; an OMS that assigns ids, runs the pre-trade
> risk gate, and is the *only* writer of cash; an average-cost
> portfolio; a kill switch on marked equity; and one driver, two tick
> sources — backtest and paper share 100% of the code. Every design
> decision is a correctness decision first and a performance decision
> second: money is integer cents because reconciliation must be
> bit-exact, the bus is single-threaded because the backtest must be
> reproducible, and the order id is reserved before the submit because
> the fill arrives *inside* the call."

**Five rules:**

1. **Invariants before structures.** State the invariants you are
   about to protect; then choose the structure; then name its
   complexity and the cost you accepted.
2. **Name the unit before the arithmetic.** "Cents, not dollars;
   int64; here is the worst case" — ch. 02's trap, avoided in public.
3. **Ask "what is the horizon?" before the latency question.** Rule
   zero (ch. 12): the strategy's half-life sets the budget; a
   candidate who reaches for silicon before asking the horizon is
   disqualified.
4. **State simplifications out loud.** The ch. 13 registry is the
   template: what the prototype does, what reality does, where the
   cost is documented. "I would add X" is worth more than "I did X"
   when X is the thing you would actually add next (the collar; the
   sandbox; the impact model).
5. **When you do not know a number, give the shape and the method.**
   "Impact cost grows with the square root of size relative to volume
   — here is how I would estimate the constant on real data" is a
   complete answer; a confident wrong number is not.

The book's traps (each chapter's "trap we hit") are the anecdote
library: seven real bugs, each with a general rule. Telling one — with
the symptom, the fix, *and* the rule — is worth more than any list of
design patterns, because it proves the loop: build → bug → rule →
test.

## Q&A: C++ (the follow-ups §14.1 does not cover)

§14.1 collects the questions and the answers; these are the *second
level* — the follow-ups the interviewer asks to see whether the answer
was built or memorized.

**Q: Events in this codebase are value types (plain structs). Why did
the design pick value semantics for events, and what breaks if events
become references into a shared store?**
Three invariants depend on it. (1) *No temporal aliasing*: handlers run
synchronously to completion (ch. 03), so with value events no handler
can observe a payload that a *later* handler mutates — a shared payload
would introduce a second, subtler form of re-entrancy (not the call
returning early, but the *data* changing under a handler that has not
finished with it). (2) *Log-ability*: the production event log (ch. 11.6)
serializes the event; a value serializes cleanly, a pointer serializes a
*dangling reference* unless the store is also logged — and replay (ch.
09's one-code-path) then depends on store identity, not just event
order. (3) *Determinism by construction*: bit-reproducible runs (ch. 09)
mean the same *bytes* through the pipeline; value events make the event
stream a pure byte stream. The cost is the documented one (ch. 14.1's
bus question): a copy per publish — production shrinks the copy (symbol
index), it does not change the semantics.

**Q: "You are single-threaded. I hand you 16 cores and 100× the tick
rate. Walk me through the upgrades, in order, and the contract each one
must preserve."**
Order by payoff-to-risk, each preserving the invariant that makes the
rest valid: (1) *payload* — symbol index instead of string (no contract
changes; the copy shrinks); (2) *transport* — the bus becomes per-event-
type SPSC rings (ch. 11.3), preserving the *only* load-bearing
transport contract: OMS before readers (registration order, ch. 05);
(3) *the book* — an id→position index per level so cancel is O(1)
(ch. 14.1's `std::map` question names the O(n) scan), preserving the
price-time matching contract (ch. 04); (4) *the thread* — one thread
per venue, fan-out only (ch. 11.3), preserving the total order on
*that venue's* fills — the invariant reconciliation depends on (ch.
11.7). The one change that would break everything is the one that
violates the total order (a second thread applying fills, ch. 11.3) —
and the *detection* is the bit-reproducibility test (Q4 below): run the
replay twice, diff the event logs, red the day it breaks. The answer
shape is ch. 14.6's rule 1 (invariants before structures): each upgrade
is "keep invariant X, pay cost Y."

**Q: Whiteboard: "Add a second strategy that trades the same symbol.
What breaks?"**
The *platform* survives; the *attribution* breaks. Shared correctly: the
portfolio (one cash writer, ch. 05 — two strategies writing cash would
be a race, the shared portfolio is the *feature*), the book (one
authoritative matching engine, ch. 04), the risk gate (firm-level limits
are correct as global, ch. 07), the kill switch (halts everything —
correct). Breaks: *P&L attribution* — the OMS accumulates all fills into
one `realizedDelta_` (ch. 05's `takeRealizedDelta()`), so per-strategy
realized P&L does not exist; the fix is an owner tag on the `Order`
(ch. 05's table is the home for it) and per-owner delta capture. And the
*client table*: one OMS, one table — two strategies' orders live in one
`std::map<OrderId, Order>` (fine for reconciliation, but each strategy's
`find()` now walks a shared space; the strategy's own open-order set,
ch. 08's trap state, stays per-strategy and is the part that must *not*
be shared). The interview point: you cannot answer this from a blog
post — the answer is "the platform is the part that stays, the
attribution is the part that is new, and here is the field I would add"
(ch. 08's box: "the platform is the part that stays fixed while the
hypotheses rotate").

**Q: This book's test suite verifies arithmetic. What is the single
test you would add first, and why?**
The *schedule* test: run the backtest twice with the same seed and diff
the *event logs* (not the summary statistics). Every existing test
asserts that the *numbers* are right; none asserts that the *order* is
stable — and the order is the invariant that makes the numbers mean
anything (the total order, ch. 03; no-look-ahead, ch. 09). It is the
cheapest to write (the backtester is already deterministic by
construction, ch. 09: "same seed → bit-identical feed, forever" — the
test *pins* a property the code currently only *assumes*) and it is the
one that would go red on the exact bug class that is hardest to find
later: a reordered handler registration, a container whose iteration
order changed, a `std::map` that became a `std::unordered_map` in a
refactor (ch. 14.1's "name the complexity of the structure you chose" —
this test names the *order* of the structure you chose). Ch. 14.3: the
tests are the executable version of the invariants — this is the
invariant no test currently guards.

## Q&A: Finance & economics (the reasoning, not the memorization)

§14.5 gives the numbers to quote; these are the questions that test
whether the numbers mean anything.

**Q: A backtest reports Sharpe 18. A live candidate reports Sharpe 2.
Which would you trust more, and why?**
The live one — *because* of the size. The book's own headline number
(Sharpe 18.46, seed 42, ch. 10) comes from a synthetic feed that is too
easy for a trend strategy: drift regimes, no gaps, no regime change
against the strategy, no other participants — a number that good is
*expected*, not evidence (ch. 09/10's "too-easy feed" caveat, stated
every time the number is printed). Live Sharpe 1–3 is the credible band
for a real strategy after costs (ch. 14.5's "1–3"); a live Sharpe
*above* ~3–5 is the number that should make you hunt for a bug — hidden
leverage, a survivorship-biased universe, a look-ahead in the data, or
an overfit (ch. 09's ≥5–10 seeds and walk-forward exist to catch
exactly this). The skill being tested: *know when a number is a red
flag rather than a trophy* — and say "the backtest number is a
plumbing check, not a performance estimate" before the interviewer
asks.

**Q: "Your maker strategy captures the full spread on every fill but
still loses money. Explain the economics."**
*Adverse selection* (ch. 04's taker/maker box): the fills you get are
not a random sample of the order flow — "the orders that fill *fastest*
are the ones where the price was about to move against you." Spread
capture is measured on the *average* fill; P&L is realized on the
*selected* fills, and the selection is negatively correlated with the
next move. The informed flow shows up *first* (ch. 04) — it lifts your
bid before the mid moves, and your fill is the top of the book at the
worst price. The economics, stated as an identity: maker P&L = spread
capture − adverse selection − (fees − rebates), and the first term is
the only one a strategy can see *before* trading (you can model the
spread; you cannot model who is on the other side). The fix is not to
capture more spread but to *choose when to be the maker*: cancel/replace
when the mid moves (ch. 04's queue position — "you cannot improve your
queue position by cancelling and resubmitting" is the cost of that
fix), or measure P&L *conditioned on fill speed* — the fast-fill bucket
is the one that loses, and that bucket *is* the adverse selection, made
visible.

**Q: "How many shares should the strategy buy?" — answer as an
economics question, not a capacity question.**
Sizing is a *growth* optimization, not a notional limit. The Kelly
frame: with win probability *p*, payoff odds *b*, the fraction *f* of
the bankroll that maximizes the expected log-growth is *f\* = (p·b −
q)/b* (q = 1 − p). The platform's fixed 200 shares (ch. 08) is a
plumbing test, not a sizing decision — the question is what *f\** is
for *this* strategy's *p* and *b*. The practical answer is *fractional*
Kelly (¼–½ of *f\*)*, and the reason is the asymmetry: *p* and *b* are
*estimates with error* (ch. 09's seed discipline — your *p* is the mean
of a sample, not a known quantity), and overbetting against an
overestimated edge is ruin-convex (you can lose at most what you have;
you can gain unboundedly — the *downside* of a sizing error is
bounded, the *upside* of being right is unbounded, so the penalty for
overestimating the edge is *not* symmetric). Ch. 14.6's rule 5 applies
to *p* directly: when you do not know the number, give the shape and the
method ("here is how I would estimate *p* and *b* from the trade-level
distribution, ch. 10, and how I would discount them").

**Q: Why does the desk care about max drawdown more than CAGR?**
Because the desk's constraint is *survival and withdrawal*, and CAGR
has no denominator. The arithmetic of the asymmetry (ch. 14.5): −50%
needs +100% to recover — a drawdown is not a symmetric excursion, it is
a *compounding tax* on the recovery. Two strategies with identical CAGR
and different drawdown profiles are not interchangeable: the one with
the deeper drawdown either took more risk (higher variance, same mean)
or hit a tail (a *different* risk, possibly one that will repeat —
ch. 09's regime argument: the drawdown that came from a regime the
strategy's horizon cannot see is the one that will come again). The
manager's constraint is a *hard stop* (a drawdown at which the strategy
is pulled, whatever the CAGR), so the comparison statistic that matches
the decision is CAGR *conditioned on drawdown tolerance* — Calmar
(CAGR / maxDD) or Sharpe (which is CAGR / *volatility*, the
drawdown's leading indicator). CAGR alone is a number with no
denominator; the interview test is whether you reach for the
denominator before the numerator.

## Try it yourself (interview practice)

1. **The pitch, in your own words.** Write your own 60-second version of
   the §14.6 pitch (≤100 words): the bus contract, the book, the OMS
   and the single writer of cash, the portfolio, the kill switch,
   one-driver-two-sources. Then a 10-second version for "so what did you
   build?" Check both against the rules: does the 60-second version
   contain at least one *correctness-before-performance* decision,
   stated as a trade (ch. 14.6's rules 2–4)? The failure mode is a
   pitch that lists components without a *why* — a component list is
   what a README is for; the pitch is the *invariants*.
2. **The trap story, as a one-pager.** Pick one "trap we hit" from ch.
   02–10 and write: the *symptom* (what the numbers looked like — "every
   trade's P&L was zero," ch. 06; "exactly one order over 250
   sessions," ch. 08), the *fix* (the code change), the *rule*
   (general, no code — "the performing handler hands the result
   forward," ch. 06; "register interest before the operation that can
   complete synchronously," ch. 05/08), and the *test* that pins it.
   Then answer the follow-up out loud: "How would you have caught it
   earlier?" For the ch. 08 trap the answer is "a test through the
   *real* engine, not a fake OMS — the fake returns without filling, so
   the bug is invisible in the unit test and visible only in the
   backtest" (ch. 08's trap, stated generally). The tell of a weak
   answer: a rule with no *symptom* (you cannot have hit the bug if you
   cannot describe the numbers).
3. **The follow-up chain.** Take any four questions from §14.1 (or from
   the Q&A above) and, for each, write the *second-order* and
   *third-order* follow-up an interviewer would actually ask, with the
   one-sentence answer. Target: every chain terminates in a *number* or
   an *invariant*, never in a restatement ("why int64?" → "what if
   price·qty overflowed?" → "10¹⁴ vs. 9.2×10¹⁸ — show the bound, ch.
   02"). Ch. 14.6's rule 5 is the fallback: when a chain would end in a
   number you do not know, end it in the *shape and the method* instead
   ("impact grows with √(Q/V), here is how I would fit the constant on
   real data") — a complete answer, by the chapter's own standard.

## Where to go next

- Re-read the **traps** (ch. 02–10) as an anecdote set — one per
  interview-question slot.
- The [glossary](glossary.md) is the vocabulary check; if a term in
  this chapter is new to you, that is the chapter to go back to.
- The code is the ground truth: `include/plt/` is 13 headers, and
  `tests/` is the executable version of the invariants in 14.3.
