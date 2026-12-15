#pragma once

#include <vector>

#include "retiretier/decimal.hpp"
#include "retiretier/int128.hpp"
#include "retiretier/money.hpp"
#include "retiretier/plan.hpp"

// Start-year ("today's") dollars: plan results divided by inflation since
// the plan's start.

namespace retiretier {

// Converts amounts to start_year dollars at a constant inflation rate.
// An amount paid during year y is divided by (1 + inflation)^(y - start_year);
// a balance at the end of year y by (1 + inflation)^(y - start_year + 1), as
// the stress test values its ending balance. The factors are fixed-point
// with 18 decimals (each step rounded to the nearest unit), and amounts are
// rounded to the nearest cent once.
class Deflator {
 public:
  Deflator(const Decimal& inflation, int start_year, int end_year);
  Money flow(Money m, int year) const { return apply(m, year - start_year_); }
  Money end_of_year(Money m, int year) const { return apply(m, year - start_year_ + 1); }
  const Decimal& inflation() const { return inflation_; }

 private:
  Money apply(Money m, int k) const;
  Decimal inflation_;
  int start_year_;
  std::vector<detail::i128> factors_;  // 1 / (1 + inflation)^k, times 10^18
};

// The inflation a plan's start-year dollars use: Plan::inflation, or else
// the plan's rules_growth.cpi_u.
Decimal plan_inflation(const Plan& plan);

// A copy of a plan's results in start_year dollars. Each year's money
// figures are converted (flows during the year, balances at its end), and
// the totals are the sums of the converted years. Not converted: the year's
// tax inputs (PlanYear::household), the Wisconsin return's detail other than
// its tax, IRMAA results, and amounts quoted in the notes.
PlanResult to_start_year_dollars(const Plan& plan, const PlanResult& result, const Decimal& inflation);

}  // namespace retiretier
