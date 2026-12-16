// Federal Schedule A (2026 form, P.L. 119-21), worked by hand from the 2026
// draft Schedule A and its instructions: the medical floor, the SALT limit
// and its phase-down, the charitable floor and 60% limit, the IRC 68
// limitation, and the non-itemizer charitable deduction (Form 1040 line
// 12f).
#include <catch2/catch_test_macros.hpp>

#include <stdexcept>

#include "../test_support.hpp"
#include "retiretier/household_tax.hpp"
#include "retiretier/household_taxes.hpp"
#include "retiretier/projection.hpp"

using retiretier::Date;
using retiretier::Filer;
using retiretier::Filing;
using retiretier::FilingStatus;
using retiretier::HouseholdTax;
using retiretier::HouseholdYear;
using retiretier::Money;
using retiretier::Rules;
using retiretier::RuleSet;

namespace {
Rules fed2026() { return Rules::untraced(retiretier::test::federal_2026()); }

// Under 65 all year, so no 65+ amounts and no senior deduction.
HouseholdYear household(FilingStatus status, int wages) {
  HouseholdYear h;
  h.tax_year = 2026;
  h.filing = Filing{status, false};
  h.primary = Filer{Date{1975, 4, 2}, false};
  if (status == FilingStatus::MarriedJoint) h.spouse = Filer{Date{1977, 9, 30}, false};
  h.income.wages = Money::dollars(wages);
  return h;
}

HouseholdTax tax(const HouseholdYear& h) { return retiretier::federal_household_tax(fed2026(), h); }
}  // namespace

TEST_CASE("Schedule A: each part, and itemizing when it is larger", "[household][schedule_a]") {
  auto h = household(FilingStatus::Single, 120000);
  h.expenses.medical_expenses = Money::dollars(15000);
  h.expenses.state_income_tax = Money::dollars(6000);
  h.expenses.property_tax = Money::dollars(7000);
  h.expenses.mortgage_interest = Money::dollars(9000);
  h.expenses.charitable_gifts = Money::dollars(4000);
  const auto t = tax(h);
  REQUIRE(t.schedule_a);
  const auto& a = *t.schedule_a;
  CHECK(a.medical_floor == Money::dollars(9000));  // 7.5% of 120,000
  CHECK(a.medical == Money::dollars(6000));
  CHECK(a.taxes == Money::dollars(13000));
  CHECK(a.taxes_limit == Money::dollars(40400));  // AGI under 505,000: no phase-down
  CHECK(a.taxes_deducted == Money::dollars(13000));
  CHECK(a.interest == Money::dollars(9000));
  CHECK(a.gifts_floor == Money::dollars(600));  // 0.5% of 120,000
  CHECK(a.gifts_deducted == Money::dollars(3400));
  CHECK(a.gifts_over_limit == Money{});
  CHECK(a.total_before_limit == Money::dollars(31400));
  CHECK(a.overall_limitation == Money{});  // far below where 37% starts
  CHECK(a.total == Money::dollars(31400));
  // 31,400 beats 16,100 + the 1,000 non-itemizer deduction it gives up.
  CHECK(t.standard_deduction == Money::dollars(16100));
  CHECK(t.itemized);
  CHECK(t.deduction == Money::dollars(31400));
  CHECK(t.charitable_deduction == Money{});
  CHECK(t.taxable_income == Money::dollars(88600));
}

TEST_CASE("Schedule A: the SALT limit and its phase-down", "[household][schedule_a]") {
  // State and Local Tax Deduction Worksheet: 40,400 less 30% of MAGI over
  // 505,000, not below 10,000; married filing separately: over 252,500,
  // and half the result.
  const auto salt = [](FilingStatus status, int wages, int taxes) {
    auto h = household(status, wages);
    h.expenses.state_income_tax = Money::dollars(taxes);
    return *tax(h).schedule_a;
  };
  auto a = salt(FilingStatus::MarriedJoint, 505000, 50000);
  CHECK(a.taxes_limit == Money::dollars(40400));  // at the threshold: no reduction
  CHECK(a.taxes_deducted == Money::dollars(40400));
  a = salt(FilingStatus::MarriedJoint, 600000, 50000);
  CHECK(a.taxes_limit == Money::dollars(11900));  // 40,400 - 30% x 95,000
  CHECK(a.taxes_deducted == Money::dollars(11900));
  a = salt(FilingStatus::MarriedJoint, 700000, 50000);
  CHECK(a.taxes_limit == Money::dollars(10000));  // 40,400 - 58,500: the minimum
  a = salt(FilingStatus::MarriedJoint, 700000, 6000);
  CHECK(a.taxes_deducted == Money::dollars(6000));  // under the limit: all of it
  a = salt(FilingStatus::MarriedSeparate, 300000, 30000);
  CHECK(a.taxes_limit == Money::dollars(13075));  // (40,400 - 30% x 47,500) / 2
  CHECK(a.taxes_deducted == Money::dollars(13075));
  a = salt(FilingStatus::MarriedSeparate, 400000, 30000);
  CHECK(a.taxes_limit == Money::dollars(5000));  // the minimum, halved
  a = salt(FilingStatus::MarriedSeparate, 100000, 30000);
  CHECK(a.taxes_limit == Money::dollars(20200));  // the form's $20,200
}

