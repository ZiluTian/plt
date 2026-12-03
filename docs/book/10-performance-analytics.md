# 10 — Performance analytics: the numbers, and how to read them

> *Stage 8. Files: `include/plt/analytics.hpp`, `src/plt_backtest.cpp`,
> `tests/test_analytics.cpp` (3 tests).*

**Learning goals.** By the end of this chapter you should be able to:

- state the definitions of total return, CAGR, annualized vol, Sharpe,
  Sortino, max drawdown, VaR95, CVaR95, profit factor, and win rate —
  in the per-tick returns `r_t` and the annualization `√T`;
- state the three Sharpe caveats (property of the returns series, not
  the strategy; sample-dependent and outlier-skewed; the 1–3 /
  above-5 decision rule);
- explain why max drawdown is "the number that keeps you solvent" and
  the −50%→+100% recovery asymmetry;
- state the difference between VaR and CVaR, and which one to budget;
- state the trade-statistic pairing rule (win rate is useless alone;
  pair with profit factor and median win/loss) and the "12 trades is an
  anecdote" rule.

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

## Q&A: C++

**Q: `analyze` takes `const std::vector<Cents>&` and works in `double`.
Where is the boundary, and why is it safe here?**
The boundary is the single conversion `cents(equity[i])` (ch. 02's
`Cents`→dollars double, the inverse of `dollars()`) — applied *once per
element, on the way out* into the statistics. Safe because the
statistics are a *measurement of the curve*, not a *state the platform
uses to decide anything* (ch. 08's indicator-hygiene rule, applied
downstream): the `double` never re-enters cash, position, or the
equity curve — it only produces the printed numbers. The `Cents`
*inputs* stay exact through the whole function (the `tradePnl` loop even
keeps the win/loss sums in `double` only after summing exact cents —
the accumulation error, if any, is in the *displayed average*, not in
the *counted P&L*). The same rule as ch. 08, one level down: widen as
late as possible, narrow as early as possible — and here "narrow" is the
whole function, because the output is a report, not a state.

