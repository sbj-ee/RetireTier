#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <stdexcept>

#include "../test_support.hpp"
#include "tierline/household_tax.hpp"
#include "tierline/projection.hpp"
#include "tierline/wisconsin_tax.hpp"

using Catch::Matchers::ContainsSubstring;
using tierline::Date;
using tierline::Filer;
using tierline::Filing;
using tierline::FilingStatus;
using tierline::HouseholdYear;
using tierline::Money;
using tierline::Rules;
using tierline::RuleSet;
using tierline::RulesError;

namespace {
const RuleSet& wi2026() {
  static const RuleSet rs = RuleSet::load_file(tierline::test::rules_dir() / "us-wi" / "2026.json");
  return rs;
}
Rules wi() { return Rules::untraced(wi2026()); }
Rules fed() { return Rules::untraced(tierline::test::federal_2026()); }

Money sd(FilingStatus s, const char* income) {
  return tierline::wisconsin_standard_deduction(wi(), s, Money::parse(income));
}

HouseholdYear single_2026(Date birth) {
  HouseholdYear h;
  h.tax_year = 2026;
  h.filing = Filing{FilingStatus::Single, false};
  h.primary = Filer{birth, false};
  return h;
}

tierline::WisconsinTax both(const HouseholdYear& h, tierline::WisconsinOptions o = {}) {
  return tierline::wisconsin_household_tax(wi(), h, tierline::federal_household_tax(fed(), h), o);
}
}  // namespace

TEST_CASE("Wisconsin 2026 sliding-scale standard deduction", "[wisconsin]") {
  // Single: 13,960 to 20,119; less 12% of income over 20,120; 0 over 136,453.
  CHECK(sd(FilingStatus::Single, "0") == Money::dollars(13960));
  CHECK(sd(FilingStatus::Single, "20119") == Money::dollars(13960));
  CHECK(sd(FilingStatus::Single, "20120") == Money::dollars(13960));
  CHECK(sd(FilingStatus::Single, "50000") == Money::parse("10374.40"));  // 13,960 - 12% x 29,880
  CHECK(sd(FilingStatus::Single, "136453") == Money::parse("0.04"));
  CHECK(sd(FilingStatus::Single, "136454") == Money{});
  // Married filing jointly: 25,840; 19.778% over 29,040; 0 over 159,690.
  CHECK(sd(FilingStatus::MarriedJoint, "29039") == Money::dollars(25840));
  CHECK(sd(FilingStatus::MarriedJoint, "159690") == Money::parse("0.04"));
  CHECK(sd(FilingStatus::MarriedJoint, "500000") == Money{});
  // Head of household: 22.515% down to the single schedule at 58,827, then 12%.
  CHECK(sd(FilingStatus::HeadOfHousehold, "20119") == Money::dollars(18030));
  CHECK(sd(FilingStatus::HeadOfHousehold, "58827") == Money::parse("9315.12"));
  CHECK(sd(FilingStatus::HeadOfHousehold, "58828") == Money::parse("9315.04"));
  CHECK(sd(FilingStatus::HeadOfHousehold, "100000") == sd(FilingStatus::Single, "100000"));
  // Married filing separately: 12,280; 19.778% over 13,780; 0 over 75,869.
  CHECK(sd(FilingStatus::MarriedSeparate, "13779") == Money::dollars(12280));
  CHECK(sd(FilingStatus::MarriedSeparate, "75870") == Money{});
  CHECK_THROWS_AS(sd(FilingStatus::QualifyingSurvivingSpouse, "1000"), RulesError);
}

TEST_CASE("Wisconsin attains an age on the birthday, unlike federal", "[wisconsin]") {
  // Born 1959-12-31: 67 on 2026-12-31, so the subtraction applies for 2026.
  auto h = single_2026(Date{1959, 12, 31});
  h.income.ira_distributions = Money::dollars(30000);
  auto t = both(h);
  CHECK(t.retirement_subtraction_limit == Money::dollars(24000));
  CHECK(t.subtraction_retirement == Money::dollars(24000));
  CHECK(t.exemptions == Money::dollars(950));  // 700 + 250 (65+)
  // Born 1960-01-01: federal law would treat the age as attained on
  // 2026-12-31; Wisconsin uses the birthday, so 67 only on 2027-01-01.
  h.primary.birth = Date{1960, 1, 1};
  t = both(h);
  CHECK(t.retirement_subtraction_limit == Money{});
  CHECK(t.subtraction_retirement == Money{});
  CHECK_FALSE(t.credits_barred);
}

