# 06 — Portfolio accounting: positions, average cost, and P&L

> *Stage 4 (part 2). Files: `include/plt/portfolio.hpp`,
> `tests/test_portfolio.cpp` (3 tests).*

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

## Where to go next

Chapter 07 puts a gun to the portfolio's head: the risk manager, which
reads these same numbers to enforce limits and pull the kill switch.
