#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <stdexcept>

#include "../test_support.hpp"
#include "retiretier/household_tax.hpp"
#include "retiretier/household_taxes.hpp"
#include "retiretier/projection.hpp"
#include "retiretier/wisconsin_tax.hpp"

using Catch::Matchers::ContainsSubstring;
using retiretier::Date;
using retiretier::Decimal;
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

HouseholdYear mfj_2026(Date primary_birth, Date spouse_birth) {
  HouseholdYear h;
  h.tax_year = 2026;
  h.filing = Filing{FilingStatus::MarriedJoint, false};
  h.primary = Filer{primary_birth, false};
  h.spouse = Filer{spouse_birth, false};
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
  CHECK(t.itemized_interest == Money::dollars(12000));

  // Wisconsin's own mortgage interest, when its limits allow more (the IRC
  // as amended to December 31, 2022: $1,000,000 and home equity debt).
  h.expenses.wi_mortgage_interest = Money::dollars(15000);
  CHECK(both(h).itemized_interest == Money::dollars(15000));
  CHECK(both(h).itemized_total == Money::dollars(58250));
  CHECK(both(h).itemized_deduction_credit == Money::parse("2633.78"));  // 5% x (58,250 - 5,574.40)
  h.expenses.wi_mortgage_interest = Money::dollars(-1);
  CHECK_THROWS_WITH(both(h), ContainsSubstring("wi_mortgage_interest"));
  h.expenses.wi_mortgage_interest.reset();

  // Below the standard deduction, no itemized credit.
  h.expenses.medical_expenses = Money{};
  h.expenses.mortgage_interest = Money{};
  h.expenses.charitable_gifts = Money::dollars(5000);
  CHECK(both(h).itemized_deduction_credit == Money{});
}

TEST_CASE("gifts to charity under the IRC Wisconsin adopts: 50% of AGI, no floor, own carryovers", "[wisconsin][credits][gifts]") {
  // Wisconsin uses the IRC as amended to December 31, 2022 (s. 71.01(6)(n)):
  // for 2026 cash gifts count up to 50% of federal AGI (the 60% limit ran
  // through 2025), with no 0.5% floor (Schedule I Part II line 1c).
  auto h = single_2026(Date{1970, 6, 1});
  h.income.wages = Money::dollars(90000);  // limit 45,000
  h.expenses.charitable_gifts = Money::dollars(60000);
  h.expenses.wi_charitable_carryover = {{2021, Money::dollars(3000)}, {2024, Money::dollars(2000)}};
  auto t = both(h);
  CHECK(t.gifts == Money::dollars(60000));
  CHECK(t.gifts_limit == Money::dollars(45000));
  CHECK(t.gifts_over_limit == Money::dollars(15000));
  CHECK(t.gifts_carryover_in == Money::dollars(5000));
  CHECK(t.gifts_carryover_used == Money{});      // the year's own gifts fill the limit
  CHECK(t.gifts_carryover_expired == Money::dollars(3000));  // 2021's last year
  CHECK(t.gifts_allowed == Money::dollars(45000));
  REQUIRE(t.gifts_carryover_next.size() == 2);
  CHECK(t.gifts_carryover_next[0].year == 2024);
  CHECK(t.gifts_carryover_next[0].amount == Money::dollars(2000));
  CHECK(t.gifts_carryover_next[1].year == 2026);
  CHECK(t.gifts_carryover_next[1].amount == Money::dollars(15000));
  CHECK(t.itemized_total == Money::dollars(45000));
  CHECK(t.itemized_deduction_credit == Money::parse("1971.28"));  // 5% x (45,000 - 5,574.40)

  // Under the limit, the carryovers fill what is left, oldest first; no
  // floor takes any of it.
  h.expenses.charitable_gifts = Money::dollars(41000);
  t = both(h);
  CHECK(t.gifts_carryover_used == Money::dollars(4000));
  CHECK(t.gifts_allowed == Money::dollars(45000));
  CHECK(t.gifts_carryover_expired == Money{});  // 2021's 3,000 used
  REQUIRE(t.gifts_carryover_next.size() == 1);
  CHECK(t.gifts_carryover_next[0].year == 2024);
  CHECK(t.gifts_carryover_next[0].amount == Money::dollars(1000));

  // The federal carryover is the federal return's: Wisconsin's own is used.
  h.expenses.charitable_carryover = {{2025, Money::dollars(9000)}};
  CHECK(both(h).gifts_carryover_in == Money::dollars(5000));

  // A Wisconsin carryover older than 5 years has expired.
  h.expenses.wi_charitable_carryover = {{2020, Money::dollars(1)}};
  CHECK_THROWS_WITH(both(h), ContainsSubstring("wi_charitable_carryover: 2020 has expired"));
}

