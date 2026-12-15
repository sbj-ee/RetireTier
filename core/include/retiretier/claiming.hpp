#pragma once

#include <optional>
#include <vector>

#include "retiretier/plan.hpp"
#include "retiretier/projection.hpp"
#include "retiretier/ss_benefits.hpp"

// Social Security claiming ages compared: the same plan run for every
// combination of claiming ages, measured at one or more horizons (the end
// of a plan year: when the last survivor dies, say).

namespace retiretier {

struct ClaimingSpec {
  // Claiming ages to try, per person in plan order (each 62 to 70).
  std::vector<std::vector<AgeYM>> ages;
  // Years at whose end to measure; each from start_year to end_year.
  // Empty: end_year only.
  std::vector<int> horizons;
  unsigned threads = 0;  // 0: hardware concurrency
  // Set: every figure in start-year dollars at this inflation (real_dollars.hpp).
  std::optional<Decimal> inflation;
};

struct ClaimingRun {
  std::vector<AgeYM> ages;  // per person
  // Per horizon: the after-tax value at the end of that year (the total of
  // the balances without ending_traditional_tax_rate), Social Security
  // received and total tax up to then, and spending left unfunded.
  std::vector<Money> value;
  std::vector<Money> social_security;
  std::vector<Money> tax;
  std::vector<Money> unfunded;
};

struct ClaimingResult {
  std::vector<int> horizons;
  bool after_tax = false;  // value is after tax (ending_traditional_tax_rate set)
  std::vector<AgeYM> full_retirement_ages;  // per person
  std::vector<ClaimingRun> runs;  // every combination, first person's ages outermost
};

// Needs a plan with social_security_pia for everyone. Runs one plan per
// combination; values at earlier horizons come from that run's years (a
// plan never looks ahead, so this equals ending the plan there).
ClaimingResult compare_claiming(const Plan& plan, const ClaimingSpec& spec, RulesCache& rules);

// Whole years 62 to 70.
std::vector<AgeYM> whole_claiming_ages();

}  // namespace retiretier
