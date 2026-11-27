# 00 — Roadmap: how this platform was built

This book is a build log: eight stages, each one a chapter, each one
leaving the platform compiling, tested, and runnable. Reading order is
stage order; every chapter says exactly what it added.

| Stage | Chapter | Code (files touched) | Test evidence | One-line summary |
|---|---|---|---|---|
| 1 | [02](02-money-and-markets.md) | `types.hpp`, `instrument.hpp` | (covered by later tests) | Money is integer cents; a security is a reference record |
| 2 | [03](03-events.md) | `events.hpp`, `event_bus.hpp` | (covered by later tests) | Everything that happens is an event on a typed bus |
| 3 | [04](04-matching-engine.md) | `matching_engine.hpp`, `order.hpp` | `tests/test_matching.cpp` (7 tests) | A limit-order book with price-time priority, fees, cancels |
| 4 | [05](05-order-management.md), [06](06-portfolio-accounting.md) | `oms.hpp`, `portfolio.hpp` | `tests/test_portfolio.cpp` (3 tests) | The client gateway; positions, average cost, realized/unrealized P&L |
| 5 | [07](07-risk-management.md) | `risk_manager.hpp` | `tests/test_risk.cpp` (3 tests) | Pre-trade limits + a daily-loss kill switch |
| 6 | [08](08-alpha-and-strategies.md) | `strategy.hpp` | (covered by integration runs) | A transparent SMA-crossover strategy, target-position execution |
| 7 | [09](09-backtesting-and-data.md) | `synthetic_feed.hpp`, `backtest.hpp`, `src/plt_paper.cpp` | `tests/test_feed.cpp` (2 tests) | A seeded feed; one driver that works for replay *and* paper |
| 8 | [10](10-performance-analytics.md) | `analytics.hpp`, `src/plt_backtest.cpp` | `tests/test_analytics.cpp` (3 tests) | Sharpe, drawdown, VaR/CVaR, trade stats |
| — | [11](11-from-prototype-to-production.md) | (design notes) | — | What a real trading system adds |
| — | [12](12-silicon-gpu-fpga-asic.md) | (design notes) | — | Where GPUs, FPGAs, and ASICs fit (and don't) |
| — | [13](13-placing-the-prototype.md) | (design notes) | — | How this compares to Nautilus/LEAN/others; every simplification; the improvement roadmap |
| — | [14](14-interview-readiness.md) | (design notes) | — | The payoff: how this book answers a trading-firm C++ interview — the "why" questions, whiteboard skeletons, and the numbers to quote |

## What "a trading platform" even means

A trading firm turns **opinions about prices** into **orders**, turns
orders into **positions**, and turns positions into **P&L** — while
continuously checking that the firm can still meet its obligations. That
sentence contains every component of this platform:

- *opinions about prices* → the strategy (stage 6), fed by market data
- *orders* → the OMS + matching engine (stages 3–5)
- *positions* → the portfolio (stage 4)
- *P&L* → accounting (stage 4) + analytics (stage 8)
- *can still meet its obligations* → risk (stage 5)

Two words the platform will keep using, defined once here: **equity** —
the account's current total value (cash plus positions valued at their
latest prices) — and **mark**: to value a position at its latest price.
**P&L** is profit and loss.

## Skills you are expected to have

- C++11-level C++ (pointers, references, `std::map`/`std::deque`,
  lambdas, templates used lightly) is enough to follow the book; the
  code itself is C++17 — the only feature beyond C++11 is structured
  bindings (`for (auto& [k, v] : m)`), which is flagged where it appears.
  No frameworks; the only external dependency in the whole project is
  the C++ standard library.
- High-school probability is enough for the statistics chapters; the
  formulas are given as code first, prose second.
- You do **not** need to know how exchanges work — that is exactly what
  chapters 02 and 04 teach.

## How to read each chapter

1. **What this stage builds** — the contract (what the component is
   allowed to do, and what it promises).
2. **The code** — short excerpts with commentary; the full source is the
   ground truth, the excerpts are the map.
3. **Knowledge boxes** — the finance/economics that justifies the design
   decisions: market microstructure, why floating point is banned from
   money, why price-time priority exists, what a kill switch is for, what
   a backtest is *not*.
4. **The trap we hit** — each chapter ends with the real bug found while
   building that stage, and what it teaches. (These bugs are not
   dramatized; they are the ones that actually happened.)

## Conventions

- **Money** = integer `Cents` (1/100 currency unit). **Shares** = signed
  integer. **Time** = integer ticks and 1-based session numbers.
- "the client" = this platform's single trading account. A real firm has
  many accounts, sub-accounts, and venues; the architecture here extends
  naturally (one `OMS`+`Portfolio`+`MatchingEngine` per venue/account) but
  we keep one.
- Numbers printed by `plt_backtest` are seed-specific. Re-run with another
  seed before believing anything; chapter 09 explains why single-seed
  results are the #1 source of self-deception in quant research.
