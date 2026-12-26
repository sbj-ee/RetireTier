#pragma once

#include <optional>
#include <string>
#include <vector>

#include "retiretier/plan.hpp"

// Plans from different files side by side. Files can differ in more than one
// choice: the years they cover, inflation, how leftovers are taxed. So figures
// are over the years every plan covers, in dollars of the first of those
// years, and what keeps them from being like for like is said in words.

namespace retiretier {

struct ComparedPlan {
  std::string label;
  Plan plan;
  PlanResult result;  // run_plan's, nominal
};

struct ComparisonRow {
  std::string label;
  std::vector<std::string> cells;  // per plan
  std::vector<Money> amounts;      // the same, for a row of money
  bool differs = false;            // between any two plans
};

struct PlanComparison {
  int first_year = 0, last_year = 0;  // the years every plan covers
  bool real = false;       // in first_year dollars, each plan at its own inflation
  bool after_tax = false;  // `left` is after tax (every plan has ending_traditional_tax_rate)
  std::vector<Money> left;      // at the end of last_year, per plan
  std::vector<Money> unfunded;  // spending not covered through last_year
  // The plan that covers the most spending and then leaves the most; none on
  // a tie, or when the plans spend different amounts (more left can then
  // simply mean less spent).
  std::optional<std::size_t> best;
  std::vector<ComparisonRow> results;  // the first is `left`
  std::vector<ComparisonRow> inputs;   // what each plan assumes and decides
  std::vector<std::string> cautions;
};

// Two or more plans. Throws std::invalid_argument when they have no year in
// common.
PlanComparison compare_plans(const std::vector<ComparedPlan>& plans);

// Which plan is ahead and by how much, in a sentence.
std::string comparison_summary(const std::vector<ComparedPlan>& plans, const PlanComparison& comparison);

}  // namespace retiretier
