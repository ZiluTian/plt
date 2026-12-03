# 09 — Backtesting and data: one driver, two tick sources

> *Stage 7. Files: `include/plt/synthetic_feed.hpp`, `include/plt/backtest.hpp`,
> `src/plt_paper.cpp`, `tests/test_feed.cpp` (2 tests).*

**Learning goals.** By the end of this chapter you should be able to:

- state the five-step per-tick sequence and why *each reordering* is a
  different (wrong) system;
- decompose the synthetic feed (GBM, √t vol scaling, AR(1) momentum,
  drift regimes, spread/depth) and say what each ingredient stands for;
- recite the gap list — what a synthetic feed cannot tell you (order
  flow, impact, spread dynamics, discontinuities, the cross-section) —
  and the square-root impact formula;
- state the seed discipline: (code, seed, config) → number, ≥5–10 seeds,
  walk-forward, the trade-level distribution;
- state the chapter's two traps and the general rules they carry (the
  paper driver is the integration test; sweep output is data, sanity
  check before acting; verify inputs before debugging machinery).

## What this stage builds

- **`SyntheticFeed`**: a deterministic Level-1 generator — geometric
  random walk (GBM) with an AR(1) momentum term, drift regimes lasting
  10–25 sessions, a 1–3 cent half-spread, and random top-of-book depth.
  Fully seeded: same seed → bit-identical feed, forever.
- **`Backtester`**: wires the whole platform (feed → bus → engine → OMS
  → risk → strategy → portfolio) and replays N sessions, recording
  per-tick equity/cash/position and per-fill realized P&L.
- **`plt_paper`**: the *same* wiring, ticks generated fresh, with a
  logging subscriber for every order/fill/risk event.

The per-tick sequence in both drivers is the contract:

```
1. engine.onSnapshot(s)   market moves; resting orders may fill
2. bus.publish(s)         strategy sees the tick; orders fill synchronously
3. portfolio.mark(sym)    update the mark-to-market price
4. risk.onSnapshot(s, eq) post-trade checks; may raise the kill switch
5. record equity
```

**No event may see data from a later tick.** That sentence is the entire
definition of "no look-ahead", and the sequence is structured so that
violating it takes effort (you would have to reach into `feed_` from a
handler).

## The feed, and what it is / is not

```cpp
logS_{t+1} = logS_t + drift_regime + phi*(logS_t - logS_{t-1}) + vol_t * z_t
```

