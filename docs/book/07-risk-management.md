# 07 — Risk management: limits and the kill switch

> *Stage 5. Files: `include/plt/risk_manager.hpp`, `tests/test_risk.cpp`
> (3 tests).*

**Learning goals.** By the end of this chapter you should be able to:

- state the two faces of risk (pre-trade synchronous gate; post-trade
  daily-loss check on *marked* equity) and what each acts on;
- explain why the daily-loss limit must be computed on mark-to-market
  equity, not realized P&L (the open-position counterexample);
- state the limit taxonomy (order → position → portfolio → daily P&L →
  firm) and which rows this platform implements;
- state the kill-switch split (halt = policy, owned by risk; flatten =
  execution, owned by the strategy) and why the halt must not depend on
  the strategy working;
- state the boundary contract: `equity <= dayStart − limit` halts *at*
  the limit, and why "≤ vs <" is a policy choice, not a bug.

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

## Q&A: C++

**Q: `check()` is `const`. What does that buy a risk system?**
The gate's decision is a *pure function of its inputs* — the order, the
current position, the limits, the halted flag — with no side effects
(other than filling `reason`). `const` makes that a compile-time
property: `check()` cannot update the portfolio, the table, or its own
state, so "the gate's answer depends on what it did earlier in the tick"
is not representable. For a component whose *entire value* is
deterministic policy application, the const-ness is the first line of
the audit story: a reviewer can read `check()` and know the complete set
of things that can influence a decision (ch. 14.1's "state the
invariant" discipline, applied to a function). The *stateful* face —
the post-trade halt — is a different method, deliberately not const.

**Q: Why does the notional check size market orders at `last` rather
than reading the book?**
Because the gate must not *peek* (ch. 07's code comment): the risk
manager reads the same snapshot the strategy and the driver read, and
"last" is the best *public* estimate of where a market order will print.
Reading the book to price the order would make the gate's answer depend
on the engine's internal state — coupling the policy component to the
execution component (the one dependency the architecture is built to
remove, ch. 01/05). The trade: in a thin book `last` can be stale
relative to the top of the ask, so the check is a *lower bound* on the
true notional. That is an accepted, documented approximation — a risk
gate that is occasionally lenient by a tick is far better than a risk
gate that is coupled to the book (ch. 14.1: name the approximation you
made).

**Q: The halt flag is a plain `bool` in the risk manager. Why is that safe,
and what would break it?**
Safe because of the same single-threaded total order that makes `peekNextId`
safe (ch. 05): exactly one thing runs at a time, and the flag is set by
the post-trade check *between* ticks (never inside a handler that
submits orders), so no reader can observe a half-updated state. What
would break it: a second thread (the production upgrade, ch. 11.3)
writing `halted_` while the gate reads it — which is exactly why the
production version needs an atomic flag *and* the "who may set it" rule
restated for the thread (ch. 14.1's follow-up: the invariant survives,
the mechanism changes). The pattern: document the concurrency assumption
in the same place as the state, so the upgrade is a review of one
comment, not a rediscovery.

**Q: Why does a rejection return a `std::string&` reason rather than an
enum?**
The reason is *for a human* (a log line, a client-table record, an
incident review), and the set of reasons is open: every future gate adds
a phrase. An enum would force a second mapping enum→string somewhere,
and that mapping would drift from the gate's actual phrasing. The cost
is the opposite of the C++ idiom (strings on the hot path — a small
heap allocation per rejection) — acceptable because rejections are
*expected-but-rare* (the gate exists to reject; a hot rejection rate is
itself the incident, ch. 11.7's monitoring). The discipline that keeps
this honest: reasons are *stable strings* (the test `position_limit`
joins on one), so a log-parsing monitor can match them without
free-text fuzzing.

## Q&A: Finance & economics

**Q: A strategy is down $50k on paper with zero losing fills. How is that
possible, and why does it make realized-P&L limits useless?**
It bought at the top: the fills are still *open*, so their loss is
unrealized (mark-to-market only, ch. 06's invariant 2). A realized-only
limit reads `realized == 0` and concludes "no loss" — which is *true in
the accounting sense* and *fatal in the economic sense*: the equity is
gone, and the limit's job was to stop the *equity* from going further.
This is why `risk.onSnapshot(s, equity)` receives the **marked** equity
(ch. 07's knowledge box): the limit is on the number the firm would have
if it liquidated *now*, not on the number the books say it has locked
in. The same argument is why the daily loss is checked *every tick* on
the mark, not once a day on realized — a position can take the whole
limit in one print.

**Q: What is a price collar, and why is it "the cheapest protection
against the most catastrophic failure"?**
A collar rejects any order whose price is more than *x*% away from the
reference (last, mid, or the previous trade): "within ±2% of last" is
the canonical form (ch. 07's taxonomy table). It is cheap because it is
one comparison with no state beyond the reference price, and it
addresses the *fat finger* — the 10×-size, 10%-off-price order that a
notional limit alone can miss if the price is *also* wrong (a 10× size
at a 10%-off price is 11× notional, which a notional limit tuned to the
10× case catches only by luck). The collar catches the *price* axis;
the notional check catches the *size* axis; together they bound both
axes of "this order is not what I meant to send" (ch. 11's production
list names it as the first addition).

**Q: Why is the kill switch split between risk and strategy, and what
would a monolithic "risk flattens everything" look like?**
The split (ch. 07's box): risk *decides* (halt, publish, gate), the
strategy *acts* (cancel, flatten — it knows what "flat" means for its
own positions, including legs other strategies or manual trades might
hold). A monolithic risk-flattens version is tempting ("one button, no
coordination") but has two failure modes the split avoids: (1) it
couples risk to the portfolio's full position state (the split keeps
risk's input surface to *equity and limits* — ch. 07's "knows nothing
about why an order exists"); (2) it cannot know a *strategy-specific*
definition of flat (a strategy with multiple symbols, or with
derivative hedges, flattens *differently* — ch. 11.8's "flatten all"
button is the OMS-side answer to the manual case). The rule: policy is
centralized, execution is local; the interface between them is the
event (`TradingHalted`), which is auditable and re-testable on both
sides independently.

**Q: "≤ limit" vs "< limit" — which side should the boundary belong to,
and why does the book call this a policy?**
Risk boundaries belong to the *risk* side: a loss of *exactly* the limit
is a breach, because the limit is "the loss you are *not allowed to
take*," and taking it is not "under" taking it (ch. 07's invariant: the
test pins `equity <= dayStart − limit`). The generalization is
institutional: *conservative* boundary assignment at risk limits
(reject at the boundary, halt at the boundary, reject at the collar
boundary) is the default in every serious desk, because the asymmetric
cost of a missed boundary (a loss the limit was supposed to stop)
outweighs the cost of a spurious boundary (one order rejected that a
looser reading would have allowed). A "< limit" implementation is not a
bug to be found — it is a *different risk policy* that someone chose
silently, which is exactly what the pinning test prevents (ch. 14.1's
"the boundary is the contract").

## Try it yourself

1. **The collar.** Add `Cents priceCollarPct` (or `double`) to
   `Limits` and a check in `check()`: reject a limit order whose limit
   price is more than the collar away from `last` (reject market orders
   only if the *limit* axis is uncheckable — name that). Tests: an order
   at exactly the collar passes (the boundary belongs to the risk side,
   ch. 07's ≤ argument), one tick beyond fails with a named reason, and
   a market order is unaffected (it has no price axis). This is ch. 11's
   "first production addition" made real.
2. **The sector limit.** The taxonomy's "per sector" row (ch. 07's
   table): add `maxGrossPerSector` with a symbol→sector map (the
   instrument table already has the fields; add `sector` to
   `Instrument`), and check the *sum of positions across a sector* in
   `check()`. The test: two symbols, same sector, each under its
   per-symbol cap but together over the sector cap → rejected with a
   reason naming the sector. This is the "net vs gross" distinction
   (ch. 13's portfolio-level note) at the smallest scale it can be
   expressed.
3. **The escalation ladder.** Replace the single `TradingHalted` with a
   three-step ladder: `Alert` (log + metric, no gate change) at 50% of
   the daily limit, `FlattenRequest` (strategies flatten but may
   re-enter — the gate stays open) at 80%, `TradingHalted` (the gate
   closes) at 100%. One event per threshold crossing per session
   (state the dedup invariant). The test: a session that walks through
   all three levels emits exactly one of each, in order, and a session
   that crosses only the alert level emits only the alert. This is
   ch. 11.8's "alert → flatten → halt" made structural.

## Where to go next

Chapter 08: the first component that *uses* everything — a strategy that
sends orders through the gate, obeys the halt, and (as it turns out)
teaches the most subtle lesson in the whole book.
