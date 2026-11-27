#pragma once
#include <algorithm>
#include <cstdlib>
#include <map>
#include <string>
#include "order.hpp"
#include "types.hpp"

namespace plt {

// Position and cash accounting. All integer cents; see
// docs/book/06-portfolio-accounting.md for the invariants:
//
//   cash_end  = cash_start - fees - sum over fills (delta_shares * price)
//   equity    = cash + sum over positions (qty * mark)
//   equity    = initial + realized + unrealized - fees
//
// The realized-P&L update on a fill that reduces (or flips) a position:
//   long:  realized += closed * (price - avgCost)
//   short: realized += closed * (avgCost - price)
class Portfolio {
 public:
  struct Position {
    Shares qty = 0;      // signed: negative = short
    Cents  avgCost = 0;  // average cost basis of the current position
    Cents  realized = 0; // cumulative realized P&L on this symbol
  };

  explicit Portfolio(Cents initialCash) : cash_(initialCash), initial_(initialCash) {}

  // `side`/`qty` describe the fill of the order the client is the taker of.
  // Returns the realized-P&L delta caused by this leg (0 for an open).
  Cents applyFill(const std::string& sym, Side side, Shares qty, Cents price, Cents fee) {
    auto& p = pos_[sym];
    const Cents realBefore = p.realized;
    const Shares d = (side == Side::BUY) ? qty : -qty;
    cash_ -= fee;
    cash_ -= d * price;   // buy spends cash; sale (incl. short open) adds cash
    if (p.qty == 0) {
      p.qty = d;
      p.avgCost = price;
    } else if ((p.qty > 0) == (d > 0)) {
      // Adding to the position: re-average. Integer division truncates:
      // error < 1 cent per add (storing total cost instead would remove it).
      p.avgCost = (p.avgCost * p.qty + price * d) / (p.qty + d);
      p.qty += d;
    } else {
      // Reducing or flipping: realize P&L on the closed shares.
      const Shares closed = std::min(std::llabs(p.qty), std::llabs(d));
      p.realized += (p.qty > 0) ? closed * (price - p.avgCost)
                                : closed * (p.avgCost - price);
      p.qty += d;
      if (p.qty == 0) p.avgCost = 0;
      else if ((p.qty > 0) == (d > 0)) p.avgCost = price;  // flipped: fresh basis
      // partial close: keep the old average
    }
    return p.realized - realBefore;
  }

  Shares position(const std::string& sym) const {
    auto it = pos_.find(sym);
    return it == pos_.end() ? 0 : it->second.qty;
  }
  Cents avgCost(const std::string& sym) const {
    auto it = pos_.find(sym);
    return it == pos_.end() ? 0 : it->second.avgCost;
  }
  Cents realizedPnl(const std::string& sym) const {
    auto it = pos_.find(sym);
    return it == pos_.end() ? 0 : it->second.realized;
  }
  Cents totalRealized() const {
    Cents r = 0;
    for (auto& [s, p] : pos_) r += p.realized;
    return r;
  }

  Cents cash() const { return cash_; }
  Cents initial() const { return initial_; }

  void mark(const std::string& sym, Cents lastPrice) { last_[sym] = lastPrice; }

  Cents equity() const {
    Cents e = cash_;
    for (auto& [s, p] : pos_) {
      auto it = last_.find(s);
      e += p.qty * (it == last_.end() ? 0 : it->second);
    }
    return e;
  }

  // Mark-to-market P&L of open positions (excludes fees).
  Cents totalUnrealized() const {
    Cents u = 0;
    for (auto& [s, p] : pos_) {
      auto it = last_.find(s);
      if (it != last_.end() && p.qty != 0) u += p.qty * (it->second - p.avgCost);
    }
    return u;
  }

 private:
  Cents cash_;
  Cents initial_;
  std::map<std::string, Position> pos_;
  std::map<std::string, Cents> last_;
};

}  // namespace plt
