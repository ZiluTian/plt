# 08 — Alpha, part I: a strategy you can actually read

> *Stage 6. Files: `include/plt/strategy.hpp`.*

**Learning goals.** By the end of this chapter you should be able to:

- state the SMA-cross signal (windows, cross-vs-state distinction,
  long/flat target position) and why it trades on a *cross*, not a
  level;
- explain the O(1) running-sum SMA (add the entering price, subtract the
  leaving one) and why the sums stay `Cents` while the division goes to
  `double`;
- state the execution policy: target-position, one order at a time, no
  pyramiding on a stale signal, flatten on halt;
- state the re-entrancy rule — "register interest in the outcome
  *before* the operation that can complete synchronously" — and the
  exact bug that violated it (insert after `order()`);
- describe the long/flat trend profile (low win rate, high payoff ratio)
  and why that *shape*, not the Sharpe, is the number to sanity-check.

## What this stage builds

A **Strategy** base class (an event subscriber that talks to the world
only through the OMS) and one concrete strategy: **SMA cross, long/flat**.

The signal: `fast = SMA(last, 240 ticks)` (20 minutes), `slow = SMA(last,
960 ticks)` (80 minutes). When fast crosses above slow → target position
+200 shares. When fast crosses below slow → target 0. Both averages are
maintained with **running sums** (O(1) per tick; the code keeps two
deques and adds/subtracts the entering/leaving price — no re-summing).

Execution: **target-position, one order at a time**. On a signal the
strategy computes `delta = target − current_position` and sends a single
market order for |delta|; while any of its orders are open, it sends
nothing (no *pyramiding* — adding to a position — on a stale signal). On
`TradingHalted` it cancels everything and flattens.

```cpp
if (histSlow_.size() < slow_) return;          // warm-up: no signal
const double f  = sumFast_  / fast_;
const double sl = sumSlow_ / slow_;
if (longNow != wasLong_) {                     // cross event, not state
  const Shares delta = target - pf_.position(symbol_);
  if (delta != 0 && open_.empty()) {
    const OrderId id = oms_.peekNextId();      // see the trap below
    open_.insert(id);
    oms_.order(..., MARKET, |delta|, ...);
  }
}
```

### Knowledge box: "long/flat" vs. "long/short", and why the choice matters

- **Long/flat** (here): the position is 0 or +N. The only way to lose is
  the price falling while long. Downside per unit of risk is *bounded by
  the position*; the strategy is a pure *trend follower* — it wants
  persistence, and it earns when the market keeps going.
- **Long/short**: the position can be −N; you earn from declines by
  shorting. Symmetric risk, but it requires the margin machinery of
  chapter 06 that this platform does not model.
- The profile of a long/flat trend strategy is **low win rate, high
  payoff ratio**: it *whipsaws* in *chop* (a range-bound, trendless
  market: the signal flips back and forth, and every flip pays spread +
  fees) and rides trends (few large wins). The default backtest prints
  exactly that — ~20% win rate, profit factor ~3 — and that shape, not
  the level, is what you should sanity-check when you see a trend
  strategy's results. A "trend strategy" with a 60% win rate is usually
  a mean-reversion strategy with a name change (mean reversion: betting
  that a price which moved away from its recent average will move back
  toward it — the opposite bet of a trend strategy).

### Knowledge box: why a moving-average cross, of all things

It is a **baseline with the honesty built in**:

- Two parameters (the windows) and one size. There is almost no room to
  overfit — and the chapter on backtesting (09) keeps saying how much
  room *other* strategies have.
- Its hypothesis is *visible*: "if the recent 20-minute average is above
  the recent 80-minute average, the trend is up." You can argue with it,
  simulate it, and see *exactly* which prints made it trade. When the
  backtest underperforms, you can point at the prints.
- It is a **taker** by construction (market orders). That forces the
  platform to price immediacy (spread + fee) into every result — which
  is where most naive backtests cheat.

In a real research flow this would be strategy #1 out of a hundred, and
the interesting question would be *which features* beat it. The platform
is the part that stays fixed while the hypotheses rotate: replace
`SmaCrossStrategy` with anything that (a) subscribes to snapshots,
(b) sends orders through the OMS, and (c) obeys the halt — and the
backtest, risk, accounting, and analytics all keep working.

### Knowledge box: indicator hygiene (where doubles are allowed)

The line in this codebase: **indicators may compute in `double`; money
never may.** The SMA values are `double` (a sum of 960 integer prices
divided by 960 is a *measurement*, not a liability). The cross test
`f > sl` is a *decision*, not a liability. The moment a double result
feeds into a cash, fee, or position update, it is money, and it moves
back to `int64`. The running sums stay `Cents` precisely so the double
conversion happens exactly once, at the compare — the widest-possible
window for the approximation, the narrowest for the accounting.

## The trap we hit (stage 6) — the most important in the book

The strategy tracks its open orders in a `std::set<OrderId>` and inserts
the id *after* `oms_.order()` returns:

