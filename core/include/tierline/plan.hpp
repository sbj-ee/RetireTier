#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "tierline/date.hpp"
#include "tierline/decimal.hpp"
#include "tierline/filing.hpp"
#include "tierline/household_tax.hpp"
#include "tierline/irmaa.hpp"
#include "tierline/money.hpp"
#include "tierline/projection.hpp"
#include "tierline/rmd.hpp"
#include "tierline/rules.hpp"
#include "tierline/wisconsin_tax.hpp"

namespace tierline {

// One person in the plan.
struct PlanPerson {
  std::string name;
  Date birth;
  bool blind = false;
  Money traditional_balance;  // traditional IRA / 401(k), December 31 before start_year
  Money roth_balance;         // Roth IRA, same date
  // Social Security: annual net benefit in start_year dollars, received
  // from social_security_start_year on (whole years). Grows each later year
  // by the COLA: the published ss.cola rule when that year has one,
  // otherwise Plan::ss_cola.
  Money social_security_annual;
  std::optional<int> social_security_start_year;
  // Gross withdrawals wanted from the traditional account, by year. The RMD
  // is taken in any case; a planned withdrawal above it adds the difference.
  std::map<int, Money> planned_withdrawals;
  // Required when the rules leave the applicable age unresolved (born 1959).
  std::optional<ApplicableAge> rmd_applicable_age;
};

struct ConversionStrategy {
  enum class Kind {
    None,
    Fixed,     // fixed_by_year amounts
    FillBracket,  // convert up to the top of the federal bracket at fill_rate
  };
  Kind kind = Kind::None;
  std::map<int, Money> fixed_by_year;
  Decimal fill_rate;
  // FillBracket only: also keep IRMAA MAGI at or under the top of this
  // IRMAA tier for the premium year the conversion year sets (two years
  // on, using that year's rules, usually projected). 0 = stay out of IRMAA.
  std::optional<int> max_irmaa_tier;
  // Years conversions may happen (inclusive); unset = every plan year.
  std::optional<int> first_year;
  std::optional<int> last_year;
};

struct Plan {
  int start_year = 0;
  int end_year = 0;  // inclusive
  Filing filing;     // the same every year (no death or remarriage modeled)
  std::vector<PlanPerson> people;  // one, or two for married filing jointly
  // Income received every year, unchanged (nominal): interest, pensions,
  // wages, other. Fields owned by the plan (ira_distributions,
  // qualified_charitable_distributions, roth_conversions,
  // social_security_benefits) must be zero here.
  HouseholdIncome recurring;
  std::optional<std::string> state;  // "us-wi" or none
  WisconsinOptions wisconsin;
  ConversionStrategy conversions;
  // MAGI already on record for years before start_year (IRMAA looks back
  // two years). Missing years make that IRMAA unknown, never zero.
  std::map<int, MagiRecord> magi_history;
  Decimal investment_return;  // annual, both accounts
  Decimal ss_cola;            // assumed COLA where none is published
  ProjectionAssumptions rules_growth;  // for years with no published rules
};

struct PlanPersonYear {
  std::string name;
  int age = 0;  // attained by December 31
  Money traditional_start;
  Money rmd;
  Money withdrawal;  // total gross withdrawal (RMD included)
  Money conversion;
  Money traditional_end;
  Money roth_start;
  Money roth_end;
  Money social_security;
  IrmaaResult irmaa;
};

struct PlanYear {
  int year = 0;
  std::string federal_rules;  // "published", or "projected from 2027"
  std::string state_rules;    // same, or empty
  bool ss_cola_published = false;  // this year's COLA came from the rules
  std::optional<Decimal> conversion_limit_rate;  // FillBracket: the rate filled to
  std::optional<Money> irmaa_magi_cap;           // FillBracket with max_irmaa_tier
  // FillBracket: what stopped the conversion: "bracket", "irmaa" or
  // "balance" (nothing left to convert).
  std::string conversion_stopped_by;
  std::vector<PlanPersonYear> people;
  HouseholdYear household;
  HouseholdTax federal;
  std::optional<WisconsinTax> state;
  Money irmaa_surcharge;   // Part B IRMAA add-ons, people with a computed tier
  bool irmaa_unknown = false;  // someone on Medicare had no MAGI on record
  Money total_tax;  // federal + state + IRMAA surcharge
};

struct PlanResult {
  std::vector<PlanYear> years;
  Money total_federal;
  Money total_state;
  Money total_irmaa;
  Money total;
  bool irmaa_unknown = false;
  bool any_projected_rules = false;
  Money ending_traditional;
  Money ending_roth;
};

// Runs a plan year by year. For each year:
//   1. rules: federal (and state) for the year, published or projected
//   2. per person: RMD (prior year-end balance / Uniform Lifetime divisor,
//      from the first RMD year; first-year deferral to April 1 not used),
//      withdrawal = max(RMD, planned), Social Security
//   3. Roth conversion per the strategy, from the primary's traditional
//      balance first, after withdrawals
//   4. federal tax, state tax, IRMAA (MAGI from two years back)
//   5. balances: (start - withdrawal - conversion) x (1 + return) and
//      (Roth start + conversion) x (1 + return): flows at the start of the
//      year
// Taxes are reported, not paid out of the accounts. Not modeled: death and
// survivor filing, QCDs, spending needs, taxable brokerage accounts,
// IRMAA appeals (life-changing events), Part D IRMAA.
PlanResult run_plan(const Plan& plan, const std::filesystem::path& rules_dir, Trace* trace = nullptr);

// Reads a plan from JSON (format: see docs/plan-format.md). Throws
// std::invalid_argument with the offending field.
Plan plan_from_json(const nlohmann::json& doc);

// Throws std::invalid_argument for an inconsistent plan.
void validate_plan(const Plan& plan);

}  // namespace tierline
