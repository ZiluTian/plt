# 10 — Performance analytics: the numbers, and how to read them

> *Stage 8. Files: `include/plt/analytics.hpp`, `src/plt_backtest.cpp`,
> `tests/test_analytics.cpp` (3 tests).*

## What this stage builds

`analyze(equity_curve, ticksPerDay, tradePnl) -> PerformanceStats`, where
the equity curve is the per-tick mark-to-market equity and `tradePnl` is
the list of per-closing-fill realized P&L (from the OMS's
`takeRealizedDelta()` plumbing, chapter 06).

The default 250-session run (seed 42) prints:

```
total return :    79.46 %     CAGR         :   80.30 %
ann. vol     :     3.20 %     Sharpe       :    18.46
Sortino      :    12.34       max drawdown :     4.08 %
trades       : 1122           win rate  20.1 %   profit factor  3.03
```

(Remember: this feed is *engineered* to have trend content. The numbers
are the price of a too-easy test — treat them as a plumbing validation,
ch. 09.)

## The definitions (code first, prose second)

Given per-tick returns `r_t = E_t/E_{t−1} − 1` and `T = ticksPerDay·252`
annualization (252 ≈ the trading days in a year):

```
totalReturn  = E_end/E_start − 1
CAGR (compound annual growth rate) = (E_end/E_start)^(252/days) − 1
annVol       = stdev(r) · √T                      (sample stdev, n−1)
Sharpe       = mean(r)/stdev(r) · √T              (risk-free rate = 0)
Sortino      = mean(r)/stdev(negative r only) · √T
maxDrawdown  = max_t (peak_{≤t} − E_t)/peak_{≤t}
VaR95 (tick) = −(5th percentile of r)             (positive = loss)
CVaR95       = mean loss conditional on r in the worst 5%
profitFactor = Σ positive trade P&L / |Σ negative trade P&L|
winRate      = (# winning trades)/(# trades)
```

### Knowledge box: Sharpe ratio — the number and the caveats

The Sharpe ratio is **risk-adjusted return**: return per unit of
*total* volatility, annualized. It is the single most quoted number in
the industry, and the most misused.

- **It is a property of the *returns series*, not the strategy.** Add
  *market beta* (a position's sensitivity to the overall market; 1.0 =
  moves in lockstep) and the Sharpe changes; the strategy's "quality" has
  not. (A real desk de-risks the curve against the *benchmark* — the
  index the strategy is judged against, e.g. the S&P 500 — *before*
  quoting Sharpe; this platform's single synthetic asset has no
  benchmark, so the reported Sharpe is total, not excess.)
- **It is sample-dependent and skewed by outliers.** A single huge
  positive tick inflates it more than many small negative ones deflate it
  (mean is up, stdev is up, but the ratio's sensitivity to the mean is
  linear and to the stdev is square-root). Small samples (fewer than
  ~100 effective observations) make Sharpe nearly meaningless; the
  per-tick returns here are autocorrelated (positions persist across
  ticks), so the *effective* sample is far smaller than 1.17M ticks. The
  correct annualization for a held position is on *daily* (or
  trade-level) returns — the per-tick Sharpe printed here is deliberately
  conservative in its denominator and aggressive in nothing, and you
  should know that.
- **The decision rule of practice**: for a liquid, low-turnover strategy,
  a *realistic* annualized Sharpe is 1–3; above 5 on out-of-sample data
  you should assume a bug, a data leak, or a sample that will not
  repeat. (The 18.46 above is the too-easy-feed signature, ch. 09.)

### Knowledge box: drawdown — the number that keeps you solvent

Max drawdown is the worst peak-to-trough equity decline. It answers the
question a CIO actually asks: **"if I allocated $10M at the peak, how
much of it can I lose on paper before the recovery?"** Three related
facts:

- Drawdown is *path-dependent and non-stationary*: the same returns in a
  different order give a different drawdown. (A −50% then +100% and a
  +100% then −50% have the same end equity and the same volatility; their
  drawdowns differ wildly.)
- **Recovery is asymmetric**: −50% requires +100% to recover; −70%
  requires +300%. This is why a strategy with a 70% historical drawdown
  is usually dead on arrival at institutional size — not because it loses
  money on average, but because the *time in the hole* and the
  counterparty/funding risk during the hole are fatal.
- The platform's daily-loss kill switch (ch. 07) is a *voluntary*
  bound on the drawdown path: it does not remove the risk, it removes the
  tail of "we kept adding while bleeding".

### Knowledge box: VaR and CVaR — the loss you should budget for

- **Historical VaR(95)**: the loss at the 5th percentile of the observed
  return distribution. "At 95% confidence, a tick will not lose more than
  X." It is *descriptive* (it assumes the future looks like the past) and
  *thin* (it says nothing about what happens *past* the 5th percentile).
- **CVaR (Expected Shortfall)**: the *average* loss in the worst 5%. It
  is the coherent fix — VaR can say "a 1% move is not in the worst 5%,
  and a 100% move is" with the same confidence, but CVaR orders them
  correctly. If you only budget one number, budget CVaR.
- The tick-level VaR here is dominated by the spread mark (ch. 06's
  caveat): on a real curve you would report *daily* VaR, because a
  strategy's risk is measured at the horizon it can actually act on
  (cancel, hedge, flatten).

### Knowledge box: trade-level statistics — the honest ones

- **Win rate** is nearly useless alone: a 40% win rate with a 3:1
  payoff is excellent; a 90% win rate with a 0.1:1 payoff is a
  slow-motion blowup. Always pair it with **profit factor** (gross
  wins / gross losses) and the **median win / median loss** (the
  *average* is outlier-driven; the median is not).
- **Profit factor < 1.0 after costs = the strategy loses money.** It is
  the single most diagnostic number in the report and the one most
  often omitted from backtest screenshots. (Ours: 3.03 — and remember
  the costs in that number are the *under*-modeled ones, ch. 09.)
- The number of trades tells you whether the statistics are *statistics*:
  1,122 trades is a distribution; 12 trades is an anecdote.

## What the tests pin down

- `stats_on_deterministic_equity_curve`: a hand-computable 2-session curve
  (100 ticks of +0.1%, then 100 ticks of −0.2%) — total return and max
  drawdown asserted against the closed-form values to 0.01pp (percentage
  points); VaR(95)
  asserted to be the day-2 tick's loss. This is the "the formula is
  actually what you think it is" test.
- `trade_level_stats`: a 4-trade P&L vector (`+100, −50, +200, −100`)
  pins win rate 50%, profit factor 2.0, median win/loss.
- `empty_and_tiny_curves_are_safe`: no division-by-zero on 0–1 point
  curves (the production failure mode of an analytics function is a
  crash in the report generator at 4 a.m.).

## The trap we hit (stage 8)

The very first backtest run of the whole project printed a "Sharpe" so
impossible it looked like the equity curve had gone negative — the real
story (ch. 09's trap 2) was a shifted `printf` column in the parameter
sweep, compounded by an over-specified volatility input. The durable
fix was procedural, not syntactic: **any table of numbers that drives a
decision gets a one-line sanity check before anyone reads it** — here,
"position range is [0, 200] and equity never went below $79k, therefore
no 70% drawdown is possible on a 0.8%-vol feed; anything else is a
misprint." The analytics code itself survived review clean; the *report*
did not.

## Where to go next

Chapter 11: everything this prototype deliberately leaves out — and the
order in which a real team would add it.
