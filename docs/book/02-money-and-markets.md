# 02 — Money and markets: fixed-point cents and the order book

> *Stage 1. Files: `include/plt/types.hpp`, `include/plt/instrument.hpp`.*

## What this stage builds

Two contracts everything else stands on:

1. **Money is an integer count of cents.** No floating point touches a
   price, a cash balance, or a P&L figure anywhere in the platform.
   Indicators may use doubles (chapter 08 says exactly where the line is).
2. **A security is a small reference record** — symbol, tick size, lot
   size — held in a `std::map<std::string, Instrument>`.

```cpp
using Cents  = std::int64_t;   // 1/100 of a display currency unit
using Shares = std::int64_t;   // share count (negative = short)

inline Cents dollars(double d) { return static_cast<Cents>(std::llround(d * 100.0)); }
inline double cents(Cents c)   { return static_cast<double>(c) / 100.0; }

struct Instrument {
  std::string symbol;
  std::string description;
  Cents  tickSize = 1;   // minimum price increment, in cents
  Shares lotSize  = 1;   // round-lot size (US equities: 100)
};
```

## Why integer cents: the three arguments

**Correctness.** The classic `0.1 + 0.2 != 0.3` is not an esoteric
gotcha — it is the daily life of anyone who stores money in a `double`.
IEEE-754 binary fractions cannot represent most decimal currency values
exactly; the errors are ~1e-16 per operation, invisible in one add, but
they accumulate over millions of fills and — worse — make *identical*
input runs produce *different* account balances on different platforms
or compiler flags. An accounting system that is not exactly reproducible
is broken by definition: reconciliation (comparing your books to the
exchange's) needs bit-exact determinism.

**Ranges fit.** The worst realistic value is a notional position: e.g.
10⁶ shares × $10⁴ = $10¹⁰ = 10¹² cents — comfortably inside `int64`
(±9.2×10¹⁸). Intermediate products (price × qty in a P&L term) can reach
~10¹⁴; still fine. This is why the code multiplies in `int64` and divides
once, rather than converting to `double` per term.

**Performance is a side benefit, not the reason.** Integer arithmetic is
faster than FP and branch-predicts better, and fixed-point compares are
exact (no "is this price *equal to* the top of book?" epsilon questions).
But the reason to ban doubles is auditability, not cycles.

### Knowledge box: tick size and lot size

- **Tick size** (or *price increment*) is the smallest allowed price
  change: 1 cent for most US equities, 0.1 cent for some, a variable
  "dynamic tick" on indices (CME SP). Storing prices in cents makes the
  tick size *data*, not arithmetic.
- **Lot size** is the smallest tradeable quantity: 100 shares in US
  equities (a *board lot*; fractional shares exist but are a clearing-house
  fiction most venues reject). Risk checks and order validation use it;
  this platform keeps it in the `Instrument` for that future.

## What a market quote actually is

The feed's payload (defined in `events.hpp`) is a **Level 1 snapshot**:

```cpp
struct MarketSnapshot {
  std::string symbol;
  Cents  bid;        // best (highest) price someone will pay
  Cents  ask;        // best (lowest) price someone will sell at
  Cents  last;       // last traded price
  Shares bidDepth;   // shares resting at the best bid
  Shares askDepth;   // shares resting at the best ask
  std::int64_t tick; // absolute tick index
  std::int64_t day;  // 1-based session number
};
```

### Knowledge box: reading a quote

- **Bid** = the highest price a *buyer* on the book is currently offering.
  If you sell into it, *you* are taking liquidity.
- **Ask** (offer) = the lowest price a *seller* is asking. If you buy
  from it, you are taking liquidity.
- **Spread** = ask − bid. It is the cost of immediacy: the minimum you
  pay (or the minimum a market maker earns) to trade now.
- **Half-spread** ≈ spread/2: crossing from the mid to one side costs
  about half the spread, so that is the per-side cost a taker pays (plus
  fees). Our synthetic feed uses a 1–3 cent half-spread on a ~$100
  instrument — that is 1–3 bps per side (a *basis point* is 0.01% of
  price; 2 bps on $100 is 2 cents), in the right order of magnitude for
  a large liquid equity.
- **Mid** = (bid+ask)/2. A fair-value *proxy*, not a price you can trade
  at (except in tiny size). Indicators often use mid or last; execution
  pays bid/ask. *That gap between "the indicator's price" and "the price
  you actually fill at" is a real, recurring source of backtest
  optimism* (chapter 09).
- **Level 2** adds the depth at *each* price level (e.g. 5,000 shares at
  99.99, 3,000 at 99.98, ...). This platform models the market's depth as
  a single pseudo-level at the top of book (chapter 04); for the order
  sizes we trade, top-of-book is where all the action is.
- **Last trade** is where the market last changed hands. It is *not* a
  current quote — in fast markets it can be stale relative to bid/ask.
  We use `last` for indicators and marks; we trade at `bid`/`ask`.

### Knowledge box: why the book is a two-sided queue

Every resting order on a venue's book is one of:

- a **bid** (limit buy) queued on the buy side, or
- an **ask** (limit sell) queued on the sell side.

Matching is the process of pairing a buyer who will pay at least the
ask price with a seller who will accept at least the bid price. The rule
that decides *which* resting order fills first when several qualify is
**price-time priority**: better price first; equal price, earlier
submission first. It is the oldest and most defensible rule (it is
*queue discipline* — you cannot jump the queue), and it is what chapter 04
implements with `std::map<price, std::deque<order>>`.

Real venues add layers on top: self-trade prevention (you cannot match
against your own order — here we allow it and note it), randomization,
display rules (how much of an order is visible at a price), and
partial-fill order retention. The prototype keeps price-time and states
the rest as known simplifications.

## The trap we hit (stage 1)

Not a runtime bug but a *unit* bug: an early draft of the risk tests used
`dollars(100)` thinking "100 cents", while `dollars()` means **100.00
dollars = 10,000 cents**. The daily-loss limit test silently passed with
the wrong threshold until the numbers were printed. Rule: in this codebase,
**the unit is part of the name** — `dollars(100)` reads as "one hundred
dollars", `Cents` fields never carry a unit label, and any test that
asserts money asserts it in the same unit it was computed.

## Where to go next

Chapters 03–04 turn these nouns into a running market: the event bus
(stage 2) and the matching engine (stage 3).
