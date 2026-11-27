# Glossary

Terms as they are used in this book. Where a term has a meaning specific
to this platform, the platform meaning comes first.

## Money and markets

- **Cents** — the unit of money in this platform: integer 1/100 of the
  display currency. All prices, cash, and P&L are `int64` counts of
  cents. (Ch. 02)
- **Shares** — signed integer share count; negative = short position.
- **Bid** — the highest price a buyer currently offers to pay. Selling
  into the bid takes liquidity.
- **Ask (offer)** — the lowest price a seller asks. Buying from the ask
  takes liquidity.
- **Spread** — ask − bid; the cost of immediacy, earned by the maker,
  paid by the taker.
- **Half-spread** — spread/2; the cost of crossing one side. The
  prototype charges a 1–3 cent half-spread.
- **Mid** — (bid+ask)/2; a fair-value proxy, not a tradeable price.
- **Last** — the price of the most recent trade. Not a current quote;
  used for indicators and marks in this platform.
- **Tick (price tick)** — the minimum price increment (1 cent here).
  "Tick" is also used as the unit of *time* (one feed update);
  context disambiguates.
- **Top of book** — the best bid and best ask levels.
- **Depth** — the size resting at a price level. L2 = depth at *every*
  level; L1 = top of book only.
- **Limit order book (LOB)** — the two-sided queue of resting limit
  orders that a venue matches against. (Ch. 04)
- **Price-time priority** — the matching rule: better price first;
  equal price, earlier order first.
- **Maker** — an order that rests on the book and waits; earns the
  spread; faces adverse selection.
- **Taker (aggressor)** — an order that crosses the spread immediately;
  pays the spread plus fees.
- **Adverse selection** — the tendency of the *fastest* fills to be the
  ones where price is about to move against you (informed flow shows
  up first).
- **Queue position** — your place in the FIFO line at a price level;
  under price-time priority it determines when your resting order
  fills.
- **Lot size** — smallest tradeable quantity (100 for US equities).
- **Self-trade** — one of your orders matching against another of
  yours; prohibited by real venues (STP), allowed in this prototype
  (ch. 04, 11).
- **Print** — an executed trade. A price "prints at 100.10" when a
  trade executes there; "the book printed against your level" means a
  trade filled at that level. (Ch. 04)
- **The touch** — the best bid and best ask collectively; "quoting at
  the touch" means resting orders at the top of book. (Ch. 11.4)

## Orders

- **Order lifecycle** — `PENDING → ACCEPTED → WORKING →
  {FILLED | CANCELLED | REJECTED}`; terminal states are exactly the
  last three. (Ch. 05)
- **Time-in-force (TIF)** — how long an order lives: `GTC` (good 'til
  cancelled), `IOC` (immediate-or-cancel: fill now or cancel the rest),
  `FOK` (fill-or-kill), `DAY`.
- **Client order id** — the id *you* assign to an order before sending;
  the key that joins orders, fills, and logs. (Ch. 05)
- **Order key** — the venue's own id for an order; production systems
  track both. (Ch. 11.5)
- **Post and cancel** — resting a limit order and cancelling it before
  it fills; the basic passive-execution tool.
- **Fat finger** — an order with the wrong price or size; guarded in
  production by price collars and size limits. (Ch. 07, 11.8)
- **Collar (price band)** — a pre-trade check that the order price is
  within N% of the current mid.
- **Notional** — an order's or position's dollar size, `qty × price`;
  the quantity a notional limit bounds. (Ch. 07)
- **GTD / ATO / ATC / OCO** — further time-in-force and contingency
  types: good-'til-date; marketable at the open / at the close; a pair
  of orders where filling one cancels the other. (Ch. 13)

## The platform

- **EventBus** — the single-threaded, synchronous publish/subscribe bus;
  handlers run in registration order, to completion, before the next.
  (Ch. 03)
- **MatchingEngine** — the in-process LOB with price-time priority and
  a pseudo top-of-book market level. (Ch. 04)
- **OMS** — the client gateway: assigns ids, runs the pre-trade risk
  gate, keeps the client order table, and is the *only* writer of cash.
  (Ch. 05)
- **Portfolio** — cash + per-symbol positions with average cost basis;
  `applyFill()` is the only mutator. (Ch. 06)
- **RiskManager** — pre-trade gate (position, notional, halted) +
  post-trade daily-loss check on marked equity; publishes
  `TradingHalted` / `TradingResumed`. (Ch. 07)
- **Strategy** — an event subscriber that sends orders only through the
  OMS and obeys the halt. `SmaCrossStrategy` is the baseline. (Ch. 08)
