#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "retiretier/date.hpp"
#include "retiretier/decimal.hpp"
#include "retiretier/money.hpp"
#include "retiretier/rules.hpp"

// Social Security benefit amounts by claiming age: old-age (retirement),
// spouse's and widow(er)'s benefits, from 20 CFR 404 subparts D and E.
// Rates and ages are rules (ss.full_retirement_age, ss.age_reduction,
// ss.delayed_retirement_credit, ...); the arithmetic and rounding are here:
//   - reductions for months before full retirement age are rounded UP to
//     the next 10 cents (404.410), delayed retirement credits and the
//     82.5% survivor floor DOWN to the next 10 cents (404.313(b),
//     RS 00615.320), and each monthly benefit DOWN to the next $1
//     (404.304(f)); round_down_to_dollar does the last step.
// Every amount here is monthly, before the $1 rounding, for a given PIA.
// Not modeled: the family maximum, the government pension offset and WEP,
// disability, divorced spouses, child-in-care. The earnings test is applied
// by the plan (plan.cpp, YearPass::earnings_test).

namespace retiretier {

// An age in years and months: "67", "66y6m".
struct AgeYM {
  int years = 0;
  int months = 0;  // 0-11
  int total_months() const { return years * 12 + months; }
  std::string to_string() const;  // "67" or "66y6m"
  auto operator<=>(const AgeYM&) const = default;
};
AgeYM parse_age_ym(std::string_view text);

YearMonth add_months(YearMonth ym, int months);
int months_between(YearMonth from, YearMonth to);  // to - from

// The month a person reaches an age. An age is reached the day before the
// birthday (20 CFR 404.102), so someone born on the 1st reaches it in the
// month before.
YearMonth month_reaching(const Date& birth, AgeYM age);

AgeYM full_retirement_age(Rules rules, const Date& birth);           // 404.409(a)
AgeYM survivor_full_retirement_age(Rules rules, const Date& birth);  // 404.409(b)

// The first month of old-age benefits when claiming at an age (62 to 70).
// Before full retirement age a person must be 62 throughout the month
// (404.311(a)(2)), so a claim at 62 by someone not born on the 1st or 2nd
// starts the next month.
YearMonth retirement_entitlement_month(Rules rules, const Date& birth, AgeYM claim_age);

// Old-age benefit for `month`, for someone entitled from `entitlement`:
// the PIA reduced for months before full retirement age, or increased by
// delayed retirement credits. Credits earned in the year of filing count
// from the next January (404.313(c)(3)), except a claim in the month of
// age 70.
Money retirement_benefit(Rules rules, const Date& birth, Money pia, YearMonth entitlement, YearMonth month);

// The spouse's benefit paid on top of the person's own benefit while both
// spouses live: half the other's PIA (rounded down to 10 cents), less the
// person's own benefit. Before full retirement age only the excess over the
// person's own PIA is reduced, at the spouse's rate (404.411(d), 404.407(a)).
// Starts when both have claimed. Zero when there is no excess.
Money spouse_benefit_excess(Rules rules, const Date& birth, Money own_pia, YearMonth own_entitlement,
                            Money other_pia, YearMonth other_entitlement, YearMonth month);

// What a deceased spouse's record pays the survivor (before comparing with
// the survivor's own benefit): the deceased's PIA, plus their delayed
// retirement credits up to the month of death, reduced if the survivor
// starts before their survivor full retirement age (404.410(c)(1)); if the
// deceased took reduced benefits, at most the larger of what they would
// receive and 82.5% of the PIA (404.338(c)).
struct DeceasedRecord {
  Date birth;
  Money pia;  // current, with COLAs
  std::optional<YearMonth> entitlement;  // their old-age benefits started, if before death
  YearMonth death;  // month of death
};
Money survivor_benefit(Rules rules, const Date& survivor_birth, YearMonth survivor_entitlement,
                       const DeceasedRecord& deceased);

// A survivor benefit of `amount` (before the reduction) for a survivor
// entitled from `survivor_entitlement`: reduced for each month before their
// survivor full retirement age, up to the maximum at 60 (404.410(b)(2)),
// the reduction rounded up to the next 10 cents.
Money reduced_survivor_benefit(Rules rules, const Date& survivor_birth, YearMonth survivor_entitlement, Money amount);

// A survivor benefit when the deceased's record is known only by an
// old-age benefit amount: `benefit`, what they were paid, or would be paid,
// from `entitlement` (clamped to 62 through 70). Their PIA is taken as the
// amount that benefit implies at that age (to the cent). If they claimed
// (`claimed`) at or after full retirement age, the survivor gets that
// benefit; if they claimed before it, the PIA, at most the larger of their
// benefit and 82.5% of the PIA (404.338(c)); if they hadn't claimed, the
// PIA with every credit earned up to the month of death. Then reduced for
// the survivor's months before survivor full retirement age.
struct SurvivorFromBenefit {
  Money pia;       // the deceased's PIA, implied by `benefit`
  Money original;  // before the survivor's reduction and the limit
  Money paid;      // the survivor benefit
  bool limited = false;  // the 82.5% limit applied
};
SurvivorFromBenefit survivor_benefit_from_benefit(Rules rules, const Date& survivor_birth,
                                                  YearMonth survivor_entitlement, const Date& deceased_birth,
                                                  Money benefit, YearMonth entitlement, bool claimed,
                                                  YearMonth death);

// The earliest month a survivor can start survivor benefits: the month of
// death, or the month they reach 60.
YearMonth earliest_survivor_month(Rules rules, const Date& survivor_birth, YearMonth death);

// A PIA after a cost-of-living increase, rounded down to the next 10 cents
// (42 U.S.C. 415(i)(2)(A)(ii)).
Money apply_cola(Money pia, const Decimal& cola);

Money round_down_to_dime(Money m);
Money round_down_to_dollar(Money m);

}  // namespace retiretier
