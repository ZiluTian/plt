# 07 — Risk management: limits and the kill switch

> *Stage 5. Files: `include/plt/risk_manager.hpp`, `tests/test_risk.cpp`
> (3 tests).*

## What this stage builds

A **RiskManager** with two faces:

- **Pre-trade (synchronous, in the order path):** `check(order) -> bool`
  plus a reason. Three gates: position limit, order-notional limit, and
  the halted flag. Called by the OMS *before* the order touches the
  engine.
- **Post-trade (every snapshot, after fills are applied):** daily-loss
  limit on mark-to-market equity. Breach publishes `TradingHalted`; the
  strategy flattens (chapter 08). A new session lifts the halt and
  publishes `TradingResumed`.

```cpp
struct Limits {
  Shares maxPositionPerSymbol = 10000; // cap on |position|
  Cents  maxOrderNotional     = 0;     // 0 = no limit
  Cents  maxDailyLoss         = 0;     // 0 = no limit; on MTM equity
};
```

The pre-trade checks:

```cpp
bool check(const Order& o, std::string& reason) const {
  if (halted_)          { reason = "trading halted by risk"; return false; }
  if (unknown symbol)   { reason = "unknown symbol";         return false; }
  if (o.qty <= 0)       { reason = "non-positive quantity";  return false; }
  const Shares next = (o.side == BUY) ? cur + o.qty : cur - o.qty;
  if (|next| > maxPositionPerSymbol)  -> "position limit would be breached"
  if (notional(order) > maxOrderNotional) -> "order notional exceeds limit"
  // notional = qty × price: the order's dollar size
  // market orders are sized at the last traded price (best available)
}
```

### Knowledge box: the taxonomy of risk limits

Every serious desk runs a matrix of limits, each with an *action*
(reject, flatten, halt, alert). In order of "blast radius":

| Level | Limit | Typical action | Here? |
|---|---|---|---|
| **Order** | max size, max notional, price collar (e.g. within ±2% of last) | reject order | ✓ (notional; size via position) |
| **Position** | max per symbol, per sector, net vs. gross | reject order | ✓ |
| **Portfolio** | max gross exposure, max gross delta (for derivatives desks; *delta*: a derivative's value sensitivity per $1 move in the underlying) | reject / flatten | partially (gross = position here) |
| **Daily P&L** | max loss since day open (on *mark-to-market* equity, incl. unrealized) | halt new orders, flatten | ✓ |
| **Firm** | VaR budget, stress-test loss, counterparty credit line | escalate to humans | ✗ (design note, ch. 11) |

Notes on the two that matter most:

- **The daily loss limit must be computed on MTM equity, not realized
  P&L.** A strategy can be down $50k on paper without a single losing
  fill (it bought at the top of a crash and the fills are still "open").
  Realized-only limits are the classic way to discover that the limit
  means something different from what you thought. `risk.onSnapshot(s,
  equity)` receives the *marked* equity for this reason.
- **A collar (price band) check is the cheapest protection against the
  most catastrophic failure: the fat finger.** "This order's price is
  4% away from last → reject" stops the 10×-size-and-10%-off-price
  accident that blows up a portfolio in one print. The notional check
  covers the size axis; a collar would cover the price axis. Deliberately
  left as an exercise — and named in chapter 11's production list.

### Knowledge box: why risk is a separate component (and a separate *team*)

In a real firm, the risk function reports to a different line of
authority than the trading desk. The reasons are institutional, not
technical: the person choosing the strategy is the person most likely to
argue the limit is wrong *in the moment*. Code structure mirrors the
org chart here on purpose: `RiskManager` has no reference to the
strategy, knows nothing about why an order exists, and can be re-tested
against any future strategy. If your risk check lives inside your
strategy, you do not have risk management; you have a preference.

### Knowledge box: the kill switch and what "flatten" means

`TradingHalted` does two things, split by component:

- **Risk** (publisher): sets `halted_`; every subsequent pre-trade check
  fails. This is the *hard* stop — even a hand-entered order would die
  here.
- **Strategy** (subscriber): cancels open orders and sends a market order
  to the target of zero ("flatten"). Flattening is *execution*, so it
  belongs to the strategy (it knows what "flat" means for its positions);
  halting is *policy*, so it belongs to risk.

The split matters: in a real incident the strategy can be dead,
buggy, or mid-rewrite — the *halt* must not depend on the strategy
working. (The strategy's flatten, on the other hand, *can* be replaced by
a manual "flatten all" button in the OMS; chapter 11.)

## The invariants (what the tests assert)

- `position_limit`: reaching *exactly* the limit passes; one share over
  fails — on both long and short sides (|position| is the metric).
- `notional_limit_includes_market_orders`: market orders are checked at
  the **last traded price** (the best available without peeking at the
  book); limit orders at their limit.
- `daily_loss_halt_and_next_day_resume`: equity falling $100.01 past a
  $100 limit halts — and a drop of *exactly* $100.00 halts too, because
  the check is `equity <= dayStart − limit`: the boundary belongs to the
  risk side, so a loss of *exactly* the limit is already a breach. After
  the halt, new orders are rejected *by the gate, not the strategy*; the
  next session resets day-start equity and lifts the halt, emitting
  exactly one `TradingResumed`.

## The trap we hit (stage 5)

A test asserted the halt fired after a $100.01 equity drop against a
limit of "100" — and failed, because the limit had been constructed with
`dollars(100)` (10,000 cents), not a literal 100 cents. Two lessons, one
each:

1. **Limits are configured, and their units are part of the config.**
   Every limits struct should carry a unit doc-comment; every test that
   asserts a threshold should compute it in the same unit.
2. **The boundary condition is the contract.** "≤ limit" vs "< limit"
   decided which side of the boundary the halt sits on; the test pins the
   choice (`equity <= dayStart − limit` halts *at* the limit). Off-by-one
   at a risk boundary is not a bug, it is a *different policy*.

## Where to go next

Chapter 08: the first component that *uses* everything — a strategy that
sends orders through the gate, obeys the halt, and (as it turns out)
teaches the most subtle lesson in the whole book.
