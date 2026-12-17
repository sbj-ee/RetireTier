// Form 6251 (2025 form, 2026 amounts from Rev. Proc. 2025-32 sec. 4.10),
// worked by hand line by line.
#include <catch2/catch_test_macros.hpp>

#include "../test_support.hpp"
#include "retiretier/household_tax.hpp"
#include "retiretier/household_taxes.hpp"
#include "retiretier/wisconsin_tax.hpp"

using retiretier::Date;
using retiretier::Filer;
using retiretier::Filing;
using retiretier::FilingStatus;
using retiretier::HouseholdYear;
using retiretier::Money;
using retiretier::Rules;
using retiretier::RuleSet;

namespace {
Rules fed2026() { return Rules::untraced(retiretier::test::federal_2026()); }

const RuleSet& wi2026() {
  static const RuleSet rs = RuleSet::load_file(retiretier::test::rules_dir() / "us-wi" / "2026.json");
  return rs;
}

// A joint Wisconsin household over the IRC 68 applicable amount ($408,900)
// that sells a large position. Under 67, so Wisconsin's retirement
// subtraction does not bar the credits the limitation applies to.
HouseholdYear wisconsin_seller(int pensions) {
  HouseholdYear h;
  h.tax_year = 2026;
  h.filing = Filing{FilingStatus::MarriedJoint, false};
  h.primary = Filer{Date{1965, 1, 1}, false};
  h.spouse = Filer{Date{1966, 1, 1}, false};
  h.income.pensions_annuities = Money::dollars(pensions);
  h.income.long_term_capital_gains = Money::dollars(1500000);
  h.expenses.property_tax = Money::dollars(20000);
  h.expenses.mortgage_interest = Money::dollars(10000);
  h.expenses.charitable_gifts = Money::dollars(50000);
  return h;
}

HouseholdYear year_2026(FilingStatus status) {
  HouseholdYear h;
  h.tax_year = 2026;
  h.filing = Filing{status, false};
  h.primary = Filer{Date{1980, 5, 5}, false};
  if (status == FilingStatus::MarriedJoint) h.spouse = Filer{Date{1981, 6, 6}, false};
  return h;
}
}  // namespace

TEST_CASE("AMT: a single filer's large gain uses up the exemption", "[amt]") {
  auto h = year_2026(FilingStatus::Single);
  h.income.other_ordinary_income = Money::dollars(60000);
  h.income.long_term_capital_gains = Money::dollars(600000);
  const auto t = retiretier::federal_household_tax(fed2026(), h);
  // Regular: taxable 643,900; 5,550 at 0%, 496,050 at 15%, 98,400 at 20%,
  // and tax on 43,900 of ordinary income.
  CHECK(t.taxable_income == Money::dollars(643900));
  CHECK(t.federal_income_tax == Money::parse("99107.50"));
  const auto& a = t.amt;
  CHECK(a.income_before_adjustments == Money::dollars(643900));
  CHECK(a.taxes_or_standard_deduction == Money::dollars(16100));  // line 2a: the standard deduction
  CHECK(a.amti == Money::dollars(660000));
  CHECK(a.exemption == Money::dollars(10100));  // 90,100 - 50% x 160,000
  CHECK(a.taxable_excess == Money::dollars(649900));
  // Part III: 49,900 at 26%, then the gain at 0/15/20% as for regular tax.
  CHECK(a.tentative_minimum_tax == Money::parse("107061.50"));
  CHECK(a.regular_tax == t.federal_income_tax);
  CHECK(a.amt == Money::dollars(7954));
  CHECK(t.total_federal_tax() == t.federal_income_tax + a.amt + t.niit);
}

TEST_CASE("AMT: with ordinary income alone, 28% over the breakpoint, and none owed", "[amt]") {
  auto h = year_2026(FilingStatus::Single);
  h.income.other_ordinary_income = Money::dollars(800000);
  const auto t = retiretier::federal_household_tax(fed2026(), h);
  CHECK(t.federal_income_tax == Money::parse("246000.25"));
  CHECK(t.amt.amti == Money::dollars(800000));
  CHECK(t.amt.exemption == Money{});  // 90,100 - 50% x 300,000 is below zero
  // 26% x 244,500 + 28% x 555,500
  CHECK(t.amt.tentative_minimum_tax == Money::dollars(219110));
  CHECK(t.amt.amt == Money{});
  CHECK(t.total_federal_tax() == t.federal_income_tax + t.niit);
}