- **SyntheticFeed** — the seeded Level-1 generator: GBM + AR(1) momentum
  + drift regimes, 1–3 c half-spread, random depth. (Ch. 09)
- **Backtester** — wires the full platform and replays sessions.
  (Ch. 09)
- **Kill switch (halt)** — the risk manager's post-trade stop: sets the
  halted flag (hard stop on all new orders) and tells the strategy to
  flatten. (Ch. 07)
- **Flatten** — trade all positions back to zero.
- **Paper trading** — the full platform running on live-shaped data
  with no real money; the integration test of the whole pipeline.
  (Ch. 09)
- **SPSC ring** — a single-producer/single-consumer lock-free queue:
  one thread writes, one reads; no locks, sequence numbers on every
  message. The transport of the ch. 11.3 concurrency upgrade.

## Accounting

- **Position** — net signed share count per symbol.
- **Average cost basis** — the mean price of the shares currently held
  (recomputed on adds; reset on flips). (Ch. 06)
- **Realized P&L** — P&L locked in by fills: for longs, `exit − basis`;
  for shorts, `basis − exit`, on the quantity closed.
- **Unrealized P&L** — `position × (mark − basis)`; moves with the
  mark, not with fills.
- **Mark-to-market (MTM)** — valuing positions at the current mark;
  `equity = cash + Σ qty·mark`.
- **Cash conservation** — `cash_end = cash_start − fees −
  Σ(Δqty·price)`; the identity the round-trip test asserts by hand.
  (Ch. 06)
- **FIFO / LIFO / specific identification** — alternative cost-basis
  conventions; all give the same *total* realized P&L over a closed
  trade sequence, differing only in timing. (Ch. 06)
- **Margin** — the collateral requirement for short (or leveraged
  long) positions; deliberately unmodeled here.
- **Borrow rate** — the fee for borrowing shares to short; a live
  market in real systems.
- **Equity** — the account's current total value: cash plus positions
  marked at their latest prices. (Ch. 00, 06)

## Risk

- **Pre-trade limit** — a check run *before* an order is submitted;
  reject or pass. (Ch. 07)
- **Post-trade limit** — a check run on the marked book after each
  snapshot; the daily-loss limit lives here.
- **Daily loss limit** — max tolerable decline of MTM equity since day
  open; breach → halt. Must be computed on *marked* equity, not
  realized P&L. (Ch. 07)
- **Gross exposure** — Σ|position value| across the book (here equal
  to the position, since one side is cash).
- **Net exposure** — Σ signed position value.
- **Stress test** — a prescriptive limit: "loss if X moves by Y",
  computed on current positions, with a defined action. (Ch. 11.8)
- **VaR (Value at Risk)** — the loss at the (1−α) percentile of the
  observed return distribution; descriptive, and says nothing about the
  tail beyond the percentile. (Ch. 10)
- **CVaR (Expected Shortfall)** — the average loss conditional on being
  in the worst α; the coherent tail measure. (Ch. 10)

## Signals and backtesting

- **Alpha** — the edge: return not explained by the benchmark; what the
  strategy exists to capture. (Ch. 01)
- **Signal** — the strategy's state about what to do (here: "long" or
  "flat"); **cross event** — the *change* of signal, the only moment an
  order is sent.
- **SMA (simple moving average)** — the mean of the last N prices.
- **SMA cross** — the baseline strategy: long when the fast SMA is
  above the slow, flat otherwise. (Ch. 08)
- **Look-ahead bias** — using information at time T that was not
  available until after T; the definition-level backtest bug. The
  per-tick sequence (ch. 09) is structured to make it effortful.
- **Survivorship bias** — backtesting only on assets that survived to
  today; out of scope here (one synthetic symbol), named for
  completeness.
- **Overfitting** — fitting noise: parameters chosen until the
  backtest looks good, with no out-of-sample support. Multi-seed
  runs and walk-forward are the minimum defenses. (Ch. 09)
- **Walk-forward** — fit on one window, test on the next; the
  held-out window is the only window you are allowed to believe.
- **Square-root law (impact)** — execution cost scales as
  `k·σ·√(Q/V)`: linear in volatility, square-root in size relative to
  volume. The most robust result in execution analytics. (Ch. 11.4)
- **Implementation shortfall** — the benchmark for execution quality:
  the difference between the decision price and the actual average
  fill. (Ch. 11.4)
- **VWAP** — volume-weighted average price; the standard benchmark for
  scheduled (passive) execution.
- **Arrival price** — the price at the moment the decision to trade
  was made; the natural "what it should have cost" benchmark.
  (Ch. 11.4)
