# 06 — Portfolio accounting: positions, average cost, and P&L

> *Stage 4 (part 2). Files: `include/plt/portfolio.hpp`,
> `tests/test_portfolio.cpp` (3 tests).*

**Learning goals.** By the end of this chapter you should be able to:

- state the four portfolio invariants and the cash-conservation identity
  (`cash_end = cash_start − fees − Σ(Δqty·price)`);
- walk the four `applyFill` cases (open / add / reduce / flip) and say
  what happens to `avgCost` in each;
- explain why realized P&L is locked in on close, not on mark, and what
  that means for a position that is up 10% and untouched;
- state the difference between average-cost, FIFO, and specific
  identification, and why average cost's O(1) state is a reconciliation
  superpower;
- name what the platform does *not* model (margin, borrow, liquidation)
  and the stance it takes ("long/flat by default, shorts allowed, margin
  unmodeled").

## What this stage builds

The **portfolio**: cash, per-symbol positions, average cost basis,
realized P&L, and mark-to-market equity. Everything is integer cents;
`applyFill()` is the only mutator.

```cpp
struct Position {
  Shares qty = 0;      // signed: negative = short
  Cents  avgCost = 0;  // average cost basis of the current position
  Cents  realized = 0; // cumulative realized P&L on this symbol
};
```

The per-fill logic, in full (it is 20 lines — read it once slowly):

```cpp
Cents applyFill(sym, side, qty, price, fee) {
  auto& p = pos_[sym];
  const Cents realBefore = p.realized;
  const Shares d = (side == BUY) ? qty : -qty;
  cash_ -= fee;
  cash_ -= d * price;                    // buy spends; sale adds (shorts included)
  if (p.qty == 0) {                      // open
    p.qty = d;  p.avgCost = price;
  } else if ((p.qty > 0) == (d > 0)) {   // add to position
    p.avgCost = (p.avgCost*p.qty + price*d) / (p.qty + d);
    p.qty += d;
  } else {                               // reduce or flip: realize on closed shares
    const Shares closed = min(|p.qty|, |d|);
    p.realized += (p.qty > 0) ? closed * (price - p.avgCost)
                              : closed * (p.avgCost - price);
    p.qty += d;
    if (p.qty == 0) p.avgCost = 0;
    else if ((p.qty > 0) == (d > 0)) p.avgCost = price;  // flipped: fresh basis
  }
  return p.realized - realBefore;        // the realized delta of this leg
}
```

The function returns the **realized delta of the leg** — the OMS sums the
legs of a fill (aggressor + own-counterparty, if any) and the backtester
uses the total for trade-level statistics. This "accounting returns a
delta, not a snapshot" design is what makes per-fill trade P&L possible
without diffing global state.

## The invariants (what the tests assert)

1. **Cash conservation.** `cash_end = cash_start − fees − Σ(delta·price)`.
   The round-trip test computes both sides of this identity by hand:
   buy 100@100.00, buy 100@110.00 (avg 105.00), sell 100@110.00 → realized
   `100·(110.00−105.00)`, position 100 @ 105.00, and the equity identity
   `equity = cash + Σ qty·mark`.
2. **Realized P&L is locked in on close, not on mark.** The mark moves
   *unrealized* P&L (`equity()`); only a fill moves *realized*. A position
   that is up 10% and untouched has `realized == 0` and a positive
   `totalUnrealized()`.
3. **Flips realize exactly the closed quantity, at the right sign.**
   Long 100 @ 105.00, sell 300 @ 100.00 → the 100 long shares realize
   `100·(100.00−105.00)`, the position is −200 with a *fresh* basis of
   100.00. Buying back 200 @ 90.00 realizes `200·(100.00−90.00)` — short
   P&L is `basis − exit`, the mirror of long's `exit − basis`. The
   `flip_long_to_short_realizes_pnl` test asserts the final cash by the
   conservation identity *and* the equity identity:
   `equity = initial + realized − fees` (flat position).
4. **Symbols are independent.** No cross-contamination of cost basis or
   realized P&L between symbols (the multi-symbol test).

### Knowledge box: average-cost accounting vs. FIFO/LIFO

Average cost (what this implements) is the *tax* convention in many
jurisdictions and the simplest basis that keeps the per-position state
at O(1). Alternatives:

- **FIFO** (first in, first out): the *closed* shares are the oldest.
  Matches how many clearing houses actually settle; needed for
  exact tax lots in the US.
- **Specific identification**: you choose which lot a sale hits —
  maximum flexibility, maximum audit burden.

For P&L *measurement* (not tax), all three give the same *total* realized
P&L over a closed sequence of trades; they differ only in *when* P&L
lands in "realized" vs "unrealized" while lots are still open. Average
cost also has a property the others lack: `avgCost` of a position is a
function of the position's history *only*, so the state is fully
reconstructable from fills — a reconciliation superpower.

### Knowledge box: shorts, margin, and why cash can be "more than cash"

A short sale receives cash (you sold shares you don't own, but the
clearing system delivers the proceeds). This platform allows that:
`cash_ -= d*price` with `d<0` *adds* cash. What it does **not** model:

- **Margin**: the requirement that you post collateral for a short (or
  for a long bought with borrowed money). A real firm's position limit
  is usually a *margin* limit, not a cash limit.
- **Borrow constraints**: you can only short what is borrowable, at a
  fee (the *borrow rate*), which is itself a live market.
- **Liquidation**: if equity falls below the maintenance margin, the
  broker sells you out. The risk kill switch (chapter 07) is a
  *voluntary* early version of this.

The platform's stance, stated plainly: **long/flat by default, shorts
allowed, margin unmodeled.** The accounting handles shorts correctly; the
*funding* of shorts is out of scope.

### Knowledge box: mark-to-market and the equity curve

`equity() = cash + Σ qty·last`. The "last" is the feed's last trade,
refreshed every tick by the driver. Two honest caveats:

- Marking at *last* rather than *mid* means the equity curve inherits
  the spread: it wiggles by ~half-spread even when "nothing happened".
  For long horizons this is negligible; for a tick-level VaR it is not —
  which is exactly why chapter 10 reports VaR *per tick* and says so.
- The equity curve is **marked at the platform's own decision frequency**
  (every tick here). A position that jumps at a print you never saw is
  still marked at the next print. Fine at 5-second ticks on a synthetic
  feed; a live system marks continuously and *also* monitors for stale
  marks (a feed that stops updating must not let "last" go stale into
  false comfort — chapter 03's stale-flag box).

## The trap we hit (stage 4)

The first draft computed a fill's realized P&L as "the difference of
`totalRealized()` before and after `applyFill`" — but the *capture*
subscribed to `Fill` ran **after** the OMS had already applied the fill,
so "before" and "after" were the same number and every trade's P&L was
zero. The fix: `applyFill` *returns* its realized delta, the OMS sums
the legs, and later subscribers pull the sum via `OMS::takeRealizedDelta()`
(a take-and-reset accessor, so the delta belongs to exactly one fill
event). General lesson: **when a computation must observe a state change
that another handler performs, the performing handler must hand the
result forward — never make the observer diff global state across a
synchronous event boundary.**

## Q&A: C++

**Q: Why does `applyFill` *return* the realized delta instead of letting
the observer diff `totalRealized()` before and after?**
Because the observer runs on the *other side of a synchronous boundary*.
Handlers run to completion inside `publish()` (ch. 03), and the OMS's
`Fill` handler — which applies the fill — runs *before* any later
subscriber sees the same event (registration order, ch. 05). By the time
the delta-capture handler runs, "before" and "after" are the same
number, and every trade's P&L is zero (this chapter's trap, first
draft). The design: `applyFill` returns its leg's realized delta, the
OMS *sums* the legs of a self-trade and accumulates them in
`realizedDelta_`, and later subscribers pull the sum through
`takeRealizedDelta()` — a take-and-reset accessor, so the delta belongs
to *exactly one* fill event (a second call returns 0). General rule (ch.
06's trap, stated generally): when a computation must observe a state
change that another handler performs, the performing handler hands the
result forward; the observer never diffs global state across a
synchronous event boundary.

**Q: The re-average `(avgCost·qty + price·d) / (qty + d)` is an integer
division that truncates. Where does the error go, and what is the
alternative?**
The error is *bounded under one cent per add*: the true average is the
rational `(avg·qty + price·d)/(qty+d)`, the stored value is its
truncation toward zero, and the next re-average carries the residual in
the numerator. It never compounds into more than one cent of bias per
position, because each add recomputes from `avg·qty` — which *is* the
rounded state — and the rounding is re-truncated each time, so the
accumulated error stays O(1) in the number of adds, not O(n²) (ch. 02's
range argument, at the cent level). The alternative: store the *total
cost* (`totalCost = avgCost·qty`) and derive the average as
`totalCost / qty` only when it is read. Then the add is a plain
addition (no division, no truncation at all) and the division happens
once, at read time, where the error is a *display* artifact. The book
pays one division per add for the simpler state — the trade is visible
in `applyFill`, and ch. 14.1's `applyFill` question lists "store the
total cost and derive the average" as the follow-up answer.

**Q: `pos_[sym]` default-constructs a position on the first fill. What
decision is that hiding, and what does it cost?**
It hides the *open* decision: the map grows lazily, on first contact,
with a default state of "flat" (`qty = 0, avgCost = 0`). `applyFill`
then needs no `find`/`insert` pair and no "does this symbol exist?"
branch — the open case is simply "the default state plus one fill."
The cost: a heap allocation per symbol, once, at first fill (cold,
wiring-level, not hot-path — ch. 04's discipline: allocation at wiring,
not per event). It also means `position()`/`avgCost()` for a symbol that
never traded report the default flat state instead of "no such symbol" —
the API has no way to distinguish *never traded* from *flat*. At
prototype scale that is a feature (the caller rarely needs the
distinction); in production it is a gap (a reconciliation report wants
"symbol absent" to be *visible* — the registry of what the platform
models, ch. 13.5).

**Q: Why are shorts negative `qty` instead of a separate `isShort` flag
and a magnitude?**
Because the *cash* update is sign-correct for free: `cash_ -= d*price`
with `d` signed *adds* cash on a short open (the proceeds, ch. 06's
knowledge box) and *spends* it on a short cover, with no branch on
direction. The flip case is where the sign logic concentrates:
`closed = min(|p.qty|, |d|)` counts the closed shares, the *direction*
of the realized term is `(p.qty > 0)` (long: `exit − basis`; short:
`basis − exit`), and the surviving leg's fresh basis is the fill price
regardless of sign. A flag+magnitude pair would duplicate all of that in
two representations and make `p.qty += d` illegal (you would branch on
the flag before every update). Signed `Shares` keeps the invariant that
*position change is always `d`* — the same `d` the matching engine and
the OMS use (ch. 04: "a fill moves both parties"), so the portfolio
cannot drift from the book by a sign.

## Q&A: Finance & economics

**Q: Average cost, FIFO, and specific identification give the same
*total* realized P&L over a closed sequence. Where do they actually
differ?**
They differ in *when* P&L moves from unrealized to realized *while lots
are still open* — and that timing is money in tax jurisdictions: in the
US, holding a lot past a year changes its rate (short-term vs.
long-term capital gains), so a sell under FIFO vs. specific
identification can owe different tax on the *same* economic outcome
(ch. 06's knowledge box: "needed for exact tax lots in the US"). For P&L
*measurement* the totals agree once the position is flat, which is why
the platform can use the cheapest basis without biasing the numbers it
reports. Average cost has one property the others lack, which is why it
is the platform's choice and not a tax choice: `avgCost` is a function
of the position's fill history *only* (ch. 06's knowledge box) — O(1)
state, fully reconstructable from the fill log. That is the
reconciliation superpower (ch. 11.7): replay the venue's fills through
`applyFill` and the resulting state must equal the live state, bit for
bit; FIFO would need the *lot queue* to be reconstructed too, and a
dropped fill would corrupt the queue, not just the numbers.

**Q: A short sale receives cash you do not "really" have. Walk the
mechanics, and why the platform's `cash_` is more than cash.**
You sell a share you do not own: the clearing system *lends* you the
share (from an inventory or a broker's pool), you sell it, and the
*proceeds* are delivered to your account — but the proceeds are
*encumbered*: they exist to (a) cover the share if the price falls, and
(b) pay the *borrow rate* (a live market in itself, ch. 06's knowledge
box). So the account's cash balance exceeds the cash the firm is free to
spend; the real constraint is the *margin* requirement (post collateral
for the short), not the cash line. The platform's `cash_ -= d*price`
(with `d < 0`) books the full proceeds and stops there — margin, borrow,
and liquidation are out of scope (ch. 06's stance: "long/flat by
default, shorts allowed, margin unmodeled"). What *substitutes* for the
margin check is the risk limit on *notional and position size* (ch. 07):
the gate bounds how far short you can go, which is the *safety* role
margin plays, without the *funding* model margin describes.

**Q: Marking at *last* instead of *mid* makes the equity curve wiggle by
~half-spread. Why is that negligible for CAGR and not for tick-level
VaR?**
The wiggle is a *deterministic* artifact of the mark: each print
re-marks the position at the trade side of the spread rather than the
mid, so `equity()` oscillates by up to ~half-spread with no economic
event. Over a long horizon the oscillation *averages out* (it is not a
drift; it is a mark-side echo of the spread), so CAGR and return
(ch. 10) are unaffected at the precision the platform claims. At the
*tick* level it is variance: a tick-level VaR (ch. 10 reports VaR per
tick and says so) measures the distribution of one-tick equity changes,
and the half-spread wiggle is *inside* that distribution — it inflates
VaR by a mark artifact with no risk content. The second caveat is
*staleness*: a feed that stops updating makes "last" a lie (ch. 03's
stale-flag box) — the equity curve then *looks* stable while the
position has actually moved, which is false comfort, not a number.

## Try it yourself

1. **The total-cost variant.** In a copy of
   `include/plt/portfolio.hpp`, replace `avgCost` with `totalCost`
   (integer cents, signed, = average × quantity) and rewrite
   `applyFill` to update it (the add becomes a plain addition; the
   realized term on a close uses `totalCost / p.qty` as the basis; a
   flip sets `totalCost = price·qty` for the surviving leg). Re-run the
   three tests in `tests/test_portfolio.cpp` — they must pass
   *unchanged* (the tests assert averages, so add a `avgCost()` that
   derives `totalCost / qty`). Then answer in a comment: which
   truncation error did this remove (the per-add re-average, Q2), and
   where did the division move to (read time / close time — a *display*
   and a *realization* artifact, no longer a state artifact).
2. **The delta-capture test.** Wire a minimal harness like
   `src/plt_backtest.cpp`: matching engine + OMS + portfolio + risk, one
   instrument, two market orders that cross (one fill). Subscribe a
   handler to `Fill` *after* the OMS is constructed (registration
   order, ch. 05) that calls `oms.takeRealizedDelta()`. Assert: (a) the
   sum of the deltas over the session equals `pf.totalRealized()`; (b)
   a second call to `takeRealizedDelta()` immediately after the first
   returns 0 (take-and-reset, Q1); (c) the delta of the fill whose
   counter-order is *ours* is the *sum of both legs* (the OMS sums the
   self-trade's legs before anyone takes the delta, ch. 05's
   `counterOrderId` path).
3. **The flip, by hand.** In `tests/test_portfolio.cpp` style, a
   portfolio starting at `dollars(100000)`, fees 0: BUY 100 @ 10000c,
   SELL 300 @ 9500c, BUY 200 @ 10500c. Work it by hand first: leg 2
   realizes `100·(9500−10000) = −50000`, leg 3 realizes
   `200·(9500−10500) = −200000`, total realized `−250000`; final
   position 0, final cash `10000000 − 250000 = 9750000`. Write the test
   asserting all four (per-leg realized is not directly exposed — assert
   the running `realizedPnl` after leg 2 *and* after leg 3), and add the
   equity identity for the flat end state: `equity == initial + realized
   − fees` (invariant 3, ch. 06).

## Where to go next

Chapter 07 puts a gun to the portfolio's head: the risk manager, which
reads these same numbers to enforce limits and pull the kill switch.
