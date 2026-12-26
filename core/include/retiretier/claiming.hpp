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
  // compare_survivor_ages: ages to start the survivor benefit (at least 60).
  // Empty: each whole age from the first month it could start to survivor
  // full retirement age, and the plan's choice.
  std::vector<AgeYM> survivor_ages;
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

// Who could take a survivor benefit in the plan, and when: nothing when no
// one is widowed.
struct SurvivorTiming {
  std::size_t person = 0;  // the survivor, in Plan::people
  AgeYM earliest;          // the first month it could start, as an age
  AgeYM plan_age;          // when the plan starts it
  // Each whole age from the first month still open to survivor full
  // retirement age, and the plan's own. One, or the plan's alone, when there
  // is nothing to choose.
  std::vector<AgeYM> ages;
};
std::optional<SurvivorTiming> survivor_timing(const Plan& plan, RulesCache& rules);

// The age, in whole months, reached in a month.
AgeYM age_in_month(const Date& birth, YearMonth month);

// For a plan with a survivor (a death_date, or late_spouse): the survivor's
// own claiming age against the age they start the survivor benefit, with the
// other's claiming age as the plan has it.
struct SurvivorAges {
  std::size_t person = 0;       // the survivor, in Plan::people
  AgeYM plan_age;               // when the plan starts their survivor benefit
  std::vector<AgeYM> own_ages;  // spec.ages of the survivor
  std::vector<AgeYM> survivor_ages;
  // Each run's ages: own, survivor (own outermost). full_retirement_ages:
  // for retirement, then for survivor benefits.
  ClaimingResult result;
};

// Nothing when no one is widowed, or there is only one age to try: the
// survivor benefit can't start before survivor full retirement age, or has
// started before the plan. Ages before the first possible month count as
// that month. With spec.survivor_ages given, only nothing without a survivor.
std::optional<SurvivorAges> compare_survivor_ages(const Plan& plan, const ClaimingSpec& spec, RulesCache& rules);

// The claiming ages still open to a person: whole ages 62 to 70 from the
// plan's first month, the first of them, and the plan's own. Only the plan's
// own when they have claimed already. For someone who dies in the plan, ages
// after the death all come to not claiming: one is enough.
std::vector<AgeYM> open_claim_ages(const Plan& plan, std::size_t person);

// Whole years 62 to 70.
std::vector<AgeYM> whole_claiming_ages();

}  // namespace retiretier