TEST_CASE("IRC 68 as Wisconsin adopts it limits Schedule 1's interest and gifts", "[wisconsin][credits][limitation]") {
  // Wisconsin Tax Bulletin 234: sec. 68 as before P.L. 115-97. Single,
  // AGI 400,000, over the computed 2026 applicable amount of 340,750.
  auto h = single_2026(Date{1970, 6, 1});
  h.income.wages = Money::dollars(400000);
  h.expenses.property_tax = Money::dollars(10000);
  h.expenses.mortgage_interest = Money::dollars(30000);
  h.expenses.charitable_gifts = Money::dollars(20000);
  h.expenses.medical_expenses = Money::dollars(40000);
  auto t = both(h);
  CHECK(t.itemized_limitation_threshold == Money::dollars(340750));
  // The taxes count: property tax and Wisconsin's tax before credits (no
  // SALT limit under the 2022 IRC). Medical expenses do not (68(c)).
  CHECK(t.itemized_limited_deductions == Money::dollars(60000) + t.tax_before_credits);
  CHECK(t.tax_before_credits == Money::parse("22123.99"));
  CHECK(t.itemized_limitation == Money::parse("1777.50"));  // 3% x 59,250, under 80%
  REQUIRE(t.itemized_limitation_share);
  CHECK(*t.itemized_limitation_share == Decimal::parse("0.9784"));  // 80,346.49 / 82,123.99
  CHECK(t.itemized_limited_away == Money::dollars(1080));
  CHECK(t.itemized_medical == Money::dollars(10000));  // 40,000 - 7.5% x 400,000: not limited
  CHECK(t.itemized_total == Money::dollars(10000 + 29352 + 19568));
  CHECK(t.itemized_deduction_credit == Money::parse("2946.00"));  // 5% x 58,920 (standard deduction 0)

  // The 80% cap does not bind here: Wisconsin's own tax (about 7.65% of
  // income at the top) is among the limited deductions, so 80% of them is
  // more than 3% of the excess even at $5,000,000.
  h.income.wages = Money::dollars(5000000);
  h.expenses.property_tax = Money{};
  t = both(h);
  CHECK(t.itemized_limitation == multiply(Money::dollars(5000000 - 340750), Decimal::parse("0.03")));
  CHECK(t.itemized_limitation < multiply(t.itemized_limited_deductions, Decimal::parse("0.80")));

  // At or under the applicable amount, nothing is limited.
  h.income.wages = Money::dollars(340750);
  t = both(h);
  CHECK(t.itemized_limitation == Money{});
  CHECK_FALSE(t.itemized_limitation_share);
  CHECK(t.itemized_total == t.itemized_medical + Money::dollars(50000));
}

