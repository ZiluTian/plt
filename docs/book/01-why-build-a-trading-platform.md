# 01 — Why build a trading platform? (a trading-firm primer)

> *Stage 0. No code yet — just the map. If you already work in (or have
> read carefully about) a trading firm, skim and jump to chapter 02.*

## The economics of trading

A trading firm makes money from **three** sources, and every design
decision in this book can be traced to one of them:

1. **Alpha** — earning from being right about price direction or from a
   statistical edge. The strategy component exists to capture this.
2. **Liquidity provision / market making** — earning the bid-ask spread by
   standing ready to buy from and sell to other participants. This platform
   does not do this (it is a *taker* — the side that takes liquidity from
   the book rather than offering it; defined in chapter 04), but the matching
   engine models the world a market maker lives in, and the cost model
   (half-spread + fee) is exactly the cost a taker pays to a market maker.
3. **Risk transfer and intermediation** — in a broader firm, converting
   client risk into house risk, or vice versa. Out of scope here.

The uncomfortable fact for newcomers: for most retail-style strategies,
**costs (source 2, paid) eat source 1**. The spread, the fee, and market
impact are a *tax on turnover* (how fast a strategy trades in and out of
positions). A strategy that trades 4–5 times a day and earns 0.1% per
winning *round trip* (open a position, then close it) is fighting a
0.05–0.1% per-side tax.
This platform models that tax explicitly (1 cent/share fee + 1–3 cent
half-spread) precisely so you can see strategies die from it in the
backtest rather than live.

## What a "systematic" desk looks like

The pipeline this prototype mirrors:

```
research (notebooks) --> backtest --> paper/sim --> small live --> scale
     ^_________________________________________|  (re-verification at every step)
```

- **Research**: hypotheses about price behavior, tested on historical data.
- **Backtest**: the hypothesis run through a *deterministic replay* of
  history, including realistic costs. A backtest is a simulation, and like
  all simulations it is only as good as the gaps between it and reality
  (chapter 09 lists the gaps).
- **Paper**: the identical code running against *live* market data with no
  real money. This catches everything the backtest's data assumptions got
  wrong: feed gaps, sequence problems, latency, exchange quirks.
- **Live, small**: real money, tiny size. Catches what paper can't:
  actual fill quality, actual slippage, real failure modes (a wrong fill
  report, a stale session).
- **Scale**: only after the live track record matches the backtest's
  distribution of P&L.

Notice that **backtest and paper share all code**. That is not a
convenience; it is a correctness requirement. If the backtest uses
different logic than live, you are not verifying your strategy, you are
verifying a different program. Chapters 03 and 09 make this the central
architectural constraint.

## Roles in a trading firm (and in this codebase)

| Role | Job | Lives in |
|---|---|---|
| Quant researcher | finds and measures alpha | `strategy.hpp` (and the notebooks that produced it) |
| Systems/execution engineer | makes orders fast, correct, observable | `matching_engine.hpp`, `event_bus.hpp` |
| OMS engineer | order lifecycle, reconciliation, audit | `oms.hpp` |
| Risk engineer | limits, kill switch, exposure reporting | `risk_manager.hpp` |
| Quant developer (you) | the whole glue | everything |

Two notes for the future employee:

- **Risk is a separate function, not a check inside the strategy.** Even
  if the strategy "knows" its limits, the gate must sit *between* the
  strategy and the exchange, owned by someone else. In this codebase that
  separation is `OMS -> RiskManager.check() -> engine.submit()`.
- **Observability is a feature.** `plt_paper` logs every order, fill, and
  risk event. A real system's logs are what you read at 4 a.m. when
  something is wrong. Boring logging now is cheap; dramatic logging later
  is a post-mortem.

## What "prototype" buys you, and costs you

Building the *whole* pipeline (data → strategy → risk → orders → fills →
accounting → stats) at prototype scale means:

- every integration bug is findable in minutes (it is a single process);
- the architecture (event bus, OMS, risk gate) is the *real* architecture
  — the production version is a scaling-up, not a redesign (chapter 11);
- the failure modes you meet are the real ones, just at lower stakes.

What it costs you: realism of the market (synthetic feed), scale
(single-threaded), and completeness (one symbol, one account, one venue).
Each cost is called out where it matters.

## Where to go next

- Chapter 02: the two nouns of the business — **money** and **markets** —
  and why the first is stored as an integer.
- Chapter 03: the verb — **events** — and the bus that carries them.
