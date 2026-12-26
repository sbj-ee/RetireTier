#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "retiretier/best_plan.hpp"
#include "retiretier/stress.hpp"

// The best plan in words: what to do, and a summary to take to an accountant
// or adviser as a starting point. Plain sentences, the same in the command
// line and the app.

namespace retiretier {

// "$1,234", "-$1,234": whole dollars.
std::string dollar_text(Money m);

// What the choice says to do, one sentence each, most people's order of
// deciding: Social Security, conversions, withdrawals.
std::vector<std::string> choice_steps(const Plan& plan, const PlanChoice& choice, RulesCache& rules);

// The steps that differ from another choice's.
std::vector<std::string> different_steps(const Plan& plan, const PlanChoice& choice, const PlanChoice& from,
                                         RulesCache& rules);

// What to keep in mind about the result, beyond its assumptions: a plan that
// ends before 90 makes claiming early look better than it may be.
std::vector<std::string> best_plan_cautions(const Plan& plan, const BestPlanResult& result);

// The best plan and the plan as written through every past market period in
// the history: sentences on how each holds up. Needs spending in the plan.
std::vector<std::string> market_check(const Plan& plan, const BestPlanResult& result, const ReturnHistory& history,
                                      const StressSpec& spec, const std::filesystem::path& rules_dir);

// "Social Security ages", "Roth conversions", "withdrawals".
std::string part_name(BestPlanResult::Part::What what);

struct AccountantSummaryOptions {
  std::string plan_name;
  std::string date;                    // as shown, such as "December 25, 2026"
  std::optional<Decimal> inflation;    // the result's figures are in start-year dollars at this rate
  std::vector<std::string> market_check;  // sentences on how it holds up in bad markets, if checked
};

// A self-contained page in the simple HTML a rich text viewer shows too (no
// scripts or styles beyond tables). `plan` is the plan as written. Holds
// names, birth years and amounts from the plan, so it is as private as the
// plan file.
std::string accountant_summary_html(const Plan& plan, const BestPlanResult& result,
                                    const AccountantSummaryOptions& options, RulesCache& rules);

}  // namespace retiretier
