# 12 — Silicon: where GPUs, FPGAs, and ASICs fit in the platform

> *Design-notes chapter, like chapter 11. No new C++ — a map of where
> custom hardware enters the architecture this book has built, what it
> buys, what it costs, and (the important part) where it buys you
> nothing.*

## A terminology correction, gently

"ASIC-like GPUs and FPGAs" is a common phrase; the taxonomy is actually
four different machines, and they solve two *different* problems in a
trading firm:

| Machine | What it is | Latency | Flexibility | Determinism | Cost shape |
|---|---|---|---|---|---|
| **CPU** | general-purpose cores | µs (software) | infinite | scheduler-nondeterministic, but *our* single-threaded loop is deterministic given input order | off-the-shelf |
| **GPU** | thousands of small cores | ms granularity (not for the hot path) | high (kernel-level) | per-kernel, not per-schedule | off-the-shelf, cheap |
| **FPGA** | reconfigurable logic; you *build* the circuit | ns–µs (cycle-accurate) | medium (re-spinnable: the design can be re-compiled and re-loaded) | **cycle-accurate: same input bits, same output bits, every time** | design cost (NRE), cheap to run |
| **ASIC** | fixed silicon fabricated for one function | ns–µs | none (the design is *mask-set*: etched into silicon, unchangeable) | cycle-accurate | very high NRE, lowest per-unit cost |

The two jobs: **(a)** shave the decision loop from milliseconds to
microseconds or less — that is the **FPGA** job (ASIC when the design is
frozen and the volume justifies a mask); **(b)** multiply compute for
research, backtesting, and model training — that is the **GPU** job.
Chapter 12.3 and 12.4 treat them separately because the decision
criteria are unrelated: a strategy that needs neither does not become
cheaper with either.

## Rule zero: the strategy's horizon sets the latency budget

Before any silicon, answer: *how much is a microsecond worth to this
strategy?* The answer is set by the alpha's *half-life* (the time over
which the edge decays to half), not by the
hardware's datasheet:

| Strategy | Decision horizon | Usable latency budget | What hardware buys |
|---|---|---|---|
| Cross-venue arbitrage / news | µs–ms | ~1–20 µs end-to-end | FPGA: everything |
| Intra-venue market making | ms | ~5–50 µs | FPGA: feed + risk + encode; CPU or FPGA: quote logic |
| Short-horizon statistical arb | seconds | ~0.1–10 ms | fast CPU is often *enough*; FPGA for the encode/decode tail |
| **This platform's SMA cross** | **20–80 minutes** | **~ms — anything** | **nothing** |

The SMA cross (chapter 08) re-decides on a 20-minute moving average. A
100 µs decision loop and a 1 ms decision loop produce the *identical*
order stream. Spending an NRE budget on FPGA latency for this strategy
buys zero alpha — it is a speedboat for a cargo ship. **Hardware is
justified only when the strategy's economics live at the scale the
hardware operates on.** That single rule kills most premature-silicon
projects, and it is the reason this chapter exists before the chapter
that would otherwise tempt you to buy parts.

The corollary, for when the rule *does* pass: maker economics (rebates,
adverse selection — chapter 04) and latency-sensitive alpha are the two
workloads where microseconds are money. In both, the firm's P&L
literally contains a term of the form `edge(Δt)` that goes to zero as
your latency Δt grows past the competition's — and that term is the
only thing the FPGA is buying.

## The map: each platform component, and where silicon would take it

| Component | Stays on CPU? | FPGA role | GPU role | ASIC role |
|---|---|---|---|---|
| `types.hpp` (Cents, int64) | — | **Ideal substrate** (12.5) | fixed-point or float | fixed-point |
| `event_bus.hpp` | the contract stays; transport becomes SPSC rings (ch. 11.3) | the *pipeline* is the bus: stages = logic stages | — | — |
| `synthetic_feed.hpp` | yes (a generator, not a bottleneck) | — | batch many | — |
| `matching_engine.hpp` | yes (client-side simulation) | venue-side reality: the LOB *is* the classic FPGA design; also cycle-accurate venue simulators for testing | — | — |
| `oms.hpp` | table + reconciliation on CPU | id assignment, protocol encode, idempotency state | — | — |
| `risk_manager.hpp` | policy state on CPU | **pre-trade gate: a decision tree, ns-scale** | — | — |
| `strategy.hpp` (SMA) | policy + orders on CPU | **signal: accumulators + comparators, the most hardware-shaped code in this book** | feature training offline | inference at the edge, if ML-based |
| `portfolio.hpp` | **yes — always.** Single writer, total order (ch. 11.3) | — | — | — |
| `backtest.hpp` | the driver stays on CPU | — | **the real win: the whole research farm** | — |