TEST_CASE("Wisconsin income: additions and subtractions", "[wisconsin]") {
  auto h = single_2026(Date{1970, 6, 1});  // 56: no retirement subtraction, no 65 exemption
  h.income.wages = Money::dollars(60000);
  h.income.taxable_interest = Money::dollars(3000);
  h.income.us_government_interest = Money::dollars(1200);
  h.income.tax_exempt_interest = Money::dollars(2000);
  h.income.tax_exempt_interest_wi_exempt = Money::dollars(500);
  const auto t = both(h);
  CHECK(t.federal_agi == Money::dollars(63000));
  CHECK(t.addition_state_municipal_interest == Money::dollars(1500));
  CHECK(t.subtraction_us_government_interest == Money::dollars(1200));
  CHECK(t.wisconsin_income == Money::dollars(63300));
  CHECK(t.standard_deduction == Money::parse("8778.40"));  // 13,960 - 12% x 43,180
  CHECK(t.exemptions == Money::dollars(700));
  CHECK(t.taxable_income == Money::parse("53821.60"));
  CHECK(t.tax == Money::parse("2249.00"));  // 2,149.81 + 5.3% x 1,871.60 = 2,249.0048
}

TEST_CASE("QCDs are not retirement income Wisconsin can subtract", "[wisconsin]") {
  auto h = single_2026(Date{1955, 3, 3});
  h.income.ira_distributions = Money::dollars(20000);
  h.income.qualified_charitable_distributions = Money::dollars(5000);
  h.income.pensions_annuities = Money::dollars(4000);
  const auto t = both(h);
  CHECK(t.qualifying_retirement_income == Money::dollars(19000));
  CHECK(t.subtraction_retirement == Money::dollars(19000));
}

TEST_CASE("married filing separately: own exemption and own limit", "[wisconsin]") {
  HouseholdYear h;
  h.tax_year = 2026;
  h.filing = Filing{FilingStatus::MarriedSeparate, true};
  h.primary = Filer{Date{1955, 3, 3}, false};
  h.income.ira_distributions = Money::dollars(60000);
  const auto t = both(h);
  CHECK(t.retirement_subtraction_limit == Money::dollars(24000));
  CHECK(t.exemptions == Money::dollars(950));
}

TEST_CASE("Roth conversions and the retirement subtraction option", "[wisconsin]") {
  auto h = single_2026(Date{1955, 3, 3});
  h.income.roth_conversions = Money::dollars(30000);
  auto t = both(h);
  CHECK(t.subtraction_retirement == Money::dollars(24000));
  CHECK(t.roth_conversions_counted);
  tierline::WisconsinOptions conservative;
  conservative.roth_conversions_qualify_for_retirement_subtraction = false;
  t = both(h, conservative);
  CHECK(t.subtraction_retirement == Money{});
  CHECK_FALSE(t.roth_conversions_counted);
  CHECK_FALSE(t.credits_barred);
}

TEST_CASE("Wisconsin input and rules are checked", "[wisconsin]") {
  auto h = single_2026(Date{1960, 1, 15});
  h.income.taxable_interest = Money::dollars(100);
  h.income.us_government_interest = Money::dollars(200);
  CHECK_THROWS_AS(tierline::federal_household_tax(fed(), h), std::invalid_argument);

  h = single_2026(Date{1960, 1, 15});
  h.income.tax_exempt_interest = Money::dollars(100);
  h.income.tax_exempt_interest_wi_exempt = Money::dollars(200);
  CHECK_THROWS_AS(tierline::federal_household_tax(fed(), h), std::invalid_argument);

  h = single_2026(Date{1960, 1, 15});
  const auto f = tierline::federal_household_tax(fed(), h);
  CHECK_THROWS_AS(tierline::wisconsin_household_tax(fed(), h, f), RulesError);  // federal rules
  auto other_year = h;
  other_year.tax_year = 2027;
  CHECK_THROWS_AS(tierline::wisconsin_household_tax(wi(), other_year, f), RulesError);

  auto qss = h;
  qss.filing = Filing{FilingStatus::QualifyingSurvivingSpouse, false};
  CHECK_THROWS_WITH(tierline::wisconsin_household_tax(wi(), qss, tierline::federal_household_tax(fed(), qss)),
                    ContainsSubstring("single or head of household"));
}

TEST_CASE("Wisconsin 2027 is projected from 2026 and traced", "[wisconsin][projection]") {
  const auto a = tierline::ProjectionAssumptions{tierline::Decimal::parse("0.03"), {}, {}, {}};
  const auto wi2027 = tierline::resolve_rules(tierline::test::rules_dir(), "us-wi", 2027, a);
  CHECK(wi2027.projected_from() == 2026);
  const auto r = Rules::untraced(wi2027);
  // Indexed: 13,960 x 1.03 = 14,378.80 -> nearest $10.
  CHECK(tierline::wisconsin_standard_deduction(r, FilingStatus::Single, Money::dollars(1000)) ==
        Money::dollars(14380));
  // Not indexed.
  CHECK(r.money("wi.retirement_subtraction.individual_limit") == Money::dollars(24000));
  CHECK(r.money("wi.exemption.personal") == Money::dollars(700));

  auto h = single_2026(Date{1955, 3, 3});
  h.tax_year = 2027;
  h.income.ira_distributions = Money::dollars(50000);
  const auto fed2027 = Rules::untraced(tierline::test::federal_2027());
  tierline::Trace trace;
  const auto t = tierline::wisconsin_household_tax(Rules{wi2027, trace}, h, tierline::federal_household_tax(fed2027, h));
  CHECK(t.subtraction_retirement == Money::dollars(24000));
  CHECK(trace.any_projected());
}
