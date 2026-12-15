#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "retiretier/date.hpp"
#include "retiretier/decimal.hpp"
#include "retiretier/filing.hpp"
#include "retiretier/household_tax.hpp"
#include "retiretier/irmaa.hpp"
#include "retiretier/money.hpp"
#include "retiretier/projection.hpp"
#include "retiretier/rmd.hpp"
#include "retiretier/rules.hpp"
#include "retiretier/wisconsin_tax.hpp"

namespace retiretier {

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
  // Qualified charitable distributions from the traditional account, paid
  // straight to charity: the same nominal amount every year, or by year
  // (a by-year entry wins). Only from the year the person reaches 70 1/2
  // (qcd.minimum_age) by December 31, and at most qcd.annual_limit. They
  // count toward the RMD and are not taxable.
  Money qcd_annual;
  std::map<int, Money> qcds;
  // Joint plans only, at most one person: the spouse who dies. The joint
  // return is still filed for the year of death; from the next year the
  // survivor files as Plan::survivor_filing_status, inherits both accounts
  // (spousal rollover, so RMDs use the survivor's age), and keeps the larger
  // of the two Social Security benefits.
  std::optional<Date> death_date;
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
  Filing filing;     // every year, until a death (see PlanPerson::death_date)
  // After a death: single, or qss (only for the two years after the year of
  // death, and only with a dependent child; then single).
  FilingStatus survivor_filing_status = FilingStatus::Single;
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

  // Cash flow. Without `spending`, taxes are only reported. With it, each
  // year must fund spending + federal tax + state tax + IRMAA surcharges
  // from: Social Security, recurring income (adjustments aside), cash taken
  // out of the traditional accounts (withdrawals beyond QCDs), and cash
  // account interest; then from the cash account; then extra traditional
  // withdrawals, grossed up for the tax they cause; then Roth. Money left
  // over goes into the cash account. What cannot be funded is reported as
  // unfunded.
  std::optional<Money> spending;  // after-tax, in start_year dollars
  Decimal spending_growth;        // annual
  Money cash_balance;             // cash / taxable account, December 31 before start_year
  Decimal cash_return;            // its interest is taxable interest each year
  // For comparisons: the tax rate assumed on traditional money left at the
  // end, so ending balances can be compared after tax.
  std::optional<Decimal> ending_traditional_tax_rate;
};

struct PlanPersonYear {
  std::string name;
  bool alive = true;  // false in the years after the year of death
  int age = 0;  // attained by December 31
  Money traditional_start;
  Money rmd;
  Money qcd;
  Money withdrawal;  // total gross traditional withdrawal: RMD, planned, QCD and spending top-up
  Money spending_withdrawal;  // the top-up part, to fund spending and tax
  Money conversion;
  Money roth_withdrawal;
  Money traditional_end;
  Money roth_start;
  Money roth_end;
  Money social_security;
  IrmaaResult irmaa;
};

struct PlanYear {
  int year = 0;
  Filing filing;  // the return filed this year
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
  // Cash flow (all zero without Plan::spending).
  Money spending;
  Money cash_start;
  Money cash_interest;
  Money cash_end;
  Money unfunded;  // spending and tax no account could cover
  std::vector<std::string> notes;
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
  Money ending_cash;
  Money total_unfunded;
  // cash + Roth + traditional x (1 - ending_traditional_tax_rate), when the
  // rate is given.
  std::optional<Money> ending_after_tax;
};

// Runs a plan year by year. For each year:
//   1. rules: federal (and state) for the year, published or projected
//   2. filing status (survivor status after a death), Social Security
//   3. per person: RMD (prior year-end balance / Uniform Lifetime divisor,
//      from the first RMD year; first-year deferral to April 1 not used),
//      QCD, withdrawal = max(RMD, planned + QCD)
//   4. with spending: the extra traditional withdrawal needed to fund
//      spending and tax (the conversion is recomputed for each candidate)
//   5. Roth conversion per the strategy, from the primary's (or survivor's)
//      traditional balance first, after withdrawals
//   6. federal tax, state tax, IRMAA (MAGI from two years back; a deceased
//      spouse pays through the month of death)
//   7. balances: (start - withdrawals - conversion) x (1 + return) and
//      (Roth start + conversion - Roth withdrawal) x (1 + return): flows at
//      the start of the year. After the year of death the survivor holds
//      both accounts.
// Not modeled: taxable account gains and dividends (the cash account earns
// interest only), IRMAA appeals (life-changing events), Part D IRMAA, the
// survivor benefit reduction for claiming before full retirement age.
PlanResult run_plan(const Plan& plan, const std::filesystem::path& rules_dir, Trace* trace = nullptr);

// Reads a plan from JSON (format: see docs/plan-format.md). Throws
// std::invalid_argument with the offending field.
Plan plan_from_json(const nlohmann::json& doc);

// Throws std::invalid_argument for an inconsistent plan.
void validate_plan(const Plan& plan);

// A plan and its variants, for comparison. The document is a plan with an
// optional "name" (default "base") and "variants": [{"name": ..., "patch":
// {...}}]: each variant is the base plan with the patch applied as a JSON
// merge patch (RFC 7386), so it can change any field.
struct NamedPlan {
  std::string name;
  Plan plan;
};
std::vector<NamedPlan> plans_from_json(const nlohmann::json& doc);

}  // namespace retiretier