TEST_CASE("credits are not more than the tax", "[wisconsin][credits]") {
  auto h = single_2026(Date{1970, 6, 1});
  h.income.wages = Money::dollars(18000);
  h.expenses.property_tax = Money::dollars(3000);
  const auto t = both(h);
  CHECK(t.tax_before_credits == Money::parse("116.90"));  // 3.5% x (18,000 - 13,960 - 700)
  CHECK(t.school_property_tax_credit == Money::dollars(300));
  CHECK(t.credits == Money::parse("116.90"));
  CHECK(t.net_tax == Money{});
  // With wages and household income of 18,000, the refundable homestead
  // credit goes past zero: Table A's 17,950-18,065 step is 874, line 18 is
  // 1,460 - 874 = 586, Table B's 580-590 step gives 468.
  CHECK(t.homestead_credit == Money::dollars(468));
  CHECK(t.tax == Money::dollars(-468));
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

TEST_CASE("homestead credit: DOR's tables, the $1,460 cap and the $10 minimum", "[wisconsin][homestead]") {
  using retiretier::homestead_credit;
  // Under $8,060 of household income nothing is taken away: 80% of $1,460.
  CHECK(homestead_credit(wi(), Money::dollars(8000), Money::dollars(3000)) == Money::dollars(1168));
  // Table B gives the credit at its step's midpoint: 80% of 305.
  CHECK(homestead_credit(wi(), Money::parse("8059.99"), Money::dollars(300)) == Money::dollars(244));
  // 24,600 is in Table A's 24,505-24,620 step (1,450): line 18 is 10, and
  // Table B's 10-20 step gives 12. At 24,650 (1,457) line 18 is 3: the
  // $10 minimum. None from 24,680.
  CHECK(homestead_credit(wi(), Money::dollars(24600), Money::dollars(1460)) == Money::dollars(12));
  CHECK(homestead_credit(wi(), Money::dollars(24650), Money::dollars(1460)) == Money::dollars(10));
  CHECK(homestead_credit(wi(), Money::dollars(24680), Money::dollars(5000)) == Money{});
  // Line 17 more than the taxes: none.
  CHECK(homestead_credit(wi(), Money::dollars(20000), Money::dollars(500)) == Money{});
}

TEST_CASE("homestead credit: instead of the 67+ subtraction, refundable", "[wisconsin][homestead]") {
  // 70, single: Social Security 14,000, IRA 6,000, interest 500, property
  // tax 2,000. No Social Security is taxable (provisional income 13,500),
  // so AGI is 6,500 and Wisconsin tax is 0 either way. Without the 67+
  // subtraction, household income is 6,500 + 14,000 = 20,500: Table A's
  // 20,480-20,595 step is 1,096, line 18 is 1,460 - 1,096 = 364, and
  // Table B's 360-370 step gives 292, refunded.
  auto h = single_2026(Date{1956, 3, 20});
  h.income.social_security_benefits = Money::dollars(14000);
  h.income.ira_distributions = Money::dollars(6000);
  h.income.taxable_interest = Money::dollars(500);
  h.expenses.property_tax = Money::dollars(2000);
  const auto t = both(h);
  CHECK(t.subtraction_retirement == Money{});
  CHECK(t.retirement_subtraction_declined == Money::dollars(6000));
  CHECK(t.homestead_household_income == Money::dollars(20500));
  CHECK(t.homestead_property_taxes == Money::dollars(2000));
  CHECK(t.homestead_credit == Money::dollars(292));
  CHECK(t.net_tax == Money{});
  CHECK(t.tax == Money::dollars(-292));
  REQUIRE(t.other_choice_tax);
  CHECK(*t.other_choice_tax == Money{});

  // Renting instead, without heat: 25% of 9,000 is 2,250, counted as 1,460.
  h.expenses.property_tax = Money{};
  h.wi_credit_inputs.rent_heat_not_included = Money::dollars(9000);
  CHECK(both(h).homestead_property_taxes == Money::dollars(2250));
  CHECK(both(h).homestead_credit == Money::dollars(292));
  // With heat, 20% of 5,000 is 1,000: line 18 is 0, so there is no credit
  // to give up and the 67+ subtraction is claimed.
  h.wi_credit_inputs.rent_heat_not_included = Money{};
  h.wi_credit_inputs.rent_heat_included = Money::dollars(5000);
  CHECK(both(h).homestead_credit == Money{});
  CHECK(both(h).subtraction_retirement == Money::dollars(6000));
}

TEST_CASE("homestead credit: household income counts what Wisconsin does not tax", "[wisconsin][homestead]") {
  // 64, single: IRA 4,000 of which 1,000 a QCD, Roth 2,000, Treasury
  // interest 300, a long-term gain of 1,000 and a short-term loss of 500,
  // Social Security 9,000, property tax 1,500. AGI 3,800 (no Social
  // Security taxable). Wisconsin: less the 300 of Treasury interest; Schedule
  // WD's net gain 500 loses 30% (150). Wisconsin income 3,350. Household
  // income: everything received, the gain without the loss: 300 + 4,000 +
  // 2,000 + 9,000 + 1,000 = 16,300. Table A's 16,225-16,340 step is 722;
  // line 18 is 738; Table B's 730-740 step gives 588.
  auto h = single_2026(Date{1962, 5, 5});
  h.income.ira_distributions = Money::dollars(4000);
  h.income.qualified_charitable_distributions = Money::dollars(1000);
  h.income.roth_distributions = Money::dollars(2000);
  h.income.taxable_interest = Money::dollars(300);
  h.income.us_government_interest = Money::dollars(300);
  h.income.long_term_capital_gains = Money::dollars(1000);
  h.income.short_term_capital_gains = Money::dollars(-500);
  h.income.social_security_benefits = Money::dollars(9000);
  h.expenses.property_tax = Money::dollars(1500);
  const auto t = both(h);
  CHECK(t.federal_agi == Money::dollars(3800));
  CHECK(t.wisconsin_income == Money::dollars(3350));
  CHECK(t.homestead_household_income == Money::dollars(16300));
  CHECK(t.homestead_credit == Money::dollars(588));
}

TEST_CASE("homestead credit: who can claim it", "[wisconsin][homestead]") {
  // Under 62 needs wages (earned income).
  auto h = single_2026(Date{1970, 6, 1});
  h.income.taxable_interest = Money::dollars(5000);
  h.expenses.property_tax = Money::dollars(2000);
  CHECK(both(h).homestead_credit == Money{});
  CHECK(both(h).homestead_household_income == Money{});
  h.income.wages = Money::dollars(3000);
  CHECK(both(h).homestead_household_income == Money::dollars(8000));
  CHECK(both(h).homestead_credit == Money::dollars(1168));  // under 8,060: 80% of 1,460
  // 62 by December 31: a January 1 birthday counts the day before.
  h.income.wages = Money{};
  h.primary.birth = Date{1965, 1, 1};
  CHECK(both(h).homestead_credit > Money{});
  h.primary.birth = Date{1965, 1, 2};
  CHECK(both(h).homestead_credit == Money{});
  // Married filing separately is not modeled: none.
  h.primary.birth = Date{1956, 1, 2};
  h.filing = Filing{FilingStatus::MarriedSeparate, false};
  CHECK(both(h).homestead_credit == Money{});
}

TEST_CASE("homestead credit: Schedule A deducts the tax before the refund", "[wisconsin][homestead][schedule_a]") {
  // 63 with a 22,000 pension and 1,460 of property tax: some Wisconsin tax
  // after the school property tax credit, and a homestead credit larger
  // than it.
  auto h = single_2026(Date{1963, 2, 1});
  h.income.pensions_annuities = Money::dollars(22000);
  h.expenses.property_tax = Money::dollars(1460);
  const Rules w = wi();
  const auto r = retiretier::household_taxes(fed(), &w, h, {});
  REQUIRE(r.state);
  CHECK(r.state->net_tax > Money{});
  CHECK(r.state->homestead_credit > r.state->net_tax);
  CHECK(r.state->tax == r.state->net_tax - r.state->homestead_credit);
  CHECK(r.household.expenses.state_income_tax == r.state->net_tax);
}


TEST_CASE("wisconsin married couple credit: caps, single earner, non-MFJ, and nonrefundable limit",
          "[wisconsin][married_couple_credit]") {
  const Rules w = wi();

  // Direct helper checks:
  // Both spouses >= $16,000 -> 3% * $16,000 = $480.
  CHECK(retiretier::married_couple_credit(w, FilingStatus::MarriedJoint, Money::dollars(80000), Money::dollars(50000)) ==
        Money::dollars(480));
  // Lesser earner at $10,000 -> 3% * $10,000 = $300.
  CHECK(retiretier::married_couple_credit(w, FilingStatus::MarriedJoint, Money::dollars(80000), Money::dollars(10000)) ==
        Money::dollars(300));
  // Single earner -> $0.
  CHECK(retiretier::married_couple_credit(w, FilingStatus::MarriedJoint, Money::dollars(80000), Money{}) == Money{});
  // Single filing status -> $0.
  CHECK(retiretier::married_couple_credit(w, FilingStatus::Single, Money::dollars(80000), Money::dollars(50000)) ==
        Money{});

  // Full Wisconsin return: both spouses earning >= $16,000 -> $480 credit reduces WI tax.
  auto h = mfj_2026(Date{1970, 5, 1}, Date{1971, 8, 1});
  h.income.wages = Money::dollars(130000);
  h.wi_credit_inputs.primary_earned_income = Money::dollars(80000);
  h.wi_credit_inputs.spouse_earned_income = Money::dollars(50000);
  const auto r_both = both(h);
  CHECK(r_both.married_couple_credit == Money::dollars(480));
  CHECK(r_both.credits == Money::dollars(480));
  CHECK(r_both.net_tax == r_both.tax_before_credits - Money::dollars(480));

  // Lesser earner at $10,000 -> $300 credit.
  h.income.wages = Money::dollars(90000);
  h.wi_credit_inputs.spouse_earned_income = Money::dollars(10000);
  const auto r_ten = both(h);
  CHECK(r_ten.married_couple_credit == Money::dollars(300));
  CHECK(r_ten.credits == Money::dollars(300));

  // Single earner -> $0 credit.
  h.income.wages = Money::dollars(80000);
  h.wi_credit_inputs.spouse_earned_income = Money{};
  const auto r_one = both(h);
  CHECK(r_one.married_couple_credit == Money{});

  // Nonrefundable cap: when WI tax_before_credits < $480, credits stop at tax_before_credits (net_tax == 0).
  // MFJ WI standard deduction ~$25,840 + exemptions $1,400 = $27,240; at $35,000 wages,
  // taxable income ~$7,760 -> tax ~$271.60 < $480.
  auto h_low = mfj_2026(Date{1970, 5, 1}, Date{1971, 8, 1});
  h_low.income.wages = Money::dollars(35000);
  h_low.wi_credit_inputs.primary_earned_income = Money::dollars(18000);
  h_low.wi_credit_inputs.spouse_earned_income = Money::dollars(17000);
  const auto r_low = both(h_low);
  CHECK(r_low.married_couple_credit == Money::dollars(480));
  CHECK(r_low.tax_before_credits > Money{});
  CHECK(r_low.tax_before_credits < Money::dollars(480));
  CHECK(r_low.credits == r_low.tax_before_credits);
  CHECK(r_low.net_tax == Money{});
  CHECK(r_low.tax == Money{});

  // Interaction with 67+ retirement subtraction: small pension ($1,000 -> saves ~$44)
  // vs. $480 married-couple credit -> declines subtraction and claims the credit.
  auto h_choice = mfj_2026(Date{1958, 5, 1}, Date{1960, 8, 1});
  h_choice.income.wages = Money::dollars(100000);
  h_choice.income.pensions_annuities = Money::dollars(1000);
  h_choice.wi_credit_inputs.primary_earned_income = Money::dollars(60000);
  h_choice.wi_credit_inputs.spouse_earned_income = Money::dollars(40000);
  const auto r_choice = both(h_choice);
  CHECK_FALSE(r_choice.credits_barred);
  CHECK(r_choice.married_couple_credit == Money::dollars(480));
  CHECK(r_choice.retirement_subtraction_declined == Money::dollars(1000));
}