TEST_CASE("AMT: married filing separately adds to AMT income past the phase-out", "[amt]") {
  auto h = year_2026(FilingStatus::MarriedSeparate);
  h.income.other_ordinary_income = Money::dollars(700000);
  const auto t = retiretier::federal_household_tax(fed2026(), h);
  // The exemption (70,100, half the joint one) is gone at 500,000 +
  // 70,100 / 50% = 640,200; AMT income gains 50% of the 59,800 over it.
  CHECK(t.amt.separate_return_addition == Money::dollars(29900));
  CHECK(t.amt.amti == Money::dollars(729900));
  CHECK(t.amt.exemption == Money{});
  // 26% x 122,250 (half the breakpoint) + 28% x 607,650
  CHECK(t.amt.tentative_minimum_tax == Money::dollars(201927));
  CHECK(t.federal_income_tax == Money::parse("214125.25"));
  CHECK(t.amt.amt == Money{});

  // At most the exemption.
  h.income.other_ordinary_income = Money::dollars(900000);
  const auto more = retiretier::federal_household_tax(fed2026(), h);
  CHECK(more.amt.separate_return_addition == Money::dollars(70100));
}

TEST_CASE("AMT: an itemizer adds back the taxes, and the IRC 68 limitation comes off", "[amt]") {
  auto h = year_2026(FilingStatus::MarriedJoint);
  h.primary.birth = Date{1955, 1, 1};
  h.spouse->birth = Date{1956, 1, 1};
  h.income.pensions_annuities = Money::dollars(300000);
  h.income.long_term_capital_gains = Money::dollars(1500000);
  h.expenses.property_tax = Money::dollars(20000);
  h.expenses.state_income_tax = Money::dollars(60000);
  h.expenses.mortgage_interest = Money::dollars(10000);
  h.expenses.charitable_gifts = Money::dollars(50000);
  const auto t = retiretier::federal_household_tax(fed2026(), h);
  REQUIRE(t.itemized);
  REQUIRE(t.schedule_a);
  // Schedule A: 10,000 of taxes (the SALT minimum), 10,000 of interest,
  // 41,000 of gifts over the 9,000 floor; less 5.4% of 61,000.
  CHECK(t.schedule_a->overall_limitation == Money::dollars(3294));
  CHECK(t.deduction == Money::dollars(57706));
  CHECK(t.senior_deduction == Money{});  // phased out
  CHECK(t.taxable_income == Money::dollars(1742294));
  CHECK(t.federal_income_tax == Money::parse("324776.26"));
  const auto& a = t.amt;
  CHECK(a.taxes_or_standard_deduction == Money::dollars(10000));
  CHECK(a.overall_limitation == Money::dollars(3294));
  CHECK(a.amti == Money::dollars(1749000));  // AGI less the interest and gifts
  CHECK(a.exemption == Money{});
  // 63,570 + 28% x 4,500 on 249,000 of ordinary income; 371,406 at 15%;
  // 1,128,594 at 20%.
  CHECK(a.tentative_minimum_tax == Money::parse("346259.70"));
  CHECK(a.amt == Money::parse("21483.44"));
}

TEST_CASE("AMT: itemizing below the standard deduction when that lowers AMT", "[amt][schedule_a]") {
  auto h = year_2026(FilingStatus::MarriedJoint);
  h.income.pensions_annuities = Money::dollars(200000);
  h.income.long_term_capital_gains = Money::dollars(1500000);
  h.expenses.mortgage_interest = Money::dollars(18000);
  h.expenses.charitable_gifts = Money::dollars(18500);
  const auto t = retiretier::federal_household_tax(fed2026(), h);
  // Schedule A: 18,000 of interest and 18,500 - 8,500 of gifts, less 5.4%
  // of 28,000; under the 32,200 standard deduction plus 2,000 of gifts.
  REQUIRE(t.schedule_a);
  CHECK(t.schedule_a->total == Money::dollars(26488));
  // With the standard deduction: regular tax 303,505, tentative minimum
  // tax 329,085 on AMT income of 1,698,000. Itemized: regular tax
  // 305,587.24, but AMT income 1,672,000 and tentative minimum tax
  // 322,710.60, so 6,374.40 less in all.
  CHECK(t.itemized);
  CHECK(t.itemized_for_amt);
  CHECK(t.deduction == Money::dollars(26488));
  CHECK(t.charitable_deduction == Money{});
  CHECK(t.taxable_income == Money::dollars(1673512));
  CHECK(t.federal_income_tax == Money::parse("305587.24"));
  CHECK(t.amt.amti == Money::dollars(1672000));
  CHECK(t.amt.tentative_minimum_tax == Money::parse("322710.60"));
  CHECK(t.amt.amt == Money::parse("17123.36"));

  // A smaller gain owes no AMT: the standard deduction, as before (18,000
  // of interest and 10,000 - 1,500 of gifts are under it).
  h.income.long_term_capital_gains = Money::dollars(100000);
  h.expenses.charitable_gifts = Money::dollars(10000);
  const auto no_amt = retiretier::federal_household_tax(fed2026(), h);
  CHECK(no_amt.amt.amt == Money{});
  CHECK_FALSE(no_amt.itemized);
  CHECK_FALSE(no_amt.itemized_for_amt);
}

