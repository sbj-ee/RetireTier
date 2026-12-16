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

namespace {
Money spt(FilingStatus s, const char* property, const char* with_heat = "0", const char* without_heat = "0") {
  retiretier::WisconsinCreditInputs rent;
  rent.rent_heat_included = Money::parse(with_heat);
  rent.rent_heat_not_included = Money::parse(without_heat);
  return retiretier::school_property_tax_credit(wi(), s, Money::parse(property), rent);
}

// Both born so they are 67 by the end of 2026, filing jointly, with
// Social Security of $40,000 and $6,000 of property taxes.
HouseholdYear couple_67(const char* ira, const char* interest) {
  HouseholdYear h;
  h.tax_year = 2026;
  h.filing = Filing{FilingStatus::MarriedJoint, false};
  h.primary = Filer{Date{1958, 3, 1}, false};
  h.spouse = Filer{Date{1959, 7, 1}, false};
  h.income.ira_distributions = Money::parse(ira);
  h.income.taxable_interest = Money::parse(interest);
  h.income.social_security_benefits = Money::dollars(40000);
  h.expenses.property_tax = Money::dollars(6000);
  h.expenses.medical_expenses = Money::dollars(15000);
  h.expenses.charitable_gifts = Money::dollars(8000);
  return h;
}
}  // namespace

TEST_CASE("school property tax credit: DOR's tables and their limits", "[wisconsin][credits]") {
  // The full tables are checked row by row in the real-world fixture; here,
  // how the amounts combine (Form 1 line 17, Special Cases).
  CHECK(spt(FilingStatus::Single, "0") == Money{});
  CHECK(spt(FilingStatus::Single, "1000") == Money::dollars(122));     // 1,000-1,025
  CHECK(spt(FilingStatus::Single, "1000", "2000") == Money::dollars(171));  // + 49, rent with heat 2,000-2,100
  // Renter's Worksheet: rent with heat and without, each from its column, added.
  CHECK(spt(FilingStatus::Single, "0", "3000", "3000") == Money::dollars(73 + 92));
  // At most $300 in all.
  CHECK(spt(FilingStatus::MarriedJoint, "2000", "0", "4000") == Money::dollars(300));  // 242 + 122
  CHECK(spt(FilingStatus::MarriedJoint, "9000") == Money::dollars(300));
  // Married filing separately: 12% of the first $1,250, so $150 at most.
  CHECK(spt(FilingStatus::MarriedSeparate, "1000") == Money::dollars(122));
  CHECK(spt(FilingStatus::MarriedSeparate, "2500") == Money::dollars(150));
  CHECK(spt(FilingStatus::MarriedSeparate, "0", "0", "20000") == Money::dollars(150));
}

TEST_CASE("itemized deduction credit: Schedule 1", "[wisconsin][credits]") {
  auto h = single_2026(Date{1970, 6, 1});  // 56: no retirement subtraction
  h.income.wages = Money::dollars(90000);
  h.expenses.medical_expenses = Money::dollars(40000);
  h.expenses.mortgage_interest = Money::dollars(12000);
  h.expenses.charitable_gifts = Money::dollars(10000);
  h.expenses.property_tax = Money::dollars(4000);
  const auto t = both(h);
  CHECK(t.standard_deduction == Money::parse("5574.40"));  // 13,960 - 12% x 69,880
  // Taxable 90,000 - 5,574.40 - 700 = 83,725.60: 2,149.81 + 5.3% x 31,775.60.
  CHECK(t.tax_before_credits == Money::parse("3833.92"));
  CHECK(t.itemized_medical == Money::dollars(33250));  // 40,000 - 7.5% x 90,000
  CHECK(t.itemized_total == Money::dollars(55250));
  CHECK(t.itemized_deduction_credit == Money::parse("2483.78"));  // 5% x (55,250 - 5,574.40)
  CHECK(t.school_property_tax_credit == Money::dollars(300));
  CHECK(t.credits == Money::parse("2783.78"));
  CHECK(t.tax == Money::parse("1050.14"));
  CHECK_FALSE(t.credits_barred);
  CHECK_FALSE(t.other_choice_tax);

  // Below the standard deduction, no itemized credit.
  h.expenses.medical_expenses = Money{};
  h.expenses.mortgage_interest = Money{};
  h.expenses.charitable_gifts = Money::dollars(5000);
  CHECK(both(h).itemized_deduction_credit == Money{});
}

TEST_CASE("credits are not more than the tax", "[wisconsin][credits]") {
  auto h = single_2026(Date{1970, 6, 1});
  h.income.wages = Money::dollars(18000);
  h.expenses.property_tax = Money::dollars(3000);
  const auto t = both(h);
  CHECK(t.tax_before_credits == Money::parse("116.90"));  // 3.5% x (18,000 - 13,960 - 700)
  CHECK(t.school_property_tax_credit == Money::dollars(300));
  CHECK(t.credits == Money::parse("116.90"));
  CHECK(t.tax == Money{});
}