- **Chop / whipsaw** — chop: a range-bound, trendless market;
  whipsaw: a signal that flips back and forth inside the chop, losing
  spread + fees on every flip. The trend strategy's home-turf
  enemy. (Ch. 08)
- **Pyramiding** — adding to a position that is already open; this
  strategy forbids it while an order is outstanding. (Ch. 08)

## Statistics

- **Annualization (√t)** — converting per-tick statistics to annual:
  multiply by √(ticks-per-year) for a mean-like quantity, √t for
  volatility; assumes iid returns, which *held positions* violate
  (ch. 10's caveat).
- **Sharpe ratio** — mean return / return standard deviation,
  annualized, risk-free rate 0 here. A property of the return series;
  realistic out-of-sample values are 1–3, >5 is a bug-or-leak
  signature. (Ch. 10)
- **Sortino ratio** — like Sharpe but the denominator uses only
  *downside* deviations; penalizes one-sided risk.
- **Maximum drawdown** — the worst peak-to-trough equity decline;
  path-dependent; recovery is asymmetric (−50% needs +100%). (Ch. 10)
- **Profit factor** — gross wins ÷ gross losses; the most diagnostic
  trade-level number. <1 after costs means the strategy loses. (Ch. 10)
- **Win rate / payoff ratio** — the two axes of a strategy's trade
  distribution; a trend strategy's honest profile is low win rate,
  high payoff ratio. (Ch. 08)
- **Beta** — a position's sensitivity to the overall market (1.0 =
  moves in lockstep); a Sharpe quoted on the raw curve includes the
  market's own risk. (Ch. 10)

## Hardware and acceleration

- **FPGA** — a reconfigurable logic device; you build the circuit, then
  it runs cycle-accurate (same input bits, same output bits, every
  time). The machine for the µs decision loop: feed decode, pre-trade
  gate, protocol encode. (Ch. 12)
- **ASIC** — fixed silicon fabricated for one function; the frozen,
  high-volume, multi-year end-state of a datapath an FPGA has already
  proven. (Ch. 12)
- **GPU (in trading)** — not for the hot path; for the research farm:
  parameter sweeps, multi-seed backtests, Monte Carlo VaR, model
  training. (Ch. 12.2)
- **Latency budget** — the end-to-end time a strategy can spend from
  feed arrival to order at the venue, set by the alpha's half-life, not
  the hardware's datasheet. Hardware fills the budget; it does not
  define it. (Ch. 12, rule zero)
- **Fixed-point** — arithmetic on scaled integers (here: `Cents`,
  int64). The FPGA's native data type; the reason this platform's
  "no floats on money" rule (ch. 02) is also its silicon-friendliness
  rule. (Ch. 12.4)
- **Kernel bypass** — a network path that skips the OS kernel
  (FPGA-attached NIC, DPDK); the µs-vs-ms divider in the software
  decision loop. (Ch. 11.5, 12.1)
- **Co-simulation** — running the C++ model and the FPGA logic on the
  same generated test vectors (the synthetic feed as vector generator);
  a divergence is a spec bug found in CI, not a timing bug at 4 a.m.
  (Ch. 12.4, 12.6)
- **NRE** — non-recurring engineering cost: the one-time design +
  verification price of custom hardware, against which every
  latency/throughput purchase must break even. (Ch. 12.6)
- **LUT** — look-up table: the FPGA's basic logic cell (a few-
  input truth table); "the model fits in LUTs" = it fits in the
  fabric. (Ch. 12.3)
- **Mask** — the silicon master a chip is fabricated from; a new mask
  is months of fab work, which is why ASICs are the frozen end-state.
  (Ch. 12.3)
- **Re-spin** — re-compiling and re-loading an FPGA design; weeks–
  months, the FPGA's flexibility expressed in calendar time.
  (Ch. 12.6)
- **JTAG** — the standard hardware debug port; the toolchain around it
  is part of an FPGA card's ops surface. (Ch. 12.5)
- **DPDK** — a user-space networking stack (kernel bypass in
  software); the ~µs software answer to the FPGA's kernel-bypass NIC.
  (Ch. 12.1)

## Platforms and ecosystems

