# 08 — Alpha, part I: a strategy you can actually read

> *Stage 6. Files: `include/plt/strategy.hpp`.*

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

## Where to go next

Chapters 09–10: the data that feeds the strategy (and what a synthetic
feed can and cannot tell you), and the numbers that come out the other
end.