TEST_CASE("the 67+ subtraction or the credits, whichever leaves less tax", "[wisconsin][credits]") {
  // $6,000 of IRA and $30,000 of interest: AGI 52,200 (taxable Social
  // Security 16,200). Without the subtraction: Wisconsin income 36,000,
  // standard deduction 25,840 - 19.778% x 6,960 = 24,463.45, taxable
  // 9,636.55, tax 337.28, less the $300 credit: 37.28. With it: income
  // 30,000, deduction 25,650.13, taxable 2,449.87, tax 85.75.
  auto t = both(couple_67("6000", "30000"));
  CHECK(t.federal_agi == Money::dollars(52200));
  CHECK(t.subtraction_retirement == Money{});
  CHECK(t.retirement_subtraction_declined == Money::dollars(6000));
  CHECK_FALSE(t.credits_barred);
  CHECK(t.tax_before_credits == Money::parse("337.28"));
  CHECK(t.itemized_medical == Money::dollars(11085));  // 15,000 - 7.5% x 52,200
  CHECK(t.itemized_deduction_credit == Money{});       // 19,085 is under the standard deduction
  CHECK(t.school_property_tax_credit == Money::dollars(300));
  CHECK(t.tax == Money::parse("37.28"));
  CHECK(t.other_choice_tax == Money::parse("85.75"));

  // $30,000 of IRA and $2,000 of interest: with the subtraction, no tax;
  // without it, tax of 169.59 that the credits would only cancel. A tie
  // keeps the subtraction.
  t = both(couple_67("30000", "2000"));
  CHECK(t.subtraction_retirement == Money::dollars(30000));
  CHECK(t.credits_barred);
  CHECK(t.credits == Money{});
  CHECK(t.tax == Money{});
  CHECK(t.credits_given_up == Money::parse("169.59"));
  CHECK(t.other_choice_tax == Money{});
  CHECK(t.retirement_subtraction_declined == Money{});

  // Without credit inputs nothing is weighed.
  auto plain = couple_67("30000", "2000");
  plain.expenses = {};
  plain.wi_credit_inputs = {};
  t = both(plain);
  CHECK(t.credits_barred);
  CHECK_FALSE(t.other_choice_tax);

  // Inputs are checked.
  plain.wi_credit_inputs.rent_heat_included = Money::dollars(-1);
  CHECK_THROWS_AS(both(plain), std::invalid_argument);
}

TEST_CASE("medical care insurance subtraction (Schedule SB line 6)", "[wisconsin][insurance]") {
  // Under 67: no retirement subtraction, so the credits apply too.
  auto h = single_2026(Date{1970, 5, 1});
  h.income.wages = Money::dollars(40000);
  h.expenses.medical_expenses = Money::dollars(10000);
  h.expenses.medical_insurance = Money::dollars(6000);
  auto t = both(h);
  CHECK(t.subtraction_medical_care_insurance == Money::dollars(6000));
  CHECK(t.wisconsin_income == Money::dollars(34000));
  // Schedule 1 medical (Form 1 line 13 worksheet): line 4 is 10,000 - 7.5%
  // x 40,000 = 7,000; insurance is .6000 of it (4,200, line 5), all of
  // which was subtracted, so 2,800 (line 10) is left.
  CHECK(t.itemized_medical == Money::dollars(2800));

  // The share is carried to 4 places: 3,000 / 9,000 is .3333, so line 5 is
  // 6,000 x .3333 = 1,999.80 and line 10 is 4,000.20.
  h.expenses.medical_expenses = Money::dollars(9000);
  h.expenses.medical_insurance = Money::dollars(3000);
  t = both(h);
  CHECK(t.subtraction_medical_care_insurance == Money::dollars(3000));
  CHECK(t.itemized_medical == Money::parse("4000.20"));

  // Insurance not all subtracted keeps its share: with income capped below
  // the premiums the rest counts for the credit (line 12).
  h.income.wages = Money::dollars(2000);
  h.expenses.medical_expenses = Money::dollars(6000);
  h.expenses.medical_insurance = Money::dollars(6000);
  t = both(h);
  CHECK(t.subtraction_medical_care_insurance == Money::dollars(2000));  // up to Wisconsin income
  CHECK(t.wisconsin_income == Money{});
  CHECK(t.itemized_medical == Money::dollars(6000 - 150 - 2000));  // ratio 1: line 5 less the subtraction

  // None without premiums.
  h.expenses.medical_insurance = Money{};
  CHECK(both(h).subtraction_medical_care_insurance == Money{});
}

TEST_CASE("medical care insurance: up to Wisconsin income, after the 67+ subtraction", "[wisconsin][insurance]") {
  // 70 in 2026: Social Security 30,000 and a 30,000 pension. Pub. 915:
  // provisional income 45,000; taxable benefits 4,500 + 85% x 11,000 =
  // 13,850; AGI 43,850. Wisconsin: less 13,850 and the 24,000 retirement
  // subtraction leaves 6,000, all that 8,000 of premiums can take.
  auto h = single_2026(Date{1956, 2, 10});
  h.income.social_security_benefits = Money::dollars(30000);
  h.income.pensions_annuities = Money::dollars(30000);
  h.expenses.medical_expenses = Money::dollars(8000);
  h.expenses.medical_insurance = Money::dollars(8000);
  const auto t = both(h);
  CHECK(t.federal_agi == Money::dollars(43850));
  CHECK(t.subtraction_retirement == Money::dollars(24000));
  CHECK(t.subtraction_medical_care_insurance == Money::dollars(6000));
  CHECK(t.wisconsin_income == Money{});
  CHECK(t.tax == Money{});

  // It is part of the medical expenses, never more.
  h.expenses.medical_insurance = Money::dollars(8001);
  CHECK_THROWS_AS(both(h), std::invalid_argument);
}
