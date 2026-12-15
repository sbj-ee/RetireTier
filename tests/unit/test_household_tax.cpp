#include <catch2/catch_test_macros.hpp>

#include <map>
#include <stdexcept>

#include "../test_support.hpp"
#include "retiretier/federal_tax.hpp"
#include "retiretier/household_tax.hpp"
#include "retiretier/irmaa.hpp"
#include "retiretier/projection.hpp"

using retiretier::Date;
using retiretier::Filer;
using retiretier::Filing;
using retiretier::FilingStatus;
using retiretier::HouseholdYear;
using retiretier::Money;
using retiretier::Rules;
using retiretier::RulesError;

namespace {
Rules fed2027() { return Rules::untraced(retiretier::test::federal_2027()); }

HouseholdYear single_2027(Date birth) {
  HouseholdYear h;
  h.tax_year = 2027;
  h.filing = Filing{FilingStatus::Single, false};
  h.primary = Filer{birth, false};
  return h;
}

HouseholdYear joint_2027() {
  HouseholdYear h;
  h.tax_year = 2027;
  h.filing = Filing{FilingStatus::MarriedJoint, false};
  h.primary = Filer{Date{1961, 3, 10}, false};
  h.spouse = Filer{Date{1960, 7, 4}, false};
  return h;
}
}  // namespace

TEST_CASE("a working single filer under 65", "[household]") {
  auto h = single_2027(Date{1980, 5, 5});
  h.income.wages = Money::dollars(80000);
  h.income.taxable_interest = Money::dollars(1000);
  const auto t = retiretier::federal_household_tax(fed2027(), h);
  CHECK(t.agi == Money::dollars(81000));
  CHECK(t.taxable_social_security == Money{});
  CHECK(t.deduction == Money::dollars(16600));
  CHECK(t.senior_deduction == Money{});
  CHECK(t.taxable_income == Money::dollars(64400));
  // 1,280 + 12% x (52,025 - 12,800) + 22% x (64,400 - 52,025)
  CHECK(t.federal_income_tax == Money::parse("8709.50"));
  CHECK(t.irmaa_magi == Money::dollars(81000));
}

TEST_CASE("65+ and blind boxes, and the January 1 birthday", "[household]") {
  // Born 1962-01-01: 65 on 2026-12-31, so 65 for 2026.
  HouseholdYear h;
  h.tax_year = 2026;
  h.filing = Filing{FilingStatus::Single, false};
  h.primary = Filer{Date{1962, 1, 1}, true};
  h.income.pensions_annuities = Money::dollars(30000);
  const auto t = retiretier::federal_household_tax(Rules::untraced(retiretier::test::federal_2026()), h);
  CHECK(t.standard_deduction == Money::dollars(16100 + 2 * 2050));  // 65+ and blind
  CHECK(t.senior_qualified_individuals == 1);
  CHECK(t.senior_deduction == Money::dollars(6000));
  CHECK(t.taxable_income == Money::dollars(30000 - 20200 - 6000));

  h.primary.birth = Date{1962, 1, 2};  // 65 only in 2027
  const auto later = retiretier::federal_household_tax(Rules::untraced(retiretier::test::federal_2026()), h);
  CHECK(later.standard_deduction == Money::dollars(16100 + 2050));  // blind only
  CHECK(later.senior_deduction == Money{});
}

TEST_CASE("itemizing when it beats the standard deduction", "[household]") {
  auto h = joint_2027();
  h.income.ira_distributions = Money::dollars(150000);
  h.itemized_deductions = Money::dollars(30000);
  auto t = retiretier::federal_household_tax(fed2027(), h);
  CHECK_FALSE(t.itemized);
  CHECK(t.deduction == Money::dollars(36600));
  h.itemized_deductions = Money::dollars(45000);
  t = retiretier::federal_household_tax(fed2027(), h);
  CHECK(t.itemized);
  CHECK(t.deduction == Money::dollars(45000));
  CHECK(t.senior_deduction == Money::dollars(12000));  // taken with itemizing too
  CHECK(t.taxable_income == Money::dollars(150000 - 45000 - 12000));
}