```cpp
auto [id, ok] = oms_.order(...);
if (ok) open_.insert(id);
```

This is **wrong**, in a way that only shows up in production-shaped
timing: `oms_.order()` submits to the engine, and the engine fills the
market order **synchronously** *inside* that call. The fill publishes
`OrderUpdate{FILLED}`, and the strategy's handler runs *before*
`order()` returns — erasing an id that has not been inserted yet. The
id is then inserted, and never removed: `open_` is permanently non-empty,
and the strategy never trades again. Symptom in the integration run:
exactly one order over 250 sessions.

The fix is to **reserve the id before the action** (chapter 05's
`peekNextId()`), insert it *before* `order()`, and let the terminal
event remove it. The general rule:

> **When an operation can complete synchronously (and emit terminal
> events) before it returns, you must register your interest in the
> outcome *before* the operation, not after.**

This rule applies to any API with synchronous side effects — not just
trading. The matching engine's `submit()` fills inside the call; the OMS's
`order()` rejects inside the call; anything "event-driven but
single-threaded" has this property. The bug is invisible to unit tests of
the strategy in isolation (a fake OMS that returns without filling never
triggers it) and to the backtest *until you watch it trade* — which is
why chapter 09's first command is "run the paper driver and read the
log."

## Q&A: C++