**Q: Why two passes over `r` (mean, then variance) rather than one
pass (Welford's online algorithm)?**
Two passes is O(n) time and O(n) space (the `r` vector) — at 1.17M
elements that is ~9 MB of doubles and a couple of seconds, which is
*nothing* against the CSV write and the `std::sort` that dominates the
function (ch. 14.1: the `std::sort` is the O(n log n) term; the two
passes are not where the cost lives). Welford would save the `r` vector
and one pass, at the cost of a running-division that is *harder to
verify by hand* (the test `stats_on_deterministic_equity_curve` asserts
closed-form values — a two-pass computation is the one a reader can
re-derive line by line, ch. 10's "code first, prose second"). The
decision rule (ch. 14.1's "name the complexity of the structure you
chose, and the cost of the one you didn't"): at prototype scale,
*verifiability* beats *optimality*; Welford is the production answer
when the curve is streaming (ch. 11.5's persistence) and the two-pass
version is the one that survives the "show me the math" review.

**Q: The percentile is an order statistic (`sorted[k−1]`), not an
interpolated quantile. What does that buy, and what does it cost?**
It buys *exactness against the test*: `stats_on_deterministic_equity_curve`
asserts "VaR95 is the day-2 tick's loss" — a statement that is true
*iff* the percentile is the k-th-smallest observed return, and the
order statistic is the only definition the test can pin without
specifying an interpolation rule (ch. 10's "the formula is actually what
you think it is" test). It costs the *convention*: a linearly
interpolated quantile (numpy's default, `R`'s type 7) would give a
slightly different number on the same data, and the two are *both
correct* — they answer "what is the 5th percentile of the *sample*"
differently (a point in the data vs. a point on the fitted CDF). The
honest disclosure (ch. 10's VaR box, "it is descriptive"): historical
VaR is a *sample* statement, and the sample statement has a
convention; the order statistic is the convention this code names, and
the test pins that convention (ch. 14.1: name the convention you made).

**Q: Why a `999.0` sentinel for "no losing trades" instead of `inf` or
`0.0`?**
`inf` is the *mathematically* right answer (gross wins / 0) but it
poisons every downstream format (`printf("%f", inf)` is locale-defined,
`std::to_string(inf)` is "inf", a CSV consumer chokes) — and the
*semantic* point of the field is "this number is not comparable to a
normal profit factor," which `999.0` conveys to a human reading the
report ("obviously not a real ratio") while staying a *finite double*
every formatter handles (ch. 09's trap 2: "sweep output is data, and
data you will act on must be sanity-checked" — a `999` in a column of
`3.0`s is *visibly* a sentinel; an `inf` or `nan` can silently sort to
the top of a table and get *acted on*). `0.0` would be the wrong
direction (it reads as "no edge"; the truth is "no losses *in the
sample*," which is the *best* possible loss profile, ch. 10's trade
stats). The general rule: sentinels for *displayed* statistics must be
finite and *distant* from the plausible range — the sentinel's job is to
be *noticed*, not to be *correct* (ch. 14.1's "name the convention").

## Q&A: Finance & economics

**Q: Why does a −50% drawdown require a +100% recovery, and what is the
decision it drives?**
The asymmetry is arithmetic: 0.5 × 2.0 = 1.0 — you must *double* to
replace half (ch. 10's drawdown box: −70% needs +300%). The decision it
drives is *allocation*, not *selection*: a strategy with a 70%
historical drawdown is "usually dead on arrival at institutional size"
(ch. 10) not because its expected return is negative, but because the
*time in the hole* (the months of equity recovery during which the firm
is not earning, is being questioned, and is exposed to funding and
counterparty risk, ch. 10's "time in the hole") makes the *risk of
being de-allocated* a larger expected cost than the strategy's edge.
The CIO's question ("if I allocated $10M at the peak, how much can I
lose on paper before the recovery?") is the question the number
*answers* (ch. 10's drawdown box) — and the daily-loss kill switch
(ch. 07) is the *voluntary* bound on the drawdown *path* that keeps the
answer within the allocatable range (ch. 10's box: "it does not remove
the risk, it removes the tail of 'we kept adding while bleeding'").

**Q: VaR says "a 1% move is not in the worst 5%, and a 100% move is,"
with the same confidence. What is wrong with that, and how does CVaR
fix it?**
VaR is a *threshold* (the 5th percentile), not a *statement about the
tail beyond it*: two distributions with the same 5th percentile but
different tails (one fat-tailed, one thin) have the *same* VaR — the
number is *indifferent* to the difference that matters most (the size
of the loss *past* the threshold, ch. 10's VaR box). CVaR (Expected
Shortfall) is the *average* of the losses in the worst 5% — it is a
functional of the *tail*, so a fatter tail gives a higher CVaR, and CVaR
*orders* the two distributions correctly (ch. 10's "coherent fix").
The decision rule: "if you only budget one number, budget CVaR" (ch.
10) — because the budget is for the *expected* loss in the bad case,
not for the *threshold* of the bad case; VaR answers "how bad is
'bad'?" and CVaR answers "how bad is it *when it is bad*?" (the number
you actually write in the risk budget).

**Q: "Profit factor < 1.0 after costs = the strategy loses money" — why
is this the most diagnostic number, and why is it omitted from
screenshots?**
It is the *only* number in the report that is a *ratio of the strategy's
own P&L to itself* — gross wins / gross losses — so it is independent
of the sample's scale (a $1M strategy and a $10k strategy with the same
per-trade economics have the same profit factor), and it is *after
costs* (the denominator includes the fees and the spread the platform
priced in, ch. 09's "the costs in that number are the *under*-modeled
ones" — the profit factor is a *ceiling*, and < 1.0 means the ceiling is
negative, ch. 10's trade-stats box). It is omitted from screenshots
because it is the number that *cannot be dressed up*: a Sharpe can be
annualized, a return can be selected for a lucky window, a drawdown can
be cut off at a convenient end-date (ch. 09's seed discipline is the
defense), but the profit factor is *the trade distribution itself* —
"3.03" means "for every dollar lost on a closed trade, three were
won," and no formatting hides that (ch. 10: "the one most often omitted
from backtest screenshots" — omitted *because* it is the one that
cannot be improved by presentation).

**Q: "1,122 trades is a distribution; 12 trades is an anecdote." State
the statistical content, and the practical threshold.**
A *distribution* is a statement about the *shape* of the trade-level
P&L (win rate, payoff ratio, profit factor, the median win/loss — ch.
10's trade-stats box), and the shape is only *identifiable* when the
sample is large enough that the *estimation error* of the shape is
smaller than the *feature* you are claiming (ch. 09's seed box: the
range across seeds is the estimation error, at the sample level; here it
is the error at the *trade* level). 12 trades: the profit factor's
standard error is of the same order as its value (the ratio of two
small sums — ch. 10's "the average is outlier-driven"; one 10σ trade
moves the profit factor by more than the other eleven *in total*), so
the "3.0" you read is "1.0 to 9.0, honestly" — an *anecdote* (a
statement about *these* twelve trades, not about the *strategy's* trade
distribution). The practical threshold (ch. 10's box, and ch. 14.3's
edge-case discipline): *enough* trades that the *median* (not the
mean) of the wins and losses is stable across a *second* sample (a
different seed, ch. 09's discipline) — the median is the
outlier-resistant statistic that makes "12 trades" a number you can
*report* and "1,122 trades" a number you can *believe* (ch. 10's
"pair it with profit factor and the median win/loss — the average is
outlier-driven; the median is not").

## Try it yourself

1. **The closed-form check, extended.** The existing test pins a
   2-session curve by hand (ch. 10's `stats_on_deterministic_equity_curve`).
   Add a *third* hand-computable curve: a flat equity (constant) —
   assert total return 0, Sharpe 0 (the `sd > 0` guard, ch. 10's code),
   max drawdown 0, VaR 0, CVaR 0, profit factor 0 (no trades), *and* no
   crash (the `empty_and_tiny_curves_are_safe` guard, ch. 10's test).
   This pins the *degenerate* inputs the production report generator
   must survive at 4 a.m. (ch. 10's trap: "the production failure mode
   of an analytics function is a crash in the report generator").
2. **The trade-level distribution, printed.** Add a `--trades` flag to
   `plt_backtest` that prints, for the default run: the median win, the
   median loss, the *largest* win, the *largest* loss, and the fraction
   of total profit contributed by the top-10 trades (the "one 20σ day"
   test, ch. 10's Sharpe box: "a Sharpe of 3 driven by one 20σ day is a
   different strategy"). Report the numbers for seed 42, and state
   which part of the "shape, not level" diagnostic (ch. 08/10) they
   confirm or contradict.
3. **The daily-horizon Sharpe.** The per-tick Sharpe annualizes by
   √(4680·252) on *autocorrelated* per-tick returns (ch. 10's Sharpe
   box: "the per-tick Sharpe printed here is deliberately conservative
   in its denominator and aggressive in nothing"). Implement the
   *daily* variant: resample the equity curve to one mark per session
   (the driver already records per-tick; take every 4680th), and
   compute the Sharpe on the *daily* returns (∴ √252 annualization).
   Report both numbers for seed 42 and state: which is the *honest*
   one for a strategy that holds positions across ticks (ch. 10's
   box: "the correct annualization for a held position is on *daily*
   (or trade-level) returns"), and why the two differ by more than the
   √(4680) factor alone would predict (the autocorrelation, ch. 10's
   "the per-tick returns here are autocorrelated (positions persist
   across ticks)").

## Where to go next

Chapter 11: everything this prototype deliberately leaves out — and the
order in which a real team would add it.
