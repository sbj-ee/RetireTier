#pragma once

#include <map>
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
// the stress test values its ending balance. With inflation by year, each
// year's own: the factor for the end of year y takes out the inflation
// during every year from start_year through y. The factors are fixed-point
// with 18 decimals (each step rounded to the nearest unit), and amounts are
// rounded to the nearest cent once.
class Deflator {
 public:
  Deflator(const Decimal& inflation, int start_year, int end_year);
  // The same, for dollars of base_year instead of start_year. base_year may
  // be before start_year or after end_year; years before it are inflated.
  Deflator(const Decimal& inflation, int start_year, int end_year, int base_year);
  // With the inflation during some years given by year
  // (Plan::inflation_by_year) instead of `inflation`.
  Deflator(const Decimal& inflation, int start_year, int end_year, int base_year,
           const std::map<int, Decimal>& by_year);
  Money flow(Money m, int year) const { return apply(m, year - base_year_); }
  Money end_of_year(Money m, int year) const { return apply(m, year - base_year_ + 1); }
  const Decimal& inflation() const { return inflation_; }
  int base_year() const { return base_year_; }

 private:
  void build(int first_year, int last_year);
  Money apply(Money m, int k) const;
  Decimal inflation_;
  std::map<int, Decimal> by_year_;
  int base_year_;
  int first_k_ = 0;  // the exponent of factors_[0]
  std::vector<detail::i128> factors_;  // 1 / (1 + inflation)^k, times 10^18, for k from first_k_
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

// The same conversion into dollars of base_year: amounts in years after
// base_year are deflated, amounts in years before it inflated. With
// base_year == plan.start_year this is to_start_year_dollars. Both take
// the plan's inflation_by_year in place of `inflation` for those years.
PlanResult to_base_year_dollars(const Plan& plan, const PlanResult& result, const Decimal& inflation, int base_year);

}  // namespace retiretier
