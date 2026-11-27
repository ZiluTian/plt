#pragma once
#include <string>
#include "types.hpp"

namespace plt {

// A security reference: everything the platform needs to know about the
// asset being traded. Real venues maintain full reference-data feeds (the
// "master file"); we keep only the fields that matter for matching, fees,
// and risk.
struct Instrument {
  std::string symbol;
  std::string description;
  Cents  tickSize = 1;   // minimum price increment, in cents
  Shares lotSize  = 1;   // round-lot size (US equities: 100)
};

}  // namespace plt
