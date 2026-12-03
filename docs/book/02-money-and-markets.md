# 02 — Money and markets: fixed-point cents and the order book

> *Stage 1. Files: `include/plt/types.hpp`, `include/plt/instrument.hpp`.*

**Learning goals.** By the end of this chapter you should be able to:

- state the three arguments for integer-cents money, in the order the book
  makes them (correctness/auditability → range → performance as a side
  benefit);
- give the range argument from memory: worst realistic notional (10¹²
  cents), worst intermediate product (~10¹⁴), the `int64` bound
  (±9.2×10¹⁸);
- read a Level-1 quote — bid/ask/spread/half-spread/mid/last — and say
  which of them you can actually trade at, and at what cost;
- define tick size and lot size, and say where each is used (validation,
  risk checks).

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

## Q&A: C++

**Q: Why `std::llround` rather than a plain `static_cast<Cents>(d * 100.0)`?**
`static_cast` from a floating type to an integer *truncates toward zero*:
`dollars(1.005)` becomes 100, not 101. `std::llround` rounds to the
nearest integer (ties away from zero), so the price→cents boundary has a
*defined* rounding direction — and it is one of only two places in the
system where a double becomes a `Cents` (the other is the feed's
price generation, ch. 09). Rounding is a policy; the policy belongs in one
named function, and the test in the guide (Part 6.2, `dollars_rounds_nearest`)
is the version-controlled record of which policy.

**Q: Why `int64` for money, and why not a decimal or `long double` type?**
`int32` overflows at ±2.1×10⁹ cents — about ±$21 million — which a single
large position passes without ceremony. `int64` runs to ±9.2×10¹⁸, and
the worst realistic values in this system are ~10¹² cents (notional) with
intermediate products ~10¹⁴ — four or more orders of magnitude of headroom
(the range argument, ch. 02). `long double` or a decimal library would
reintroduce the *representation* problem (most decimal currency values are
not exact in binary) with slower arithmetic — the point is exact,
auditable arithmetic, and scaled integers give it natively. It is also,
incidentally, the FPGA's favorite data type (ch. 12.4): the auditability
decision and the silicon-friendliness decision are the same decision.

**Q: What is `using Cents = std::int64_t;` doing, and what would be
stronger?**
A type alias that names the *role* (money in cents) rather than the *type*
— `typedef` is the older spelling of the same thing. The honest stronger
version is a distinct type (`struct Cents { std::int64_t v; };`) so the
compiler rejects `Cents + double` outright: today the "indicators may use
doubles, money never may" rule (ch. 08) is enforced by *review* and by the
conversion happening exactly once at a named boundary; with a distinct
type it would be enforced by *construction*. The alias buys the smaller
good: the unit is visible in every signature, which is what made ch. 02's
trap (the test written in the wrong unit) a *reading* error instead of a
silent one.

**Q: What happens if `price × qty` actually exceeds `int64`?**
Undefined behavior — the compiler may do anything (in practice it wraps).
The design's first line of defense is the range argument (10¹⁴ worst case
vs the 9.2×10¹⁸ bound — stated in the design, not discovered in the field);
the second line is checked arithmetic (`__builtin_mul_overflow`, or a
`__int128` intermediate), which ch. 14.1 names as the follow-up answer.
The discipline: when the bound stops being obvious (a new instrument with
a $10⁵ price, a position limit raised tenfold), the checked path is where
the overflow goes — it is a named, tested, *audited* overflow, not a wrap.

## Q&A: Finance & economics

**Q: Why do exchanges set tick sizes, and what does "prices in cents make
the tick size *data*" mean?**
The tick size (price increment) is the smallest allowed price change the
venue enforces: 1 cent for most US equities, smaller for some, a variable
"dynamic tick" on index futures (ch. 02's knowledge box). Storing prices
as integer cents makes the tick a property of the *instrument record*
(`Instrument.tickSize` — data, validated by a check) rather than a
floating-point artifact that "happens to be representable": a price is
legal iff it is an integer multiple of the tick, a one-line test on
integers (ch. 11's order-validation note is where venues live; here the
OMS/risk do it).

**Q: What is a basis point, and why does the book think in bps rather than
cents?**
1 bp = 0.01% of price (ch. 02's quote box). Cents are an *absolute* unit;
bps are *relative* — 2 cents on a $100 instrument is 2 bps, but 2 cents on
a $2,000 instrument is 1 bp. Costs (spread, fee, impact) scale with price,
so their natural unit is bps: a 1–3 cent half-spread on a ~$100 instrument
is "1–3 bps per side," which is the right order of magnitude for a large
liquid equity (ch. 02) and comparable across instruments in a way cents
are not. When the book quotes a cost, it is in bps; when the code stores a
cost, it is in cents — the translation is ×(price/100).

**Q: Why does the bid-ask spread exist at all? Who pays it and who earns
it?**
The spread is compensation for *providing liquidity*: the maker earns it
for standing ready and absorbing risk — inventory risk and, above all,
adverse selection (ch. 04: the orders that fill fastest are the ones where
the price was about to move against the maker, because informed flow shows
up first). The taker pays it for the *immediacy* of crossing now rather
than waiting in the queue (ch. 02's "cost of immediacy"). The spread is
the price of information asymmetry, charged per cross — which is why it is
a *tax on turnover* (ch. 01) and why the cost model of every strategy
contains a term that is exactly this (ch. 04's fee/rebate box).

**Q: What is Level 2, and why does the book model only a single
pseudo-level?**
L2 is the depth at *each* price level (5,000 shares at 99.99, 3,000 at
99.98, …) versus L1's top-of-book only (ch. 02's quote box). The prototype
models the market as a single pseudo-level at the snapshot's bid/ask with
finite depth (ch. 04): for the order sizes traded here, the top of book is
where all the action is, and a pseudo-level keeps the matching engine at
~200 lines. Walking *multiple* levels (a market order consuming level by
level at a weighted-average price) is the documented production upgrade
(ch. 11.4's fill-price realism; the guide's Part 5 exercises sketch it) —
a simplification with a cost, registered as M3 in ch. 13's registry.

## Try it yourself

1. In `types.hpp`, add a `fmt2(Cents)` that formats with a thousands
   separator (`12345678` → `"123,456.78"`) and add a test in
   `tests/test_types.cpp` (create it per the guide's Part 6.3, with the
   CMakeLists entry). Edge cases to pin: 0; sub-dollar; exactly one
   thousand dollars; a negative value; a value just under a thousand.
2. Write `bool checkedMultiply(Cents a, Cents b, Cents& out)` — false on
   `int64` overflow (a `__int128` product, or the division check
   `a != 0 && b > LLONG_MAX / a` for the positive case, signed-aware).
   Tests: the boundary cases (`LLONG_MAX / 2` × 2 succeeds; `LLONG_MAX − 1`
   × 2 fails) and the zero cases. This is ch. 14.1's "what if it
   overflowed?" follow-up, made into a function.
3. Give `Instrument` a `bool validate() const` (`tickSize >= 1`,
   `lotSize >= 1`, symbol non-empty) and call it from `OMS::order()`
   (reject with a named reason if the symbol's instrument fails). The
   test: an order on a symbol whose `tickSize` is 0 is rejected with the
   reason — which is ch. 04's "order validation lives in the OMS/risk
   here, on the venue in reality" made into a line of code.

## Where to go next

Chapters 03–04 turn these nouns into a running market: the event bus
(stage 2) and the matching engine (stage 3).
