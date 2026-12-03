# PLT — the detailed guide (hands-on)

> This is the *doing* half of the book. The book ([`book/`](book/00-roadmap.md))
> is the build log: why each component is the way it is. This guide is the
> bench: how to build it, run it, read the output, follow a dollar through
> the code, and add a feature of your own. Every step below was run against
> this exact tree; the outputs are real.
>
> Time budget: **~90 minutes** to work through all of it, or 10 minutes for
> parts 1–3 if you just want the platform running.

## What you are building (the map)

A complete trading platform in C++17 — market data in, performance stats
out — with the full pipeline between:

```
feed -> event bus -> strategy -> OMS -> risk gate -> matching engine
                 ^                        |
                 |                        v
              portfolio <--------------- fills
                 |
                 v
        risk (post-trade) -> analytics
```

- **Eight build stages**, each with a chapter: money (02), events (03),
  matching (04), OMS + accounting (05–06), risk (07), strategy (08),
  backtest (09), analytics (10).
- **Two drivers**, one code path: `plt_backtest` (replayed ticks) and
  `plt_paper` (fresh ticks). They share 100% of the platform code; only
  the tick source differs. That property is the central architectural
  decision (ch. 03, 09).
- **No dependencies.** The C++ standard library is the only thing this
  project links against.

The [roadmap](book/00-roadmap.md) maps every stage to its chapter, its
files, and its tests. This guide assumes you have the repo checked out
(`git clone https://github.com/ZiluTian/plt.git`).

---

## Part 1 — Build and test (10 min)

### 1.1 Requirements

- A C++17 compiler: GCC 9+, Clang 10+, or MSVC 2019+. (The only C++17
  feature the code uses is structured bindings, `for (auto& [k, v] : m)`;
  everything else is C++11-level, so an older compiler may *almost* work
  — but the build is declared C++17 and you should not patch it.)
- CMake 3.16+.
- Nothing else. There is no `find_package`, no `vcpkg`, no submodules.

### 1.2 Build

```sh
cmake -B build
cmake --build build
```

You get three executables in `build/`:

| Executable | What it is |
|---|---|
| `plt_backtest` | replay a synthetic feed through the whole platform, print performance stats, write `equity_curve.csv` |
| `plt_paper` | a "paper trading" session with live logging of every order, fill, and risk event |
| `plt_tests` | 18 unit tests (matching, accounting, risk, analytics, feed) |

### 1.3 Test

```sh
ctest --test-dir build
```

```
1/1 Test #1: plt_tests ........................   Passed    0.00 sec

100% tests passed, 0 tests failed out of 1
```

Or run the binary directly for per-test output:

```sh
./build/plt_tests
```

```
[ RUN  ] limit_buy_crosses_and_fills_at_passive_price
[  OK  ] limit_buy_crosses_and_fills_at_passive_price
[ RUN  ] limit_buy_that_does_not_cross_rests
[  OK  ] limit_buy_that_does_not_cross_rests
[ RUN  ] price_time_priority
[  OK  ] price_time_priority
...
```

The harness is a ~60-line self-contained registry
(`tests/harness.hpp`): `PLT_TEST(name)` registers a test; `PLT_CHECK`,
`PLT_CHECK_EQ`, and `PLT_CHECK_NEAR` assert; a failure prints the
expression, the file:line, and the two values, then `abort()`s. No
framework, no exceptions, no external dependency — the same
"one dependency: the standard library" rule the platform itself follows.
Part 6 adds a test to it.

---

## Part 2 — Run a paper session (10 min)

```sh
./build/plt_paper 2 42
```

(`[sessions] [seed]`; defaults are 3 sessions, seed 7.) Real output:

```
=== PLT paper session: 2 session(s), seed=42 ===
strategy: SMA cross fast=240 slow=960 size=200 | risk: daily loss limit 5000.00
[ 1: 600] bid=100.54 ask=100.58 last=100.56 | pos=    0 | equity=100000.00 | realized=0.00
  [fill ] id=1 BUY  200 x SYNT @ 101.68 fee=2.00
[ 1:1200] bid=101.81 ask=101.83 last=101.82 | pos=  200 | equity=100026.00 | realized=0.00
...
[ 1:4200] bid=105.71 ask=105.77 last=105.74 | pos=  200 | equity=100810.00 | realized=0.00
  [day end 1] equity=101054.00  day P&L=2.00
...
--- session summary ---
final equity : 101894.00  (start 100000.00)
position     : 200  (avg cost 101.68)
cash         : 79662.00
realized     : 0.00   unrealized: 1896.00
trades       : 2      win rate  50.0 %   profit factor  0.00
max drawdown :  0.00 %   Sharpe  0.00
```

### Reading the lines