TEST_CASE("adjustments above income leave no taxable income", "[household]") {
  auto h = single_2027(Date{1980, 1, 15});
  h.income.other_ordinary_income = Money::dollars(5000);
  h.income.adjustments = Money::dollars(8000);
  const auto t = retiretier::federal_household_tax(fed2027(), h);
  CHECK(t.agi == Money::dollars(-3000));
  CHECK(t.taxable_income == Money{});
  CHECK(t.federal_income_tax == Money{});
}

TEST_CASE("household input is validated", "[household]") {
  auto h = joint_2027();
  h.spouse.reset();
  CHECK_THROWS_AS(retiretier::federal_household_tax(fed2027(), h), std::invalid_argument);

  auto s = single_2027(Date{1960, 1, 15});
  s.spouse = Filer{Date{1960, 1, 15}, false};
  CHECK_THROWS_AS(retiretier::federal_household_tax(fed2027(), s), std::invalid_argument);

  s = single_2027(Date{1960, 1, 15});
  s.income.ira_distributions = Money::dollars(5000);
  s.income.qualified_charitable_distributions = Money::dollars(6000);
  CHECK_THROWS_AS(retiretier::federal_household_tax(fed2027(), s), std::invalid_argument);

  s = single_2027(Date{1960, 1, 15});
  s.income.wages = Money::dollars(-1);
  CHECK_THROWS_AS(retiretier::federal_household_tax(fed2027(), s), std::invalid_argument);

  s = single_2027(Date{1960, 1, 15});
  s.filing.lived_with_spouse = true;
  CHECK_THROWS_AS(retiretier::federal_household_tax(fed2027(), s), std::invalid_argument);

  s = single_2027(Date{1960, 1, 15});
  s.tax_year = 2026;
  CHECK_THROWS_AS(retiretier::federal_household_tax(fed2027(), s), RulesError);

  const auto wi = retiretier::RuleSet::load_file(retiretier::test::rules_dir() / "us-wi" / "2026.json");
  s.tax_year = 2026;
  CHECK_THROWS_AS(retiretier::federal_household_tax(Rules::untraced(wi), s), RulesError);
}

TEST_CASE("a projected year after the senior deduction ends", "[household][projection]") {
  const auto rs = retiretier::resolve_rules(retiretier::test::rules_dir(), "us-federal", 2030,
                                          retiretier::ProjectionAssumptions::constant_dollars());
  auto h = joint_2027();
  h.tax_year = 2030;
  h.income.social_security_benefits = Money::dollars(48000);
  h.income.ira_distributions = Money::dollars(40000);
  h.income.taxable_interest = Money::dollars(2000);
  h.income.tax_exempt_interest = Money::dollars(1000);
  retiretier::Trace trace;
  const auto t = retiretier::federal_household_tax(Rules{rs, trace}, h);
  CHECK(t.senior_qualified_individuals == 2);
  CHECK(t.senior_deduction == Money{});  // expired after 2028
  // Same as the 2027 golden "no conversion" case, without the 12,000.
  CHECK(t.taxable_income == Money::dollars(18950 + 12000));
  CHECK(trace.any_projected());
}

TEST_CASE("a year's IRMAA MAGI sets the tier two years later", "[household][irmaa]") {
  auto h = joint_2027();
  h.income.social_security_benefits = Money::dollars(48000);
  h.income.ira_distributions = Money::dollars(40000);
  h.income.roth_conversions = Money::dollars(200000);
  const auto t = retiretier::federal_household_tax(fed2027(), h);
  CHECK(t.irmaa_magi == t.agi);  // no tax-exempt interest here
  CHECK(t.irmaa_record().filing.status == FilingStatus::MarriedJoint);

  const std::map<int, retiretier::MagiRecord> magi{{2027, t.irmaa_record()}};
  const auto rs2029 = retiretier::resolve_rules(retiretier::test::rules_dir(), "us-federal", 2029,
                                              retiretier::ProjectionAssumptions::constant_dollars());
  const auto r = retiretier::irmaa_for_person(Rules::untraced(rs2029), {"P", h.primary.birth}, 2029, magi);
  REQUIRE(r.computed());
  CHECK(r.year().lookback_tax_year == 2027);
  // AGI 280,800 (240,000 + 40,800 SS): joint tier 1 (224,000-282,000).
  CHECK(t.agi == Money::dollars(280800));
  CHECK(r.year().tier == 1);
}