TEST_CASE("Schedule A: gifts within 60% of AGI, over the 0.5% floor", "[household][schedule_a]") {
  auto h = household(FilingStatus::Single, 10000);
  h.expenses.charitable_gifts = Money::dollars(8000);
  const auto t = tax(h);
  const auto& a = *t.schedule_a;
  CHECK(a.gifts_over_limit == Money::dollars(2000));  // over 60% of 10,000
  CHECK(a.gifts_floor == Money::dollars(50));
  CHECK(a.gifts_deducted == Money::dollars(5950));
  // The standard deduction wins; the non-itemizer deduction is 1,000 (the
  // cap), within 60% of AGI.
  CHECK_FALSE(t.itemized);
  CHECK(t.charitable_deduction == Money::dollars(1000));
  CHECK(t.taxable_income == Money{});
}

TEST_CASE("Schedule A: the IRC 68 limitation near the top bracket", "[household][schedule_a]") {
  // Itemized Deduction Worksheet: 5.4% of the smaller of the deductions
  // and AGI (less the senior deduction) over 640,600 (single).
  auto h = household(FilingStatus::Single, 700000);
  h.expenses.state_income_tax = Money::dollars(50000);  // limited to 10,000
  h.expenses.mortgage_interest = Money::dollars(30000);
  h.expenses.charitable_gifts = Money::dollars(20000);  // less 3,500
  auto a = *tax(h).schedule_a;
  CHECK(a.taxes_deducted == Money::dollars(10000));
  CHECK(a.gifts_deducted == Money::dollars(16500));
  CHECK(a.total_before_limit == Money::dollars(56500));
  CHECK(a.overall_limitation == Money::dollars(3051));  // 5.4% x 56,500 (59,400 over)
  CHECK(a.total == Money::dollars(53449));

  h.income.wages = Money::dollars(660000);  // 19,400 over: the smaller
  a = *tax(h).schedule_a;
  CHECK(a.total_before_limit == Money::dollars(56700));  // gifts floor 3,300
  CHECK(a.overall_limitation == Money::parse("1047.60"));
  CHECK(a.total == Money::parse("55652.40"));

  // Joint: the 37% bracket starts at 768,700.
  auto j = household(FilingStatus::MarriedJoint, 770000);
  j.expenses.mortgage_interest = Money::dollars(40000);
  CHECK(tax(j).schedule_a->overall_limitation == Money::parse("70.20"));  // 5.4% x 1,300
}

TEST_CASE("the non-itemizer charitable deduction, and ties", "[household][schedule_a]") {
  auto h = household(FilingStatus::MarriedJoint, 100000);
  h.expenses.charitable_gifts = Money::dollars(3000);
  auto t = tax(h);
  CHECK(t.schedule_a->total == Money::dollars(2500));  // 3,000 - 0.5% x 100,000
  CHECK_FALSE(t.itemized);
  CHECK(t.charitable_deduction == Money::dollars(2000));  // joint cap
  CHECK(t.taxable_income == Money::dollars(100000 - 32200 - 2000));

  auto s = household(FilingStatus::Single, 100000);
  s.expenses.charitable_gifts = Money::dollars(500);
  CHECK(tax(s).charitable_deduction == Money::dollars(500));  // no floor without itemizing

  // Itemizing gives the non-itemizer deduction up: 17,000 of Schedule A
  // loses to 16,100 + 1,000.
  s.expenses.charitable_gifts = Money::dollars(1500);  // 1,000 on Schedule A
  s.expenses.mortgage_interest = Money::dollars(16000);
  t = tax(s);
  CHECK(t.schedule_a->total == Money::dollars(17000));
  CHECK_FALSE(t.itemized);
  CHECK(t.charitable_deduction == Money::dollars(1000));
  // A tie takes the standard deduction.
  s.expenses.charitable_gifts = Money{};
  s.expenses.mortgage_interest = Money::dollars(16100);
  t = tax(s);
  CHECK_FALSE(t.itemized);
  CHECK(t.deduction == Money::dollars(16100));
  s.expenses.mortgage_interest = Money::parse("16100.01");
  CHECK(tax(s).itemized);
}