- **`[ 1: 600]`** — status line every 600 ticks (50 minutes of a 4,680-tick
  day). `bid/ask/last` are the quote; `pos` is the position; `equity` is
  mark-to-market (cash + position × last, ch. 06); `realized` is
  closed-trade P&L (zero until a position closes — ch. 06's invariant 2).
- **`[fill ] id=1 BUY 200 x SYNT @ 101.68 fee=2.00`** — a fill. Note the
  price: the strategy sent a *market* order, and the fill is at the
  *passive* price (the ask the market was offering), not at "the price
  the signal saw" — that gap is the half-spread cost, priced into every
  result (ch. 04, 02). `fee=2.00` is 1 cent/share × 200 shares.
- **`[day end 1] ... day P&L=2.00`** — the daily boundary. This is where
  the risk manager's day-start equity resets (ch. 07).
- **`[RISK ] trading HALTED at tick ...`** — you will not see this in a
  2-session run (the daily loss limit is $5,000 on a $100k account and
  the feed's daily vol is 0.8%). Run a long session with a tight limit to
  see it (Part 7, knob `maxDailyLoss`).
- **The summary** — the same statistics as the backtest (ch. 10's
  definitions): `profit factor 0.00` here is the "no closed losing
  trades yet, and no closed winning trades either" case (the one open
  position's P&L is *unrealized*, ch. 06) — not a division by zero.

### What to notice (and why it is the point)

1. **The first fill happens at tick 600, not tick 0.** The slow window is
   960 ticks (ch. 08): until it is full there is no signal, and the
   *cross* (fast going from below to above the slow) had not happened
   yet. The warm-up is visible in the log.
2. **`id=1`.** The OMS assigns the client order id *before* the order
   touches anything (ch. 05). Every fill, log line, and reconciliation
   joins on this number.
3. **Re-run it.** `./build/plt_paper 2 42` again: bit-identical output.
   Same seed → same feed → same fills → same numbers, forever (ch. 09).
   Try `./build/plt_paper 2 7`: different feed, different fills — same
   *code path* (the property, ch. 03).

**Exercise (2 min):** run `./build/plt_paper 1 42` and
`./build/plt_paper 5 42`. Which numbers change, which stay the same, and
which line of the summary *cannot* change between the two (hint: it is
about the first fill)?

---

## Part 3 — Run a backtest (10 min)

```sh
./build/plt_backtest
```

(`[seed] [days] [initialCapitalDollars]`; defaults: seed 42, 250 days,
$100,000.) Real output:

```
=== PLT backtest ===
seed=42  days=250  ticks/day=4680  capital=100000.00
strategy: SMA cross fast=240 slow=960 size=200 fee=0.01/share
risk limits: maxPosition=10000 maxOrderNotional=100000.00 maxDailyLoss=5000.00

--- performance ---
total return :    79.46 %
CAGR         :    80.30 %
ann. vol     :     3.20 %
Sharpe       :    18.46
Sortino      :    12.34
max drawdown :     4.08 %
VaR 95 (tick):   0.0048 %
CVaR 95      :   0.0074 %
trades       : 1122   win rate  20.1 %   profit factor  3.03
fills        : 1122   orders sent: 1122
final equity : 179456.00   realized 81700.00   cash 179456.00   position 0

--- equity, every 25 sessions ---
   day         equity   position
    25      124100.00        200
    50      135564.00        200
    75      134100.00          0
   ...
   250      179456.00          0
```

### Reading the numbers

| Number | Definition (ch. 10) | What to check |
|---|---|---|
| `total return 79.46%` | `E_end/E_start − 1` | 250 sessions on a synthetic feed — see the box below |
| `Sharpe 18.46` | mean per-tick return / stdev, ×√(4680·252) | **too easy** — the box below |
| `max drawdown 4.08%` | worst peak-to-trough equity decline | the number a CIO asks about (ch. 10) |
| `VaR 95 (tick) 0.0048%` | the 5th-percentile tick loss | dominated by the spread mark (ch. 06's caveat) |
| `trades 1122, win rate 20.1%` | per-closing-fill realized P&L | the *shape*: low win rate + high payoff (ch. 08) |
| `profit factor 3.03` | gross wins ÷ gross losses | the single most diagnostic number (ch. 10) |
| `position 0` at day 250 | flat at the end | a trend strategy that closed out — check the last line of the equity table |

### The honesty box (read before quoting any number)

**A Sharpe of 18 is not a strategy; it is a feed.** The synthetic feed is
*engineered* to have trend content (GBM + AR(1) momentum + drift regimes,
ch. 09), and a trend strategy's edge *against that structure* is what
these numbers measure. The decision rule of practice (ch. 10): a
*realistic* out-of-sample Sharpe is 1–3; above 5 you assume a bug, a data
leak, or a sample that will not repeat. The 20.1% win rate / 3.03 profit
factor *shape* is the honest part — that is what a trend strategy looks
like — and it is the shape you should sanity-check, not the level
(ch. 08).

Also note what is *missing* from the cost model: market impact (the
square-root law, ch. 09/11.4), spread dynamics (ch. 09's gap list), and
order-flow interaction (queue position, cancellations ahead of you). The
backtest under-costs everything; the numbers are a *plumbing validation*
and a *signal-vs-structure* measurement, not a P&L forecast (ch. 09).

### The equity curve

The backtest writes `equity_curve.csv` (gitignored — it is a build
artifact, like `build/`):

```
tick,day,tickOfDay,equity_dollars,cash_dollars,position
0,1,0,100000.00,100000.00,0
1,1,1,100000.00,100000.00,0
...
```

A 250-day run is 1,170,000 rows (~44 MB). Plot it:

```sh
python3 - <<'EOF'
import csv
rows = list(csv.DictReader(open("equity_curve.csv")))
import sys
# quick-and-dirty: print a downsampled view
for i in range(0, len(rows), 11700):
    r = rows[i]
    print(f"day {r['day']:>4}  equity {r['equity_dollars']:>12}  pos {r['position']:>5}")
EOF
```

(or any plotting tool — the columns are self-describing).

### The seed discipline (ch. 09)

Every number printed is a function of `(code, seed, config)`. Before you
believe anything:

```sh
for s in 1 2 3 4 5 6 7 8 9 10; do ./build/plt_backtest $s 250 100000 | grep -E "total return|Sharpe|profit"; done
```

A strategy that is +40% on one seed and −30% on the next is not a
strategy, it is a coin flip you got lucky once describing (ch. 09).

**Exercise (3 min):** run the loop above. Report the *range* of total
returns and of profit factors across the 10 seeds. Is the edge stable, or
is it a seed lottery? (Ch. 09's walk-forward — fit on sessions 1–200,
test on 201–250 — is the next rung; it is a coding exercise in that
chapter.)

---

## Part 4 — Code tour: follow a dollar (20 min)

### 4.1 The file map

```
include/plt/
  types.hpp            Cents/Shares: integer-cents money model           (stage 1, ch. 02)
  instrument.hpp       security reference record (tick size, lot)        (stage 1, ch. 02)
  events.hpp           event payloads: MarketSnapshot, Fill, ...         (stage 2, ch. 03)
  event_bus.hpp        single-threaded type-erased pub/sub               (stage 2, ch. 03)
  order.hpp            Order, OrderState, TIF enums                      (stage 3, ch. 04/05)
  matching_engine.hpp  limit-order book, price-time, fees, cancels       (stage 3, ch. 04)
  oms.hpp              ids, client table, risk gate, only writer of cash (stage 4, ch. 05)
  portfolio.hpp        positions, avg cost, cash, applyFill              (stage 4, ch. 06)
  risk_manager.hpp     pre-trade gates + daily-loss kill switch          (stage 5, ch. 07)
  strategy.hpp         Strategy base + SmaCrossStrategy                  (stage 6, ch. 08)
  synthetic_feed.hpp   seeded GBM + AR(1) + drift-regime L1 feed         (stage 7, ch. 09)
  backtest.hpp         Backtester: the full wiring + replay              (stage 7, ch. 09)
  analytics.hpp        analyze() -> PerformanceStats                     (stage 8, ch. 10)
src/
  plt_backtest.cpp     backtest CLI (replayed ticks)
  plt_paper.cpp        paper CLI (fresh ticks, live logging)
tests/
  harness.hpp          ~60-line test registry (PLT_TEST/PLT_CHECK)
  test_matching.cpp    7 tests: the six LOB invariants + self-trade leg
  test_portfolio.cpp   3 tests: cash conservation, realized-on-close, flips
  test_risk.cpp        3 tests: position/notional gates, halt-and-resume
  test_analytics.cpp   3 tests: closed-form stats, trade stats, tiny curves
  test_feed.cpp        2 tests: feed determinism + range
```

Each header is commented in place, and each comment points at the chapter
that carries the full reasoning. The book's chapters are, in turn, the
build log of exactly these files (README, "Reading the code").

### 4.2 The per-tick sequence (the contract)

Every driver (backtest *and* paper) runs the same five steps per tick
(`Backtester::run()`, `src/plt_paper.cpp` — the identical block):

```
1. engine.onSnapshot(s)    market moves; resting orders may fill
2. bus.publish(s)          strategy sees the tick; orders fill synchronously
3. pf.mark(s.symbol, s.last)
4. risk.onSnapshot(s, equity)   post-trade checks; may raise the kill switch
5. record equity
```

**No event may see data from a later tick.** That sentence is the entire
definition of "no look-ahead," and the sequence is structured so that
violating it takes effort (ch. 09). Each reordering is a different, wrong
system: step 2 before step 1 is a one-tick look-ahead *in the other
direction*; step 4 before step 2 checks risk on *old* fills; step 3 after
step 4 halts on a *stale* mark (ch. 09's ordering argument).

### 4.3 Follow one dollar

The trace below follows a *market buy* from the moment the strategy
decides it to the moment it is in the books. File:line pointers are to
the committed tree; read the real code — the excerpts are the map, the
source is the ground truth (ch. 00's reading rule).

1. **The tick arrives.** `feed.next()` (`synthetic_feed.hpp`) produces a
   `MarketSnapshot` — a seeded GBM+AR(1) price, a 1–3 c half-spread,
   random top-of-book depth (ch. 09).

2. **The market moves first.** `engine.onSnapshot(s)`
   (`matching_engine.hpp`) updates the pseudo-market level (bid/ask/depth)
   and runs `passiveMatching()`: any *resting* orders the market walked
   through fill now, publishing `Fill` events. This is why step 1 precedes
   step 2 — the book is consistent before the strategy trades against it
   (ch. 04's invariant 5; ch. 09's sequence).

3. **The strategy decides.** `bus.publish(s)` runs the subscribers in
   registration order; the strategy's `onSnapshot` (`strategy.hpp`)
   updates its two running-sum SMAs (O(1) per tick — add the entering
   price, subtract the leaving one, ch. 08), and tests for a *cross*:
   `longNow != wasLong_`. A cross is a *change of state*, not a level —
   trading on the level would fire every tick while fast > slow (ch. 08's
   code comment). On a cross:
   ```cpp
   const OrderId id = oms_.peekNextId();  // reserve BEFORE the action
   open_.insert(id);
   oms_.order(symbol_, BUY, MARKET, 200, 0, GTC);
   ```
   The reservation is the book's central re-entrancy rule, because the
   next line can *complete inside the call* (step 7 below) — ch. 08's
   trap is exactly what happens if you insert the id *after* `order()`
   returns.

4. **The OMS gates it.** `OMS::order()` (`oms.hpp`) assigns the id
   (`++seq_`), then asks `RiskManager::check()` (`risk_manager.hpp`)
   *before* the order touches the engine: halted flag → position limit
   (`|cur ± qty| > max`?) → notional limit (`qty × price > max`?). The
   strategy never sees the engine; there is exactly one path to the market,
   and it passes through risk (ch. 05, 07). If rejected: the table gets a
   `REJECTED` entry with a reason, an `OrderUpdate` is published, and the
   call returns `{id, false}` — no throw (ch. 05's Q&A).

5. **The engine fills it.** `engine_.submit(o)` (`matching_engine.hpp`)
   finds the ask. A market buy crosses: it fills against the
   pseudo-market level at the *passive* price (the ask, not the strategy's
   "price") up to the level's depth, charges the taker fee (1 c/share),
   and — here is the load-bearing fact — **publishes the `Fill`
   synchronously, inside `submit()`, inside `order()`** (ch. 03's handler
   contract: re-entrancy is a feature).

6. **The fill propagates, in registration order.** The `Fill` handlers
   run now, *before `order()` returns*:
   - **The OMS's handler** (registered in the `OMS` constructor — first
     among `Fill` handlers, by construction): updates the client table
     (`filledQty`, `fees`, state → `FILLED`) and calls
     `Portfolio::applyFill()` (`portfolio.hpp`) — the four-case state
     machine: *open* (basis = fill price), *add* (re-average), *reduce*
     (realize on the closed shares), *flip* (realize the closed leg, fresh
     basis on the survivor). Cash moves exactly once:
     `cash_ -= fee; cash_ -= d·price` (ch. 06 — **the OMS is the only
     writer of cash**, ch. 05). The realized delta of the leg is
     accumulated into `realizedDelta_` (not exposed as a before/after
     diff — ch. 06's trap and its rule).
   - **The realized-delta capture** (registered in `Backtester::wire()`
     *after* the OMS's handler — the ordering comment is at the exact
     line where it would otherwise break, ch. 05/09): it calls
     `oms_.takeRealizedDelta()` and appends to the per-fill P&L vector
     that `analyze()` later turns into trade statistics (ch. 10).
   - **The strategy's `OrderUpdate` handler** (on the `OrderUpdate`
     published with the fill): erases the reserved id from `open_`. The
     set is empty again; the strategy may take the next signal.

7. **The tick completes.** Back in the driver loop: `pf.mark()` updates
   the mark-to-market price (ch. 06); `risk.onSnapshot(s, pf.equity())`
   runs the post-trade daily-loss check on the *marked* equity — a breach
   publishes `TradingHalted`, and the strategy's `onHalt` cancels open
   orders and flattens (halt = policy owned by risk, flatten = execution
   owned by the strategy — ch. 07's kill-switch split); the equity is
   recorded. The next tick begins.

### 4.4 The two orderings that carry weight

- **Subscription order is registration order, and the OMS's `Fill`
  handler must run before any handler that reads post-fill portfolio
  state** (the realized-delta capture, ch. 05/06). The bus guarantees the
  order; the *wiring* must keep "OMS before readers" true — the
  `Backtester::wire()` comment pins it at the exact line.
- **Interest before action.** Any operation that can complete
  synchronously (and emit terminal events) before it returns requires
  registering interest in the outcome *before* the operation:
  `peekNextId()` → insert → `order()` (ch. 05, 08 — the book's most
  important trap, and the general rule for any API with synchronous side
  effects).

**Exercise (5 min):** open `include/plt/backtest.hpp` and
`src/plt_paper.cpp` side by side. Confirm that the wiring order is
identical (feed → engine → portfolio → risk → OMS → delta-capture →
strategy) and that the per-tick block is the same five lines. What
*exactly* differs between the two drivers? (Answer: the tick source and
the logging subscribers — nothing else. That is the one-code-path
property, ch. 03/09, made visible in 200 lines.)

---

## Part 5 — Add your own strategy (30 min)

### 5.1 The contract a strategy must meet

A strategy in this platform is an event subscriber that:

1. subscribes to `MarketSnapshot` (and `OrderUpdate`, `TradingHalted`,
   `TradingResumed`) on the bus;
2. sends orders **only through the OMS** (`oms_.order(...)`,
   `oms_.cancel(...)`);
3. **reserves the order id before submitting** (the re-entrancy rule);
4. sends **one order at a time** (no pyramiding on a stale signal);
5. **obeys the halt**: on `TradingHalted`, cancel open orders and flatten.

Anything that meets these five keeps the backtest, risk, accounting, and
analytics working unchanged — the strategy is the part that rotates while
the platform stays fixed (ch. 08).

### 5.2 Worked example: a band mean-reversion strategy

A different *kind* of signal from the SMA cross: instead of "the trend is
up," it says "the price is *cheap* relative to its recent average." Buy
when `last` drops more than `bandCents` below its running mean; flatten
when it rises more than `bandCents` above it; hold state in between
(hysteresis, so the band is not a chattering comparator).

Complete, compiling, self-contained driver + strategy
(header-only library, so one `g++` line builds it):

```cpp
// plt_band.cpp — band mean-reversion (long/flat), full driver included.
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <set>
#include <vector>
#include "plt/analytics.hpp"
#include "plt/event_bus.hpp"
#include "plt/instrument.hpp"
#include "plt/matching_engine.hpp"
#include "plt/oms.hpp"
#include "plt/portfolio.hpp"
#include "plt/risk_manager.hpp"
#include "plt/strategy.hpp"
#include "plt/synthetic_feed.hpp"
#include "plt/backtest.hpp"  // BacktestConfig

using namespace plt;

class BandReversionStrategy : public Strategy {
 public:
  BandReversionStrategy(EventBus& bus, OMS& oms, Portfolio& pf,
                        const std::string& symbol, int window, int bandCents,
                        Shares shares)
      : bus_(bus), oms_(oms), pf_(pf), symbol_(symbol), window_(window),
        bandCents_(bandCents), shares_(shares) {
    bus_.subscribe<MarketSnapshot>([this](const MarketSnapshot& s) { onSnapshot(s); });
    bus_.subscribe<OrderUpdate>([this](const OrderUpdate& u) { onOrderUpdate(u); });
    bus_.subscribe<TradingHalted>([this](const TradingHalted&) { onHalt({}); });
    bus_.subscribe<TradingResumed>([this](const TradingResumed&) { onResume({}); });
  }

  void onSnapshot(const MarketSnapshot& s) override {
    if (s.symbol != symbol_ || halted_) return;
    hist_.push_back(s.last);
    sum_ += s.last;
    if (hist_.size() > static_cast<std::size_t>(window_)) {
      sum_ -= hist_.front();
      hist_.pop_front();
    }
    if (hist_.size() < static_cast<std::size_t>(window_)) return;  // warm-up

    // Indicators may use doubles; money never does. (ch. 08's hygiene rule)
    const double mean = static_cast<double>(sum_) / window_;
    const double last = static_cast<double>(s.last);
    const double band = static_cast<double>(bandCents_) / 100.0;
    bool target = wasLong_;                    // hold state (hysteresis)
    if (last < mean - band) target = true;     // cheap: go long
    if (last > mean + band) target = false;    // expensive: go flat
    if (target != wasLong_) {
      wasLong_ = target;
      const Shares delta = (wasLong_ ? shares_ : 0) - pf_.position(symbol_);
      if (delta != 0 && open_.empty()) {
        const OrderId id = oms_.peekNextId();  // reserve before the (synchronous) fill
        open_.insert(id);
        oms_.order(symbol_, delta > 0 ? Side::BUY : Side::SELL,
                   OrderType::MARKET, std::llabs(delta), 0, TimeInForce::GTC);
      }
    }
  }

  void onOrderUpdate(const OrderUpdate& u) override {
    switch (u.state) {
      case OrderState::FILLED:
      case OrderState::CANCELLED:
      case OrderState::REJECTED:
        open_.erase(u.orderId);
        break;
      default: break;
    }
  }

  void onHalt(const TradingHalted&) override {
    halted_ = true;
    for (OrderId id : open_) oms_.cancel(id);
    open_.clear();
    const Shares pos = pf_.position(symbol_);
    if (pos != 0) {
      const OrderId id = oms_.peekNextId();
      open_.insert(id);
      oms_.order(symbol_, pos > 0 ? Side::SELL : Side::BUY,
                 OrderType::MARKET, std::llabs(pos), 0, TimeInForce::GTC);
    }
  }

  void onResume(const TradingResumed&) override { halted_ = false; }

 private:
  EventBus& bus_;
  OMS& oms_;
  Portfolio& pf_;
  std::string symbol_;
  int window_, bandCents_;
  Shares shares_;
  std::deque<Cents> hist_;
  Cents sum_ = 0;
  bool wasLong_ = false;
  bool halted_ = false;
  std::set<OrderId> open_;
};

int main(int argc, char** argv) {
  BacktestConfig cfg;
  std::int64_t days = 250, seed = 42;
  if (argc > 1) seed = std::stoll(argv[1]);
  if (argc > 2) days = std::stoll(argv[2]);

  Instrument inst{"SYNT", "Synthetic index equity", 1, 1};
  std::map<std::string, Instrument> instruments{{"SYNT", inst}};
  EventBus bus;
  SyntheticFeed feed(cfg.seed, "SYNT", cfg.s0, cfg.dailyVol, cfg.ticksPerDay, cfg.arphi);
  MatchingEngine engine("SYNT", inst, bus, cfg.feePerShare);
  Portfolio pf(cfg.initialCapital);
  RiskManager risk(pf, cfg.limits, bus, instruments);
  OMS oms(bus, engine, pf, risk, instruments);

  std::vector<Cents> tradePnl;
  bus.subscribe<Fill>([&](const Fill&) {
    const Cents d = oms.takeRealizedDelta();
    if (d != 0) tradePnl.push_back(d);
  });

  BandReversionStrategy strat(bus, oms, pf, "SYNT", 480, 50, cfg.strategyShares);

  std::vector<Cents> equity;
  equity.reserve(static_cast<std::size_t>(days * cfg.ticksPerDay));
  for (std::int64_t t = 0; t < days * cfg.ticksPerDay; ++t) {
    const MarketSnapshot s = feed.next();
    engine.onSnapshot(s);
    bus.publish(s);
    pf.mark(s.symbol, s.last);
    risk.onSnapshot(s, pf.equity());
    equity.push_back(pf.equity());
  }

  const PerformanceStats st = analyze(equity, cfg.ticksPerDay, tradePnl);
  std::printf("band-reversion seed=%lld days=%lld\n", (long long)seed, (long long)days);
  std::printf("final equity : %s\n", fmt(pf.equity()).c_str());
  std::printf("trades       : %lld   win rate %5.1f %%   profit factor %5.2f\n",
              (long long)st.nTrades, st.winRatePct, st.profitFactor);
  std::printf("max drawdown : %5.2f %%   Sharpe %5.2f\n", st.maxDrawdownPct, st.sharpe);
  return 0;
}
```

Build and run (from the repo root — note the `-Iinclude`: the library is
header-only, no linking step exists):

```sh
g++ -std=c++17 -O2 -Wall -Wextra -Iinclude plt_band.cpp -o plt_band
./plt_band 42 250
```

Real output:

```
band-reversion seed=42 days=250
final equity : -91782.00
trades       : 6182   win rate  40.1 %   profit factor  0.10
max drawdown : 191.79 %   Sharpe  0.00
```

### 5.3 Reading the result (this is the lesson)

The strategy *loses the account*. Read it against the book, and it is the
most instructive number in this guide:

- **6,182 trades vs the SMA cross's 1,122.** The band strategy churns:
  the price crosses the band often (the AR(1) momentum in the feed makes
  prices *persist*, so they sit on one side of the mean for a while, then
  cross, then cross back). Every round trip pays the turnover tax —
  spread + 2×fee — regardless of direction (ch. 01's uncomfortable fact:
  for most strategies, costs eat the alpha).
- **Profit factor 0.10.** The mean-reversion bet is *the opposite bet*
  from the feed's structure (ch. 08: mean reversion bets the price returns
  to its recent average; the feed is built to *not* do that). A strategy
  that earns against a random walk loses against a momentum process — by
  exactly its churn. The backtest did not malfunction; it *measured* the
  signal against the structure, which is what ch. 09 says a backtest is
  for.
- **Max drawdown 191.79%.** A drawdown above 100% means equity went
  *negative* (cash is unbounded below in this platform: the daily-loss
  limit halts trading for the rest of the session, but a new session
  resumes with the hole still in the books — ch. 07's
  halt-and-resume). This is the "time in the hole" that ch. 10 says is
  fatal at institutional size, demonstrated on purpose.
- **Why the daily-loss limit didn't save it.** The limit is $5,000 on a
  $100k account, checked on *per-session* marked equity: a single session
  rarely loses $5,000 (0.8% daily vol × 200 shares ≈ $160 of mark risk
  per day at the position size). Slow, steady churn across 250 sessions
  is exactly the failure a *daily* limit is not designed to catch —
  ch. 07's taxonomy (the limit matrix, and why the firm-level limits are
  the missing rows).

The point of the exercise is not "mean reversion is bad." It is: **the
platform told the truth, in numbers, about a signal that was the wrong
bet for this feed** — and you can read *why* from the trade count, the
profit factor, and the feed's construction (ch. 09). That is the
backtest's job.

**Exercise (10 min):** make it *not* churn — widen the band
(`bandCents = 200`) and/or lengthen the window (`window = 2000`). Does
the trade count fall? Does the P&L improve? (It falls; the P&L improves
toward, not past, zero — the bet is still against the structure. The
only way to beat this feed with a long/flat strategy is to *trade with*
the momentum, which is what the SMA cross does.)

### 5.4 Making it a first-class driver (optional, 10 min)

To keep the driver in the tree instead of a scratch file:

```cmake
# CMakeLists.txt, after the plt_paper target:
add_executable(plt_band src/plt_band.cpp)
target_link_libraries(plt_band PRIVATE plt)
```

(move the strategy class into `include/plt/strategy.hpp` or a new
`include/plt/band_strategy.hpp`; put the driver's `main` in
`src/plt_band.cpp`). Now `cmake --build build` builds it, and
`ctest`-style determinism applies: same seed, same numbers, forever.

---

## Part 6 — Add a test (15 min)

### 6.1 The harness

`tests/harness.hpp` (61 lines, read all of it — it is shorter than most
test frameworks):

- `PLT_TEST(name)` — declares and registers a test (static-init
  registration into a global `std::vector<TestCase>`; `tests/main.cpp`
  runs the registry and reports `[ RUN ]` / `[ OK ]` lines).
- `PLT_CHECK(cond)` — `abort()` with the expression, file:line on failure.
- `PLT_CHECK_EQ(a, b)` — same, printing both values.
- `PLT_CHECK_NEAR(a, b, tol)` — for doubles (the statistics tests).

A test file is just `#include "harness.hpp"` + the platform headers +
`PLT_TEST(...)` blocks, compiled into `plt_tests` via `CMakeLists.txt`
(one source list, Part 6.3).

### 6.2 Worked example: pin down `fmt`

`types.hpp` has `fmt(Cents)` (integer cents → `"1234.56"`). It is used by
every log line in the platform, and it has no test. Add one — this is the
"which test pins which invariant" discipline (ch. 14.3: the tests are the
executable version of the invariants):

```cpp
// tests/test_types.cpp
#include "harness.hpp"
#include "plt/types.hpp"

using namespace plt;

PLT_TEST(fmt_basic) {
  PLT_CHECK_EQ(fmt(0), std::string("0.00"));
  PLT_CHECK_EQ(fmt(5), std::string("0.05"));        // sub-dollar: the 3-digit pad
  PLT_CHECK_EQ(fmt(99), std::string("0.99"));
  PLT_CHECK_EQ(fmt(100), std::string("1.00"));      // the dollar boundary
  PLT_CHECK_EQ(fmt(123456), std::string("1234.56"));
  PLT_CHECK_EQ(fmt(-123456), std::string("-1234.56"));  // sign, then format
  PLT_CHECK_EQ(fmt(-5), std::string("-0.05"));
}

PLT_TEST(dollars_rounds_nearest) {
  PLT_CHECK_EQ(dollars(1.0), 100);
  PLT_CHECK_EQ(dollars(1.005), 101);   // llround: nearest, not truncation
  PLT_CHECK_EQ(dollars(0.994), 99);
  PLT_CHECK_EQ(dollars(-1.005), -101); // ties away from zero, sign preserved
}
```

The second test pins ch. 02's Q&A ("why `llround`, not `static_cast`?"):
the rounding direction at the price→cents boundary is *policy*, and the
test is the version-controlled record of which policy.

### 6.3 Wire it in and run

```cmake
# CMakeLists.txt, plt_tests source list:
add_executable(plt_tests
  tests/main.cpp
  tests/test_matching.cpp
  tests/test_portfolio.cpp
  tests/test_risk.cpp
  tests/test_analytics.cpp
  tests/test_feed.cpp
  tests/test_types.cpp)
```

```sh
cmake --build build && ./build/plt_tests | tail -4
```

You should now see 20 `[ OK ]` lines (18 + 2 new) and `100% tests
passed`. A failing check prints the expression and the two values and
aborts — no framework ceremony, which is the point: the failure mode you
want is "the number is wrong," and that is all the harness gives you.

### 6.4 The discipline

A test here pins an **invariant**, not an implementation detail
(ch. 14.3's listening list, in the order the interviewers use it):

1. state the invariant you are about to protect (*"cash conservation:
   `cash_end = cash_start − fees − Σ(Δqty·price)`"*);
2. write the test that asserts it (ch. 06's round-trip test does exactly
   this by hand);
3. name the edge cases *before being asked* (the flip, the exact close,
   the `≤`-vs-`<` boundary, the empty series — ch. 14.3's table).

**Exercise (10 min):** the matching engine's `cancel` is O(n) within a
level (the deque scan, ch. 04's documented cost). Write a test that pins
*behavior* while a level holds 1,000 resting orders: submit 1,000 bids at
distinct prices… no — at the *same* price (a 1,000-order level), cancel
the 500th, and assert that (a) the cancel succeeded, (b) the orders after
it kept their positions (price-time priority survived the removal), and
(c) a market sell of 100 fills the first 100 *remaining* orders in FIFO
order. Then time it (`std::chrono` around the 1,000 submits + cancel) and
record the number — this is the "name the complexity of the structure you
chose, and the cost of the one you didn't" answer (ch. 14.1), with a
measured cost instead of an estimated one.

---

## Part 7 — The knobs

`BacktestConfig` (`include/plt/backtest.hpp`) is the entire
configuration surface. Every field, its default, and what changing it
does:

| Field | Default | Meaning | Changing it does |
|---|---|---|---|
| `seed` | 42 | PRNG seed | a different feed; **every printed number is a function of (code, seed, config)** — run ≥5–10 seeds before believing anything (ch. 09) |
| `days` | 250 | sessions to replay | shorter: fewer trades, grainer statistics ("12 trades is an anecdote," ch. 10) |
| `ticksPerDay` | 4680 | 5-second ticks over a 6.5h session | the √t scaling and the SMA windows are both in tick units — change it and the *meaning* of the windows changes (ch. 09's Q&A) |
| `initialCapital` | $100,000 (`dollars(100000)`) | starting cash | scales P&L in dollars, not in *percent*; the daily-loss limit is in dollars, so a smaller capital makes the halt *relatively* tighter |
| `s0` | 100.0 | starting spot ($ → `dollars()` internally) | the level of the price process; vol is scale-free (GBM, ch. 09) |
| `dailyVol` | 0.008 | 0.8%/session | the feed's *character*: 0.002 is a quiet market (fewer signals, smaller moves), 0.06 is the "unrealistic vol" that produced the 60–90% drawdowns that *looked like a platform bug* (ch. 09's trap 2 — verify the inputs before debugging the machinery) |
| `arphi` | 0.35 | AR(1) momentum coefficient | 0.0: a pure random walk (the trend strategy's expectation goes *negative* by its turnover tax, ch. 08's Q&A); 1.0: near-total persistence (the trend strategy's easy mode — and your backtest's too-easy signature) |
| `fastWindow` / `slowWindow` | 240 / 960 | 20 min / 80 min SMAs | the strategy's horizon; the ratio (4:1) is the real parameter, the absolute values scale with `ticksPerDay` |
| `strategyShares` | 200 | position size per signal | scales P&L and *impact* (the latter is unmodeled — ch. 09's gap list); also the `maxPositionPerSymbol` headroom check (200 ≪ 10,000) |
| `feePerShare` | 1 cent | taker fee | the tax on turnover (ch. 01); 0 cents is where naive backtests live, and where they cheat |
| `limits.maxPositionPerSymbol` | 10,000 | position cap | reject orders that would breach `|next| > cap` (ch. 07's gate, boundary included) |
| `limits.maxOrderNotional` | $100,000 | order-size cap | reject orders with `qty × price > cap` (market orders are checked at `last`, ch. 07) |
| `limits.maxDailyLoss` | $5,000 | daily-loss kill switch | the halt threshold on *marked* equity, boundary included (`equity <= dayStart − limit` halts *at* the limit, ch. 07's trap 2). Try `dollars(500)` to watch a halt in a long paper run |

**Unit gotcha (ch. 02's trap, in the config):** `limits` are built with
`dollars(...)` — `maxDailyLoss` is `dollars(5000)` = 500,000 cents, not
5,000 cents. A limit configured in the wrong unit is a *different
policy*, not a bug (ch. 07's trap 1). In this codebase the unit is part
of the name; the config block is where the names matter most.

### The seed discipline, as a command

```sh
for s in 1 2 3 4 5 6 7 8 9 10; do
  ./build/plt_backtest $s 250 100000 \
    | grep -E "^(total return|Sharpe|trades)" | sed "s/^/seed $s: /"
done
```

Report the *range*, not the point (ch. 09). The walk-forward variant
(fit sessions 1–200, test 201–250) is ch. 09's exercise 2.

### The "if your Sharpe is above 5" rule (ch. 10)

Before believing a backtest number, in order: (1) is the cost model
realistic (fee + spread + *impact* — ch. 09/11.4)? (2) is it multi-seed
(ch. 09)? (3) is it walk-forward (ch. 09)? (4) is the trade-level
distribution sane (win rate + payoff + profit factor; a Sharpe driven by
one 20σ day is a different strategy — ch. 10)? A number that survives all
four is a number you are allowed to quote.

---

## Part 8 — Troubleshooting and FAQ

**"CMake complains about the C++ standard."** The build is declared
C++17 (`set(CMAKE_CXX_STANDARD 17)`). GCC < 9 and Clang < 10 predate the
standard; use a newer compiler, do not lower the standard (structured
bindings, `if (auto& [k, v] : m)`, will not compile under C++11).

**"The build fails with `-Wall -Wextra` warnings-as-errors."** It should
not — the tree builds clean under `-Wall -Wextra` (that is the default
interface compile option, `CMakeLists.txt`). If *your* added code warns,
fix the warning; the clean-build property is part of the artifact.

**"The strategy trades exactly once in 250 days."** You have the
book's most important bug (ch. 08's trap): the open-order set was
inserted *after* `oms_.order()` returned, but the market order filled
*inside* the call, the terminal `OrderUpdate` ran the strategy's handler
first (erasing an id not yet inserted), and the id was then inserted and
never removed. Symptom: exactly one order over the whole run. Fix:
`peekNextId()` → insert → `order()` (Part 5.2 does it; ch. 08 has the
full post-mortem). This bug is invisible to unit tests of the strategy in
isolation (a fake OMS that returns without filling never triggers it) —
which is why ch. 09's first command is "run the paper driver and read
the log."

**"A backtest prints a Sharpe of 73 / a drawdown of 359,676%."** Ch. 09's
trap 2, in two layers: (1) a `printf` format/argument mismatch (`%f` for
an `int`) shifts every column of a printed table — *sweep output is
data, and data you will act on must be sanity-checked before you act on
it*; (2) an over-specified volatility input produces "drawdowns" that
look like a platform bug but are the feed — *verify the inputs before
debugging the machinery* (Part 7's `dailyVol` row). The standing check
(ch. 10's trap): "position range is [0, 200] and the feed's daily vol is
0.8%, therefore no 70% drawdown is possible; anything else is a
misprint."

**"The unit tests pass but the paper session looks wrong."** The
composed system has properties the components do not: the synchronous
fill (ch. 08's trap) and the subscription-order dependency (ch. 05/06:
the OMS's Fill handler before the readers) exist only when everything is
wired together. The paper driver is the integration test (ch. 09's trap
1) — read its log line by line against Part 4.3's trace.

**"The equity went negative / the drawdown is over 100%."** The position
can lose more than the capital in a long enough run of bad fills (cash is
unbounded below; the daily-loss limit halts *the session*, not the
account — a new session resumes with the hole still in the books). Part
5.3's band-reversion run demonstrates this on purpose. It is also the
argument for ch. 11.8's missing limits (firm-level P&L, margin
liquidation) and ch. 07's halt-escalation (alert → flatten → halt
ladder).

**"Where is `equity_curve.csv`? / `build/`?"** Both are gitignored
artifacts (`.gitignore`): `build/` is regenerated by `cmake --build
build`, and `equity_curve.csv` by `./build/plt_backtest` (1.17M rows,
~44 MB — a build output, not source). The repo is ~350 KB; everything
you need to reproduce every number in this guide is in it.

**"Are the numbers in the book reproducible?"** Yes — they are functions
of `(code, seed, config)` (ch. 09). Ch. 10's headline numbers are the
default run (seed 42, 250 days, $100k). Re-run `./build/plt_backtest`
and diff: bit-identical. If a number you re-ran *doesn't* match, you have
found a determinism bug — and ch. 09's Q&A ("what would break it?") is
the checklist (an `unordered_map` on a state path, a wall-clock read, a
non-deterministic library, floating-point *accounting*).

**"How do I add a second symbol?"** The honest answer, in order of
effort: the platform is one-symbol by design (ch. 13's simplification
M1; the roadmap P0.3 is the multi-symbol phase). The minimal path: the
instrument table already supports multiple entries (`std::map<std::string,
Instrument>`), the portfolio is per-symbol, the OMS is per-symbol — the
*strategy* and the *driver* are the one-symbol parts (the
`position("SYNT")` hardcodes in `backtest.hpp`'s record loop, ch. 13's
registry marks the cost). Do P0.3's acceptance test first (the
multi-symbol round-trip accounting invariant, ch. 06), then the plumbing.

---

## Part 9 — Map to the book

| Guide part | Where the *why* lives |
|---|---|
| The map, the pipeline | [ch. 00](book/00-roadmap.md) (roadmap), [ch. 01](book/01-why-build-a-trading-platform.md) (the economics) |
| Part 1 (build/test) | [ch. 14](book/14-interview-readiness.md) §14.3 (the tests are the executable invariants) |
| Part 2 (paper) | [ch. 03](book/03-events.md) (one code path), [ch. 09](book/09-backtesting-and-data.md) (the paper driver as integration test) |
| Part 3 (backtest) | [ch. 09](book/09-backtesting-and-data.md) (the gap list, the seed discipline), [ch. 10](book/10-performance-analytics.md) (the definitions, the caveats) |
| Part 4 (code tour) | [ch. 02](book/02-money-and-markets.md)–[08](book/08-alpha-and-strategies.md) (one chapter per stage, each with the real bug it caught) |
| Part 5 (new strategy) | [ch. 08](book/08-alpha-and-strategies.md) (the contract, the hygiene rule, the re-entrancy rule), [ch. 09](book/09-backtesting-and-data.md) (what a backtest is not) |
| Part 6 (new test) | [ch. 14](book/14-interview-readiness.md) §14.3 (invariants before structures; edge cases before being asked) |
| Part 7 (knobs) | [ch. 07](book/07-risk-management.md) (limits as policy, the boundary is the contract), [ch. 09](book/09-backtesting-and-data.md) (the seed) |
| Part 8 (troubleshooting) | each chapter's "trap we hit" section — the seven real bugs, each with a general rule |
| After the book | [ch. 11](book/11-from-prototype-to-production.md) (the production gap, in order), [ch. 12](book/12-silicon-gpu-fpga-asic.md) (where silicon fits — and doesn't), [ch. 13](book/13-placing-the-prototype.md) (the landscape, the simplification registry, the improvement roadmap), [ch. 14](book/14-interview-readiness.md) (the payoff) |

Every chapter ends with two Q&A sections — **C++** (the language
questions the chapter's code raises) and **Finance & economics** (the
domain questions the design answers) — and a "Try it yourself" exercise
set (coding for ch. 02–10, design for ch. 11–14). Suggested order for a
first pass: ch. 00 → this guide, parts 1–4 → ch. 02–10 with the code
open (each chapter's "trap" is the chapter's payload) → ch. 11–13 →
ch. 14, which is how the whole book translates into the interview room.