- **Venue adapter** — the client that connects the OMS to one venue:
  protocol, session, data, orders. Backtest and live differ *only* in
  this substitution (Nautilus's boundary; ch. 13.3).
- **Smart order routing** — splitting/routing an order across venues to
  minimize cost; meaningless at one venue (simplification O6), central
  at many. (Ch. 11, 13)
- **Hot/cold wallet** — separating order-placement credentials from
  withdrawal credentials, so a compromised execution path cannot move
  principal; the kill-switch idea applied to keys. (Ch. 13,
  Hummingbot)
- **Vectorized backtest** — batch, array-based simulation (NumPy/Cython
  family); fast for screening, structurally prone to look-ahead; the
  complement to event-driven verification ("screen vectorized, verify
  event-driven"). (Ch. 13.3)
- **Corporate actions** — splits, dividends, delistings: events that
  change positions/prices without a trade; processed in the event loop
  by real engines (LEAN), unmodeled here (simplification A4, roadmap
  P0.10).
- **OOS (out-of-sample) backtest** — a backtest run *in parallel with*
  the live run over the same window; diffing its equity curve against
  live is a reconciliation technique (ch. 13.3, LEAN; roadmap P1.5).
- **Data catalog** — a versioned, queryable store of historical market
  data (Parquet/Arrow in Nautilus; curated datasets in LEAN); the
  substrate of walk-forward and multi-seed discipline (ch. 09, 13).

## Institutions and operations

- **Venue (exchange)** — the counterparty that runs the book and
  matches orders.
- **Broker / clearing house** — the intermediary that routes orders and
  settles positions; the end-of-session reconciliation counterparty.
  (Ch. 11.7)
- **FIX / OUCH / ITCH** — the wire protocols of real venues; OUCH/ITCH
  are the low-latency US-equity order/fill feeds. (Ch. 11.5)
- **Blotter** — the real-time, queryable view of every open order and
  fill; what humans read and what risk queries. (Ch. 11.6)
- **Reconciliation** — comparing your state to another party's (venue,
  broker, your own strategy); mismatch = stop-trading event. (Ch. 11.7)
- **Session calendar** — the per-venue schedule of pre-open,
  continuous, and close sessions; the authority for "today" in P&L
  terms. (Ch. 11.1)
- **Stale (feed/book)** — a state whose freshness has exceeded its
  heartbeat budget; trading on a stale book is prohibited. (Ch. 03,
  11.2)
- **Sequence number** — the venue's per-feed monotonic counter; gaps
  mean lost messages and trigger stale-marking and resync. (Ch. 11.2)
- **Idempotency / retransmit** — sending "order N again" with a flag so
  the venue deduplicates instead of double-filling. (Ch. 11.5)
- **Drain** — the deploy procedure: halt new orders, finish or cancel
  resting ones, swap, resume; uses the kill switch as the drain
  primitive. (Ch. 11.9)
- **T+N settlement** — the trade date is T; the actual transfer of
  cash and shares settles N business days later (US equities: T+3 →
  T+2 in 2017 → T+1 in 2024). (Ch. 13)
- **CEX / DEX** — centralized exchange (an operator matches orders;
  the classic exchange model) vs. decentralized exchange (orders match
  on-chain). (Ch. 13)
- **CFD** — contract for difference: a contract that pays the price
  change without owning the underlying. (Ch. 13)
- **Repo (repurchase agreement)** — a short-term, collateralized loan;
  "repo/rates" = the fixed-income world. (Ch. 13)
- **Colocation** — housing your machines in the exchange's data
  center; the physical half of a latency budget. (Ch. 13)
- **LULD** — limit-up/limit-down: the exchange's circuit-breaker
  price bands that halt trading in one instrument. (Ch. 13)
- **SLO (service-level objective)** — a measurable target, e.g.
  "p99.9 feed-to-order < 50 µs"; latency budgets made checkable.
  (Ch. 11.9)
- **Counterparty** — the other side of a trade; "counterparty risk" is
  the risk it fails to perform. (Ch. 07)
- **Bar (candle)** — one fixed-interval summary of the market
  (open/high/low/close); the data unit of bar-based strategies.
  (Ch. 13)

## C++ terms

- **Forwarding reference** — `Fn&&` where `Fn` is *deduced* (a template
  parameter or `auto`): binds to lvalues and rvalues alike; it collapses
  to `T&` when an lvalue is passed and to `T&&` when a temporary is
  (the collapsing rules: an lvalue-reference component anywhere in the
  chain wins — there is no reference-to-reference type).
  `std::forward<Fn>(x)` then propagates the value category to the
  callee, which can therefore *move* rvalues and *copy* lvalues — the
  mechanism by which `EventBus::subscribe` stores call-site lambdas
  without an avoidable copy. If the left side of `&&` is a concrete
  (non-deduced) type, it is just an ordinary rvalue reference.
  Full version with the deduction table: ch. 03's knowledge box.