TEST_CASE("Schedule A from 2027 on: the SALT limit's statutory growth, and 2030", "[household][schedule_a][projection]") {
  const auto rules_for = [](int year) {
    return retiretier::resolve_rules(retiretier::test::rules_dir(), "us-federal", year,
                                     retiretier::ProjectionAssumptions::constant_dollars());
  };
  const RuleSet r2027 = rules_for(2027);
  CHECK(r2027.find("fed.salt.limit")->value == "40804");  // published file: 101% of 40,400
  const RuleSet r2028 = rules_for(2028);
  const RuleSet r2029 = rules_for(2029);
  // 101% a year, unrounded, even in constant dollars; and still statutory.
  CHECK(Money::parse(r2028.find("fed.salt.limit")->value.get<std::string>()) == Money::parse("41212.04"));
  CHECK(Money::parse(r2029.find("fed.salt.limit")->value.get<std::string>()) == Money::parse("41624.16"));
  CHECK(Money::parse(r2028.find("fed.salt.phasedown_threshold")->value.get<std::string>()) == Money::parse("515150.50"));
  CHECK(Money::parse(r2029.find("fed.salt.phasedown_threshold")->value.get<std::string>()) == Money::parse("520302.01"));
  CHECK(r2029.find("fed.salt.limit")->kind == "statutory");
  CHECK(r2029.find("fed.salt.limit")->method.find("statutory 1%/yr") != std::string::npos);
  // From 2030 the limit is 10,000, with no phase-down.
  const RuleSet r2030 = rules_for(2030);
  CHECK_FALSE(r2030.has("fed.salt.limit"));
  CHECK(r2030.expired("fed.salt.limit"));
  CHECK_FALSE(r2030.has("fed.salt.phasedown_rate"));
  auto h = household(FilingStatus::MarriedJoint, 100000);
  h.tax_year = 2030;
  h.expenses.state_income_tax = Money::dollars(30000);
  CHECK(retiretier::federal_household_tax(Rules::untraced(r2030), h).schedule_a->taxes_deducted ==
        Money::dollars(10000));
  h.filing = Filing{FilingStatus::MarriedSeparate, false};
  h.spouse.reset();
  CHECK(retiretier::federal_household_tax(Rules::untraced(r2030), h).schedule_a->taxes_deducted ==
        Money::dollars(5000));
  h.tax_year = 2029;
  CHECK(retiretier::federal_household_tax(Rules::untraced(r2029), h).schedule_a->taxes_deducted ==
        Money::parse("20812.08"));  // half of 41,624.16
}

TEST_CASE("Schedule A input is checked", "[household][schedule_a]") {
  auto h = household(FilingStatus::Single, 50000);
  h.expenses.medical_expenses = Money::dollars(-1);
  CHECK_THROWS_AS(tax(h), std::invalid_argument);
  h.expenses.medical_expenses = Money::dollars(1);
  h.itemized_deductions = Money::dollars(20000);
  CHECK_THROWS_AS(tax(h), std::invalid_argument);  // a total, or the expenses: not both
  // Wisconsin's own mortgage interest or gift carryover: not with a total either.
  h.expenses = {};
  h.expenses.wi_mortgage_interest = Money::dollars(12000);
  CHECK_THROWS_AS(tax(h), std::invalid_argument);
  h.expenses = {};
  h.expenses.wi_charitable_carryover = {{2025, Money::dollars(3000)}};
  CHECK_THROWS_AS(tax(h), std::invalid_argument);
  h.expenses = {};
  CHECK(tax(h).itemized);  // the given total alone still works
  CHECK_FALSE(tax(h).schedule_a);
}

