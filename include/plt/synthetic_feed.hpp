#pragma once
#include <cmath>
#include <cstdint>
#include <random>
#include <string>
#include "events.hpp"
#include "types.hpp"

namespace plt {

// A deterministic synthetic Level-1 feed: geometric random walk with an
// AR(1) momentum term and regime-switching drift.
//
// This is a PRICE PROCESS, not a market simulator: it has no order flow,
// no queueing, no adverse selection, no overnight gaps. What it DOES have:
//  - a log-normal price (GBM), so prices stay positive and volatility is
//    scale-free (the right first approximation for equity returns);
//  - intraday momentum (AR(1)), which is what a short-horizon trend
//    strategy actually has to detect;
//  - drift regimes lasting 10-25 sessions, from a fixed set of per-session
//    drifts, so there are real trends to follow;
//  - a realistic-ish quote: last plus/minus a 1-3 cent half-spread and a
//    random top-of-book depth, so market orders pay real (synthetic)
//    transaction costs.
//
// Everything is seeded => the whole backtest is reproducible bit-for-bit.
// See docs/book/09-backtesting-and-data.md for what this captures and,
// just as important, what it does not.
class SyntheticFeed {
 public:
  SyntheticFeed(std::int64_t seed, const std::string& symbol, double s0Dollars,
                double dailyVol, std::int64_t ticksPerDay, double arphi)
      : rng_(static_cast<std::uint64_t>(seed)), sym_(symbol),
        logS_(std::log(s0Dollars)),
        perTickVol_(dailyVol / std::sqrt(static_cast<double>(ticksPerDay))),  // volatility scales as sqrt(time): per-tick = daily / sqrt(ticks per day)
        tpd_(ticksPerDay), phi_(arphi) {
    logS_prev_ = logS_;
    pickDrift();
  }

  // Advance one tick and return the new snapshot.
  MarketSnapshot next() {
    if (tick_ == tpd_) {  // new session
      day_++;
      tick_ = 0;
      regimeTicksLeft_ -= tpd_;
      if (regimeTicksLeft_ <= 0) pickDrift();
    }
    const double z = g_(rng_);  // one standard-normal draw (g_ is a distribution object; the call takes the engine)
    const double innov = perTickVol_ * z + phi_ * (logS_ - logS_prev_);  // AR(1): noise + phi * previous tick's return (short-horizon momentum)
    logS_prev_ = logS_;
    logS_ += perTickDrift_ + innov;
    Cents last = static_cast<Cents>(std::llround(std::exp(logS_) * 100.0));  // exp(log S) = price in dollars; *100 + round -> cents (the feed's one rounding boundary)
    if (last < 100) last = 100;  // keep the quote sane (1.00)
    const Cents half = 1 + static_cast<Cents>(rng_() % 3);  // 1..3 cents
    const Shares depth = 300 + static_cast<Shares>(rng_() % 4700);
    MarketSnapshot s;
    s.symbol = sym_;
    s.bid = last - half;
    s.ask = last + half;
    s.last = last;
    s.bidDepth = depth;
    s.askDepth = depth;
    s.tick = (day_ - 1) * tpd_ + tick_;
    s.day = day_;
    tick_++;
    return s;
  }

  std::int64_t ticksPerDay() const { return tpd_; }
  std::int64_t day() const { return day_; }

 private:
  // Pick the next per-session drift. The positive side is slightly fatter:
  // a stand-in for the trend/persistence a trend strategy profits from.
  void pickDrift() {
    static const double drifts[] = {-0.030, -0.015, -0.005, 0.000, 0.005, 0.015, 0.030};
    perTickDrift_ = drifts[rng_() % 7] / static_cast<double>(tpd_);  // per-session drift converted to per-tick
    regimeTicksLeft_ = (10 + rng_() % 16) * tpd_;
  }

  std::mt19937_64 rng_;
  std::normal_distribution<double> g_;  // mean 0, stddev 1
  std::string sym_;
  double logS_;
  double logS_prev_;
  double perTickVol_;
  double perTickDrift_ = 0.0;
  std::int64_t tpd_;
  double phi_;
  std::int64_t regimeTicksLeft_ = 0;
  std::int64_t tick_ = 0;
  std::int64_t day_ = 1;
};

}  // namespace plt