Three patterns are visible: the *decision path* (feed → signal → risk →
encode) is what FPGAs absorb, one stage at a time; the *state and
accounting* (OMS table, portfolio, reconciliation) never moves, because
they require the single-writer total order that silicon's strength
(determinism) does not replace — it *serves*; and the *compute farm*
(backtests, sweeps, training) is GPU territory.

## 12.1 Case A: the microsecond decision loop (FPGA)

Suppose the strategy *did* need a 20 µs end-to-end loop (market maker).
The budget decomposes, and each line item has an owner:

```
feed arrive (NIC)          →  FPGA: kernel-bypass RX, protocol decode    ~0.1–0.5 µs
snapshot → snapshot struct →  FPGA: field extract, seq check, staleness  ~ns
signal (SMA fast vs slow)  →  FPGA: two accumulators + 960-deep FIFOs    ~ns
risk gate (3 checks)       →  FPGA: comparator tree                      ~ns
order decision (target)    →  CPU or FPGA: policy state (size, windows)  ~ns–µs
order encode (protocol)    →  FPGA: wire format, id, idempotency         ~0.1–0.3 µs
NIC TX, kernel bypass      →  FPGA-attached NIC                         ~0.5–1 µs
network to venue           →  the light-speed floor, 1–10 µs by distance
──────────────────────────────────────────────────────────────────
software-only equivalent   →  10–100 µs (kernel sockets) to 1–5 µs (DPDK — a user-space networking stack)
```

The architecture that results is a **CPU/FPGA partition**, and the
partition line follows this book's existing seams exactly:

- **On the FPGA** (stateless per event, deterministic, ns): feed decode,
  sequence/staleness check (ch. 11.2), the SMA accumulators, the
  pre-trade gate (chapter 07's three checks are a comparator tree —
  *smaller* than the book logic), and protocol encode (ch. 11.5).
- **On the CPU** (state, policy, exceptions): the OMS table, the
  portfolio, the risk *policy* (limit values, the halt flag, the
  session calendar — ch. 11.1), order *intent* (target-position logic,
  chapter 08), reconciliation (ch. 11.7), and everything the FPGA
  cannot represent: the kill-switch *decision* (which needs the marked
  equity, a mark the FPGA does not own — it forwards fills up, the CPU
  marks, the CPU sets `halted_`, the FPGA reads a shadow register).

The interface between them is the SPSC ring from chapter 11.3, widened:
FPGA → CPU carries `{fill, order_update}`; CPU → FPGA carries `{order,
risk_state_update}`. The rings carry *sequence numbers* because the
FPGA's determinism makes every mismatch reproducible — a dropped ring
message is not a race, it is a missing sequence, and the stale logic of
chapter 11.2 applies to the ring exactly as it applies to the feed.

Note what did *not* change: the **event vocabulary** (chapter 03), the
**per-tick sequence** (chapter 09: market moves → strategy sees tick →
mark → risk → record), and the **single-writer-of-cash** rule (chapter
05). The FPGA is a *faster, deterministic implementation* of stages
already in the pipeline; the pipeline is the architecture, and it is
what survives the move to silicon. This is chapter 11's thesis —
production adds things *around* the contracts, not *instead of* them —
now extended one layer down: **silicon adds speed *inside* the stages,
not new stages.**

## 12.2 Case B: the research and backtest farm (GPU)

This is where silicon pays for *this* platform, even though the live
strategy needs none of it. The bottleneck in quant work is not the
decision loop; it is the **verification workload** — chapter 09's
discipline (≥5–10 seeds, walk-forward, parameter sweeps, trade-level
distributions) multiplies the backtest by thousands:

```
seeds(10) × configs(200) × sessions(250) × ticks(4,680) ≈ 230 million ticks
```

Each backtest is a *sequential* loop (the per-tick sequence is a total
order — you cannot parallelize *within* it without breaking no-look-ahead,
chapter 09), but the space *across* backtests is embarrassingly parallel:

- **Multi-core CPU first**: the same `Backtester` object, N of them, one
  per core, each with its own seed. Determinism is preserved *per run*
  (fixed seed ⇒ bit-identical), which is all chapter 09 asks for.
- **GPU for the sweep**: the parameter sweep of chapter 09 (windows,
  fees, volatility) vectorizes — thousands of strategy instances
  advance in lockstep over *one shared* price series, each row a
  backtest. The SMA's running-sum update (chapter 08) is a per-row
  scalar recurrence, exactly what a GPU lane executes; the cost model
  (fee + half-spread, chapter 02) is per-row arithmetic. One GPU pass
  replaces an overnight CPU farm.