TEST_CASE("household_taxes: the Wisconsin tax is deducted as state income tax", "[household][schedule_a][wisconsin]") {
  const RuleSet& wi = [] () -> const RuleSet& {
    static const RuleSet rs = RuleSet::load_file(retiretier::test::rules_dir() / "us-wi" / "2026.json");
    return rs;
  }();
  const Rules wi_rules = Rules::untraced(wi);
  auto h = household(FilingStatus::MarriedJoint, 150000);
  h.expenses.property_tax = Money::dollars(12000);
  h.expenses.mortgage_interest = Money::dollars(15000);
  h.expenses.state_income_tax = Money::dollars(99999);  // replaced by the Wisconsin tax
  const auto r = retiretier::household_taxes(fed2026(), &wi_rules, h);
  REQUIRE(r.state);
  const Money wi_tax = r.state->tax;
  CHECK(wi_tax > Money{});
  CHECK(r.household.expenses.state_income_tax == wi_tax);
  CHECK(r.federal.schedule_a->taxes == Money::dollars(12000) + wi_tax);
  // 12,000 + the Wisconsin tax + 15,000 is over 32,200: itemized.
  CHECK(r.federal.itemized);
  CHECK(r.federal.deduction == Money::dollars(27000) + wi_tax);
  // Wisconsin is figured from AGI, so it is the same as on its own.
  HouseholdYear plain = h;
  plain.expenses.state_income_tax = Money{};
  CHECK(retiretier::wisconsin_household_tax(wi_rules, plain, tax(plain)).tax == wi_tax);

  // Without state rules, the household's own state income tax is used.
  const auto federal_only = retiretier::household_taxes(fed2026(), nullptr, h);
  CHECK_FALSE(federal_only.state);
  CHECK(federal_only.federal.schedule_a->taxes == Money::dollars(12000 + 99999));

  // The result is the federal return figured with the Wisconsin tax in it,
  // whether or not that return needs a second full pass (it does not when
  // the standard deduction still wins).
  for (const int wages : {30000, 80000, 150000, 400000}) {
    for (const int property : {0, 5000, 12000}) {
      for (const int interest : {0, 9000, 20000}) {
        auto x = household(FilingStatus::MarriedJoint, wages);
        x.expenses.property_tax = Money::dollars(property);
        x.expenses.mortgage_interest = Money::dollars(interest);
        x.expenses.charitable_gifts = Money::dollars(1500);
        const auto both = retiretier::household_taxes(fed2026(), &wi_rules, x);
        const auto full = tax(both.household);
        CAPTURE(wages, property, interest);
        CHECK(both.household.expenses.state_income_tax == both.state->tax);
        CHECK(both.federal.itemized == full.itemized);
        CHECK(both.federal.deduction == full.deduction);
        CHECK(both.federal.charitable_deduction == full.charitable_deduction);
        CHECK(both.federal.taxable_income == full.taxable_income);
        CHECK(both.federal.total_federal_tax() == full.total_federal_tax());
        REQUIRE(both.federal.schedule_a);
        CHECK(both.federal.schedule_a->taxes == full.schedule_a->taxes);
        CHECK(both.federal.schedule_a->total == full.schedule_a->total);
      }
    }
  }

  // A qualifying surviving spouse files the Wisconsin return as single.
  auto survivor = household(FilingStatus::QualifyingSurvivingSpouse, 150000);
  CHECK_NOTHROW(retiretier::household_taxes(fed2026(), &wi_rules, survivor));
}

TEST_CASE("gift carryovers: used oldest first within the 60% limit", "[household][schedule_a][carryover]") {
  // AGI 50,000: the limit is 30,000. The year's 20,000 leaves 10,000 of it,
  // which takes all 8,000 from 2024 and 2,000 of 2025's 6,000. Floor 250:
  // line 15 is 20,000 + 10,000 - 250. Nothing over the limit this year, so
  // the floor's 250 is lost, not carried.
  auto h = household(FilingStatus::Single, 50000);
  h.expenses.charitable_gifts = Money::dollars(20000);
  h.expenses.charitable_carryover = {{2024, Money::dollars(8000)}, {2025, Money::dollars(6000)}};
  const auto t = tax(h);
  REQUIRE(t.schedule_a);
  const auto& a = *t.schedule_a;
  CHECK(a.gifts_carryover_in == Money::dollars(14000));
  CHECK(a.gifts_carryover_used == Money::dollars(10000));
  CHECK(a.gifts_floor == Money::dollars(250));
  CHECK(a.gifts_deducted == Money::dollars(29750));
  CHECK(a.gifts_floor_carried == Money{});
  REQUIRE(a.gifts_carryover_next.size() == 1);
  CHECK(a.gifts_carryover_next[0].year == 2025);
  CHECK(a.gifts_carryover_next[0].amount == Money::dollars(4000));
  CHECK(t.itemized);
}

