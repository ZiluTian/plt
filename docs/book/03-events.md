# 03 — Events: the event-driven core

> *Stage 2. Files: `include/plt/events.hpp`, `include/plt/event_bus.hpp`.*

**Learning goals.** By the end of this chapter you should be able to:

- state the event vocabulary (who publishes each event, who cares about
  it) and the handler contract (what a handler may and must not do);
- explain why the bus is synchronous and single-threaded, and what that
  buys: a total order on events, bit-reproducible runs, one code path for
  backtest and live;
- explain the `Fn&&` forwarding reference and reference collapsing, and
  say when `subscribe` moves the handler and when it copies it;
- state why subscription order is load-bearing, and name the two wiring
  rules that keep it true (OMS before readers; interest before action).

## What this stage builds

Every state change in the platform is an **event** with a payload, and
every component talks to every other component *only* by publishing and
subscribing to events on a single bus:

```cpp
// event_bus.hpp (abridged)
class EventBus {
 public:
  template <typename EventT, typename Fn>
  void subscribe(Fn&& fn);          // register a handler for EventT
  template <typename EventT>
  void publish(const EventT& e);    // synchronously invoke all handlers
};
```

### Knowledge box: `Fn&&` in the signature is not a reference-to-reference

C++ has no reference-to-reference types — and the `&&` in `subscribe` is
not one. Because `Fn` is *deduced* from the argument, `Fn&&` is a
**forwarding reference**: it binds to lvalues *and* rvalues, and what it
collapses to depends on which one was passed:

| argument passed | `Fn` deduced as | parameter collapses to |
|---|---|---|
| named object (lvalue) | `T&` | `T& &` → `T&` |
| temporary (rvalue) | `T` | `T &&` |

The reference-collapsing rules behind the table: `T& &` and `T& &&` both
→ `T&`; `T&& &` → `T&`; only `T&& &&` stays `T&&`. An lvalue-reference
component anywhere in the chain wins — "a reference to a reference"
simply never exists.

The consequence inside `subscribe`: a *named* lambda (lvalue) is deduced
as `T&`, so `std::forward<Fn>(fn)` yields an lvalue and `make_shared`
**copies** it (the caller still owns it — it cannot be moved out from
under them); a *temporary* lambda is deduced as `T`, forwarded as an
rvalue, and **moved** into the heap allocation. Every call site in this
codebase passes a temporary, so the live path is always the move branch;
the lvalue branch is what keeps the signature general.

