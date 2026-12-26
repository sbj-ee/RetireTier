#pragma once

#include <atomic>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "retiretier/plan.hpp"
#include "retiretier/projection.hpp"
#include "retiretier/ss_benefits.hpp"
#include "retiretier/strategy_search.hpp"

// The best plan found: Social Security ages, a survivor's benefit, Roth
// conversions and withdrawals searched together, since each changes what is
// best for the others. "Best" is by the plan's own assumptions, ranked as the
// strategy search ranks (ranks_ahead).

namespace retiretier {

// What the search decides. Applied to a plan by apply_choice().
struct PlanChoice {
  Strategy strategy;
  // Per person, in plan order. Empty when benefits don't come from a PIA:
  // they stay as the plan has them.
  std::vector<AgeYM> claim_ages;
  std::optional<AgeYM> survivor_age;  // when there is a survivor benefit to time
};

Plan apply_choice(const Plan& plan, const PlanChoice& choice);

// The JSON merge patch that turns the plan file's base plan into the choice,
// for a variant. Claiming ages are in "people", which a patch replaces whole:
// later changes to the base plan's people don't reach such a variant.
nlohmann::json choice_patch(const nlohmann::json& doc, const PlanChoice& choice);

// The same for Social Security ages alone (as PlanChoice has them): the rest
// stays as the base plan has it.
nlohmann::json ages_patch(const nlohmann::json& doc, const std::vector<AgeYM>& claim_ages,
                          const std::optional<AgeYM>& survivor_age);

struct BestPlanSpec {
  // Its dimensions; its threads and inflation aren't used. Nor are its window
  // names: which milestones leave any years follows the claiming ages, so the
  // defaults are tried at each.
  SearchSpec strategies;
  // With this many combinations or fewer, every one is tried. With more, the
  // search tries every strategy at a spread of claiming ages, then every
  // claiming age with the leading strategies, and so on until neither helps.
  std::size_t try_all = 10000;
  unsigned threads = 0;  // 0: hardware concurrency
  std::optional<Decimal> inflation;  // figures in start-year dollars at this inflation
  // Read and written while running, from any thread.
  const std::atomic<bool>* cancel = nullptr;  // true: stop, throwing BestPlanCancelled
  std::atomic<std::size_t>* done = nullptr;   // combinations run so far
};

struct BestPlanCancelled : std::runtime_error {
  BestPlanCancelled() : std::runtime_error("the search was stopped") {}
};

// The value (as SearchRun::value) if the plan ended at the end of `year`.
struct ValueAt {
  int year = 0;
  Money value;
  Money unfunded;
};

struct BestPlanRun {
  PlanChoice choice;
  SearchRun measures;            // its strategy is choice.strategy
  std::vector<ValueAt> horizons;  // shorter and longer lives; the leaders and the plan as written
};

struct BestPlanResult {
  std::size_t tried = 0;   // different combinations run
  bool tried_all = false;  // every combination: otherwise the best found, perhaps not the best there is
  // Set when the plan has no ending_traditional_tax_rate: the rate taken on
  // traditional money left at the end, without which not converting would win.
  std::optional<Decimal> assumed_tax_rate;

  BestPlanRun as_written;
  bool improves = false;  // the best ranks ahead of the plan as written
  BestPlanRun best;
  // Other ways to do nearly as well, best first: the best with other Social
  // Security ages, and the best with another strategy.
  std::vector<BestPlanRun> alternatives;

  // What each part of the best is worth: how much less there would be with
  // that part as the plan has it, and the rest as in the best.
  struct Part {
    enum class What { SocialSecurity, Conversions, Withdrawals } what;
    Money worth;
    Money unfunded;  // spending left unfunded without it
  };
  std::vector<Part> parts;  // the parts that differ from the plan

  // The plan year by year under the best, for what to do each year. Nominal.
  Plan best_plan;
  PlanResult best_result;
};

BestPlanResult find_best_plan(const Plan& plan, const BestPlanSpec& spec, RulesCache& rules);

}  // namespace retiretier