| Ingredient | Why it is there | What it stands for |
|---|---|---|
| GBM (log-normal increments) | prices stay positive; vol is scale-free | the standard first-order price process |
| `vol_t = dailyVol/√ticksPerDay` | daily vol is the natural unit (0.8%/day ≈ a liquid index) | correct per-tick scaling: √t diffusion |
| AR(1) term (auto-regressive: the previous tick's return partly repeats), `phi=0.35` on the *return* | short-horizon persistence | the intraday momentum a short-window trend strategy must detect |
| drift regimes (one of {0, ±0.5%, ±1.5%, ±3%} per session, each regime 10–25 sessions) | multi-day trends | the "regime" the strategy's slow window is sized to catch |
| 1–3c half-spread, 300–5000 depth | costs + finite liquidity | the tax on immediacy (ch. 02), and a cap on what market orders can absorb |

### Knowledge box: what a synthetic feed captures — and what it cannot

**Captures:** arithmetic correctness of the full pipeline (fills, fees,
accounting, risk halts, P&L stats), cost behavior (spread + fee vs.
turnover), and the *decision* structure of the strategy against a
plausible price process with real trend content.

**Cannot capture (the gap list — memorize it):**

1. **Order-flow interaction.** Real fills depend on *your position in the
   queue*, on how the book reorders while you wait, on whether the trader
   in front of you cancels. Here, market orders always fill at the
   snapshot price up to depth. (Adverse selection, ch. 04, is invisible.)
2. **Market impact.** A 10,000-share order moves the real book; here,
   depth is random and unreactive. Real cost models add impact
   (empirically ≈ `k·σ·√(Q/V)` — σ is the instrument's daily volatility, Q your order size, V the day's volume; the cost grows with the *square root* of your size relative to volume), and the backtest under-costs everything.
3. **Spread dynamics.** The real spread widens in fast markets and before
   news; here it is a fixed random draw. A strategy that trades in fast,
   high-volatility markets is systematically under-costed.
4. **Discontinuities.** Gaps (the jump between one session's close and
   the next open), halts, limit-up/limit-down, feed drops, stale prints.
   The feed never misbehaves; production feeds do, daily.
5. **The cross-section** (the *other* instruments, and how their prices
   move together). One symbol, no correlation structure. Multi-asset
   strategies (pairs, baskets, volatility) cannot be studied at all.

The honest read: **this backtest measures "does the plumbing work and does
the signal have an edge against *this* price process" — not "will it make
money on real data".** Real-data backtesting is chapter 09 of *your*
career, built on the same driver with a different `feed`.

### Knowledge box: why the seed is part of the result

Every number `plt_backtest` prints is a function of `(code, seed, config)`.
A single-seed result is a *point* from the distribution of results, not
the distribution. The minimum viable discipline:

- run ≥5–10 seeds and report the range (a strategy that is +40% on seed 42
  and −30% on seed 43 is not a strategy, it is a coin flip you got lucky
  once describing);
- walk-forward: fit/tune on session 1..200, test on 201..250 — the
  numbers on the *held-out* window are the only ones you are allowed to
  believe;
- report the trade-level distribution (win rate, profit factor, median
  win/loss), not just the aggregate. A Sharpe of 3 driven by one 20σ day
  is a different strategy than a Sharpe of 3 spread over 1,100 trades.
  (The default run: 1,122 trades, ~20% win rate, profit factor ~3 — the
  classic trend profile, ch. 08.)

## The per-tick sequence, and why the *order* of the five steps matters

Try reordering step 2 before step 1: the strategy would trade at tick T's
quote while resting orders from T−1 are still matched against T−1's book
— a one-tick look-ahead in the *other* direction (and an inconsistent
book). Step 4 before step 2: the risk check runs on the *old* fills. Step
3 after step 4: the halt decision uses a stale mark. The documented
sequence is not ceremony; each ordering is a different (wrong) system.
When you add a second consumer (a blotter, an algo-execution layer), the
question "where does it go in the sequence?" has a real answer:
**between 2 and 3, before any state it reads is mutated**.

## The trap we hit (stage 7)

Two, both found by *running and reading*, which is the discipline this
chapter preaches:

1. **The strategy that trades once in 250 days** (chapter 08's trap) was
   found by running `plt_paper 3` and noticing the log had one fill. The
   lesson: *the paper driver is the integration test*. Unit tests of each
   component all passed; only the composed system revealed the
   open-order-tracking bug, because only the composed system has the
   synchronous-fill timing.
2. **A sweep that printed "Sharpe 73, drawdown 359,676%"** — a `printf`
   format/argument mismatch (`%f` for an `int`) that shifted every column
   of the parameter sweep. The fix was the format string; the lesson is
   that **sweep output is data, and data that you will act on must be
   checked for sanity before you act on it.** (A second, subtler lesson
   from the same sweep: the "unrealistic volatility" configs were
   producing 60–90% drawdowns that looked like a platform bug but were
   just a 6%/day vol feed — verify the *inputs* before debugging the
   *machinery*.)

## Q&A: C++

**Q: What does "fully seeded → bit-identical feed, forever" actually
require, and what is the checklist for breaking it?**
Every source of non-determinism must be a function of the seed: the PRNG
(a single `std::mt19937_64` in `SyntheticFeed`, ch. 09's `test_feed`
determinism test pins it), *and* anything the feed reads. The checklist
for "what would break it?" (the standing answer in this book): (1) a
hash-based container on a state path (`std::unordered_map`/`set` —
insertion order or iteration order varies by hash seed); (2) a
wall-clock read (a timestamp in the event, a `std::chrono::now()` in the
driver); (3) a non-deterministic library call (a locale-dependent
`atof`, a platform-dependent `qsort`); (4) floating-point *accounting*
(any `double` that feeds cash, ch. 02 — note: doubles in *indicators*
are fine, ch. 08, because they never re-enter the state). The test
suite's determinism test (run the feed, hash the output, run again,
compare) is the executable version of the checklist (ch. 14.3: the
tests are the invariants).

**Q: The `Backtester` hardcodes `SmaCrossStrategy` in `wire()`. Is that a
design flaw?**
No — it is the *test harness* property. The `Backtester` is a specific
experiment (this strategy, this feed, this config), and hardcoding the
strategy makes the experiment a *reproducible artifact*: `plt_backtest
42` is a function, not a configuration surface (ch. 09's "(code, seed,
config)"). The guide's Part 5 shows the general path: a *driver* (like
`plt_paper.cpp`) wires the platform with *its* strategy — the
`Backtester` stays as the canonical experiment, and a new experiment is a
new driver, not a new constructor argument. The design rule (ch. 08's
"the platform is the part that stays fixed"): the *wiring shape* is
general (feed → bus → engine → OMS → risk → strategy → portfolio, the
five-step loop), the *wiring contents* are per-experiment. Generalizing
`wire()` to take a strategy would buy you one constructor argument and
lose the "this driver, this experiment" clarity — a bad trade at
prototype scale (ch. 14.1: name the cost of the structure you *didn't*
choose).

