#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <stdexcept>

#include "../test_support.hpp"
#include "retiretier/household_tax.hpp"
#include "retiretier/projection.hpp"
#include "retiretier/wisconsin_tax.hpp"

using Catch::Matchers::ContainsSubstring;
using retiretier::Date;
using retiretier::Filer;
using retiretier::Filing;
using retiretier::FilingStatus;
using retiretier::HouseholdYear;
using retiretier::Money;
using retiretier::Rules;
using retiretier::RuleSet;
using retiretier::RulesError;

namespace {
const RuleSet& wi2026() {
  static const RuleSet rs = RuleSet::load_file(retiretier::test::rules_dir() / "us-wi" / "2026.json");
  return rs;
}
Rules wi() { return Rules::untraced(wi2026()); }
Rules fed() { return Rules::untraced(retiretier::test::federal_2026()); }

Money sd(FilingStatus s, const char* income) {
  return retiretier::wisconsin_standard_deduction(wi(), s, Money::parse(income));
}

HouseholdYear single_2026(Date birth) {
  HouseholdYear h;
  h.tax_year = 2026;
  h.filing = Filing{FilingStatus::Single, false};
  h.primary = Filer{birth, false};
  return h;
}

retiretier::WisconsinTax both(const HouseholdYear& h, retiretier::WisconsinOptions o = {}) {
  return retiretier::wisconsin_household_tax(wi(), h, retiretier::federal_household_tax(fed(), h), o);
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
  retiretier::WisconsinOptions conservative;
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
  CHECK_THROWS_AS(retiretier::federal_household_tax(fed(), h), std::invalid_argument);

  h = single_2026(Date{1960, 1, 15});
  h.income.tax_exempt_interest = Money::dollars(100);
  h.income.tax_exempt_interest_wi_exempt = Money::dollars(200);
  CHECK_THROWS_AS(retiretier::federal_household_tax(fed(), h), std::invalid_argument);

  h = single_2026(Date{1960, 1, 15});
  const auto f = retiretier::federal_household_tax(fed(), h);
  CHECK_THROWS_AS(retiretier::wisconsin_household_tax(fed(), h, f), RulesError);  // federal rules
  auto other_year = h;
  other_year.tax_year = 2027;
  CHECK_THROWS_AS(retiretier::wisconsin_household_tax(wi(), other_year, f), RulesError);

  auto qss = h;
  qss.filing = Filing{FilingStatus::QualifyingSurvivingSpouse, false};
  CHECK_THROWS_WITH(retiretier::wisconsin_household_tax(wi(), qss, retiretier::federal_household_tax(fed(), qss)),
                    ContainsSubstring("single or head of household"));
}

TEST_CASE("Wisconsin 2027 is projected from 2026 and traced", "[wisconsin][projection]") {
  const auto a = retiretier::ProjectionAssumptions{retiretier::Decimal::parse("0.03"), {}, {}, {}, {}};
  const auto wi2027 = retiretier::resolve_rules(retiretier::test::rules_dir(), "us-wi", 2027, a);
  CHECK(wi2027.projected_from() == 2026);
  const auto r = Rules::untraced(wi2027);
  // Indexed: 13,960 x 1.03 = 14,378.80 -> nearest $10.
  CHECK(retiretier::wisconsin_standard_deduction(r, FilingStatus::Single, Money::dollars(1000)) ==
        Money::dollars(14380));
  // Not indexed.
  CHECK(r.money("wi.retirement_subtraction.individual_limit") == Money::dollars(24000));
  CHECK(r.money("wi.exemption.personal") == Money::dollars(700));

  auto h = single_2026(Date{1955, 3, 3});
  h.tax_year = 2027;
  h.income.ira_distributions = Money::dollars(50000);
  const auto fed2027 = Rules::untraced(retiretier::test::federal_2027());
  retiretier::Trace trace;
  const auto t = retiretier::wisconsin_household_tax(Rules{wi2027, trace}, h, retiretier::federal_household_tax(fed2027, h));
  CHECK(t.subtraction_retirement == Money::dollars(24000));
  CHECK(trace.any_projected());
}

TEST_CASE("Wisconsin subtracts 30% of long-term gain, none of short-term", "[wisconsin][gains]") {
  auto h = single_2026(Date{1980, 1, 1});
  h.income.wages = Money::dollars(40000);
  h.income.long_term_capital_gains = Money::dollars(10000);
  h.income.short_term_capital_gains = Money::dollars(5000);
  h.income.ordinary_dividends = Money::dollars(2000);
  h.income.qualified_dividends = Money::dollars(2000);
  const auto w = both(h);
  CHECK(w.subtraction_capital_gain == Money::dollars(3000));
  CHECK(w.wisconsin_income == Money::dollars(54000));  // 57,000 - 3,000; dividends fully taxed
}
