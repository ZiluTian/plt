# 13 — Placing the prototype: a comparison with existing platforms

> *Design-notes chapter, like 11–12. The landscape below is accurate as of
> writing (2026); open-source trading frameworks change fast — treat
> specific feature lists as snapshots and the comparison *axes* as the
> durable part.*

## How to read this chapter

Compare platforms on **axes**, not names. The axes are stable; the
features move. A platform is a point in this space:

1. **Role** — research engine / backtest+live engine / live-first bot / venue infrastructure
2. **Execution model** — vectorized (batch) vs. event-driven (streaming)
3. **Backtest↔live code sharing** — none / same engine / same *kernel* + swapped clients
4. **Concurrency philosophy** — single-threaded-deterministic vs. multi-threaded-throughput
5. **Coverage** — venues × assets × order types
6. **State durability** — ephemeral vs. logged vs. reconciled
7. **Verification regime** — unit tests / replay / parallel out-of-sample (OOS)
8. **Cost realism** — what the backtest charges

The prototype is a deliberate point: *minimum complete pipeline, every
line justified by a chapter.* Everything in this chapter either
justifies a simplification or lands on the improvement roadmap
(§13.6).

## 13.1 The landscape, in five categories

| Category | Examples | What they are |
|---|---|---|
| **Production engines** (backtest + live, one architecture) | **Nautilus Trader** (Rust core, Python control plane), **QuantConnect LEAN** (C#/.NET, Python via Python.NET) | The full machine: data, OMS, risk, accounting, adapters, persistence. This is the category the prototype is a *pedagogical skeleton of*. |
| **Live-first bots** | **Freqtrade** (crypto), **Hummingbot** (market making) | Strategy frameworks around exchange APIs; paper mode as the pre-live gate; execution realism comes from the exchange, not the framework. |
| **Research / vectorized engines** | **Zipline(-reloaded)**, **vectorbt** | Backtest-only, batch-oriented, fast for screening; no live path by design. |
| **Venue infrastructure** (not platforms, but what a platform sits on) | **QuickFIX** (FIX engine), **ccxt** (unified exchange-API library), commercial feed handlers (Solaris-class), **Rithmic/CQG** (data + routing) | The wire layer: sessions, resends, gap-fill, protocol decode. Chapter 11.5's "what a real OMS talks to." |
| **Commercial suites** | Murex (repo/rates; *repo* = a short-term, collateralized loan), Charles River (perpetual P&L), Refinitive/Bloomberg (data + EMS) | Multi-year, multi-entity, compliance-shaped; the "enterprise" end of the coverage axis. Named for completeness; not a building block. |

Two more shapes, one sentence each: **OpenBB** is a research/data
aggregator (no execution); **vn.py (VeighNa)** is a Python
event-driven framework whose event-engine/gateway/app split looks the
most like this book's component split, and is worth reading as a
"Python edition of the same idea."

## 13.2 The axes, filled in

| Axis | **PLT (this book)** | **Nautilus Trader** | **QuantConnect LEAN** | **Freqtrade** | **Hummingbot** | **vectorbt / Zipline** |
|---|---|---|---|---|---|---|
| Role | learning artifact | production engine | production engine | crypto bot | market-maker bot | research engine |
| Core language | C++17 | Rust (+ Python) | C#/.NET (+ Python) | Python | Python | Cython/NumPy |
| Exec model | event-driven, streaming | event-driven, streaming (nanosecond-resolution clock) | event-driven, streaming ("Time Frontier") | bar-based (candles) | event-driven, live-first | vectorized (batch) |
| Backtest↔live sharing | one driver, two tick sources | **one kernel**, swapped data/exec clients; + *sandbox* (live data, sim execution) | same algorithm, streaming in both | backtest + dry-run + live | live + paper | backtest only |
| Concurrency | single-threaded, synchronous (determinism) | single-threaded event loop (by design) + async I/O off-thread | **multi-threaded**; fills arrive from the brokerage thread | single process | single process | NumPy-parallel |
| Venues | 0 (simulated in-process) | ~15 adapters (crypto CEX/DEX, IB (Interactive Brokers), FX, futures, options; CEX = centralized, DEX = decentralized exchange) | many brokerages | via ccxt (many CEX/DEX) | many CEX/DEX | 0 |
| Assets | 1 synthetic equity | multi-asset (incl. options, futures) | equities, options, futures, FX, crypto, CFD | crypto | crypto | mostly equities |
| Order types | LIMIT/MARKET, GTC/IOC | full set: IOC/FOK/GTC/GTD/DAY/ATO/ATC, post-only, reduce-only, iceberg, OCO/OUO/OTO | full set | market/limit/stop/trailing | market-making quoting (quotes both sides) | simulated |
| Risk | 3 limits + kill switch | RiskEngine pre-trade checks | brokerage models + margin models | drawdown/stop controls | inventory limits | none |
| OMS | client table, 1 venue, no persistence | full order state machine + reconciliation | full + reconciliation | order tracking | order tracking | none |
| Accounting | avg-cost, 1 currency, no margin | full multi-venue portfolio | full: corporate actions, margin, settlement timing (T+N), option assignment | P&L tracking | wallet-aware (hot/cold) | returns only |
| Data | synthetic (seeded) | Parquet/Arrow catalog + adapters | curated datasets + custom feeds | exchange history via ccxt | live exchanges | historical files |
| Cost model | flat fee + random spread | configurable **fill / fee / latency / order-book models** | slippage + impact + fee models, per brokerage | exchange fee schedule | spread capture (maker) | none/param |
| Durability | none | persistent (Parquet, optional Redis) | persistent | sqlite | persistent | none |
| Maker support | engine supports rests; platform never uses them | yes (market-making strategies) | yes | limited | **the primary use case** | no |

Abbreviations not defined earlier: *GTD* (good-'til-date), *ATO/ATC*
(marketable at the open/close), *OCO* (a pair of orders where filling one
cancels the other), *MM* (market making), and *T+N settlement*: the trade
date is T; the actual transfer of cash and shares settles N business days
later — US equities moved T+3 → T+2 (2017) → T+1 (2024), so any doc that
says "T+3" is describing the past.

Read down the PLT column and the pattern is exactly the book's thesis:
*every cell is "minimum viable," and each minimum is a chapter.*

## 13.3 Deep comparisons

### PLT vs. Nautilus Trader — the closest relative, at different altitudes

The two architectures are nearly twins, which makes Nautilus the best
mirror:

- **Same core conviction, same core choice.** Nautilus's engine is
  *"single-threaded by design; the message bus explicitly requires
  calls from the same thread as the event loop; handlers execute
  synchronously in priority order, eliminating concurrency within the
  engine boundary"* — this book's event bus (chapter 03) is the same
  decision, with registration order in place of priority order.
- **Same "one kernel" structure, formalized more cleanly.** Nautilus
  puts `NautilusKernel` (cache, portfolio, data engine, exec engine,
  risk engine, message bus, clock) under both `BacktestEngine` and
  `LiveNode`, and draws an explicit **substitution boundary**: in
  backtest, data and execution clients route into a *SimulatedExchange*
  with configurable **fill model, fee model, latency model, and
  order-book model**; in live, the same clients route into venue
  adapters. *"Everything below that boundary runs identical code."*
  This book's `Backtester` wiring (chapter 09) is the same boundary at
  prototype scale — the gap is that Nautilus's simulated exchange is a
  *parameterized component* (fill/fee/latency are first-class,
  swappable) while ours has the fee and spread hardcoded into the
  engine (roadmap item §13.6-P0.2).
- **The one environment this platform lacks: *sandbox*.** Nautilus has
  three contexts — *backtest* (history, simulated execution),
  *sandbox* (**real-time data, simulated execution**), *live* (real
  data, real execution). This book's "paper" mode is *synthetic* data +
  simulated execution; the true sandbox — a live feed with a simulated
  venue — is the missing rung between the backtest and real money, and
  it is cheap to add once a real feed exists (roadmap §13.6-P1.2).
- **Scale of coverage.** ~15 venue adapters, multi-asset including
  options and futures, full order-type set with contingencies, a
  Parquet/Arrow data catalog, optional Redis persistence, an external
  message bus (JSON/MessagePack/Cap'n Proto/SBE), and a pure-Rust mode
  for mission-critical deployments. PLT: one synthetic instrument, two
  order types, no persistence. The *shape* matches; the *surface* is
  the entire book.
- **Language tier.** Rust core in 2026 vs. C++17 here. Same
  performance tier, different ecosystem gravity; the book chose C++
  partly because it is the language most trading desks already read.
  Nothing in the architecture depends on the choice.
- **What PLT has that Nautilus prices differently: the explanation.**
  Nautilus's docs are excellent but assume the concepts. This book
  *derives* each component from first principles and ends each chapter
  with the real bug it caught. Use Nautilus to *build*; use this book
  to understand *why the machine is shaped that way*.

### PLT vs. QuantConnect LEAN — the full-stack pole, with the opposite concurrency philosophy

- **Scale.** The broadest open coverage of the group: equities,
  options, futures, FX, crypto, CFDs at tick→daily resolutions;
  survivorship-bias-free curated datasets; 200+ indicators; universe
  selection (to avoid selection bias); portfolio-construction models
  (equal weight, mean-variance, Black-Litterman); margin models,
  settlement timing (T+N business days after the trade), option
  assignment (when a sold option is exercised against you);
  **corporate actions (splits, dividends, delistings) processed inside
  the event loop**;
  pluggable brokerage *models* that simulate fees, order support, and
  even API-behavior quirks.
- **The determinism tradeoff, stated openly.** LEAN is
  *multi-threaded*: it "attempts to consume as much CPU as possible,"
  and in live trading **order events are triggered immediately from
  the brokerage thread (asynchronously)** to minimize latency — with
  the recommendation to "use thread-safe collections or locks."
  Nautilus and PLT both refuse this deal: single-threaded, synchronous,
  determinism over throughput. LEAN's philosophy buys speed at the
  price of the *bit-reproducible backtest* that chapters 03 and 09
  treat as load-bearing; its answer to the resulting
  backtest-vs-live gap is a different mechanism — run an **out-of-sample
  backtest in parallel with the live run** and reconcile the two equity
  curves ("a perfectly reconciled algorithm has an exact overlap
  between live and OOS equity curves"). That is a genuinely elegant
  production technique, and it is a roadmap item (§13.6-P1.5) in
  disguise: *replay the logged live day through the backtester and
  diff the curves.*
- **Streaming as no-look-ahead, made a contract.** LEAN's docs draw the
  line this book draws in chapter 09, in stronger terms: batch
  backtests "load all data into an array… it is easy to introduce
  look-ahead bias. Most home-grown analysis tools are batch systems";
  LEAN instead *streams* data "in fast-forward mode" so the algorithm
  "can't access price data beyond the **Time Frontier**." The PLT
  per-tick sequence (market moves → strategy → mark → risk → record)
  is the same contract at prototype scale; "Time Frontier" is the name
  a production system gives it.
- **Language.** C#/.NET core with Python algorithms via Python.NET;
  Apache 2.0; runs on-prem or on QuantConnect's cloud (co-located
  servers — physically in the exchange's data center — and a dataset
  market). The cloud offering is a *distribution*
  model, not an architecture one — worth remembering when a comparison
  table starts to look like a product review.

### PLT vs. Freqtrade / Hummingbot — live-first, different abstractions

- **Freqtrade** (crypto): a strategy is a Python class over *bars* (a
  *bar*/candle: one fixed-interval summary of the market, e.g. each
  1-hour open/high/low/close); `populate_indicators` / entry-exit trend, backtest + **dry-run** +
  live, `ccxt` for exchange connectivity, hyperopt for parameter
  search, FreqAI for ML strategies, Telegram/webhooks for control.
  Two lessons: (a) **the bar-based strategy API is a deliberate
  abstraction dial** — it sacrifices tick-level execution realism for
  strategy clarity, which is the right trade for a weekly-horizon
  crypto strategy and the wrong one for this book's tick-level
  teaching; (b) **dry-run as the pre-live gate** is exactly this
  book's paper mode, industrialized.
- **Hummingbot** (market making): live-first, many CEX/DEX connectors,
  strategies that *quote* both sides (pure MM, cross-exchange MM,
  arbitrage), and a **hot/cold wallet split** — order-placement keys
  separated from withdrawal keys, so a compromised execution path
  cannot move principal. That split is the kill-switch idea
  (chapter 07) applied to *credentials*: policy (halt) and execution
  (trade) get different trust boundaries. A design this platform
  never needed at prototype scale and would need the day real keys
  exist (roadmap §13.6-P3).

### The vectorized pole: vectorbt / Zipline, and why the book went event-driven

Vectorized engines (NumPy/Cython over full dataframes) are *fast* —
often 10–100× faster than an event loop for screening hundreds of
parameter sets — and they have a real job: **research**. But they pay
for speed with two things this book treats as correctness:

1. **Look-ahead is a property of the data layout, not a bug you avoid.**
   In a vectorized backtest the whole history is an array; a feature
   computed on the full column (a normalization, a rolling window that
   "warms up" on pre-window data, a cross-sectional rank) silently uses
   the future. Chapter 09's per-tick sequence makes look-ahead
   *effortful* by construction; LEAN's "Time Frontier" is the same
   idea with a name.
2. **Execution realism is a scalar you fake, not a process you
   simulate.** Fill price, fees, and slippage are vectorized *models*
   (`fill = close × (1 + slippage)`), which is fine for screening and
   wrong for the question "would this order, at this size, on this
   book, have filled at this price." The event-driven matching engine
  (chapter 04) answers the second question; the vectorized engine
   answers the first ("which 20 of 400 parameter sets deserve
   event-driven verification").

The mature workflow is both: **screen vectorized, verify
event-driven** — and notice that this is exactly the co-simulation
principle of chapter 12.4 (one spec, two implementations, diff the
outputs), applied to backtesting instead of to silicon.

### The venue infrastructure layer: what the OMS would actually sit on

**QuickFIX** (open-source FIX engine, C++/Java) supplies what chapter
11.5 describes and the prototype omits: session management, sequence
numbers, resend and gap-fill (the "order N was already received —
deduplicate" idempotency of §11.5 is literally FIX's `ResetSequenceNumber`
and resend mechanics), and protocol encode/decode. A production PLT
OMS would speak FIX (or OUCH/ITCH) through a QuickFIX session; the
client-order-id discipline of chapter 05 is the exact discipline FIX's
`ClOrdID` field enforces. **ccxt** plays the same role for
REST/WebSocket crypto exchanges at the library level. Reading either
codebase is the single fastest way to see chapter 11.5's list in
production form.

## 13.4 What to steal from each (one line apiece)

| Platform | The one idea worth stealing |
|---|---|
| Nautilus | The **substitution boundary**: backtest and live differ *only* in the data/execution clients; and the **fill/fee/latency models as first-class swappable components**. |
| LEAN | The **Time Frontier** (streaming as a no-look-ahead contract); **parallel OOS-backtest reconciliation** of live runs; corporate actions *inside* the event loop. |
| Freqtrade | The **dry-run gate** as an industrialized paper mode; the bar-API as a *deliberate* abstraction dial. |
| Hummingbot | **Hot/cold wallet separation** — different trust boundaries for "place orders" and "move money." |
| QuickFIX / ccxt | **Sequence/resend/gap-fill semantics** — the OMS's wire layer, already solved, for free. |
| vectorbt | **Two engines, one spec**: vectorized to screen, event-driven to verify; diff the outputs. |
| Zipline | Backtest-only is a *legitimate role*; and the community-standard data format is worth more than any single feature. |

## 13.5 The simplification registry

Every simplification the book has scattered into "honest limitation"
notes, consolidated in one place. Group, then: what the prototype
does, what the real system does, where the cost was already paid
(chapter). This table is the single source of truth; the chapters are
the receipts.

**Market and data**

| # | Simplification | Prototype | Reality | Cost documented |
|---|---|---|---|---|
| M1 | One instrument | single synthetic equity | cross-section, correlations, allocation | 09 |
| M2 | Synthetic feed | seeded GBM+AR(1) | order flow, queueing, adverse selection | 04, 09 |
| M3 | L1, one pseudo-depth level | top-of-book with random depth | full L2 book that reorders while you wait | 02, 09 |
| M4 | No market impact | flat fee + 1–3c half-spread | cost ≈ `k·σ·√(Q/V)`, grows with size | 09, 11.4 |
| M5 | One venue | one in-process "exchange" | multi-venue, cross-venue flows | 11 |
| M6 | Feed never misbehaves | no gaps, halts, LULD (the exchange's limit-up/limit-down circuit-breaker band), drops | feed outages and stale prints are *daily* | 03, 09 |
| M7 | Static spread | random constant | widens in fast markets, before news | 09 |
| M8 | Time = tick index, driver-owned sessions | no real clock | venue timestamps, session calendar, early closes | 09, 11.1 |
| M9 | Mark at `last` | equity inherits ~half-spread wiggles | mark at mid + staleness monitoring | 06, 10 |

**Orders and execution**

| # | Simplification | Prototype | Reality | Cost documented |
|---|---|---|---|---|
| O1 | Two order types, two TIFs | LIMIT/MARKET, GTC/IOC | FOK, DAY, post-only, iceberg, ATO/ATC, contingencies (OCO…) | 04 |
| O2 | Self-trades allowed | OMS applies both legs | STP is mandatory (you can't match against yourself) | 04, 05 |
| O3 | Synchronous fills | market order fills inside `order()` | submit → ack → partials → fill, with latency at each hop | 03, 12.1 |
| O4 | Always fillable up to depth | depth is a random constant | queue position, cancellations ahead of you, book reordering | 09 |
| O5 | No wire layer | no protocol, no session | FIX/OUCH/ITCH, client ids on the wire, idempotency, resends | 11.5 |
| O6 | No routing | nothing to route | smart order routing across venues | 11 |
| O7 | Taker-only in practice | strategy sends market orders | passive execution is a cost tool (rebates vs. adverse selection) | 04, 08, 11.4 |

**OMS and state**

| # | Simplification | Prototype | Reality | Cost documented |
|---|---|---|---|---|
| S1 | One account, one OMS | single client | multi-account, sub-accounts, venue×account matrix | 11 |
| S2 | No persistence | restart = gone | append-only event log + state snapshots + recovery | 11.6 |
| S3 | No reconciliation | engine table is the only truth | 3-way: venue, broker, strategy belief; mismatch = stop | 05, 11.7 |
| S4 | Hardcoded config | limits/windows in the driver | versioned config store with change approval | 11.9 |

**Risk**

| # | Simplification | Prototype | Reality | Cost documented |
|---|---|---|---|---|
| R1 | Three limits | position, notional, daily loss | limit matrix incl. **price collars** (fat finger) | 07, 11.8 |
| R2 | Per-symbol daily loss | on MTM equity of one instrument | firm-wide P&L, VaR budget, stress limits | 07, 11.8 |
| R3 | Session-driven resume | new day lifts halt | human escalation with deadlines; alert → flatten → halt ladder | 07, 11.8 |
| R4 | Risk trusts fresh marks | no feed-freshness check | stale-mark protection gates the pre-trade check | 03, 11.2 |

**Accounting**

| # | Simplification | Prototype | Reality | Cost documented |
|---|---|---|---|---|
| A1 | Average cost only | O(1) per position | FIFO / specific-ID tax lots | 06 |
| A2 | No margin or borrow | shorts allowed, funding unmodeled | margin, maintenance, liquidation, borrow market | 06 |
| A3 | One currency | cents in one unit | multi-currency, FX, settlement currency | 02 |
| A4 | No corporate actions | — | splits/dividends/delistings processed in-loop (LEAN does) | — (roadmap P0.10) |
| A5 | Flat taker fee | 1c/share, no rebates | maker/taker schedules, dynamic pricing, per-venue | 04 |
| A6 | No buying-power check | notional limit substitutes | cash/margin buying power before submit | 07 |

**Strategy and analytics**

| # | Simplification | Prototype | Reality | Cost documented |
|---|---|---|---|---|
| T1 | One baseline strategy | SMA cross, long/flat | strategy zoo + ML signals, feature store (a versioned store of pre-computed model inputs), model versioning | 08, 12.3 |
| T2 | No benchmark | Sharpe is total, not excess | benchmark-relative (alpha) statistics | 10 |
| T3 | No walk-forward automation | discipline: "run more seeds" | train/test split enforced by the harness | 09 |
| T4 | Per-tick stats | autocorrelated ticks | daily/trade-level as the primary horizon | 10 |

**Infrastructure**

| # | Simplification | Prototype | Reality | Cost documented |
|---|---|---|---|---|
| I1 | Single-threaded, in-process | the whole bus | per-venue hot threads + SPSC rings (or Nautilus-style off-thread I/O) | 03, 11.3 |
| I2 | Logging = stdout | paper driver prints | durable blotter, alerting, audit trail | 11.6 |
| I3 | No observability | no health/heartbeat | latency SLOs, feed-freshness monitors, data-quality halts | 11.2, 11.9 |
| I4 | No deployment story | rebuild and run | drain/swap/resume, canary, failover, chaos drills | 11.9 |
| I5 | No identity/security | single local user | multi-tenant, credentials, hot/cold key split, audit | (13.4, Hummingbot) |

## 13.6 The improvement roadmap

Phased so that each phase is **independently valuable** and each item
ships with the acceptance test that proves it. Phase 0 needs no new
architecture; Phases 1–3 follow chapters 11–12.

### Phase 0 — Realism (no new architecture; the book's discipline applied to the existing code)

| Item | Change (where) | Acceptance test |
|---|---|---|
| **P0.1 Real data loader** | `IFeed`-style interface (the driver's tick source); `CsvFeed`/`ParquetFeed` alongside `SyntheticFeed` (ch. 09: the feed is already a swappable component) | Replay of a fixed file is bit-identical across runs; equity curve of a reference replay checked in as a golden hash |
| **P0.2 Cost models as components** | fee + spread become *configurable components* (steal from Nautilus: fill/fee/latency models); add the impact term `k·σ·√(Q/V)` (M4) | Cost is monotone in size; same signal, realistic cost ⇒ strictly lower net P&L than flat cost; both reproducible |
| **P0.3 Multi-symbol portfolio** | strategy targets *weights* across N symbols; risk gains gross-exposure limit (already in the taxonomy, ch. 07) | multi-symbol round-trip accounting invariant (ch. 06) extended; gross-limit rejection test |
| **P0.4 Risk hardening** | **price collar** (reject limit orders ±N% from mid — the fat-finger guard of ch. 07); gross exposure; halt escalation (alert → auto-halt after unacknowledged ticks) | a 4%-off-price order is rejected with reason; escalation test with a non-acknowledging handler |
| **P0.5 Order types** | FOK (all-or-nothing atomic), post-only (reject if it would cross), DAY (cancel at session end) | FOK leaves the book untouched when depth is short; post-only never prints; DAY orders gone at session boundary |
| **P0.6 Self-trade prevention** | engine refuses (or self-cancels, per policy) a match where both legs are ours (O2) | two of our orders that would match: zero fills, one cancels; both orders' state consistent |
| **P0.7 Walk-forward harness** | driver splits sessions into fit/test; sweeps on fit, reports **only test** results (T3) | a deliberately overfit parameter set shows measurably worse test than fit performance |
| **P0.8 Multi-seed CLI** | `--seeds N`; report min/median/max of return/Sharpe/PF across seeds (T4, ch. 09) | seed-to-seed variance is *printed*, not just rerun manually |
| **P0.9 Benchmark-relative stats** | an index feed (or risk-free proxy); excess-return Sharpe (T2) | benchmark-relative Sharpe differs from total Sharpe on a beta-loaded curve |
| **P0.10 Corporate actions** | split/dividend handler: adjust qty and price, keep equity invariant (A4) | 1:2 split ⇒ qty×2, price÷2, equity unchanged; dividend ⇒ cash +div·qty |

### Phase 1 — the production floor (ch. 11's gaps 1–2, 5–7)

| Item | Change | Acceptance test |
|---|---|---|
| **P1.1 Session calendar + venue time** (ch. 11.1) | venue-stamped time; session rollover drives the daily-loss reset | early-close day resets limits at the venue close, not local midnight |
| **P1.2 Real feed adapter + sandbox mode** (ch. 11.2) | sequence tracking, stale flag, resync; **sandbox = live feed + simulated venue** (the missing Nautilus rung) | injected gap ⇒ stale ⇒ no orders; resync restores; sandbox replay of a logged day reproduces the day's fills |
| **P1.3 Wire layer** (ch. 11.5) | QuickFIX (or venue-native) session; client id on the wire; idempotent retransmit | lost-ack scenario: exactly one venue-side order exists |
| **P1.4 Durable event log + snapshots** (ch. 11.6) | append-only log of all events; state snapshot at safe points; startup = replay-then-verify | kill -9 mid-session; restart; books equal the pre-crash snapshot + replay |
| **P1.5 Three-way reconciliation** (ch. 11.7) | OMS↔venue, OMS↔broker, **strategy-belief↔OMS** (the `open_` set of ch. 08); mismatch = halt | injected fill-report loss ⇒ halt, not a silent divergence; *and* the LEAN trick: parallel OOS backtest of the live day, diff the equity curves |
| **P1.6 Versioned config** (ch. 11.9) | limits/windows/fees in a config store with a change record | a hotfix that changes a limit is auditable after the fact |
| **P1.7 Multi-venue OMS + routing** (ch. 11) | order router across venue clients | a split order across venues reconciles to one client position |

### Phase 2 — scale and operations (ch. 11's gaps 3, 8–9)

| Item | Change | Acceptance test |
|---|---|---|
| **P2.1 Per-venue hot thread + SPSC rings** (ch. 11.3) | the event *contract* is unchanged; the transport is (ch. 03's upgrade path) | a venue-thread crash never corrupts another venue's books; sequence numbers on every ring message |
| **P2.2 Latency budget + continuous p99.9 measurement** (ch. 11.9) | SLO per stage of the ch. 12.1 decomposition | budget table with live percentiles; a 10× p99.9 spike pings, it doesn't average out |
| **P2.3 Full risk stack** (ch. 11.8) | stress limits (prescriptive), VaR budget, human escalation with deadlines | a 5% gap stress test on the live book breaches the stress limit and flattens before open |
| **P2.4 Deployment + chaos drills** (ch. 11.9) | drain (kill switch) → swap → resume; canary; feed-kill / fill-corruption drills | every ch. 12.6 "anticipated trap" is a rehearsal script with a passing criterion |

### Phase 3 — specialization (only after rule zero, ch. 12: the strategy's horizon justifies it)

| Item | Change | Acceptance test |
|---|---|---|
| **P3.1 Maker support** (ch. 04, 11.4) | passive execution, inventory risk, adverse-selection-aware quoting | a quoting strategy *earns* the spread in backtest net of being picked off; inventory stays bounded |
| **P3.2 ML strategy support** (ch. 12.3) | feature store, model versioning, inference path (GPU → FPGA → ASIC as stability grows) | a model swap is a config change with a *shadow run* (the new model runs in parallel, its outputs compared, without trading), not a redeploy |
| **P3.3 FPGA offload + co-simulation** (ch. 12.1, 12.4) | feed decode, risk gate, order encode on silicon; synthetic feed as the test-vector generator | C++ and FPGA produce bit-identical fills on the same vector set; a deliberately flipped bit in the fee path fails CI |
| **P3.4 Key/credential architecture** (ch. 13, Hummingbot) | hot/cold separation: execution keys cannot move principal | a compromised execution path can trade, and cannot withdraw |

### When to stop extending (the adopt-vs-build line)

Phase 0 has an excellent return on *any* strategy: realism is
strategy-independent. Phases 1–2 are where the decision gets honest.
If what you need next is **venue adapters, a curated data catalog, or
multi-asset accounting**, the comparison in this chapter says: stop
reimplementing the surface — **adopt** Nautilus or LEAN (both
open-source; LEAN explicitly Apache 2.0) and spend the saved effort on
*alpha and verification*, which no framework gives you. Rebuilding that surface from this prototype is only
rational when a framework cannot fit: a proprietary or exotic venue,
an extreme-latency requirement that demands a bespoke hot path (ch.
12), a compliance regime that forbids third-party cores, or a research
program whose entire value is in controlling every line — which is,
of course, exactly why this book exists.

## Where to go next

The [glossary](glossary.md) picks up the new terms: venue adapter,
smart order routing, hot/cold wallet, vectorized backtest, corporate
action, OOS reconciliation, data catalog. Chapters 11 and 12 remain
the production and silicon references; this chapter is the map from
*this* platform to the rest of the industry, with the simplification
registry as its index and the roadmap as its exit.

And [chapter 14](14-interview-readiness.md) is the payoff: how this
book translates into a trading-firm C++ interview — the questions the
codebase answers, the whiteboard problems it is a reference solution
for, and the numbers you should be able to quote from memory.