TEST_CASE("gift carryovers: over the limit, the floor carries, and the oldest expires", "[household][schedule_a][carryover]") {
  // Joint, AGI 100,000: limit 60,000, all taken by 70,000 of gifts, so no
  // carryover is used. 2021's 4,000 has had its 5 years (2022-2026) and
  // expires. Floor 500: line 15 is 59,500. With the year over the limit,
  // the 500 the floor took carries too (IRC 170(d)(1)(C)): 10,000 + 500.
  auto h = household(FilingStatus::MarriedJoint, 100000);
  h.expenses.charitable_gifts = Money::dollars(70000);
  h.expenses.charitable_carryover = {{2021, Money::dollars(4000)}, {2023, Money::dollars(3000)}};
  const auto t = tax(h);
  REQUIRE(t.schedule_a);
  const auto& a = *t.schedule_a;
  CHECK(a.gifts_over_limit == Money::dollars(10000));
  CHECK(a.gifts_carryover_used == Money{});
  CHECK(a.gifts_carryover_expired == Money::dollars(4000));
  CHECK(a.gifts_deducted == Money::dollars(59500));
  CHECK(a.gifts_floor_carried == Money::dollars(500));
  REQUIRE(a.gifts_carryover_next.size() == 2);
  CHECK(a.gifts_carryover_next[0].year == 2023);
  CHECK(a.gifts_carryover_next[0].amount == Money::dollars(3000));
  CHECK(a.gifts_carryover_next[1].year == 2026);
  CHECK(a.gifts_carryover_next[1].amount == Money::dollars(10500));
  // Taxable income 100,000 - 59,500; tax 10% of 24,800 (2,480) and 12% of
  // the other 15,700 (1,884).
  CHECK(t.taxable_income == Money::dollars(40500));
  CHECK(t.federal_income_tax == Money::parse("4364.00"));
}

TEST_CASE("gift carryovers: used up in a year that does not itemize", "[household][schedule_a][carryover]") {
  // Reg. 1.170A-10(b)(2): a carryover is treated as paid in a standard
  // deduction year, as much as itemizing would have allowed. 1,000 fits
  // within 60% of 100,000; Schedule A (1,000 less the 500 floor) loses to
  // the standard deduction, and nothing is left to carry.
  auto h = household(FilingStatus::MarriedJoint, 100000);
  h.expenses.charitable_carryover = {{2025, Money::dollars(1000)}};
  const auto t = tax(h);
  REQUIRE(t.schedule_a);
  CHECK_FALSE(t.itemized);
  CHECK(t.schedule_a->gifts_carryover_used == Money::dollars(1000));
  CHECK(t.schedule_a->gifts_carryover_next.empty());
  // Carryovers are not gifts for the non-itemizer deduction (line 12f).
  CHECK(t.charitable_deduction == Money{});
}

TEST_CASE("gift carryovers are checked", "[household][schedule_a][carryover]") {
  auto h = household(FilingStatus::Single, 50000);
  h.expenses.charitable_carryover = {{2026, Money::dollars(100)}};  // not before the year
  CHECK_THROWS_AS(tax(h), std::invalid_argument);
  h.expenses.charitable_carryover = {{2020, Money::dollars(100)}};  // expired before 2026
  CHECK_THROWS_AS(tax(h), std::invalid_argument);
  h.expenses.charitable_carryover = {{2025, Money::dollars(100)}, {2024, Money::dollars(100)}};  // oldest first
  CHECK_THROWS_AS(tax(h), std::invalid_argument);
  h.expenses.charitable_carryover = {{2025, Money::dollars(-1)}};
  CHECK_THROWS_AS(tax(h), std::invalid_argument);
  // A carryover is an expense: it cannot go with a given itemized total.
  h.expenses.charitable_carryover = {{2025, Money::dollars(100)}};
  h.itemized_deductions = Money::dollars(20000);
  CHECK_THROWS_AS(tax(h), std::invalid_argument);
}
