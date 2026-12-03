# PLT — a C++ trading platform, built in stages

PLT is a small but **complete** trading platform written in modern C++17,
built from first principles in eight stages, each one backed by unit tests
and a chapter in [`docs/book/`](docs/book/).

It is designed as a learning artifact — a **tutorial** — with two halves:

- **The bench** — [`docs/GUIDE.md`](docs/GUIDE.md), a detailed hands-on
  guide: build, run, read the output, follow a dollar through the code,
  add your own strategy, add your own test, turn the knobs. ~90 minutes,
  every output real.
- **The log** — the book in [`docs/book/`](docs/book/): the *why* behind
  every line, one chapter per stage, each with learning goals, the real
  bug that stage caught, and closing **Q&A on C++ and on
  finance/economics** plus a "try it yourself" exercise set.

A quant engineer working through the guide while reading the book should
be able to answer "why is it built this way?" at every step.

```
            market data (L1)
                   |
                   v
            +--------------+      +----------------+
            |  EventBus    |<---- | SyntheticFeed  |  (or a real L1/L2 feed)
            +------+-------+      +----------------+
                   | publish
      +------------+------------+------------+
      |                          |            |
      v                          v            v
+-------------+   +------------------+   +------------+
|  Strategy    |-->|      OMS         |-->|  Risk Mgr  |  (pre-trade gate)
| (SMA cross)  |   | ids, table, cash |   +-----+------+
+-------------+   +----------+-------+         |
      ^                    |  submit           | allow
      | fills, updates     v                    v
      |             +---------------------+
      +-------------|    MatchingEngine   |  (limit order book,
        (events)    |  price-time priority|   fees, cancels)
                    +---------------------+
                          | fills
                          v
                    +------------------+
                    |     Portfolio    |  (positions, avg cost, cash, MTM)
                    +------------------+
                          | equity
                          v
                    +------------------+
                    |  Risk Mgr (post- |  (daily-loss kill switch)
                    |  trade, halting) |
                    +------------------+
```

## What you can run

| Command | What it does |
|---|---|
| `cmake -B build && cmake --build build` | build everything (header-only lib, no dependencies) |
| `ctest --test-dir build` | 18 unit tests (matching, accounting, risk, analytics, feed) |
| `./build/plt_backtest [seed] [days] [capital$]` | replay 250 synthetic sessions through the full platform, print performance stats, write `equity_curve.csv` |
| `./build/plt_paper [sessions] [seed]` | a "paper trading" session with live logging of every order, fill, risk event |

Both drivers use the **same platform code**; only the tick source differs
(replayed vs. fresh). That property — one code path for backtest and live —
is the central architectural decision, and it gets its own chapter
([03](docs/book/03-events.md)).

## Layout

```
include/plt/
  types.hpp           integer-cents money model          (stage 1)
  instrument.hpp      security reference data           (stage 1)
  events.hpp          event payloads                    (stage 2)
  event_bus.hpp       single-threaded pub/sub           (stage 2)
  matching_engine.hpp limit-order book + fees           (stage 3)
  oms.hpp             order management                  (stage 4)
  portfolio.hpp       positions, cash, P&L              (stage 4)
  risk_manager.hpp    pre-trade gate + kill switch      (stage 5)
  strategy.hpp        SMA-crossover strategy            (stage 6)
  synthetic_feed.hpp  seeded GBM+AR(1) L1 feed          (stage 7)
  backtest.hpp        backtest driver                   (stage 7)
  analytics.hpp       Sharpe, drawdown, VaR, ...        (stage 8)
src/
  plt_backtest.cpp    backtest CLI
  plt_paper.cpp       paper-trading CLI
tests/                self-contained test harness + 18 tests
docs/book/            the book (one chapter per stage + glossary)
```

## Reading the code

The headers are written for a reader who knows C++ but not trading: every
non-obvious idiom is commented in place — the `Fn&&` forwarding reference
and type-erased handler storage in `event_bus.hpp`, the integer-cents
rounding boundaries in `types.hpp` and `synthetic_feed.hpp`, the two
different risk-boundary choices (strict vs. inclusive) in
`risk_manager.hpp`, the price-time book structure and its documented
costs in `matching_engine.hpp`, the 252/√-time annualization and the
VaR/CVaR order statistics in `analytics.hpp`. Each comment points at the
book chapter that carries the full reasoning; the book's chapters are,
in turn, the build log of exactly these files.

## The book

Start with [00 — Roadmap](docs/book/00-roadmap.md), which maps every stage
to its chapter, code, and tests, and tells you which chapters you can skip
if you already know the material. Then work the [detailed
guide](docs/GUIDE.md) for the hands-on half (build, run, follow a dollar
through the code, add a strategy, add a test).

The chapters double as the build log: each one explains what was added,
*why*, and the quant/finance knowledge that justifies it — market
structure, fixed-point money, price-time priority, the order lifecycle,
average-cost accounting, risk limits, signal design, backtest pitfalls,
and performance statistics. Every chapter follows the same shape: learning
goals → the contract → the code → knowledge boxes → the real bug that
stage caught → **Q&A (C++)** → **Q&A (Finance & economics)** → a
"try it yourself" exercise set, so the book works both read-through and
looked-up.
Chapters [11](docs/book/11-from-prototype-to-production.md),
[12](docs/book/12-silicon-gpu-fpga-asic.md), and
[13](docs/book/13-placing-the-prototype.md) are design-note appendices
(no code): the production gap list; where GPUs, FPGAs, and ASICs fit in
the architecture (the short answer: FPGAs inside the decision stages,
GPUs on the research farm, silicon nowhere the strategy's horizon
doesn't pay for it); and how this prototype compares to existing
platforms (Nautilus Trader, QuantConnect LEAN, Freqtrade, Hummingbot,
QuickFIX, the vectorized research engines) — including a complete
registry of every simplification made and a phased, test-accepting
improvement roadmap. [Chapter 14](docs/book/14-interview-readiness.md)
is the payoff chapter: how the codebase translates into a trading-firm
C++ interview — the "why" questions it answers, whiteboard problems it
is a reference solution for, and the numbers to be able to quote from
memory.

## Honest limitations (read before quoting any number)

- The feed is **synthetic** (seeded GBM with an AR(1) momentum term and
  drift regimes). It is a price process, not a market: no order flow, no
  queueing, no adverse selection. Results are what the strategy earns
  *against the feed's structure*, which we deliberately make trend-y so a
  trend strategy has something to find.
- Costs are a flat 1 cent/share plus a 1–3 cent half-spread. Real costs
  also include market impact (which grows with size), rebates, and spread
  widening in fast markets.
- Everything runs single-threaded and in-process. Chapter 11 maps the
  gap between this prototype and a production system (multi-threading,
  kernel bypass, reconciliation, failover).
- If your backtest prints a Sharpe ratio above ~5, it is almost certainly
  a bug or a data leak — even here, on a feed designed to be easy.
