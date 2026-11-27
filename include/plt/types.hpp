#pragma once
// ---------------------------------------------------------------------------
// Stage 1: The money model.
//
// All prices, cash, and P&L amounts are stored as INTEGER cents. Positions
// are integer share counts. This is the single most important "quant
// engineering" decision in a trading system: money must be exact.
// See docs/book/02-money-and-markets.md for the reasoning (fixed point,
// determinism, the 0.1 + 0.2 != 0.3 problem).
// ---------------------------------------------------------------------------
#include <cmath>
#include <cstdint>
#include <string>

namespace plt {

using Cents  = std::int64_t;   // 1/100 of a display currency unit
using Shares = std::int64_t;   // share count (negative = short)

// Round a dollar amount to integer cents. std::llround rounds to the
// nearest integer (a plain static_cast would truncate toward zero). This
// and the feed's price->cents conversion are the only two places in the
// system where a double becomes a Cents.
inline Cents dollars(double d) { return static_cast<Cents>(std::llround(d * 100.0)); }
inline double cents(Cents c)   { return static_cast<double>(c) / 100.0; }

// Format 123456 -> "1234.56": pad to at least 3 digits (5 -> "005"),
// then insert the decimal point two digits from the right.
inline std::string fmt(Cents c) {
  bool neg = c < 0;
  if (neg) c = -c;
  std::string s = std::to_string(c);
  while (s.size() < 3) s.insert(0, "0");
  s.insert(s.size() - 2, ".");
  return (neg ? "-" : "") + s;
}

}  // namespace plt
