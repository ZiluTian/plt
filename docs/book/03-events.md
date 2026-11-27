# 03 — Events: the event-driven core

> *Stage 2. Files: `include/plt/events.hpp`, `include/plt/event_bus.hpp`.*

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

## Where to go next

Chapter 04 builds the first *stateful* component: the matching engine,
which turns `MarketSnapshot`s and orders into `Fill`s.