TEST_CASE("AMT: the senior deduction is added back", "[amt]") {
  auto h = year_2026(FilingStatus::Single);
  h.primary.birth = Date{1955, 1, 1};
  h.income.pensions_annuities = Money::dollars(50000);
  const auto t = retiretier::federal_household_tax(fed2026(), h);
  REQUIRE(t.senior_deduction == Money::dollars(6000));
  // AGI, once the standard deduction (16,100 + 2,050) and the senior
  // deduction are added back.
  CHECK(t.amt.income_before_adjustments == t.taxable_income + Money::dollars(6000));
  CHECK(t.amt.amti == Money::dollars(50000));
  CHECK(t.amt.exemption == Money::dollars(90100));
  CHECK(t.amt.tentative_minimum_tax == Money{});
  CHECK(t.amt.amt == Money{});
}

TEST_CASE("AMT: owing it waives Wisconsin's IRC 68 limitation", "[amt][wisconsin][limitation]") {
  const Rules wi = Rules::untraced(wi2026());
  const HouseholdYear h = wisconsin_seller(300000);
  const auto r = retiretier::household_taxes(fed2026(), &wi, h);
  REQUIRE(r.state);
  CHECK(r.federal.amt.amt > Money{});
  CHECK(r.state->itemized_limitation_waived);
  CHECK(r.state->itemized_limitation == Money{});
  CHECK(r.state->itemized_limited_away == Money{});
  CHECK_FALSE(r.state->itemized_limitation_waiver_undone);

  // The same return with the limitation: more Wisconsin tax.
  auto first_household = h;
  first_household.expenses.state_income_tax = Money{};
  const auto first = retiretier::federal_household_tax(fed2026(), first_household);
  const auto limited = retiretier::wisconsin_household_tax(wi, first_household, first, {}, false);
  CHECK(limited.itemized_limitation > Money{});
  CHECK_FALSE(limited.itemized_limitation_waived);
  CHECK(r.state->tax < limited.tax);
  const auto waived = retiretier::wisconsin_household_tax(wi, first_household, first, {}, true);
  CHECK(r.state->tax == waived.tax);
  // The federal return deducts the lower tax: only $10,000 of taxes are
  // deductible at this income, so federal tax is the same either way.
  CHECK(r.household.expenses.state_income_tax == waived.tax);

  // Without AMT (a smaller gain) the limitation stays.
  auto smaller = h;
  smaller.income.long_term_capital_gains = Money::dollars(200000);
  const auto s = retiretier::household_taxes(fed2026(), &wi, smaller);
  CHECK(s.federal.amt.amt == Money{});
  CHECK(s.state->itemized_limitation > Money{});
  CHECK_FALSE(s.state->itemized_limitation_waived);
}

TEST_CASE("AMT: a waiver that would undo the AMT it rests on is not taken", "[amt][wisconsin][limitation]") {
  // The band only exists when the Wisconsin tax is deductible in full: with
  // the SALT limit at its $10,000 floor, as at every income that owes AMT
  // under 2026 law, a lower Wisconsin tax moves nothing federal. Lift the
  // floor, then find a household just over the line, where the lower
  // Wisconsin tax raises regular tax past the minimum tax: with a $1.5
  // million gain, a pension near $1.7 million (the waiver moves AMT by
  // about $300).
  nlohmann::json doc = retiretier::test::read_json(retiretier::test::rules_dir() / "us-federal" / "2026.json");
  for (auto& rule : doc["rules"]) {
    if (rule["rule_id"] == "fed.salt.minimum") rule["value"] = "1000000";
  }
  const RuleSet no_salt_limit = RuleSet::from_json(doc);
  const Rules fed = Rules::untraced(no_salt_limit);
  const Rules wi = Rules::untraced(wi2026());
  bool found = false;
  for (int pensions = 1500000; pensions <= 2000000 && !found; pensions += 500) {
    const auto r = retiretier::household_taxes(fed, &wi, wisconsin_seller(pensions));
    if (!r.state->itemized_limitation_waiver_undone) continue;
    found = true;
    // The limitation is kept, and with it AMT is owed.
    CHECK(r.federal.amt.amt > Money{});
    CHECK(r.state->itemized_limitation > Money{});
    CHECK_FALSE(r.state->itemized_limitation_waived);
    // Without it, none would be.
    auto first_household = wisconsin_seller(pensions);
    const auto first = retiretier::federal_household_tax(fed, first_household);
    auto waived_household = first_household;
    waived_household.expenses.state_income_tax =
        retiretier::wisconsin_household_tax(wi, first_household, first, {}, true).tax;
    CHECK(retiretier::federal_household_tax(fed, waived_household).amt.amt == Money{});
  }
  CHECK(found);
}