The rule that makes people misread this line: if the type on the left of
`&&` were *concrete* rather than deduced, `Fn&&` would be an ordinary
rvalue reference — temporaries only, no collapsing. The
forwarding-reference behavior exists only when the left side is a
template parameter (or `auto`). (Classic interview question; the
one-sentence answer: "it is a forwarding reference — deduction picks the
value category, and `std::forward` propagates it to the callee.")

A condensed version of this box lives in the comment on `subscribe` in
`include/plt/event_bus.hpp` — the code is the first place a reader meets
it, and it is written to stand alone for a C++ reader who never opens
the book.

The payload vocabulary (all of it):

| Event | Who publishes | Who cares |
|---|---|---|
| `MarketSnapshot` | the feed driver | strategy (signal), risk (mark) |
| `Fill` | matching engine | OMS (accounting), logging |
| `OrderUpdate` | matching engine / OMS | strategy (track open orders), OMS (table) |
| `TradingHalted` / `TradingResumed` | risk manager | strategy (flatten / resume) |

## Why event-driven, and why *synchronous* single-thread

The design has two properties that do most of the work:

1. **The same handler runs in backtest and live.** The strategy receives
   `MarketSnapshot` in both; it cannot tell replayed ticks from fresh
   ones. "One code path" is enforced structurally, not by discipline.
2. **Execution order is total and deterministic.** `publish()` invokes
   handlers in registration order, and each handler runs to completion
   before the next. So "the OMS applied the fill before the risk manager
   saw the new equity" is a *guarantee*, not a race. Determinism is what
   makes a backtest reproducible bit-for-bit (re-run, same numbers), and
   what makes the unit tests possible at all.

The price of this choice: it does not scale to many symbols/venues.
Chapter 11 shows the upgrade path (one SPSC — single-producer/
single-consumer — ring buffer per event type, producer thread per feed,
handler threads per consumer). The *contract*
between components (the event vocabulary) does not change — only the
transport.

### Knowledge box: sequence numbers and out-of-order delivery

A production feed delivers market data over UDP multicast — fast,
unordered, lossy. Real systems therefore: (a) trust the venue's sequence
numbers to detect gaps, (b) keep a *stale* flag (a late snapshot must not
be matched against a stale book), and (c) only act on the latest state,
not on every update. Our single-threaded bus has none of these problems
by construction; when you add real feeds, *this* is the list of things
to re-check.

### Knowledge box: why events instead of "the strategy calls the engine"

Direct calls (`strategy->engine->submit(order)`) create a web of
dependencies: the strategy must know the OMS, the OMS must know risk, risk
must know the portfolio... and the backtest needs a *different* web (no
real engine). The event bus inverts this: components depend only on the
*vocabulary* of events, and the *driver* (chapter 09) decides who is
wired to whom and in what order. That last part — **subscription order is
registration order** — is load-bearing: the OMS's `Fill` handler must run
before any handler that reads post-fill portfolio state. This bites in
chapter 08 (the trap), which is exactly why the rule is written down here
instead of discovered in the field.

## The handler contract

A handler may: read any state; publish *new* events (synchronously, so the
handler for those events runs to completion before this handler returns);
submit orders (which may cause fills, which publish more events, which...).
It must not: block on I/O, hold a reference to a payload after return, or
assume it is the *only* handler for its event.

The re-entrancy of "submit an order and watch it fill before `submit()`
returns" is the single most important fact in the codebase. It is what
makes the matching engine useful in the backtest (fills are immediate and
visible), and it is what the strategy's open-order tracking must cope with
(chapter 08's trap).

## The trap we hit (stage 2)

None at runtime — the trap is *anticipatory*. The bus stores handlers as
type-erased `std::function<void(const void*)>` guarded by a `shared_ptr`
to the original lambda, so a handler's captures outlive `publish()`. The
temptation that the design must resist is "just call the engine directly
from the strategy" — the moment that happens, the backtest and the paper
driver diverge, and no unit test can catch it because each side still
passes its own tests. The architecture's value is that the violation is
*visible* (a `#include "matching_engine.hpp"` in `strategy.hpp`) and
*uncompilable-by-review* (the strategy only includes `oms.hpp`).

## Q&A: C++

**Q: Walk me through `subscribe`: where is the allocation, and does the
hot path pay for it?**
Once, at wiring: `std::make_shared<Fn>(std::forward<Fn>(fn))`
heap-allocates the lambda (moved if the caller passed a temporary, copied
if it passed a named object — the forwarding-reference mechanics, the
knowledge box above), and the emplaced `std::function` wrapper captures
the `shared_ptr` (a reference-count increment, still at wiring time). The
hot path — `publish()` — pays: a `std::map` lookup by `std::type_index`,
a `std::vector` iteration, and a call *through* `std::function`
(a virtual-like indirection; no inlining across the handler boundary).
Allocation is a wiring cost; dispatch is a hot cost. The honest first win
when the dispatch stops being cheap is not in the queue at all, it is in
the *event*: the payload's `std::string symbol` copies per event, and
production events carry a symbol *index* (a `uint32`) with the string in
the reference table (ch. 14.1's third question).

**Q: Why type-erase to `std::function<void(const void*)>` instead of
storing `std::function<void(const EventT&)>` per event type?**
One map serves every event type, keyed by the runtime identity of the
type: `std::type_index(typeid(EventT))` — so the handler table is one
`std::map<std::type_index, std::vector<...>>` instead of one container per
event type (ch. 03's `subscribe` comment). The wrapper's
`static_cast<const EventT*>(p)` is *unchecked by design*: the key *is* the
invariant — a handler stored under `type_index<MarketSnapshot>` only ever
receives pointers from `publish<MarketSnapshot>`. The trade: the cast is
unchecked (a wrong key is undefined behavior, not a compile error), versus
per-type maps (type-safe, but one container and one template
instantiation per event type, and no single "what is subscribed to what"
view). The bus's `hasSubscribers(type_info)` exists so the wiring can
*assert* the vocabulary (a test can check the driver subscribed to the
events it expects — the guide's Part 4.4 exercise uses exactly this).

**Q: A handler publishes an event of a type it is itself subscribed to.
What happens?**
Re-entrancy, in the good sense: `publish()` invokes handlers synchronously
to completion, so the nested event's handlers run *inside* the outer
handler's execution (ch. 03's handler contract — "submit an order and
watch it fill before `submit()` returns" is the single most important fact
in the codebase, and it is this). The dangerous variant: a handler
*subscribes* to its own event type mid-publish — `publish()` iterates
`handlers_[key]` by reference into the `std::vector`, and the nested
`subscribe` could *reallocate* that vector under the active iterator
(undefined behavior). The wiring discipline (everything subscribes before
the loop starts — the drivers wire in a fixed order, ch. 09) is what keeps
this latent; a production bus snapshots the handler list per publish, or
uses a grow-only generation scheme (ch. 14.1's follow-up answer, stated as
the honest prototype limitation).

**Q: Why `std::forward<Fn>(fn)` rather than just `fn` (or
`std::move(fn)`)?**
`fn` (an lvalue) always *copies* — even a temporary lambda the caller no
longer needs, paying a copy that was never necessary. `std::move(fn)`
always *moves* — even a *named* lambda the caller still owns, moving out
from under them (they would then read a moved-from object).
`std::forward<Fn>` propagates the *value category the caller actually
passed*: a temporary is deduced as `Fn = T`, forwarded as an rvalue, and
moved into the heap allocation; a named lambda is deduced as `Fn = T&`,
forwarded as an lvalue, and copied (the caller keeps ownership — ch. 03's
knowledge box table). Every call site in this codebase passes a temporary,
so the live path is always the move branch; the lvalue branch is what keeps
the signature *general* (a future caller with a named, reusable handler
still compiles, and is copied safely). The one-sentence interview version
(ch. 03's box): "it is a forwarding reference — deduction picks the value
category, and `std::forward` propagates it to the callee."

## Q&A: Finance & economics

**Q: Why event-driven, rather than "the strategy calls the engine"?**
Direct calls create a web of dependencies — the strategy must know the OMS,
the OMS must know risk, risk must know the portfolio — and the backtest
would need a *different* web (no real engine to call). The event bus
inverts the dependency: components depend only on the *vocabulary* of
events, and the *driver* decides who is wired to whom and in what order
(ch. 03's "why events" box). The backtest and the paper driver differ only
in the tick source (ch. 09) — the substitution that makes "one code path"
structural instead of aspirational (ch. 01). The price of the inversion:
*subscription order becomes load-bearing* — the OMS's `Fill` handler must
run before any handler that reads post-fill portfolio state (ch. 05), and
the wiring must keep that true, pinned by a comment at the exact line where
it would otherwise break (ch. 09's `wire()`).

**Q: Why single-threaded, when the machine has cores?**
Because determinism is a *correctness* property here, not a performance
choice (ch. 03's "why synchronous single-thread"). A total order on events
makes "the OMS applied the fill before the risk manager saw the new
equity" a *guarantee, not a race*; a total order makes the backtest
bit-reproducible (re-run, same numbers) — which is what the unit tests are
possible at all because of, and what a reconciliation diff relies on
(ch. 11.7: a mismatch is a stop-trading event, and a *race* is an
unreproducible mismatch). The scale-up is structured, not a rewrite:
one SPSC ring per event type, a producer thread per feed, handler threads
per consumer (ch. 03's upgrade path, ch. 11.3) — the *contract* between
components (the vocabulary, the registration order) does not change, only
the transport. The multi-threaded alternative (fills arriving
asynchronously from a brokerage thread) is the open, documented tradeoff
LEAN makes (ch. 13.3) — throughput at the price of the
bit-reproducible backtest.

**Q: What is a sequence number, and why does production care about it so
much?**
The venue's per-feed monotonically increasing counter, stamped on every
market data message (ch. 03's sequence box). Production feeds deliver over
UDP multicast — fast, unordered, *lossy* — so a consumer tracks
`expected_seq`: a gap means a message was lost, the action is to mark the
book *stale*, request a re-snapshot (or reconstruct from the venue's
snapshot stream), and **not trade on the stale book** (ch. 11.2: trading
on a stale book is the single most common way a production system loses
money while looking healthy). The single-threaded bus has none of these
problems *by construction*; when you add a real feed, the sequence number +
stale flag + "act only on the latest state" checklist is the list of things
to re-check (ch. 03's box, ch. 11.2's implementation shape).

**Q: What is "one code path," and who enforces it?**
The same handler runs in backtest and live: the strategy receives
`MarketSnapshot` in both and cannot tell replayed ticks from fresh ones
(ch. 03's property 1). It is enforced *structurally*, not by discipline:
the strategy only `#include`s `oms.hpp` (and the bus), never the matching
engine (ch. 03's anticipatory trap — the moment a
`#include "matching_engine.hpp"` appears in `strategy.hpp`, the property is
violated, *visibly*, at review time). No unit test catches a code-path
divergence, because each side still passes its own tests — which is exactly
why the enforcement has to be in the *includes*, where a reviewer's eye
lands.

## Try it yourself

1. **Pin the re-entrancy.** Write a unit test: subscribe a handler to type
   A that, when invoked, publishes a type-B event; a second handler
   (registered *after* the first) for type B increments a counter. Assert
   that after `publish(A)`, the counter is 1 — i.e. B's handler ran
   *inside* A's handler, before A returned. This is ch. 03's "the
   single most important fact" turned into an executable invariant.
2. **Assert the wiring.** Add a `size_t handlerCount(const std::type_info&)
   const` accessor to `EventBus` (a two-line `handlers_.count` + size sum),
   and write a test that builds the `Backtester` wiring (ch. 09) and
   asserts: the `Fill` handler count is 2 (the OMS's own + the
   realized-delta capture), and the OMS's handler is index 0 (it
   subscribed in the `OMS` constructor, before the driver's capture —
   ch. 05/06's "OMS before readers," made checkable).
3. **The ordering, argued.** Ch. 09's per-tick loop publishes the snapshot
   *after* `engine.onSnapshot(s)`. In one paragraph each: what breaks if
   `bus.publish(s)` ran *before* `engine.onSnapshot(s)` (a one-tick
   look-ahead in the *other* direction, plus a strategy trading against a
   book that has not yet absorbed the current tick's movement)? And what
   breaks if `risk.onSnapshot` ran *before* `pf.mark` (a halt decision on
   a stale mark)? These are ch. 09's "each ordering is a different, wrong
   system" — write the two wrong systems down before you are asked.

## Where to go next

Chapter 04 builds the first *stateful* component: the matching engine,
which turns `MarketSnapshot`s and orders into `Fill`s.
