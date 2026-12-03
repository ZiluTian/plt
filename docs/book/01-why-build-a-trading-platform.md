# 01 — Why build a trading platform? (a trading-firm primer)

> *Stage 0. No code yet — just the map. If you already work in (or have
> read carefully about) a trading firm, skim and jump to chapter 02.*

**Learning goals.** By the end of this chapter you should be able to:

- name the three sources of revenue for a trading firm, and say which one
  this platform targets (and which one it models the *cost* of);
- describe the research → backtest → paper → live pipeline, and state why
  backtest and live must share all code (a correctness requirement, not a
  convenience);
- map each desk role (quant researcher, execution engineer, OMS engineer,
  risk engineer) to a file in this repo;
- state what "prototype" buys you (the real architecture, at low stakes)
  and what it costs (realism, scale, completeness).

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

## Q&A: C++ (and systems)

*This chapter has no code yet, so these are the language/platform
questions the whole build will keep coming back to.*

**Q: Why C++ for a trading platform, rather than Rust, Java, or Python?**
Three reasons, in order of weight: (1) the desks' hiring pool and codebases
are mostly C++ — the language is the interface to the job, not just to the
machine; (2) C++17's zero-cost abstractions — the event bus, the
containers, the strategy's running sums — cost exactly what you wrote
(the documented exceptions, like the payload's `std::string`, are named
where they occur, ch. 03); (3) the standard library is the *only*
dependency — no runtime to ship, no GC pauses on the hot path, no framework
deciding your architecture for you. Rust is the strongest alternative
(ch. 13 compares it against Nautilus's core); nothing in this architecture
is C++-specific (ch. 13.3's language-tier note).

**Q: Why is the library header-only, and what does that cost?**
`add_library(plt INTERFACE)` plus `include/plt/` means every driver and
test just `#include`s; there is no separate library build to keep in sync,
and "the code is the documentation" holds literally — the comments in the
header are the first thing a reader meets (ch. 03's `subscribe` comment
exists for a reader who never opens the book). The cost: every translation
unit that includes `backtest.hpp` pays the full include-and-instantiate
price (that header transitively pulls in nearly the whole platform), and
ODR is the compiler's job to police across translation units. At prototype
scale, compile time is the only real cost — and it is seconds.

**Q: Where would a framework (Nautilus, LEAN, Freqtrade) sit in this
picture?**
A framework is the *production surface* — venues, data catalog,
persistence, the venue adapters (ch. 13's axis list) — around the kernel
this book builds by hand. Building the kernel first means every
architecture decision (the event vocabulary, the one-code-path property,
the single writer of cash) is visible and argued; the framework is what
you *adopt* once the kernel is understood (ch. 13.6's adopt-vs-build line).
The one place the framework beats the prototype today is the surface it
already ships: venue adapters and a data catalog you would otherwise build
yourself.

**Q: What does "one code path for backtest and live" mean at the level of
API design?**
It means the strategy's dependencies are *interfaces the driver satisfies*:
ticks arrive as `MarketSnapshot` events on an `EventBus`, and orders go out
through an `OMS` (ch. 03, 08). The backtest and paper drivers differ only
in who *generates* the `MarketSnapshot`s (ch. 09) — the strategy cannot
tell replayed ticks from fresh ones. Any design that lets the strategy
`#include "matching_engine.hpp"` directly (ch. 03's anticipatory trap)
breaks the property, and it breaks *visibly* — in review, at the include
line — not later, in the P&L.

## Q&A: Finance & economics

**Q: A strategy trades 4–5 times a day and earns 0.1% per winning round
trip. What is it actually fighting?**
The tax on turnover: spread + fee per side, plus impact (unmodeled here,
ch. 09). On this platform a round trip costs ~2 cents of fee + ~2–6 cents
of half-spread on a $100 instrument — 2–6 bps per side (ch. 02's bps
box), so 4–8 bps per round trip before impact. Against a 10 bps gross
edge, half or more is paid to the market maker before a single unit of
alpha counts (ch. 01's opening: costs eat alpha for most retail-style
strategies). The platform prices that tax explicitly (1 c/share fee +
1–3 c half-spread) so strategies *die from it in the backtest rather
than live* (ch. 01).

**Q: Why must backtest and paper run the same code? Is it just nice to
have?**
No — it is a correctness requirement (ch. 01's pipeline section, stated
as a load-bearing constraint by ch. 03 and 09). If the backtest uses
different logic than live, you are not verifying your strategy, you are
verifying *a different program* — and every gap between the two programs
is a place where the live P&L diverges from the backtest P&L for a reason
you cannot attribute. The production-grade version of the same idea is
LEAN's parallel out-of-sample backtest: run the *same* algorithm against
the logged live day and diff the equity curves (ch. 13.3) — a technique
that only means anything if "the same algorithm" is literally the same
code.

**Q: What is alpha, in a sentence that survives contact with a fee
schedule?**
Alpha is the edge *after the cost of getting in and out*: a signal whose
edge per round trip exceeds spread + fee + impact at the strategy's
turnover (ch. 01's three sources; ch. 09's gap list). Most "strategies"
in the wild are signals whose edge is *below* that tax — the backtest with
costs is where they die, and the cost model existing at all (ch. 02/04/09)
is what makes the death visible instead of silent. The guide's
band-reversion run (a 40% win rate, profit factor 0.10, account blown by
churn) is the tax, measured.

**Q: Why is risk a separate function (a separate team), not a check inside
the strategy?**
Separation of duties: the person most motivated to argue the limit is
wrong *in the moment* is the person who chose the strategy (ch. 07's
knowledge box — the org-chart argument). Structurally: the gate must sit
*between* the strategy and the market, owned by someone else, and be
re-testable against any future strategy. In this codebase that is
`OMS → RiskManager.check() → engine.submit()` — the strategy never sees
the engine, and the risk manager knows nothing about *why* an order exists
(ch. 07: "if your risk check lives inside your strategy, you do not have
risk management; you have a preference").

## Try it yourself

1. Open `src/plt_paper.cpp`. Find the line where the *driver* (not the
   strategy) decides a session boundary, and the line where the strategy
   decides to flatten. Which component owns the **halt policy** and which
   owns the **flatten**? (Ch. 07: policy is owned by risk, execution is
   owned by the strategy — the split that makes the halt independent of
   the strategy working.)
2. In the README's architecture diagram, trace the single path from a
   strategy idea to an executed fill: name each component in order, and
   say which one can *reject* the order (and with what state the order
   ends up in the client table — ch. 05's lifecycle).
3. No-code experiment: run `./build/plt_paper 1 42` and
   `./build/plt_paper 1 7` (one session, two seeds). List three things
   that differ and one thing that *cannot* differ (the fee per share, the
   position limit, the strategy's windows — the *config*; versus the
   fills, the P&L — the *seed*). This is ch. 09's "(code, seed, config)"
   made concrete.

## Where to go next

- Chapter 02: the two nouns of the business — **money** and **markets** —
  and why the first is stored as an integer.
- Chapter 03: the verb — **events** — and the bus that carries them.