TEST_CASE("capital gains worksheet edge cases", "[household][gains]") {
  // Deductions absorb all ordinary income: the gain left in taxable income is at 0%.
  auto h = single_2027(Date{1980, 5, 5});
  h.income.long_term_capital_gains = Money::dollars(20000);
  auto t = retiretier::federal_household_tax(fed2027(), h);
  CHECK(t.taxable_income == Money::dollars(3400));  // 20,000 - 16,600
  CHECK(t.ordinary_taxable_income == Money{});
  CHECK(t.preferential_income == Money::dollars(3400));
  CHECK(t.taxed_at_0 == Money::dollars(3400));
  CHECK(t.federal_income_tax == Money{});

  // No preferential income: the worksheet is the rate schedule. Short-term
  // gains are ordinary income, but investment income.
  h.income.long_term_capital_gains = Money{};
  h.income.wages = Money::dollars(50000);
  h.income.short_term_capital_gains = Money::dollars(10000);
  t = retiretier::federal_household_tax(fed2027(), h);
  CHECK(t.ordinary_taxable_income == t.taxable_income);
  CHECK(t.preferential_income == Money{});
  CHECK(t.federal_income_tax == retiretier::income_tax(fed2027(), FilingStatus::Single, t.taxable_income));
  CHECK(t.net_investment_income == Money::dollars(10000));
  CHECK(t.niit == Money{});

  // A qualifying surviving spouse uses the joint 0% ceiling (102,100), single does not (51,050).
  h.income = {};
  h.income.wages = Money::dollars(100000);
  h.income.long_term_capital_gains = Money::dollars(20000);
  t = retiretier::federal_household_tax(fed2027(), h);
  CHECK(t.taxed_at_15 == Money::dollars(20000));  // ordinary 103,400 - 20,000 = 83,400 > 51,050
  h.filing = Filing{FilingStatus::QualifyingSurvivingSpouse, false};
  t = retiretier::federal_household_tax(fed2027(), h);
  CHECK(t.taxable_income == Money::dollars(86800));  // 120,000 - 33,200
  CHECK(t.taxed_at_0 == Money::dollars(20000));
  CHECK(t.federal_income_tax == retiretier::income_tax(fed2027(), FilingStatus::MarriedJoint, Money::dollars(66800)));

  h.income.ordinary_dividends = Money::dollars(100);
  h.income.qualified_dividends = Money::dollars(101);
  CHECK_THROWS_AS(retiretier::federal_household_tax(fed2027(), h), std::invalid_argument);
}

TEST_CASE("net investment income tax thresholds", "[household][niit]") {
  const auto niit = [](FilingStatus s, int wages) {
    HouseholdYear h;
    h.tax_year = 2027;
    h.filing = Filing{s, false};
    h.primary = Filer{Date{1980, 1, 2}, false};
    if (s == FilingStatus::MarriedJoint) h.spouse = Filer{Date{1980, 1, 2}, false};
    h.income.wages = Money::dollars(wages);
    h.income.taxable_interest = Money::dollars(30000);
    return retiretier::federal_household_tax(fed2027(), h).niit;
  };
  // AGI 220,000: 3.8% x min(30,000, 20,000) over the 200,000 single threshold.
  CHECK(niit(FilingStatus::Single, 190000) == Money::parse("760.00"));
  CHECK(niit(FilingStatus::HeadOfHousehold, 190000) == Money::parse("760.00"));
  CHECK(niit(FilingStatus::MarriedJoint, 190000) == Money{});              // under 250,000
  CHECK(niit(FilingStatus::QualifyingSurvivingSpouse, 190000) == Money{});  // joint threshold
  // AGI 150,000, MFS threshold 125,000: 3.8% x min(30,000, 25,000).
  CHECK(niit(FilingStatus::MarriedSeparate, 120000) == Money::parse("950.00"));
  // Investment income is the smaller: 3.8% x 30,000.
  CHECK(niit(FilingStatus::Single, 400000) == Money::parse("1140.00"));
}