**Q: Why does the driver loop call `feed.next()` *before*
`engine.onSnapshot(s)` — is the feed "ahead" of the market?**
It is the *source*, not a participant: `feed.next()` produces tick T's
snapshot, and *every* consumer of tick T (engine, strategy via the bus,
portfolio mark, risk) reads the same object, in the documented order
(ch. 09's sequence). "Ahead" would mean a consumer sees tick T+1's data
while acting on tick T — which the sequence structurally prevents (the
only holder of T+1 is `feed_`, reachable only by the driver, and no
handler is allowed to reach in — ch. 09's "violating it takes
effort"). The feed is deterministic and stateful (it *is* the market's
state in the backtest); in the paper driver it is the *live* market's
state instead. Same interface, different generator — that substitution
is the one-code-path property made concrete (ch. 03).

**Q: What is the real cost of `equity.reserve(days * ticksPerDay)` and
the per-tick `equity.push_back`, and when would you change it?**
A `std::vector<Cents>` of 1,170,000 int64s is ~9.4 MB — one allocation
(the `reserve`), one append per tick (amortized O(1), no reallocation
because of the `reserve`). The *real* cost is downstream: the CSV write
(1.17M rows, ~44 MB, ch. 09's Part 3) and the `analyze()` pass over the
whole curve (O(n), the `std::sort` for the percentiles, O(n log n) —
the dominant term of the analytics, ch. 14.1). When you would change it:
when the *report* needs random access (a replay viewer, a walk-forward
split at session 200) — then a per-session file or an
append-only binary (not a CSV) is the structure, because the CSV's
cost profile (human-readable, one giant row stream) does not match the
access pattern (seek to session 200, read 50 sessions) (ch. 14.1's
"name the complexity of the structure you chose, and the cost of the
one you didn't").

## Q&A: Finance & economics

**Q: State the square-root impact law and what "under-costing" means for
a backtest.**
Market impact ≈ `k·σ·√(Q/V)`: the price move your order causes grows
with the *square root* of your size Q relative to the day's volume V
(scaled by the instrument's daily volatility σ, ch. 09's gap list).
"Under-costing" means the backtest's cost model has the spread and the
fee but *not* this term — so a strategy that trades size Q is backtested
as if its own orders moved the market by zero, which is true only in the
limit Q/V → 0 (ch. 09's gap 2). The consequence is asymmetric: it biases
*toward* the strategy (the backtest P&L is a *ceiling*, not a forecast),
and the bias grows with size — a strategy that is +2% at prototype size
can be negative at production size purely from impact (ch. 11.4's
fill-price realism; the gap list is the standing "what this number does
not include" disclosure).

**Q: Why √t scaling for the per-tick vol (`vol_t = dailyVol/√ticksPerDay`)?**
Diffusion: the variance of a Brownian motion over time T is
proportional to T, so the *standard deviation* over T is proportional to
√T (ch. 09's feed table: "correct per-tick scaling: √t diffusion").
Daily vol is the natural *input* (0.8%/day ≈ a liquid index — the
number everyone knows), and the per-tick vol is the daily vol divided by
√(ticks per day) so that the *sum of per-tick variances over the day*
reconstructs the daily variance (1.17M ticks… no: 4,680 ticks; 0.8%/√4680
per tick × √4680 ticks = 0.8%/day). Getting the scaling wrong (dividing
by ticks, not √ticks) makes the feed's daily vol 0.8%/√4680 ≈ 0.0037% —
a feed so quiet the strategy never sees a trend, and every backtest
number is measured against a *different market* than the one the config
says it is (ch. 09's trap 2's "verify the inputs before debugging the
machinery," at the level of the *definition* of the input).

**Q: "A strategy that is +40% on seed 42 and −30% on seed 43 is not a
strategy, it is a coin flip you got lucky once describing." What is the
statistical content of the sentence?**
The seeds are *independent draws* from the feed's price-process
distribution (ch. 09's seed box): each run is one sample path, and the
*reported number* (total return, Sharpe) is a random variable with a
sampling distribution over seeds. A strategy's "edge" is the *mean* of
that distribution; the *variance* over seeds is the estimation error.
The sentence says: if the spread of the sampling distribution (the
range across 5–10 seeds) is wider than the claimed edge, the claim is
within one standard error of zero — the +40% is a draw, not a
measurement (ch. 09's "a single-seed result is a point from the
distribution of results, not the distribution"). The walk-forward variant
(ch. 09) adds the *independence* condition: fit on 1–200, test on
201–250 — the held-out window is a different draw from the fitting
window, which is the same logic as a train/test split in any
estimation problem (ch. 10's "shape, not level," at the sample level).

**Q: What is adverse selection, and why does the gap list put
"order-flow interaction" first?**
Adverse selection: the orders that fill *fastest* are the ones where
the informed traders knew the price was about to move against the maker
(ch. 04's taker/maker box) — so a fill is *correlated with bad
news*, and the maker's expected P&L per fill is negative in the
informed-flow fraction. The gap list puts order-flow interaction first
because it is the *only* gap that changes the *sign* of a strategy's
edge, not just its magnitude (ch. 09's gap 1): impact (gap 2) and
spread dynamics (gap 3) are *cost terms* (the backtest is a ceiling,
but the strategy's sign is unchanged); order-flow interaction is a
*selection* — the backtest assumes "I get filled at the snapshot price
whenever I want," which is exactly the fill the informed flow
*refuses* (the queue moved, the level was lifted, the print that was
there when the signal fired is gone). A strategy whose edge depends on
getting the good fills (passive, ch. 04's maker economics) is
backtested against a fill model that is *wrong in the informative
direction* — which is why it is gap #1 (ch. 11.4's passive execution
is the production answer, with its own cost model).

## Try it yourself

1. **The reordering, as a diff.** In a scratch copy of
   `src/plt_paper.cpp`, move `bus.publish(s)` *before*
   `engine.onSnapshot(s)` (ch. 09's sequence step 2 before step 1) and
   run one session. Find the concrete difference in the log (a resting
   order that should have filled at tick T's move instead fills at T+1,
   or the strategy trades against a book that has not absorbed tick T).
   Then restore the order and show the diff is gone. This is ch. 09's
   "each ordering is a different (wrong) system" made into a
   before/after — write the one-paragraph explanation the guide's Part
   4.4 exercise asks for, *from the log*.
2. **The walk-forward.** Split the default 250-session run: fit (pick
   the fast/slow windows by total return) on sessions 1–200, then run
   the *chosen* windows on 201–250 with the same seed and report: the
   fit-window return, the held-out return, and the ratio. Do it for
   3–4 window pairs. The exercise's lesson (ch. 09's seed box, rung 2):
   the held-out number is the only one you are allowed to believe, and
   the fit/held-out gap *is* the overfitting measurement.
3. **The gap list, instrumented.** Add one line to the feed: a
   *discontinuity* (gap 4) — at the session boundary, offset the new
   session's open by a random ±0.5% jump (seeded, so it stays
   deterministic). Re-run the default backtest and report which numbers
   moved (the daily returns, the drawdown path, the trade-level
   distribution) and which did not (the per-tick arithmetic — fills
   still price at the passive level). This is ch. 09's "the feed never
   misbehaves; production feeds do, daily" made into a two-line change
   and a before/after table.

## Where to go next

Chapter 10 turns the recorded curves into the numbers you will actually
defend: returns, volatility, Sharpe, drawdown, VaR, and trade statistics.