**Q: Why does the strategy keep `std::deque<Cents>` for the history but a
running `Cents sum_` for the average — and not just re-sum the window?**
Two costs, separated: the *storage* must be a window (drop the oldest,
append the newest — a deque's two-end O(1)); the *sum* must not walk the
window (re-summing 960 elements per tick is O(n) where O(1) is available:
`sum_ += entering; sum_ -= leaving;` — the running sum, ch. 08's "two
deques and add/subtract"). The deque exists only to know *what leaves*
when the window slides. The invariant the pair maintains:
`sum_ == reduce(hist_)` — which is why both are updated in the same
branch (push + add before the size check; pop + subtract together) and
why the warm-up guard (`hist_.size() < slow_`) keeps the division from
running on a partial window (ch. 14.1's "state the invariant, then find
the code that maintains it").

**Q: The running sums are `Cents` (int64) but the comparison is in
`double`. Where exactly is the double, and why is the boundary there?**
The boundary is the *division* (ch. 08's indicator-hygiene box): the sum
stays integer — exact, auditable, no rounding anywhere in the
accumulation — and the conversion happens once, at `sum_ / window`,
producing a `double` that is used *only* for the cross decision
(`f > sl`). The decision is a comparison of two measurements; the
accounting (position, cash, realized) is downstream of the *decision*,
not of the `double`. If the code had kept the sums in `double`, the
boundary would have moved *upstream* — every accumulation would carry
representation error, and the error would be in the thing you audit
(the sum), not in the thing you throw away (the comparison). Rule:
widen as late as possible, narrow as early as possible; the widening
here is one line, and it is named (ch. 02's "money never in double").

**Q: Why `std::set<OrderId>` for the open-order tracking, and why is
`open_.empty()` the "no pyramiding" check?**
The set answers exactly the question the strategy asks: "do I have
anything outstanding?" — O(log n) insert/erase (driven by terminal
`OrderUpdate`s), O(1)-ish `empty()`. A `std::vector` would work for
`empty()` but make erasure O(n) at every terminal event; a counter would
work for `empty()` but lose the *ids*, which `onHalt` needs to cancel
specific orders (the set is doing double duty: the gate *and* the cancel
list). `open_.empty()` as the pyramiding check is the policy in one
token: while any order is open, the signal is *stale* — the market moved
since the last decision, and sending another order into an open order is
how a two-order strategy becomes a position it did not compute
(ch. 08's "no pyramiding on a stale signal"). The generalization
(ch. 14.1): when state means "I am between decisions," the check is on
the *state*, not on the latest signal.

**Q: The strategy's handlers take `const` references. Why does a
*subscriber* care about value categories at all?**
The bus's contract (ch. 03): handlers receive `const T&` — the event is
the publisher's object (or a copy made for the publish), and the handler
must not outlive it or mutate it. The `const` is the audit: a handler
that mutates its event is corrupting shared state for every later
subscriber in the same publish (subscription order, ch. 03 — the next
handler sees the mutation). The `&` is the cost: no copy of the payload
per handler (the `MarketSnapshot`'s `std::string symbol` would be copied
per handler otherwise — ch. 03's Q&A names this as the first hot-path
win). The two properties together — `const T&` at the boundary — are the
difference between "the handler reads the event" (safe, O(1)) and "the
handler copies or mutates the event" (both wrong, for different reasons).

## Q&A: Finance & economics

**Q: Why trade the *cross*, not the level ("fast > slow → long")? What
breaks?**
Trading the level re-fires *every tick* while the condition holds:
"fast > slow" is true for hundreds of consecutive ticks after a cross,
and a level-driven strategy that re-sends "target +200" every tick
sends 200-share orders repeatedly — not because the signal changed,
because the *state* did. The cross (`longNow != wasLong_`) is the
*change of state*, and the platform's execution model (target position,
one order at a time, ch. 08) is built on exactly that distinction: the
order is the delta to a *target*, sent when the target *changes*. This
is the same rule as "state machines emit on transitions, not on
states" — and it is why the strategy's entire per-tick cost is one
comparison plus (rarely) one order (ch. 14.1's "name the complexity").
A level-driven version is not a bug in the signal — it is a
*re-sampling* of the signal at the wrong rate, which the turnover tax
(ch. 01) charges per sample.

**Q: Why is the SMA cross a good *first* strategy, and what is its
structural limitation?**
Good first: two parameters (windows) + one size (ch. 08's box) —
almost no degrees of freedom to overfit (ch. 09's "how much room do
*other* strategies have"), a visible hypothesis ("the 20-minute average
is above the 80-minute average"), and taker execution that forces the
cost model to work (ch. 08's "where most naive backtests cheat"). The
structural limitation: it is a *linear* function of the last 960
prices — any market structure that is not a persistent trend in that
window (mean reversion at the 20-minute scale, volatility regimes,
gaps) is *invisible* to it, and the strategy's whipsaw rate in chop is
the price of that limitation (ch. 08's knowledge box: low win rate,
high payoff, whipsaw in chop). The platform's answer is not "a better
SMA" — it is "the platform is the part that stays fixed while the
hypotheses rotate" (ch. 08's box): swap in the next hypothesis, and the
backtest, risk, accounting, analytics all keep working. That
swappability *is* the value of the SMA cross being strategy #1.

**Q: A "trend strategy" backtests at 60% win rate. What is it, probably?**
A mean-reversion strategy with a name change (ch. 08's box, verbatim):
a 60% win rate with modest payoff is the *opposite* profile from a
trend follower's (low win rate, high payoff — the default backtest
prints ~20% win rate, profit factor ~3, ch. 08). The diagnostic
question is not "is the win rate good?" (both 20% and 60% can be good,
with the right payoff) but "which bet is the signal making, and does
the profile match the bet?" (ch. 10's "shape, not level"). The deeper
version: a signal that is *supposed* to be a trend follower but
backtests like a mean reverter is usually a signal that is *reversing*
at the wrong horizon (windows too short for the trend it is chasing,
ch. 09's walk-forward as the test). The profile is the fingerprint of
the *bet*; the level (Sharpe) is the fingerprint of the *sample*.

**Q: What does "the platform prices immediacy into every result" mean
concretely, and what would a backtest that does *not* do this look
like?**
Concretely: the SMA cross sends *market* orders (taker), and every fill
prices at the passive side of the spread (ask for a buy, bid for a
sell) plus the taker fee (ch. 04's passive-price fill, ch. 02's
half-spread) — so each round trip costs spread + 2×fee *in the
numbers* (ch. 01's "costs eat alpha, priced"). A backtest that does
not do this fills at "the price the signal saw" (the mid, or the last
*before* the decision) — which is the *maker* price, charged to a
*taker* order, and the gap is exactly the half-spread + fee (ch. 02's
bps box: 1–3 bps per side on a $100 instrument). Over 1,122 trades
(the default backtest's count), that gap is the difference between
"the strategy earns" and "the strategy's cost model is a lie" — which
is why ch. 09's first question of any backtest is "where is the
immediacy cost?" and why the platform's answer is structural, not a
knob (ch. 08's "taker by construction").

## Try it yourself

1. **The cross, made a test.** Write a strategy-level unit test (a fake
   OMS that records orders without filling — ch. 08's trap notes this is
   safe for *signal* tests, not for re-entrancy tests): feed a price
   path where the fast SMA crosses above the slow exactly once, and
   assert exactly one order (the cross), then feed 20 more ticks with
   fast still above slow and assert *no further orders* (the
   state-hold). Then the reverse: cross back down → exactly one
   flatten. This pins "crosses, not levels" as an executable invariant
   (ch. 08's box, made checkable).
2. **The warm-up invariant.** Assert that during the first `slow_`
   ticks, the strategy sends *zero* orders no matter what the prices
   are (a spike in tick 1 must not fire a signal on a partial window).
   The `histSlow_.size() < slow_` guard is the code; the test is the
   contract (ch. 14.1's "edge cases before being asked" — the warm-up
   boundary is the one nobody asked about and everyone hits).
3. **The guide's band-reversion strategy, instrumented.** Build the
   guide's Part 5.2 strategy, then run it with `window=2400,
   bandCents=200` (the guide's Part 5.3 exercise) and report: the trade
   count vs the default 6,182, the profit factor vs 0.10, and the
   *shape* question (ch. 08's 60%-win-rate diagnostic): does it still
   look like mean reversion (high win rate, low payoff), or did the
   wider band turn it into something else? State which bet the
   instrumented version is making, and whether the feed's structure
   (ch. 09) is on its side.

## Where to go next

Chapters 09–10: the data that feeds the strategy (and what a synthetic
feed can and cannot tell you), and the numbers that come out the other
end.
