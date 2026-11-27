# 09 — Backtesting and data: one driver, two tick sources

> *Stage 7. Files: `include/plt/synthetic_feed.hpp`, `include/plt/backtest.hpp`,
> `src/plt_paper.cpp`, `tests/test_feed.cpp` (2 tests).*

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

## Where to go next

Chapter 10 turns the recorded curves into the numbers you will actually
defend: returns, volatility, Sharpe, drawdown, VaR, and trade statistics.