- **GPU for the statistics**: Monte Carlo VaR/CVaR (chapter 10's
  historical VaR is *descriptive* — a Monte Carlo overlay answers
  "what if the regime changed"), bootstrap confidence intervals on the
  Sharpe (chapter 10's caveat that per-tick returns are autocorrelated
  makes the bootstrap the honest interval), and any ML feature work
  (chapter 08's "which features beat the baseline" question).
- **What stays on CPU**: the *driver* and the *report*. The equity curve
  comes back as a batch; `analyze()` (chapter 10) runs on it. The
  analytics are cheap and must be auditable — keep them in the language
  the book is written in.

The determinism story is the quiet win: **GPU determinism is
per-kernel** (same inputs, same kernel, same outputs — when the kernel
is written that way, which the integer-cents model makes easy: no
floating-point associativity surprises in the accounting terms), while
the *composition* across many backtests is independent by
construction. You get a thousand bit-reproducible backtests without
giving up chapter 09's "re-run, same numbers" contract — because each
"number" is a function of `(code, seed, config)` exactly as the roadmap
warns, and the farm only changes *how many* functions you evaluate.

## 12.3 Case C: fixed, high-volume inference (ASIC)

The third machine enters when a strategy stops being "two moving
averages" and becomes a **model** — an ML signal whose inference runs on
every tick, on many symbols, forever. Then:

- **Why not GPU?** A GPU running one model's inference at 4,680
  ticks/second/symbol across 100 symbols is *throughput*-fine but
  *latency*-grainy (scheduling in µs–ms) and expensive to run at
  always-on duty. If the model's edge lives at the ms scale, the GPU's
  granularity and the data-center's bill both hurt.
- **Why not FPGA?** An FPGA *can* host the inference — and for the
  smaller models (the ones that fit in LUTs — the FPGA's basic logic cells), it does, with
  cycle-accurate determinism as a bonus. The FPGA is the
  reconfigurable middle ground: when the model changes quarterly,
  re-spin.
- **Why ASIC?** When the model is *frozen* (validated, versioned, the
  firm's core alpha), the volume is high (every symbol, every tick,
  every day, for years), and the NRE (the *mask* — the silicon master the chip is fabricated from — plus verification and tooling;
  nine figures in the extreme, but the relevant comparison is
  "5-year GPU/FPGA opex vs one mask") flips. The ASIC is the
  *final-form* inference engine: cheapest per inference, most
  deterministic, and — the cost — **inflexible**. A new model means a
  new silicon cycle measured in months. Firms buy ASICs only after the
  FPGA has proven the datapath for a year.

The pattern across the three cases is the same decision, applied at
three frequencies: **FPGA = reconfigurable logic for a workload that is
stable for months; ASIC = fixed logic for a workload stable for years;
GPU = flexible compute for workloads that change daily.** A strategy
research program lives on the GPU; a productionized, frozen alpha
*graduates* down the flexibility axis as it is validated.

## 12.4 The determinism connection: why this codebase is already silicon-shaped

Two design decisions in this book were made for *auditability* reasons
(chapters 02 and 03) that turn out to be exactly the properties hardware
needs:

1. **Integer-cents money (chapter 02).** An FPGA has no floating-point
   unit by default; fixed-point *is* the native arithmetic. `int64`
   prices and cash map to hardware adders, shifters, and DSP slices (built-in multiplier blocks)
   with **zero conversion, zero rounding policy, and bit-exact
   results on silicon and in C++** — the same fill, computed in
   Verilog (the hardware description language of FPGAs) and in g++, is identical. A `double`-based codebase would
   have to *choose* a fixed-point format for the FPGA and then prove
   the two agree — the conversion layer where bugs live. The book's
   "no floats touch money" rule was an auditability decision; it is
   also, incidentally, the FPGA's favorite data type.
2. **The synchronous, ordered event bus (chapter 03).** The bus's
   guarantee — handlers in registration order, each to completion — is
   the *definition* of a hardware pipeline: stage 1's output is stage
   2's input, every cycle, no reordering. Moving a stage to silicon is
   moving a *handler* to a pipeline stage; the ordering contract (OMS
   before readers, chapter 05) becomes the interconnect contract, and
   the stale/sequence machinery (ch. 11.2) polices it.

And the verification story follows the same line. The platform's test
discipline (18 unit tests + the paper driver as integration test,
chapter 09) extends to silicon as **co-simulation**: the FPGA logic and
the C++ model are *the same specification* run in two substrates, and
the test harness generates vectors (the synthetic feed *is* a
vector generator — seeded, bit-reproducible) that both implementations
must pass. The "one code path for backtest and live" principle
(chapter 03) becomes "one *model* for C++ and silicon, two
implementations." When they disagree, the discrepancy is a *spec bug*
found at test time, not a timing bug found at 4 a.m. — the exact
failure mode chapter 11.9's chaos drills exist to prevent, moved
upstream.

## 12.5 What silicon does *not* fix

Chapter 11's gap list survives silicon intact — and some gaps get
*harder*:

- **Reconciliation (ch. 11.7) still needs the CPU.** Comparing your
  books to the venue's is a stateful, exception-heavy, human-readable
  activity. The FPGA makes your *own* state more trustworthy (no races,
  no lost events — sequence numbers on the ring); it does not make the
  venue's fill report match yours. Mismatch detection stays where the
  two sides' full state lives.
- **The session calendar and configuration (ch. 11.1, 11.9)** are
  policy, not datapath. Silicon executes; it does not decide what
  "today" is or approve a limit change.
- **Ops surface grows, not shrinks.** An FPGA card is a new failure
  domain (a dead card takes the whole decision loop down), a new power
  line item, a new debug toolchain (JTAG — the standard port for probing
  circuit hardware), and a new "the silicon and the
  spec disagree" incident class. The determinism dividend (every
  incident is reproducible — a *feature* for debugging, chapter 09's
  discipline made literal) is real, but it is a dividend on a larger
  exposure.
- **Data quality and the cross-section (ch. 09's gap list)** are
  unaffected: faster matching against a stale book is just a faster way
  to make the same mistake.

## 12.6 The cost shape (orders of magnitude, so the tradeoff is legible)

| Item | FPGA | ASIC | GPU (research farm) |
|---|---|---|---|
| Upfront (NRE: design, verification, tools) | ~10⁵–10⁶ $, months | 10⁶–10⁸ $, 1–2+ years | ~10⁴–10⁵ $, days |
| Steady-state | ~10¹–10² W/card, cheap to run | cheapest per op | electricity + depreciation |
| Flexibility | re-spin in weeks–months | frozen | per-kernel |
| Break-even logic | the workload is stable **and** latency-sensitive **and** volume justifies | all of the above, for years | — |
| Who owns it | the execution team, next to the strategy | the firm's P&L, years ahead | the research org |

The break-even is always the same inequality: **the P&L term
`edge(Δt)` that the latency buys (chapter 12's rule zero), or the
research-throughput term (12.2), must exceed NRE + ops + the
verification burden, at the workload's actual stability.** Write that
inequality down before buying; it is the only document that keeps the
silicon purchase an engineering decision instead of a status upgrade.

## The trap we would hit (stages 12, anticipated)

Three, in decreasing order of how often they are seen:

1. **Buying latency the strategy doesn't spend.** The firmware team
   shaves the loop from 2 ms to 20 µs; the strategy's signal has a
   20-minute horizon; the P&L term bought is zero. The rule-zero table
   is the guardrail: *measure the strategy's usable budget first; the
   hardware fills it, it does not define it.*
2. **Silicon before the spec is frozen.** An FPGA design that changes
   every quarter is paying NRE at GPU prices while getting GPU
   flexibility *worse* (re-spins in weeks, not recompiles in seconds).
   The 12.3 stability axis (months → FPGA, years → ASIC, days → GPU)
   exists to catch this: if you cannot say how long the datapath will
   be stable, you do not get to pick the machine yet.
3. **Trusting the silicon without co-simulation.** The C++ model and
   the FPGA logic diverge by one bit in the fee term (a rounding
   direction that only shows up at a specific price). Without the
   shared-vector discipline (12.4), the divergence is a 4 a.m.
   incident; with it, it is a red test in CI the day the bit was
   flipped. The platform's existing "unit tests + paper driver as
   integration test" structure (chapter 09) is the template; the FPGA
   is just another implementation of the same contract.

## Where to go next

Back to [11](11-from-prototype-to-production.md) — this chapter is its
continuation at the silicon layer: chapter 11's gaps 3 (concurrency),
5 (protocol), and 9 (ops/latency SLOs) are the gaps silicon
*partially* closes, and 11.7 (reconciliation) is the one it
*demonstrably* doesn't. The [glossary](glossary.md) picks up the new
terms: FPGA, ASIC, latency budget, fixed-point, kernel bypass,
co-simulation.
