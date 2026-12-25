#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <fstream>
#include <map>
#include <stdexcept>
#include <string>

#include "../test_support.hpp"
#include "retiretier/heir_estate.hpp"
#include "retiretier/plan.hpp"
#include "retiretier/real_dollars.hpp"
#include "retiretier/report.hpp"

using namespace retiretier;
using Catch::Matchers::ContainsSubstring;

namespace {

// A single 75-year-old in 2026, $400,000 traditional, $30,000 Social Security.
nlohmann::json single_doc() {
  return nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2027, "filing_status": "single",
    "people": [{"name": "Sam", "birth_date": "1951-06-01", "traditional_balance": "400000",
                "social_security_annual": "30000", "social_security_start_year": 2016}],
    "recurring_income": {"taxable_interest": "1000"},
    "magi_history": {"2024": {"magi": "50000", "filing_status": "single"},
                     "2025": {"magi": "50000", "filing_status": "single"}},
    "investment_return": "0.04", "ss_cola": "0.02"
  })");
}

PlanResult run(const nlohmann::json& doc) { return run_plan(plan_from_json(doc), test::rules_dir()); }

}  // namespace

TEST_CASE("plan: RMDs, planned withdrawals and balances", "[plan]") {
  auto doc = single_doc();
  doc["people"][0]["planned_withdrawals"] = {{"2026", "10000"}, {"2027", "40000"}};
  const auto r = run(doc);
  const auto& y26 = r.years[0].people[0];
  // Age 75 in 2026: divisor 24.6. 400,000 / 24.6 = 16,260.16 > planned 10,000.
  CHECK(y26.age == 75);
  CHECK(y26.rmd == Money::parse("16260.16"));
  CHECK(y26.withdrawal == y26.rmd);
  CHECK(y26.traditional_end == Money::parse("399089.43"));  // (400,000 - 16,260.16) x 1.04
  const auto& y27 = r.years[1].people[0];
  // 399,089.43 / 23.7 (age 76) = 16,839.22; the planned 40,000 is larger.
  CHECK(y27.rmd == Money::parse("16839.22"));
  CHECK(y27.withdrawal == Money::dollars(40000));
  CHECK(r.years[1].household.income.ira_distributions == Money::dollars(40000));
  // Social Security: 2027 uses the published COLA (3.6%), not the assumed 2%.
  CHECK(r.years[1].ss_cola_published);
  CHECK(y27.social_security == Money::dollars(31080));
  CHECK(r.ending_traditional == y27.traditional_end);
  CHECK(r.total == r.total_federal + r.total_state + r.total_irmaa);
}

TEST_CASE("plan: fixed conversions are capped by what is left after withdrawals", "[plan]") {
  auto doc = single_doc();
  doc["conversions"] = {{"strategy", "fixed"}, {"amounts", {{"2026", "50000"}, {"2027", "999999"}}}};
  const auto r = run(doc);
  CHECK(r.years[0].people[0].conversion == Money::dollars(50000));
  CHECK(r.years[0].people[0].roth_end == Money::dollars(52000));
  const auto& y27 = r.years[1].people[0];
  CHECK(y27.conversion == y27.traditional_start - y27.withdrawal);
  CHECK(y27.traditional_end == Money{});
  CHECK(r.ending_traditional == Money{});
}

TEST_CASE("plan: fill the bracket, or stop at the IRMAA ceiling", "[plan]") {
  auto doc = single_doc();
  doc["end_year"] = 2026;
  doc["conversions"] = {{"strategy", "fill_bracket"}, {"fill_rate", "0.22"}};
  auto r = run(doc);
  const auto top22 = Money::dollars(105700);  // 2026 single: 24% starts at 105,700
  CHECK(r.years[0].federal.taxable_income <= top22);
  CHECK(r.years[0].federal.taxable_income > top22 - Money::dollars(2));  // whole-dollar search
  CHECK(r.years[0].conversion_limit_rate == Decimal::parse("0.22"));
  CHECK_FALSE(r.years[0].irmaa_magi_cap);
  CHECK(r.years[0].conversion_stopped_by == "bracket");

  // Same, but IRMAA tier 0 for 2028 (2027 table at constant dollars: 112,000
  // single, inclusive) binds first.
  doc["conversions"]["max_irmaa_tier"] = 0;
  r = run(doc);
  REQUIRE(r.years[0].irmaa_magi_cap);
  CHECK(*r.years[0].irmaa_magi_cap == Money::dollars(112000));
  CHECK(r.years[0].federal.irmaa_magi <= Money::dollars(112000));
  CHECK(r.years[0].federal.irmaa_magi > Money::dollars(111998));
  CHECK(r.years[0].federal.taxable_income < top22);
  CHECK(r.years[0].conversion_stopped_by == "irmaa");

  // The top bracket has no ceiling: everything converts.
  doc["conversions"] = {{"strategy", "fill_bracket"}, {"fill_rate", "0.37"}};
  r = run(doc);
  const auto& p = r.years[0].people[0];
  CHECK(p.conversion == p.traditional_start - p.withdrawal);
  CHECK(r.years[0].conversion_stopped_by == "balance");

  doc["conversions"] = {{"strategy", "fill_bracket"}, {"fill_rate", "0.23"}};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("not a 2026 federal bracket rate"));
}

TEST_CASE("plan: conversion window", "[plan]") {
  auto doc = single_doc();
  doc["end_year"] = 2028;
  doc["conversions"] = {{"strategy", "fixed"},
                        {"amounts", {{"2026", "1000"}, {"2027", "1000"}, {"2028", "1000"}}},
                        {"first_year", 2027},
                        {"last_year", 2027}};
  const auto r = run(doc);
  CHECK(r.years[0].people[0].conversion == Money{});
  CHECK(r.years[1].people[0].conversion == Money::dollars(1000));
  CHECK(r.years[2].people[0].conversion == Money{});
}

TEST_CASE("plan: IRMAA with no MAGI on record is unknown, not zero", "[plan]") {
  auto doc = single_doc();
  doc.erase("magi_history");
  const auto r = run(doc);
  CHECK(r.years[0].irmaa_unknown);  // 2026 needs 2024 (or 2023)
  CHECK(r.years[0].people[0].irmaa.status == IrmaaStatus::MissingMagi);
  CHECK(r.years[1].irmaa_unknown);  // 2027 needs 2025, or falls back to 2024
  CHECK(r.irmaa_unknown);

  doc = single_doc();
  doc["end_year"] = 2028;
  const auto known = run(doc);
  CHECK_FALSE(known.irmaa_unknown);
  // 2028 is set by the plan's own 2026 MAGI.
  CHECK(known.years[2].people[0].irmaa.year().lookback_tax_year == 2026);
}

TEST_CASE("plan: a 1959 birth needs an explicit RMD applicable age", "[plan]") {
  auto doc = single_doc();
  doc["people"][0]["birth_date"] = "1959-04-01";
  doc["end_year"] = 2033;
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("rmd_applicable_age"));
  doc["people"][0]["rmd_applicable_age"] = 73;
  const auto r = run(doc);
  CHECK(r.years[5].year == 2031);
  CHECK(r.years[5].people[0].rmd == Money{});  // 72
  CHECK(r.years[6].people[0].rmd > Money{});   // 73 in 2032
}

TEST_CASE("plan: Wisconsin state tax each year", "[plan][wisconsin]") {
  auto doc = single_doc();
  doc["state"] = "us-wi";
  const auto r = run(doc);
  REQUIRE(r.years[0].state);
  CHECK(r.years[0].state_rules == "published");
  CHECK(r.years[1].state_rules == "projected from 2026");
  CHECK(r.years[0].state->subtraction_retirement == r.years[0].people[0].withdrawal);  // under 24,000
  CHECK(r.total_state == r.years[0].state->tax + r.years[1].state->tax);
}

TEST_CASE("plan: Wisconsin credit inputs by year, grown, and the choice they make", "[plan][wisconsin]") {
  auto doc = single_doc();
  doc["state"] = "us-wi";
  // Enough income that the Wisconsin tax stays above zero after the
  // medical care insurance subtraction, with the 67+ subtraction or without.
  doc["recurring_income"]["taxable_interest"] = "20000";
  doc["wisconsin_credits"] = nlohmann::json::parse(R"({
    "property_tax": "3000", "rent": {"2027": "1200"}, "rent_includes_heat": true,
    "medical_expenses": {"2027": "9000"}, "growth": "0.10"})");
  const auto r = run(doc);
  // A plan written before `deductions`: the expenses are read from here.
  const auto& in26 = r.years[0].household.wi_credit_inputs;
  const auto& in27 = r.years[1].household.wi_credit_inputs;
  const auto& ex26 = r.years[0].household.expenses;
  const auto& ex27 = r.years[1].household.expenses;
  CHECK(ex26.property_tax == Money::dollars(3000));
  CHECK(ex27.property_tax == Money::dollars(3300));  // grown 10%
  CHECK(in26.rent_heat_included == Money{});          // by year: none listed for 2026
  CHECK(in27.rent_heat_included == Money::dollars(1200));  // not grown
  CHECK(in27.rent_heat_not_included == Money{});
  // Medical: the plan's Medicare premiums, plus what is entered.
  CHECK(r.years[0].medical_premiums > Money{});
  CHECK(ex26.medical_expenses == r.years[0].medical_premiums);
  CHECK(ex27.medical_expenses == Money::dollars(9000) + r.years[1].medical_premiums);
  // Sam's RMD (16,260.16) is under the $24,000 limit: the subtraction takes
  // all of it, and is worth more than the $300 credit it bars.
  const auto& st = *r.years[0].state;
  CHECK(st.credits_barred);
  CHECK(st.credits_given_up > Money{});
  CHECK(st.other_choice_tax);
  CHECK(*st.other_choice_tax >= st.tax);
  bool noted = false;
  for (const auto& n : r.years[0].notes) noted = noted || n.find("67+ retirement subtraction claimed") != std::string::npos;
  CHECK(noted);
  CHECK(r.total_state == r.years[0].state->tax + r.years[1].state->tax);

  // Growth defaults to spending_growth.
  doc["wisconsin_credits"].erase("growth");
  doc["spending"] = "0";
  doc["spending_growth"] = "0.05";
  CHECK(run(doc).years[1].household.expenses.property_tax == Money::dollars(3150));

  // Under 67 there is no subtraction to weigh: the credits apply.
  doc["people"][0]["birth_date"] = "1966-06-01";
  doc["people"][0]["social_security_annual"] = "0";
  doc["recurring_income"]["wages"] = "40000";
  const auto young = run(doc);
  CHECK(young.years[0].state->school_property_tax_credit == Money::dollars(300));
  CHECK(young.years[0].state->credits == Money::dollars(300));
  noted = false;
  for (const auto& n : young.years[0].notes) noted = noted || n.find("Wisconsin credits 300.00 (school property tax 300.00)") != std::string::npos;
  CHECK(noted);
}

TEST_CASE("plan: Wisconsin credit inputs are checked", "[plan][wisconsin]") {
  auto doc = single_doc();
  doc["wisconsin_credits"] = {{"property_tax", "3000"}};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("us-wi"));
  doc["state"] = "us-wi";
  doc["wisconsin_credits"] = {{"rent", "9000"}};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("rent_includes_heat"));
  doc["wisconsin_credits"] = {{"property_tax", "-1"}};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("wisconsin_credits.property_tax"));
  doc["wisconsin_credits"] = {{"mortgage_interest", {{"2026", "-5"}}}};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("wisconsin_credits.mortgage_interest"));
  // An empty object is no credits, and needs no state.
  doc.erase("state");
  doc["wisconsin_credits"] = nlohmann::json::object();
  CHECK_FALSE(plan_from_json(doc).wisconsin_credits);
  doc["state"] = "us-wi";
  doc["wisconsin_credits"] = {{"property_taxes", "1"}};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("unknown field \"property_taxes\""));
}

TEST_CASE("plan: invalid plans are rejected with the field", "[plan]") {
  auto doc = single_doc();
  doc["recurring_income"]["ira_distributions"] = "5";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("unknown field \"ira_distributions\""));

  doc = single_doc();
  doc["filing_status"] = "mfj";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("joint plan needs two people"));

  doc = single_doc();
  doc["conversions"] = {{"strategy", "sometimes"}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("expected none, fixed or fill_bracket"));

  doc = single_doc();
  doc["people"][0]["traditional_balance"] = 5;
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("amounts are strings"));

  doc = single_doc();
  doc["people"][0].erase("social_security_start_year");
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("social_security_start_year is required"));

  doc = single_doc();
  doc["end_year"] = 2025;
  CHECK_THROWS_AS(plan_from_json(doc), std::invalid_argument);

  doc = single_doc();
  doc["state"] = "us-mn";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("unsupported jurisdiction"));

  Plan p = plan_from_json(single_doc());
  p.recurring.wages.start = Money::dollars(-1);
  CHECK_THROWS_WITH(validate_plan(p), ContainsSubstring("recurring_income.wages"));
}

namespace {
// A joint couple, both on Medicare, with a high 2024 MAGI (IRMAA tier in 2026).
nlohmann::json couple_doc() {
  return nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2030, "filing_status": "mfj",
    "people": [
      {"name": "Ash", "birth_date": "1950-02-01", "traditional_balance": "300000",
       "social_security_annual": "30000", "social_security_start_year": 2016, "death_date": "2026-04-20"},
      {"name": "Kit", "birth_date": "1953-07-01", "traditional_balance": "100000",
       "social_security_annual": "12000", "social_security_start_year": 2019}],
    "magi_history": {"2024": {"magi": "300000", "filing_status": "mfj"},
                     "2025": {"magi": "100000", "filing_status": "mfj"}},
    "investment_return": "0.05", "ss_cola": "0.02"
  })");
}
}  // namespace

TEST_CASE("plan: death year, survivor filing and inherited accounts", "[plan][survivor]") {
  auto doc = couple_doc();
  auto r = run(doc);
  const auto& y26 = r.years[0];
  CHECK(y26.filing.status == FilingStatus::MarriedJoint);
  // IRMAA: Ash pays January-April only.
  const auto& ash = y26.people[0].irmaa.year();
  const auto& kit = y26.people[1].irmaa.year();
  REQUIRE(ash.tier > 0);
  // Parts B and D, each person for their months.
  CHECK(ash.part_d_monthly_addon > Money{});
  CHECK(y26.irmaa_part_d == ash.part_d_monthly_addon * 4 + kit.part_d_monthly_addon * 12);
  CHECK(y26.irmaa_surcharge == ash.monthly_addon * 4 + kit.monthly_addon * 12 + y26.irmaa_part_d);
  {
    auto no_d = couple_doc();
    no_d["people"][1]["medicare_part_d"] = false;  // Kit has no Part D: only Ash's
    const PlanResult nr = run(no_d);
    const auto& y = nr.years[0];
    CHECK(y.irmaa_part_d == ash.part_d_monthly_addon * 4);
    no_d["people"][1]["medicare_part_d"] = "no";
    CHECK_THROWS_WITH(run(no_d), ContainsSubstring("medicare_part_d: true or false"));
  }
  // From 2027: Kit files single, holds both accounts, takes Ash's benefit.
  const auto& y27 = r.years[1];
  CHECK(y27.filing.status == FilingStatus::Single);
  CHECK_FALSE(y27.people[0].alive);
  CHECK(y27.people[0].traditional_start == Money{});
  CHECK(y27.people[1].traditional_start == y26.people[0].traditional_end + y26.people[1].traditional_end);
  CHECK(y26.people[0].traditional_end == Money{});  // moved at the end of the year of death
  CHECK(y27.people[1].social_security == Money::dollars(31080));  // 30,000 x 1.036
  CHECK(y27.household.spouse == std::nullopt);
  CHECK_FALSE(y27.notes.empty());

  // Qualifying surviving spouse: the two years after the year of death, then single.
  doc["survivor_filing_status"] = "qss";
  doc["state"] = "us-wi";
  r = run(doc);
  CHECK(r.years[1].filing.status == FilingStatus::QualifyingSurvivingSpouse);
  CHECK(r.years[2].filing.status == FilingStatus::QualifyingSurvivingSpouse);
  CHECK(r.years[3].filing.status == FilingStatus::Single);
  REQUIRE(r.years[1].state);  // Wisconsin: filed as single
  CHECK(r.years[1].state->exemptions == Money::dollars(950));
}

TEST_CASE("plan: QCD age and limit", "[plan][qcd]") {
  auto doc = single_doc();
  doc["people"][0]["birth_date"] = "1956-08-01";  // 70 1/2 on 2027-02-01
  doc["people"][0]["qcd_annual"] = "200000";
  doc["end_year"] = 2027;
  const auto r = run(doc);
  CHECK(r.years[0].people[0].qcd == Money{});
  CHECK_FALSE(r.years[0].notes.empty());
  CHECK(r.years[1].people[0].qcd == Money::dollars(114000));  // 2027 limit
  CHECK(r.years[1].household.income.qualified_charitable_distributions == Money::dollars(114000));
  CHECK(r.years[1].people[0].withdrawal >= Money::dollars(114000));
}

TEST_CASE("plan: spending runs through cash, IRA, Roth, then unfunded", "[plan][spending]") {
  auto doc = single_doc();
  doc["people"][0]["traditional_balance"] = "20000";
  doc["people"][0]["roth_balance"] = "10000";
  doc["spending"] = "80000";
  doc["cash_balance"] = "5000";
  doc["end_year"] = 2026;
  const auto r = run(doc);
  const auto& y = r.years[0];
  const auto& p = y.people[0];
  CHECK(p.withdrawal == Money::dollars(20000));  // everything
  CHECK(p.roth_withdrawal == Money::dollars(10000));
  CHECK(y.cash_end == Money{});
  CHECK(y.unfunded > Money{});
  CHECK(r.total_unfunded == y.unfunded);
  // cash in = SS 30,000 + interest 1,000 + IRA 20,000; cash 5,000 (no cash_return); Roth 10,000
  CHECK(y.unfunded == Money::dollars(80000) + y.total_tax - Money::dollars(66000));
}

TEST_CASE("plan: a surplus goes to the cash account", "[plan][spending]") {
  auto doc = single_doc();
  doc["spending"] = "10000";
  doc["end_year"] = 2026;
  const auto r = run(doc);
  const auto& y = r.years[0];
  CHECK(y.people[0].spending_withdrawal == Money{});
  CHECK(y.cash_end == Money::dollars(31000) + y.people[0].withdrawal - Money::dollars(10000) - y.total_tax);
}

TEST_CASE("plan: variants and after-tax ending value", "[plan][compare]") {
  auto doc = single_doc();
  doc["name"] = "no conversions";
  doc["spending"] = "30000";
  doc["ending_traditional_tax_rate"] = "0.22";
  doc["variants"] = nlohmann::json::parse(R"([
    {"name": "fill 12%", "patch": {"conversions": {"strategy": "fill_bracket", "fill_rate": "0.12"}}},
    {"name": "no Wisconsin", "patch": {"state": null}}])");
  doc["state"] = "us-wi";
  const auto plans = plans_from_json(doc);
  REQUIRE(plans.size() == 3);
  CHECK(plans[0].name == "no conversions");
  CHECK(plans[1].plan.conversions.kind == ConversionStrategy::Kind::FillBracket);
  CHECK(plans[1].plan.state == std::optional<std::string>("us-wi"));  // patch keeps the rest
  CHECK_FALSE(plans[2].plan.state);
  const auto r = run_plan(plans[0].plan, test::rules_dir());
  REQUIRE(r.ending_after_tax);
  CHECK(*r.ending_after_tax ==
        r.ending_cash + r.ending_roth + r.ending_traditional - multiply(r.ending_traditional, Decimal::parse("0.22")));

  doc["variants"] = nlohmann::json::parse(R"([{"name": "bad", "patch": {"conversions": {"strategy": "x"}}}])");
  CHECK_THROWS_WITH(plans_from_json(doc), ContainsSubstring("variant \"bad\""));
}

TEST_CASE("plan: survivor and cash-flow input checks", "[plan]") {
  auto doc = single_doc();
  doc["people"][0]["death_date"] = "2027-01-01";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("only for a joint plan"));

  doc = couple_doc();
  doc["people"][1]["death_date"] = "2028-01-01";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("at most one person"));

  doc = couple_doc();
  doc["people"][0]["death_date"] = "2025-06-01";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("before start_year"));

  doc = couple_doc();
  doc["survivor_filing_status"] = "hoh";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("single or qss"));

  doc = single_doc();
  doc["cash_balance"] = "1000";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("need spending"));

  doc = single_doc();
  doc["ending_traditional_tax_rate"] = "1.5";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("between 0 and 1"));
}

TEST_CASE("plan: brokerage sale order, losses and after-tax value", "[plan][brokerage]") {
  auto doc = single_doc();
  doc["end_year"] = 2026;
  doc["spending"] = "60000";
  doc["brokerage"] = {{"balance", "100000"}, {"basis", "50000"}, {"price_return", "0.05"}};
  auto r = run(doc);
  auto y = r.years[0];
  // Brokerage first: income (SS 30,000 + RMD 16,260.16 + interest 1,000) falls short.
  CHECK(y.brokerage_sale > Money{});
  CHECK(y.people[0].spending_withdrawal == Money{});
  CHECK(y.realized_gain == y.brokerage_sale - multiply(y.brokerage_sale, Decimal::parse("0.5")));
  CHECK(y.brokerage_basis_end == Money::dollars(50000) - (y.brokerage_sale - y.realized_gain));
  CHECK(y.brokerage_end == multiply(Money::dollars(100000) - y.brokerage_sale, Decimal::parse("1.05")));
  CHECK(y.cash_end < Money::dollars(1));

  doc["withdrawal_order"] = "traditional_first";
  r = run(doc);
  y = r.years[0];
  CHECK(y.brokerage_sale == Money{});
  CHECK(y.people[0].spending_withdrawal > Money{});
  CHECK(y.brokerage_end == Money::dollars(105000));

  // A sale below basis: a long-term loss, $3,000 of it against other income, the rest carried over.
  doc["withdrawal_order"] = "brokerage_first";
  doc["brokerage"]["basis"] = "150000";
  r = run(doc);
  y = r.years[0];
  REQUIRE(y.brokerage_sale > Money::dollars(6000));
  CHECK(y.realized_gain == y.brokerage_sale - multiply(y.brokerage_sale, Decimal::parse("1.5")));
  CHECK(y.household.income.long_term_capital_gains == y.realized_gain);
  CHECK(y.federal.capital_gain_or_loss == Money::dollars(-3000));
  // Carryover worksheet: line 4 = min(3,000, max(taxable income before the floor + 3,000, 0)).
  const Money before_floor = y.federal.agi - y.federal.deduction - y.federal.senior_deduction;
  const Money line4 = min(Money::dollars(3000), max(before_floor + Money::dollars(3000), Money{}));
  CHECK(y.capital_loss_carryover_next.long_term == -y.realized_gain - line4);
  CHECK(y.capital_loss_carryover_next.short_term == Money{});

  // After tax: brokerage less its unrealized gain at the given rate.
  doc["brokerage"]["basis"] = "50000";
  doc["ending_traditional_tax_rate"] = "0.2";
  doc["ending_capital_gains_tax_rate"] = "0.15";
  r = run(doc);
  REQUIRE(r.ending_after_tax);
  CHECK(*r.ending_after_tax == r.ending_cash + r.ending_roth + r.ending_traditional -
                                   multiply(r.ending_traditional, Decimal::parse("0.2")) + r.ending_brokerage -
                                   multiply(r.ending_brokerage - r.ending_brokerage_basis, Decimal::parse("0.15")));
}

TEST_CASE("plan: brokerage dividends are income and cash", "[plan][brokerage]") {
  auto doc = single_doc();
  doc["end_year"] = 2026;
  doc["spending"] = "0";
  doc["brokerage"] = {{"balance", "200000"}, {"basis", "200000"}, {"dividend_yield", "0.03"},
                      {"qualified_share", "0.5"}};
  const auto r = run(doc);
  const auto& y = r.years[0];
  CHECK(y.dividends == Money::dollars(6000));
  CHECK(y.household.income.ordinary_dividends == Money::dollars(6000));
  CHECK(y.household.income.qualified_dividends == Money::dollars(3000));
  CHECK(y.brokerage_sale == Money{});
  CHECK(y.brokerage_end == Money::dollars(200000));  // price_return 0: dividends are paid out
  CHECK(y.cash_end == Money::dollars(37000) + y.people[0].withdrawal - y.total_tax);
}

TEST_CASE("plan: brokerage basis steps up at a death", "[plan][brokerage][survivor]") {
  auto doc = couple_doc();
  doc["end_year"] = 2027;
  doc["spending"] = "0";
  doc["brokerage"] = {{"balance", "100000"}, {"basis", "40000"}, {"price_return", "0.10"}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("step_up_at_death is required"));
  const auto basis_after = [&](const char* step) {
    doc["brokerage"]["step_up_at_death"] = step;
    const auto r = run(doc);
    CHECK(r.years[0].brokerage_end == Money::dollars(110000));
    return r.years[0].brokerage_basis_end;
  };
  CHECK(basis_after("full") == Money::dollars(110000));
  CHECK(basis_after("half") == Money::dollars(75000));  // (40,000 + 110,000) / 2
  CHECK(basis_after("none") == Money::dollars(40000));
}

TEST_CASE("plan: brokerage input checks", "[plan][brokerage]") {
  auto doc = single_doc();
  doc["brokerage"] = {{"balance", "1000"}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("brokerage needs spending"));
  doc["spending"] = "0";
  doc["brokerage"]["qualified_share"] = "1.5";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("brokerage.qualified_share"));
  doc["brokerage"].erase("qualified_share");
  doc["brokerage"]["price_return"] = "-1";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("brokerage.price_return"));
  doc["brokerage"].erase("price_return");
  doc["brokerage"]["step_up_at_death"] = "most";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("half, full or none"));
  doc["brokerage"].erase("step_up_at_death");
  doc["brokerage"]["cost"] = "1";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("unknown field \"cost\""));
  doc["brokerage"].erase("cost");
  doc["withdrawal_order"] = "roth_first";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("brokerage_first or traditional_first"));
  doc["withdrawal_order"] = "traditional_first";
  doc["ending_capital_gains_tax_rate"] = "-0.1";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("between 0 and 1"));
}

TEST_CASE("plan: planned brokerage sales", "[plan][brokerage]") {
  auto doc = single_doc();
  doc["end_year"] = 2027;
  doc["spending"] = "0";
  doc["brokerage"] = {{"balance", "200000"}, {"basis", "50000"}, {"price_return", "0"},
                      {"planned_sales", {{"2026", "80000"}}}};
  auto r = run(doc);
  // More than the year needs: exactly the planned amount, its gain taxed,
  // and what is left over goes to cash.
  const auto& y = r.years[0];
  CHECK(y.planned_sale == Money::dollars(80000));
  CHECK(y.brokerage_sale == Money::dollars(80000));
  CHECK(y.realized_gain == Money::dollars(60000));  // 80,000 less a quarter of it in basis
  CHECK(y.household.income.long_term_capital_gains == Money::dollars(60000));
  CHECK(y.brokerage_end == Money::dollars(120000));
  CHECK(y.cash_end > Money::dollars(60000));
  CHECK(r.years[1].planned_sale == Money{});  // only the year given
  CHECK(r.years[1].brokerage_sale == Money{});
  bool noted = false;
  for (const auto& n : y.notes) noted = noted || n == "planned brokerage sale 80000.00";
  CHECK(noted);

  // Less than spending needs: spending sells more.
  doc["spending"] = "150000";
  doc["brokerage"]["planned_sales"] = {{"2026", "10000"}};
  r = run(doc);
  CHECK(r.years[0].planned_sale == Money::dollars(10000));
  CHECK(r.years[0].brokerage_sale > Money::dollars(10000));
  CHECK(r.years[0].cash_end < Money::dollars(1));

  // More than the account: all of it, with a note.
  doc["spending"] = "0";
  doc["brokerage"]["planned_sales"] = {{"2026", "500000"}};
  r = run(doc);
  CHECK(r.years[0].planned_sale == Money::dollars(200000));
  CHECK(r.years[0].brokerage_sale == Money::dollars(200000));
  CHECK(r.years[0].brokerage_end == Money{});
  noted = false;
  for (const auto& n : r.years[0].notes) noted = noted || n.find("is more than the account") != std::string::npos;
  CHECK(noted);

  doc["brokerage"]["planned_sales"] = {{"2026", "-1"}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("brokerage.planned_sales"));
  doc["brokerage"]["planned_sales"] = {{"next", "1"}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("is not a year"));
}

TEST_CASE("plan: withdrawal limits do not hold a planned sale back", "[plan][limits][brokerage]") {
  auto doc = single_doc();
  doc["end_year"] = 2026;
  doc["spending"] = "0";
  doc["brokerage"] = {{"balance", "500000"}, {"basis", "100000"}, {"price_return", "0"},
                      {"planned_sales", {{"2026", "300000"}}}};
  doc["withdrawal_limits"] = {{"max_bracket_rate", "0.12"}, {"max_irmaa_tier", 0}};
  const auto r = run(doc);
  CHECK(r.years[0].brokerage_sale == Money::dollars(300000));
  CHECK(r.years[0].realized_gain == Money::dollars(240000));
}

TEST_CASE("plan: capital loss carryovers run from year to year", "[plan][brokerage][capital]") {
  auto doc = single_doc();
  doc["spending"] = "0";
  doc["capital_loss_carryover"] = {{"long_term", "7000"}, {"wi_long_term", "5000"}};
  doc["state"] = "us-wi";
  doc["recurring_income"] = {{"pensions_annuities", "60000"}};  // taxable income well above zero
  auto r = run(doc);
  // No gains: $3,000 a year against income (taxable income stays positive), the rest carried.
  const auto& y0 = r.years[0];
  CHECK(y0.household.income.capital_loss_carryover_long == Money::dollars(7000));
  CHECK(y0.federal.capital_gain_or_loss == Money::dollars(-3000));
  CHECK(y0.capital_loss_carryover_next.long_term == Money::dollars(4000));
  CHECK(y0.capital_loss_carryover_next.wi_long_term == Money::dollars(2000));
  const auto& y1 = r.years[1];
  CHECK(y1.household.income.capital_loss_carryover_long == Money::dollars(4000));
  CHECK(y1.household.income.wi_capital_loss_carryover_long == Money::dollars(2000));
  CHECK(y1.capital_loss_carryover_next.long_term == Money::dollars(1000));
  CHECK(y1.capital_loss_carryover_next.wi_long_term == Money{});
  CHECK(y1.state->capital_gain_or_loss == Money::dollars(-2000));

  // Without a state, Wisconsin carryovers are not tracked.
  doc.erase("state");
  r = run(doc);
  CHECK(r.years[0].capital_loss_carryover_next.wi_long_term == Money{});

  // Input checks.
  doc["capital_loss_carryover"] = {{"short_term", "-1"}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("capital_loss_carryover.short_term"));
  doc["capital_loss_carryover"] = {{"long", "1"}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("unknown field \"long\""));
  doc.erase("capital_loss_carryover");
  doc["recurring_income"]["long_term_capital_gains"] = "-500";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("recurring_income.long_term_capital_gains"));
}

TEST_CASE("plan: the survivor keeps half the capital loss carryover", "[plan][capital][survivor]") {
  auto doc = couple_doc();
  doc["end_year"] = 2027;
  doc["spending"] = "0";
  doc["capital_loss_carryover"] = {{"short_term", "1000"}, {"long_term", "20000"}};
  doc["recurring_income"] = {{"pensions_annuities", "80000"}};  // taxable income well above zero
  const auto r = run(doc);
  // 2026 (joint, year of death): $3,000 used, short-term first: 18,000 long-term left, halved.
  const auto& y0 = r.years[0];
  CHECK(y0.federal.capital_gain_or_loss == Money::dollars(-3000));
  CHECK(y0.capital_loss_carryover_next.short_term == Money{});
  CHECK(y0.capital_loss_carryover_next.long_term == Money::dollars(9000));
  bool noted = false;
  for (const auto& n : y0.notes) noted = noted || n.find("keeps half the capital loss carryover") != std::string::npos;
  CHECK(noted);
  CHECK(r.years[1].household.income.capital_loss_carryover_long == Money::dollars(9000));
}

namespace {
// Pat (FRA 67) claims at 70 and dies in August 2034; Lee claims at 62.
nlohmann::json pia_doc() {
  return nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2036, "filing_status": "mfj",
    "people": [
      {"name": "Pat", "birth_date": "1961-04-15", "social_security_pia": "3000",
       "social_security_claim_age": "70", "death_date": "2034-08-10"},
      {"name": "Lee", "birth_date": "1963-09-20", "social_security_pia": "1000",
       "social_security_claim_age": "62"}],
    "magi_history": {"2024": {"magi": "80000", "filing_status": "mfj"},
                     "2025": {"magi": "80000", "filing_status": "mfj"}},
    "investment_return": "0", "ss_cola": "0.025"
  })");
}

bool has_note(const PlanYear& y, const std::string& text) {
  for (const auto& n : y.notes) {
    if (n.find(text) != std::string::npos) return true;
  }
  return false;
}
}  // namespace

namespace {

// Claims at 62 (entitled July 2026) and keeps working; full retirement age
// 67 is reached in June 2031.
nlohmann::json early_claimer_doc() {
  return nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2032, "filing_status": "single",
    "people": [{
      "name": "Casey", "birth_date": "1964-06-15", "traditional_balance": "100000",
      "retirement_date": "2028-12-31", "wages": "50000",
      "social_security_pia": "2500", "social_security_claim_age": "62"
    }],
    "investment_return": "0.05", "ss_cola": "0.02"
  })");
}

}  // namespace

TEST_CASE("plan: the earnings test withholds benefits for wages before full retirement age", "[plan][ss][earnings_test]") {
  auto doc = early_claimer_doc();
  const PlanResult r = run(doc);
  doc["people"][0].erase("wages");
  doc["people"][0].erase("retirement_date");
  const PlanResult base = run(doc);
  const auto& p26 = r.years[0].people[0];
  const auto& b26 = base.years[0].people[0];
  REQUIRE(b26.social_security_monthly > Money{});

  // 2026: (50,000 - 24,480) / 2 = 12,760 to withhold, more than July to
  // December's benefits, so all six are withheld; July to November would be
  // paid in 2026, December in 2027.
  CHECK(p26.social_security == Money{});
  CHECK(has_note(r.years[0], "Casey: the earnings test withholds " + (b26.social_security_monthly * 6).to_string() +
                                 " of Social Security (6 months from 2026-07): wages 50000.00 over the 24480.00 "
                                 "limit, $1 for every $2"));
  // 2027: December 2026 stays withheld (the COLA does not pay part of it),
  // and (50,000 - 25,560) / 2 = 12,220 more from January, the seventh month
  // only partly.
  const Money m27 = base.years[1].people[0].social_security_monthly;
  CHECK(r.years[1].people[0].social_security == base.years[1].people[0].social_security - m27 - Money::dollars(12220));
  CHECK(has_note(r.years[1], "the earnings test withholds 12220.00 of Social Security (7 months from 2027-01)"));
  CHECK(r.years[1].people[0].social_security_monthly == m27);  // the benefit, before withholding
  // Benefits withheld are not taxable income.
  CHECK(r.years[1].household.income.social_security_benefits == r.years[1].people[0].social_security);

  // No wages from 2029: nothing withheld.
  CHECK(r.years[3].people[0].social_security == base.years[3].people[0].social_security);
  // At full retirement age the reduction leaves out the 6 + 7 + 7 months
  // withheld: as if benefits had started 20 months later.
  CHECK(has_note(r.years[5], "Casey: benefit recalculated at full retirement age without the 20 months the "
                             "earnings test withheld from 2031-06"));
  CHECK(r.years[4].people[0].social_security_monthly == base.years[4].people[0].social_security_monthly);
  CHECK(r.years[6].people[0].social_security_monthly > base.years[6].people[0].social_security_monthly);
  // The same as claiming 20 months after July 2026 without wages.
  doc["people"][0]["social_security_claim_age"] = "63y9m";  // from March 2028
  CHECK(r.years[6].people[0].social_security_monthly == run(doc).years[6].people[0].social_security_monthly);
}

TEST_CASE("plan: the earnings test's grace year pays months without work", "[plan][ss][earnings_test]") {
  // Retires at the end of September 2026 after 90,000 of wages; benefits
  // from July. 2026 is the grace year (October is a month without work), so
  // only July to September can be withheld, whatever the year's wages.
  auto doc = early_claimer_doc();
  doc["people"][0]["retirement_date"] = "2026-09-30";
  doc["people"][0]["wages"] = "120000";
  const PlanResult r = run(doc);
  const auto& p = r.years[0].people[0];
  REQUIRE(r.years[0].people[0].wages == Money::dollars(90000));
  CHECK(has_note(r.years[0], "(3 months from 2026-07): wages 90000.00 over the 24480.00 limit, $1 for every $2; "
                             "grace year: months earning 2040.00 or less are paid"));
  // October and November are paid in 2026 (December in 2027).
  CHECK(p.social_security == p.social_security_monthly * 2);

  // Working again in a later year: no second grace year.
  doc["people"][0]["retirement_date"] = "2027-09-30";
  doc["people"][0]["wages"] = {{"2026", "0"}, {"2027", "90000"}};
  const PlanResult again = run(doc);
  CHECK_FALSE(has_note(again.years[0], "earnings test"));
  CHECK(has_note(again.years[1], "the earnings test withholds"));
  CHECK_FALSE(has_note(again.years[1], "grace year"));
}

TEST_CASE("plan: the earnings test in the year of full retirement age", "[plan][ss][earnings_test]") {
  // Full retirement age 67 in March 2027; benefits from 66 (March 2026).
  // In 2027 only January and February's wages count, over the higher
  // amount, $1 for every $3: (80,000 - 67,920) / 3 = 4,026.66.
  auto doc = nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2028, "filing_status": "single",
    "people": [{
      "name": "Drew", "birth_date": "1960-03-15", "traditional_balance": "100000",
      "retirement_date": "2027-12-31", "wages": "480000",
      "social_security_pia": "3000", "social_security_claim_age": "66"
    }],
    "investment_return": "0.05", "ss_cola": "0.02"
  })");
  const PlanResult r = run(doc);
  CHECK(has_note(r.years[1], "Drew: the earnings test withholds 4026.66 of Social Security (2 months from 2027-01): "
                             "wages 80000.00 before full retirement age over the 67920.00 limit, $1 for every $3"));
  CHECK(has_note(r.years[1], "Drew: benefit recalculated at full retirement age without the"));
  // From March 2027 nothing is withheld, whatever the wages.
  CHECK_FALSE(has_note(r.years[2], "earnings test"));
}

TEST_CASE("plan: Social Security from a PIA, with notes", "[plan][ss]") {
  const PlanResult r = run(pia_doc());
  const auto at = [&](int year) -> const PlanYear& { return r.years.at(static_cast<std::size_t>(year - 2026)); };
  // Lee: entitled October 2025 (62 throughout the month), so December 2025
  // through November 2026 are paid in 2026 at the 2026 PIA.
  CHECK(at(2026).people[1].social_security == Money::dollars(8448));
  CHECK(at(2026).people[1].social_security_monthly == Money::dollars(704));
  CHECK(at(2026).people[0].social_security == Money{});
  CHECK(has_note(at(2031), "Pat: Social Security at 70 from 2031-04, 4253.00 a month"));
  CHECK(has_note(at(2031), "Lee: spouse's benefit added from 2031-04, 1376.00 a month"));
  CHECK(at(2031).people[0].social_security_monthly == Money::dollars(4253));
  CHECK(has_note(at(2034), "Lee: survivor benefit from 2034-08, 4580.00 a month"));
  CHECK(at(2034).people[1].social_security_monthly == Money::dollars(4580));
  CHECK_FALSE(has_note(at(2026), "earnings test"));

  // Recurring wages belong to no one: the earnings test cannot count them.
  auto doc = pia_doc();
  doc["recurring_income"] = {{"wages", "40000"}};
  CHECK(has_note(run(doc).years[0], "recurring_income wages are not counted by the Social Security earnings test"));

  // A survivor whose own benefit is larger.
  doc = pia_doc();
  doc["people"][1]["social_security_pia"] = "4000";
  doc["people"][1]["social_security_claim_age"] = "67";
  CHECK(has_note(run(doc).years.at(8), "Lee: own benefit is larger than the survivor benefit (2034-08)"));

  // Waiting to take the survivor benefit.
  doc = pia_doc();
  doc["people"][1]["survivor_benefit_age"] = "72";
  CHECK(has_note(run(doc).years.at(9), "Lee: survivor benefit from 2035-09"));
}

namespace {
// Made up: Pat dies in August 2026 before claiming; Lee, 60 since March 2026,
// can take a survivor benefit on Pat's 2,400 PIA at once.
nlohmann::json switching_doc() {
  return nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2038, "filing_status": "mfj", "spending": "50000", "cash_balance": "300000",
    "people": [
      {"name": "Pat", "birth_date": "1960-02-10", "traditional_balance": "500000", "death_date": "2026-08-10",
       "social_security_pia": "2400", "social_security_claim_age": "70"},
      {"name": "Lee", "birth_date": "1966-03-15", "traditional_balance": "400000",
       "social_security_pia": "2800", "social_security_claim_age": "70"}],
    "investment_return": "0.04", "ss_cola": "0"
  })");
}
}  // namespace

TEST_CASE("plan: a survivor switches between the survivor benefit and their own", "[plan][ss][survivor]") {
  const auto lee = [](const PlanResult& r, int year) { return r.years.at(static_cast<std::size_t>(year - 2026)).people[1]; };
  // Survivor benefit first, own at 70 with every credit.
  const PlanResult first = run(switching_doc());
  CHECK(has_note(first.years[0], "Lee: survivor benefit from 2026-08"));
  CHECK(has_note(first.years[10], "Lee: Social Security at 70 from 2036-03"));
  CHECK(lee(first, 2037).social_security_monthly > lee(first, 2035).social_security_monthly);
  // The survivor benefit taken early leaves their own unreduced.
  auto doc = switching_doc();
  doc["people"][1]["survivor_benefit_age"] = "67";
  CHECK(lee(run(doc), 2037).social_security_monthly == lee(first, 2037).social_security_monthly);

  // An own benefit that never passes the survivor benefit.
  auto small = switching_doc();
  small["people"][1]["social_security_pia"] = "500";
  const PlanResult never = run(small);
  CHECK(has_note(never.years[10], "Lee: own benefit is not larger than the survivor benefit (2036-03)"));
  CHECK_FALSE(has_note(never.years[10], "Lee: Social Security at 70"));

  // Own first at 62, the survivor benefit unreduced at 67.
  doc["people"][1]["social_security_pia"] = "1500";
  doc["people"][1]["social_security_claim_age"] = "62";
  const PlanResult own = run(doc);
  CHECK(has_note(own.years[2], "Lee: Social Security at 62 from 2028-04"));
  CHECK(has_note(own.years[7], "Lee: survivor benefit from 2033-03"));
  doc["people"][1]["social_security_claim_age"] = "70";
  CHECK(lee(run(doc), 2034).social_security_monthly == lee(own, 2034).social_security_monthly);
}

TEST_CASE("plan: the earnings test counts a survivor benefit taken before one's own",
          "[plan][ss][survivor][earnings_test]") {
  const auto lee = [](const PlanResult& r, int year) { return r.years.at(static_cast<std::size_t>(year - 2026)).people[1]; };
  const PlanResult idle = run(switching_doc());
  auto doc = switching_doc();
  doc["people"][1]["wages"] = "60000";
  doc["people"][1]["retirement_date"] = "2029-12-31";
  const PlanResult r = run(doc);
  // 79 months before survivor full retirement age, of 84: 2,400 less 26.8%.
  CHECK(has_note(idle.years[0], "Lee: survivor benefit from 2026-08, 1756.00 a month"));
  // 2027: (60,000 - 25,560) / 2 = 17,220.
  CHECK(has_note(r.years[1], "Lee: the earnings test withholds 17220.00 of Social Security (10 months from 2027-01)"));
  CHECK(lee(r, 2027).social_security < lee(idle, 2027).social_security);
  // Withheld months stop reducing it at 62, and again at survivor full
  // retirement age; their own benefit was never early, so it's unchanged.
  CHECK(lee(r, 2027).social_security_monthly == lee(idle, 2027).social_security_monthly);
  // 2,486.40 (with 2027's COLA) less 28.5% * 62/84.
  CHECK(has_note(r.years[2], "Lee: survivor benefit recalculated without the 17 months the earnings test withheld "
                             "from 2028-03, 1963.00 a month"));
  CHECK(has_note(r.years[7], "Lee: survivor benefit recalculated without the"));
  CHECK(lee(r, 2028).social_security_monthly > lee(idle, 2028).social_security_monthly);
  CHECK(lee(r, 2034).social_security_monthly > lee(r, 2030).social_security_monthly);
  CHECK(lee(r, 2037).social_security_monthly == lee(idle, 2037).social_security_monthly);
  for (int year = 2030; year <= 2038; ++year) {
    CHECK_FALSE(has_note(r.years.at(static_cast<std::size_t>(year - 2026)), "the earnings test withholds"));
  }

  // Wages that belong to no one say so for a survivor benefit too.
  doc = switching_doc();
  doc["recurring_income"] = {{"wages", "40000"}};
  CHECK(has_note(run(doc).years[0], "recurring_income wages are not counted by the Social Security earnings test"));
}

TEST_CASE("plan: a survivor benefit from a spouse who died before the plan", "[plan][ss][survivor]") {
  // The same death inside a joint plan and before a plan for one person pays
  // the same benefits, month by month.
  for (const char* claimed : {"", "62", "66"}) {
    for (const char* wages : {"0", "60000"}) {
      CAPTURE(claimed, wages);
      auto joint = switching_doc();
      joint["people"][0]["birth_date"] = "1958-02-10";
      joint["people"][0]["death_date"] = "2026-03-10";
      joint["people"][0]["social_security_claim_age"] = *claimed ? claimed : "70";
      joint["people"][1]["survivor_benefit_age"] = "61";
      joint["people"][1]["wages"] = wages;
      joint["people"][1]["retirement_date"] = "2029-12-31";
      auto alone = joint;
      const auto pat = joint["people"][0];
      alone["people"].erase(0);
      alone["start_year"] = 2027;
      alone["filing_status"] = "single";
      // As of 2027: 2,400.00 and 2,800.00 with 2027's COLA.
      const PlanResult both = run(joint);
      RulesCache cache(test::rules_dir());
      const Decimal cola = Rules::untraced(cache.get("us-federal", 2027, ProjectionAssumptions{})).decimal("ss.cola");
      alone["people"][0]["social_security_pia"] = apply_cola(Money::dollars(2800), cola).to_string();
      alone["people"][0]["late_spouse"] = {{"birth_date", pat["birth_date"]},
                                          {"death_date", pat["death_date"]},
                                          {"social_security_pia", apply_cola(Money::dollars(2400), cola).to_string()}};
      if (*claimed) alone["people"][0]["late_spouse"]["social_security_claim_age"] = claimed;
      const PlanResult one = run(alone);
      for (std::size_t k = 0; k < one.years.size(); ++k) {
        CAPTURE(one.years[k].year);
        CHECK(one.years[k].people[0].social_security_monthly == both.years[k + 1].people[1].social_security_monthly);
        CHECK(one.years[k].people[0].social_security == both.years[k + 1].people[1].social_security);
      }
      CHECK(has_note(one.years[0], "Lee: survivor benefit from 2027-03"));
      CHECK(has_note(one.years[9], "Lee: Social Security at 70 from 2036-03"));
    }
  }
}

TEST_CASE("plan: late spouse input checks", "[plan][ss][survivor]") {
  auto doc = switching_doc();
  doc["people"].erase(0);
  doc["filing_status"] = "single";
  auto& lee = doc["people"][0];
  lee["survivor_benefit_age"] = "61";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("only in a joint plan, or with late_spouse"));
  const nlohmann::json good = {{"birth_date", "1958-02-10"}, {"death_date", "2024-08-10"}, {"social_security_pia", "2400"}};
  lee["late_spouse"] = good;
  CHECK_NOTHROW(plan_from_json(doc));
  for (const char* key : {"birth_date", "death_date", "social_security_pia"}) {
    lee["late_spouse"] = good;
    lee["late_spouse"].erase(key);
    CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring(std::string("late_spouse.") + key + ": required"));
  }
  const auto refuses = [&](const char* key, const char* value, const char* message) {
    lee["late_spouse"] = good;
    lee["late_spouse"][key] = value;
    CHECK_THROWS_WITH(run(doc), ContainsSubstring(message));
  };
  refuses("death_date", "2026-01-01", "late_spouse.death_date: before start_year");
  refuses("death_date", "1950-01-01", "before birth_date");
  refuses("social_security_pia", "2400.05", "a multiple of 10 cents");
  refuses("social_security_pia", "-10", "must not be negative");
  refuses("social_security_claim_age", "68", "after the death");
  refuses("social_security_claim_age", "61", "late_spouse.social_security_claim_age");
  refuses("name", "Pat", "late_spouse");
  lee["late_spouse"] = good;
  lee.erase("social_security_pia");
  lee.erase("social_security_claim_age");
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("own social_security_pia"));
  doc = switching_doc();
  doc["people"][1]["late_spouse"] = good;
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("only in a plan for one person"));
}

TEST_CASE("plan: Social Security PIA input checks", "[plan][ss]") {
  auto doc = pia_doc();
  doc["people"][0]["social_security_pia"] = "3000.05";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("a multiple of 10 cents"));

  doc = pia_doc();
  doc["people"][0]["social_security_pia"] = "-10";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("must not be negative"));

  doc = pia_doc();
  doc["people"][0]["social_security_annual"] = "30000";
  doc["people"][0]["social_security_start_year"] = 2030;
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("replaces social_security_annual"));

  doc = pia_doc();
  doc["people"][0].erase("social_security_claim_age");
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("social_security_claim_age is required"));

  doc = couple_doc();
  doc["people"][1]["social_security_claim_age"] = "65";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("social_security_claim_age needs social_security_pia"));
  // survivor_benefit_age works with social_security_annual too, from 60.
  doc = couple_doc();
  doc["people"][1]["survivor_benefit_age"] = "65";
  CHECK_NOTHROW(plan_from_json(doc));
  doc["people"][1]["survivor_benefit_age"] = "59";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("survivor_benefit_age: at least 60"));

  doc = pia_doc();
  doc["people"][1].erase("social_security_pia");
  doc["people"][1].erase("social_security_claim_age");
  doc["people"][1]["social_security_annual"] = "12000";
  doc["people"][1]["social_security_start_year"] = 2026;
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("both people or neither"));

  doc = pia_doc();
  doc["people"][0]["social_security_claim_age"] = "61";
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("Pat.social_security_claim_age"));

  doc = pia_doc();
  doc["people"][0]["social_security_claim_age"] = "67y12m";
  CHECK_THROWS(plan_from_json(doc));

  doc = pia_doc();
  doc["people"][1]["survivor_benefit_age"] = "59";
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("at least 60"));
}

namespace {
nlohmann::json marketplace_doc() {
  return nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2027, "filing_status": "single",
    "people": [{"name": "Ari", "birth_date": "1966-03-10", "traditional_balance": "300000",
                "marketplace_benchmark_premium": "900", "marketplace_premium": "700"}],
    "recurring_income": {"pensions_annuities": "40000"},
    "magi_history": {"2024": {"magi": "50000", "filing_status": "single"},
                     "2025": {"magi": "50000", "filing_status": "single"}},
    "investment_return": "0", "ss_cola": "0", "health_premium_growth": "0.05",
    "spending": "45000", "cash_balance": "0"
  })");
}
}  // namespace

TEST_CASE("plan: Marketplace premiums less the credit are paid from cash", "[plan][aca]") {
  const PlanResult r = run(marketplace_doc());
  const PlanYear& y = r.years[0];
  REQUIRE(y.premium_tax_credit);
  CHECK(y.people[0].marketplace_months == 12);
  CHECK(y.people[0].marketplace_premium == Money::dollars(8400));
  CHECK(y.health_premiums == y.premium_tax_credit->net_premiums());
  CHECK(has_note(y, "Marketplace: premiums 8400.00, premium tax credit"));
  // Spending, tax and net premiums are funded: a larger withdrawal than without coverage.
  auto doc = marketplace_doc();
  doc["people"][0].erase("marketplace_benchmark_premium");
  doc["people"][0].erase("marketplace_premium");
  const PlanResult without = run(doc);
  CHECK(y.people[0].spending_withdrawal > without.years[0].people[0].spending_withdrawal);
  CHECK(r.total_health_premiums == r.years[0].health_premiums + r.years[1].health_premiums);
  CHECK(without.total_health_premiums == Money{});

  // The credit counts the extra withdrawal: household income rises with it.
  CHECK(y.premium_tax_credit->household_income > Money::dollars(40000));
}

TEST_CASE("plan: Marketplace input checks", "[plan][aca]") {
  auto doc = marketplace_doc();
  doc.erase("health_premium_growth");
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("health_premium_growth is required"));

  doc = marketplace_doc();
  doc["people"][0].erase("marketplace_benchmark_premium");
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("need marketplace_benchmark_premium"));

  doc = marketplace_doc();
  doc["people"][0]["marketplace_benchmark_premium"] = "-1";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("must not be negative"));

  doc = marketplace_doc();
  doc["people"][0]["marketplace_from"] = "2026-13";
  CHECK_THROWS(plan_from_json(doc));

  doc = marketplace_doc();
  doc["conversions"] = {{"strategy", "fill_bracket"}, {"fill_rate", "0.12"}, {"max_aca_income_percent", 99}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("at least 100"));
}

namespace {
// Single, 60 in 2026 (standard deduction $16,100, 12% bracket to $50,400),
// a $20,000 pension, $90,000 of spending and no cash.
nlohmann::json limits_doc() {
  return nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2026, "filing_status": "single",
    "people": [{"name": "Ari", "birth_date": "1966-03-10", "traditional_balance": "800000", "roth_balance": "200000"}],
    "recurring_income": {"pensions_annuities": "20000"},
    "magi_history": {"2024": {"magi": "50000", "filing_status": "single"},
                     "2025": {"magi": "50000", "filing_status": "single"}},
    "investment_return": "0", "ss_cola": "0", "spending": "90000",
    "withdrawal_limits": {"max_bracket_rate": "0.12"}
  })");
}
}  // namespace

TEST_CASE("plan: withdrawal limits hold withdrawals back and spend Roth", "[plan][limits]") {
  const PlanResult r = run(limits_doc());
  const PlanYear& y = r.years[0];
  const auto& p = y.people[0];
  // The most that keeps taxable income in the 12% bracket: 50,400 + 16,100 - 20,000.
  CHECK(p.spending_withdrawal == Money::dollars(46500));
  CHECK(y.federal.ordinary_taxable_income == Money::dollars(50400));
  // Roth pays exactly what is left of spending and tax.
  CHECK(p.roth_withdrawal == Money::dollars(90000) + y.total_tax - Money::dollars(20000) - Money::dollars(46500));
  CHECK(y.roth_for_limit == p.roth_withdrawal);
  CHECK(y.withdrawal_limited_by == "bracket");
  CHECK_FALSE(y.withdrawal_limit_exceeded);
  CHECK(y.unfunded == Money{});
  CHECK(has_note(y, "from Roth to stay within the limit for the bracket"));

  // Income already past the limit, before anything is drawn: Roth still
  // pays the rest, and the note says the limit was already passed.
  auto past = limits_doc();
  past["recurring_income"]["pensions_annuities"] = "80000";
  const PlanYear over = run(past).years[0];
  CHECK(over.people[0].spending_withdrawal == Money{});
  CHECK(over.roth_for_limit > Money{});
  CHECK(has_note(over, "from Roth: income was already past the limit for the bracket, and more sales or withdrawals "
                       "would only go further past it"));
  CHECK_FALSE(has_note(over, "to stay within the limit"));

  // So with a planned sale past it (an IRMAA tier: a sale's gain counts
  // toward MAGI, not toward the bracket).
  auto sale = limits_doc();
  sale["people"][0]["birth_date"] = "1960-06-01";  // on Medicare in the premium year, two years on
  sale["withdrawal_limits"] = {{"max_irmaa_tier", 0}};
  sale["spending"] = "260000";  // more than the sale and the pension bring in
  sale["brokerage"] = {{"balance", "800000"}, {"basis", "100000"}, {"price_return", "0"},
                       {"planned_sales", {{"2026", "200000"}}}};
  const PlanYear sold = run(sale).years[0];
  CHECK(sold.brokerage_sale == Money::dollars(200000));
  CHECK(sold.withdrawal_limited_by == "irmaa");
  CHECK(sold.roth_for_limit > Money{});
  CHECK(has_note(sold, "from Roth: income was already past the limit for the IRMAA tier"));

  // Without the limit the traditional account pays it all, at 22%.
  auto doc = limits_doc();
  doc.erase("withdrawal_limits");
  const PlanResult plain = run(doc);
  CHECK(plain.years[0].people[0].roth_withdrawal == Money{});
  CHECK(plain.years[0].federal.ordinary_taxable_income > Money::dollars(50400));
  CHECK(plain.total > r.total);

  // A limit that does not bind changes nothing.
  doc = limits_doc();
  doc["withdrawal_limits"] = {{"max_bracket_rate", "0.24"}};
  const PlanResult loose = run(doc);
  CHECK(loose.years[0].people[0].spending_withdrawal == plain.years[0].people[0].spending_withdrawal);
  CHECK(loose.total == plain.total);
  CHECK(loose.years[0].withdrawal_limited_by.empty());
}

TEST_CASE("plan: past the limit only when Roth runs out", "[plan][limits]") {
  auto doc = limits_doc();
  doc["people"][0]["roth_balance"] = "5000";
  const PlanResult r = run(doc);
  const PlanYear& y = r.years[0];
  CHECK(y.withdrawal_limit_exceeded);
  // All of Roth but the cents left by a whole-dollar withdrawal.
  CHECK(y.people[0].roth_withdrawal > Money::dollars(4999));
  CHECK(y.people[0].roth_withdrawal <= Money::dollars(5000));
  CHECK(y.people[0].spending_withdrawal > Money::dollars(46500));
  CHECK(y.unfunded == Money{});
  CHECK(has_note(y, "withdrawals went past the limit for the bracket: Roth ran out"));
  CHECK_FALSE(has_note(y, "before 59 1/2"));  // 59 1/2 in September 2025

  // Under 59 1/2 on January 1: noted.
  doc = limits_doc();
  doc["people"][0]["birth_date"] = "1966-08-10";  // 59 1/2 in February 2026
  CHECK(has_note(run(doc).years[0], "Ari: Roth withdrawal before 59 1/2"));
}

TEST_CASE("plan: IRMAA and premium tax credit withdrawal limits", "[plan][limits]") {
  // IRMAA: a 70-year-old; MAGI stays within the base tier for 2028.
  auto doc = limits_doc();
  doc["people"][0]["birth_date"] = "1956-03-10";
  doc["spending"] = "150000";
  doc["withdrawal_limits"] = {{"max_irmaa_tier", 0}};
  PlanResult r = run(doc);
  CHECK(r.years[0].withdrawal_limited_by == "irmaa");
  CHECK(r.years[0].people[0].roth_withdrawal > Money{});
  // Within $1 of the ceiling, and not over it.
  const Money ceiling = Money::dollars(112000);  // the 2027 base tier, carried to 2028 (no growth assumed)
  CHECK(r.years[0].federal.irmaa_magi <= ceiling);
  CHECK(r.years[0].federal.irmaa_magi > ceiling - Money::dollars(1));

  // Premium tax credit: household income at 400% of the poverty line.
  doc = limits_doc();
  doc["people"][0]["marketplace_benchmark_premium"] = "1000";
  doc["health_premium_growth"] = "0";
  doc["withdrawal_limits"] = {{"max_aca_income_percent", 400}};
  r = run(doc);
  REQUIRE(r.years[0].premium_tax_credit);
  CHECK(r.years[0].premium_tax_credit->eligible);
  CHECK(r.years[0].premium_tax_credit->income_percent == 400);
  CHECK(r.years[0].withdrawal_limited_by == "aca");
  CHECK(r.years[0].people[0].spending_withdrawal == Money::dollars(62600 - 20000));
}

TEST_CASE("plan: withdrawal limit input checks", "[plan][limits]") {
  auto doc = limits_doc();
  doc.erase("spending");
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("withdrawal_limits need spending"));
  doc = limits_doc();
  doc["withdrawal_limits"] = {{"max_aca_income_percent", 50}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("at least 100"));
  doc = limits_doc();
  doc["withdrawal_limits"] = {{"max_irmaa_tier", -1}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("max_irmaa_tier < 0"));
  doc = limits_doc();
  doc["withdrawal_limits"] = {{"max_bracket_rate", "0.13"}};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("withdrawal_limits.max_bracket_rate 0.13 is not a"));
  doc = limits_doc();
  doc["withdrawal_limits"] = {{"cap", "1"}};
  CHECK_THROWS(plan_from_json(doc));
}

TEST_CASE("plan: a brokerage sale's gain counts against a withdrawal limit", "[plan][limits][brokerage]") {
  auto doc = limits_doc();
  doc["people"][0]["marketplace_benchmark_premium"] = "1000";
  doc["health_premium_growth"] = "0";
  doc["withdrawal_limits"] = {{"max_aca_income_percent", 400}};
  doc["brokerage"] = {{"balance", "300000"}, {"basis", "150000"}, {"dividend_yield", "0"}, {"price_return", "0"}};
  doc["spending"] = "130000";  // more than a sale within the limit can pay (half of a sale is gain)
  const PlanResult r = run(doc);
  const PlanYear& y = r.years[0];
  REQUIRE(y.premium_tax_credit);
  const Money cap = Money::dollars(62600);
  CHECK(y.premium_tax_credit->household_income <= cap);
  CHECK(y.premium_tax_credit->household_income >= cap - Money::dollars(1));
  CHECK(y.brokerage_sale > Money{});
  CHECK(y.realized_gain <= cap - Money::dollars(20000));
  CHECK(y.people[0].spending_withdrawal == Money{});  // no room left for traditional money
  CHECK(y.withdrawal_limited_by == "aca");
  CHECK(y.people[0].roth_withdrawal > Money{});
}

TEST_CASE("plan: deductions itemize on federal Schedule A, with no state", "[plan][schedule_a]") {
  auto doc = single_doc();
  doc["recurring_income"]["pensions_annuities"] = "60000";
  doc["deductions"] = nlohmann::json::parse(R"({
    "property_tax": "6000", "mortgage_interest": "15000", "charitable_gifts": {"2027": "2000"},
    "growth": "0"})");
  const auto r = run(doc);
  const auto& y = r.years[0];
  REQUIRE(y.federal.schedule_a);
  const auto& a = *y.federal.schedule_a;
  // Sam is 75 with IRMAA at tier 0: twelve standard Part B premiums.
  CHECK(y.medical_premiums == Money::parse("2434.80"));
  CHECK(a.medical_expenses == y.medical_premiums);
  CHECK(a.taxes == Money::dollars(6000));  // no state: no state income tax
  CHECK(a.interest == Money::dollars(15000));
  CHECK(a.gifts_deducted == Money{});
  // 21,000 and more beats 16,100 + 2,050 (65+) + the 1,000 it gives up.
  CHECK(y.federal.itemized);
  CHECK(y.federal.deduction == a.total);
  CHECK_FALSE(y.state);
  const auto& a27 = *r.years[1].federal.schedule_a;
  CHECK(a27.gifts == Money::dollars(2000));
  CHECK(a27.medical_expenses == Money::parse("2512.80"));  // 12 x 209.40
  CHECK(has_note(y, "itemized deductions " + a.total.to_string() + " (standard 18150.00): taxes 6000.00, interest 15000.00"));
  CHECK(has_note(r.years[1], "itemized deductions"));

  // Itemizing lowers the federal tax. Without deductions the premiums are
  // still on a Schedule A, which loses to the standard deduction.
  doc.erase("deductions");
  const PlanResult plain = run(doc);
  CHECK(plain.years[0].federal.total_federal_tax() > y.federal.total_federal_tax());
  REQUIRE(plain.years[0].federal.schedule_a);
  CHECK(plain.years[0].federal.schedule_a->medical_expenses == Money::parse("2434.80"));
  CHECK_FALSE(plain.years[0].federal.itemized);
}

TEST_CASE("plan: gifts over 60% of AGI carry over, oldest used first", "[plan][schedule_a][carryover]") {
  auto doc = single_doc();
  doc["recurring_income"]["pensions_annuities"] = "60000";
  doc["deductions"] = nlohmann::json::parse(R"({
    "charitable_gifts": {"2026": "200000"}, "charitable_carryover": {"2022": "5000"}})");
  const auto r = run(doc);
  REQUIRE(r.years[0].federal.schedule_a);
  const auto& a = *r.years[0].federal.schedule_a;
  const Money agi = r.years[0].federal.agi;
  const Money limit = multiply(agi, Decimal::parse("0.60"));
  const Money floor = multiply(agi, Decimal::parse("0.005"));
  // 2026: the year's gifts fill the limit; 2022's 5,000 waits. What is over
  // the limit carries, with the floor (IRC 170(d)(1)(C)).
  CHECK(a.gifts_over_limit == Money::dollars(200000) - limit);
  CHECK(a.gifts_carryover_used == Money{});
  CHECK(a.gifts_deducted == limit - floor);
  REQUIRE(r.years[0].charitable_carryover_next.size() == 2);
  CHECK(r.years[0].charitable_carryover_next[0].year == 2022);
  CHECK(r.years[0].charitable_carryover_next[0].amount == Money::dollars(5000));
  const Money from_2026 = a.gifts_over_limit + floor;
  CHECK(r.years[0].charitable_carryover_next[1].amount == from_2026);
  CHECK(has_note(r.years[0], "gifts carried over: 0.00 of 5000.00 used, " +
                                 (from_2026 + Money::dollars(5000)).to_string() + " to next year"));
  // 2027, no gifts: 2022's 5,000 first (its last year), then 2026's, up to
  // 60% of 2027's AGI.
  REQUIRE(r.years[1].federal.schedule_a);
  const auto& b = *r.years[1].federal.schedule_a;
  const Money limit27 = multiply(r.years[1].federal.agi, Decimal::parse("0.60"));
  CHECK(b.gifts_carryover_in == from_2026 + Money::dollars(5000));
  CHECK(b.gifts_carryover_used == limit27);
  CHECK(b.gifts_carryover_expired == Money{});
  REQUIRE(r.years[1].charitable_carryover_next.size() == 1);
  CHECK(r.years[1].charitable_carryover_next[0].year == 2026);
  CHECK(r.years[1].charitable_carryover_next[0].amount == from_2026 + Money::dollars(5000) - limit27);
  CHECK(r.years[1].federal.itemized);

  // Checked: each year in the 5 before start_year, not negative.
  doc["deductions"]["charitable_carryover"] = {{"2020", "1"}};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("deductions.charitable_carryover: 2020"));
  doc["deductions"]["charitable_carryover"] = {{"2026", "1"}};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("deductions.charitable_carryover: 2026"));
  doc["deductions"]["charitable_carryover"] = {{"2025", "-1"}};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("deductions.charitable_carryover"));
  doc["deductions"]["charitable_carryover"] = "100";
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("by contribution year"));
}

TEST_CASE("plan: after a death the survivor keeps half the gifts carried over", "[plan][schedule_a][carryover][survivor]") {
  auto doc = couple_doc();  // Ash dies in 2026
  doc["end_year"] = 2027;
  doc["deductions"] = {{"charitable_carryover", {{"2025", "1000000"}}}};
  const auto r = run(doc);
  REQUIRE(r.years[0].federal.schedule_a);
  const auto& a = *r.years[0].federal.schedule_a;
  // The joint return for the year of death uses the carryover as before.
  CHECK(a.gifts_carryover_used == multiply(r.years[0].federal.agi, Decimal::parse("0.60")));
  const Money left = Money::dollars(1000000) - a.gifts_carryover_used;
  REQUIRE(r.years[0].charitable_carryover_next.size() == 1);
  CHECK(r.years[0].charitable_carryover_next[0].amount == multiply(left, Decimal::parse("0.5")));
  CHECK(has_note(r.years[0], "the survivor keeps half the gifts carried over"));
  CHECK(r.years[1].federal.schedule_a->gifts_carryover_in == multiply(left, Decimal::parse("0.5")));
}

TEST_CASE("plan: Wisconsin keeps its own gifts carried over", "[plan][wisconsin][carryover]") {
  auto doc = single_doc();
  doc["state"] = "us-wi";
  doc["recurring_income"]["pensions_annuities"] = "60000";
  doc["deductions"] = nlohmann::json::parse(R"({
    "charitable_gifts": {"2026": "200000"}, "charitable_carryover": {"2022": "5000"}})");
  auto r = run(doc);
  REQUIRE(r.years[0].state);
  const auto& w = *r.years[0].state;
  const Money agi = r.years[0].federal.agi;
  // Not given, Wisconsin's carryover starts as the federal one.
  CHECK(w.gifts_carryover_in == Money::dollars(5000));
  // 50% of AGI, not 60%, and no floor: more carries over than federally.
  CHECK(w.gifts_limit == multiply(agi, Decimal::parse("0.50")));
  CHECK(w.gifts_allowed == w.gifts_limit);
  const Money wi_from_2026 = Money::dollars(200000) - w.gifts_limit;
  REQUIRE(r.years[0].wi_charitable_carryover_next.size() == 2);
  CHECK(r.years[0].wi_charitable_carryover_next[0].year == 2022);
  CHECK(r.years[0].wi_charitable_carryover_next[1].year == 2026);
  CHECK(r.years[0].wi_charitable_carryover_next[1].amount == wi_from_2026);
  CHECK(r.years[0].charitable_carryover_next[1].amount != wi_from_2026);
  CHECK(has_note(r.years[0], "Wisconsin gifts carried over: 0.00 of 5000.00 used, " +
                                 (wi_from_2026 + Money::dollars(5000)).to_string() + " to next year (" +
                                 wi_from_2026.to_string() + " over 50% of AGI this year)"));
  // 2027 starts from Wisconsin's own.
  REQUIRE(r.years[1].state);
  CHECK(r.years[1].state->gifts_carryover_in == wi_from_2026 + Money::dollars(5000));
  CHECK(r.years[1].state->gifts_carryover_used == multiply(r.years[1].federal.agi, Decimal::parse("0.50")));

  // Given (here: none), it is used instead.
  doc["deductions"]["wi_charitable_carryover"] = nlohmann::json::object();
  r = run(doc);
  CHECK(r.years[0].state->gifts_carryover_in == Money{});
  REQUIRE(r.years[0].wi_charitable_carryover_next.size() == 1);
  CHECK(r.years[0].wi_charitable_carryover_next[0].year == 2026);

  // Checked as the federal one is; and it needs a state.
  doc["deductions"]["wi_charitable_carryover"] = {{"2020", "1"}};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("deductions.wi_charitable_carryover: 2020"));
  doc["deductions"]["wi_charitable_carryover"] = {{"2025", "1"}};
  doc.erase("state");
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("wi_charitable_carryover needs state us-wi"));
}

TEST_CASE("plan: Wisconsin's own mortgage interest", "[plan][wisconsin][mortgage]") {
  auto doc = single_doc();
  doc["state"] = "us-wi";
  doc["deductions"] = nlohmann::json::parse(R"({
    "mortgage_interest": "6000", "wi_mortgage_interest": "8000", "growth": "0.03"})");
  auto r = run(doc);
  REQUIRE(r.years[0].state);
  REQUIRE(r.years[0].federal.schedule_a);
  CHECK(r.years[0].federal.schedule_a->interest == Money::dollars(6000));
  CHECK(r.years[0].state->itemized_interest == Money::dollars(8000));
  CHECK(r.years[1].federal.schedule_a->interest == Money::dollars(6180));  // grown alike
  CHECK(r.years[1].state->itemized_interest == Money::dollars(8240));
  // By year too.
  doc["deductions"]["wi_mortgage_interest"] = {{"2026", "9000"}};
  r = run(doc);
  CHECK(r.years[0].state->itemized_interest == Money::dollars(9000));
  CHECK(r.years[1].state->itemized_interest == Money{});
  // Not given: the federal amount.
  doc["deductions"].erase("wi_mortgage_interest");
  CHECK(run(doc).years[0].state->itemized_interest == Money::dollars(6000));
  // It needs a state.
  doc["deductions"]["wi_mortgage_interest"] = "8000";
  doc.erase("state");
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("wi_mortgage_interest needs state us-wi"));
}

TEST_CASE("plan: Wisconsin's IRC 68 limitation is noted", "[plan][wisconsin][limitation]") {
  auto doc = single_doc();
  doc["state"] = "us-wi";
  doc["recurring_income"]["pensions_annuities"] = "500000";
  doc["deductions"] = nlohmann::json::parse(R"({"mortgage_interest": "40000", "charitable_gifts": "40000"})");
  const auto r = run(doc);
  REQUIRE(r.years[0].state);
  const auto& w = *r.years[0].state;
  REQUIRE(w.itemized_limitation > Money{});
  CHECK(w.itemized_limitation_threshold == Money::dollars(340600));
  CHECK(has_note(r.years[0], "Wisconsin IRC 68 limitation: AGI over the 340600.00 applicable amount takes " +
                                 w.itemized_limitation.to_string() + " off the limited deductions; Schedule 1's "
                                 "interest and gifts keep " + w.itemized_limitation_share->to_string() + " (" +
                                 w.itemized_limited_away.to_string() + " less)"));
  // 2027 grows the amount by the chained CPI-U assumption.
  REQUIRE(r.years[1].state);
  CHECK(r.years[1].state->itemized_limitation_threshold >= Money::dollars(340600));

  // Under the applicable amount, no note.
  doc["recurring_income"]["pensions_annuities"] = "50000";
  CHECK_FALSE(has_note(run(doc).years[0], "IRC 68"));
}

TEST_CASE("plan: after a death the survivor keeps half of Wisconsin's gifts carried over", "[plan][wisconsin][carryover][survivor]") {
  auto doc = couple_doc();  // Ash dies in 2026
  doc["state"] = "us-wi";
  doc["end_year"] = 2027;
  doc["deductions"] = {{"wi_charitable_carryover", {{"2025", "1000000"}}}};
  const auto r = run(doc);
  REQUIRE(r.years[0].state);
  const auto& w = *r.years[0].state;
  CHECK(w.gifts_carryover_used == multiply(r.years[0].federal.agi, Decimal::parse("0.50")));
  const Money left = Money::dollars(1000000) - w.gifts_carryover_used;
  REQUIRE(r.years[0].wi_charitable_carryover_next.size() == 1);
  CHECK(r.years[0].wi_charitable_carryover_next[0].amount == multiply(left, Decimal::parse("0.5")));
  CHECK(has_note(r.years[0], "the survivor keeps half the Wisconsin gifts carried over"));
  CHECK(r.years[0].charitable_carryover_next.empty());  // no federal carryover was given
  CHECK(r.years[1].state->gifts_carryover_in == multiply(left, Decimal::parse("0.5")));
}

TEST_CASE("plan: the Wisconsin tax is deducted as state income tax", "[plan][schedule_a][wisconsin]") {
  auto doc = single_doc();
  doc["recurring_income"]["pensions_annuities"] = "60000";
  doc["state"] = "us-wi";
  doc["deductions"] = {{"property_tax", "6000"}, {"mortgage_interest", "15000"}};
  const auto r = run(doc);
  for (const auto& y : r.years) {
    REQUIRE(y.state);
    REQUIRE(y.federal.schedule_a);
    CHECK(y.household.expenses.state_income_tax == y.state->tax);
    CHECK(y.federal.schedule_a->taxes == y.household.expenses.property_tax + y.state->tax);
  }
  CHECK(r.years[0].state->tax > Money{});
  // The same expenses feed Wisconsin's itemized deduction credit.
  CHECK(r.years[0].household.expenses.mortgage_interest == Money::dollars(15000));
}

TEST_CASE("plan: Marketplace premiums after the credit are medical expenses", "[plan][schedule_a][aca]") {
  const PlanResult r = run(marketplace_doc());
  for (const auto& y : r.years) {
    REQUIRE(y.premium_tax_credit);
    CHECK(y.medical_premiums == y.health_premiums);  // under 65: no Medicare
    CHECK(y.household.expenses.medical_expenses == y.health_premiums);
  }
  auto doc = marketplace_doc();
  doc["deductions"] = {{"medical_expenses", "1000"}};
  const PlanResult with = run(doc);
  const auto& y = with.years[0];
  CHECK(y.household.expenses.medical_expenses == Money::dollars(1000) + y.health_premiums);
}

TEST_CASE("plan: premiums are subtracted in Wisconsin as medical care insurance", "[plan][wisconsin][insurance]") {
  auto doc = single_doc();
  doc["recurring_income"]["pensions_annuities"] = "60000";
  doc["state"] = "us-wi";
  doc["deductions"] = {{"medical_expenses", "1000"}, {"medical_insurance_premiums", "3000"}, {"growth", "0.10"}};
  const auto r = run(doc);
  const auto& y = r.years[0];
  REQUIRE(y.state);
  // Insurance: the premiums entered and the Part B premiums the plan adds.
  CHECK(y.household.expenses.medical_insurance == Money::dollars(3000) + y.medical_premiums);
  CHECK(y.household.expenses.medical_expenses == Money::dollars(4000) + y.medical_premiums);
  CHECK(y.state->subtraction_medical_care_insurance == y.household.expenses.medical_insurance);
  CHECK(r.years[1].household.expenses.medical_insurance == Money::dollars(3300) + r.years[1].medical_premiums);
  CHECK(has_note(y, "Wisconsin medical care insurance subtraction " +
                        y.state->subtraction_medical_care_insurance.to_string()));
  // It lowers the Wisconsin tax.
  doc["deductions"].erase("medical_insurance_premiums");
  const auto less = run(doc);
  CHECK(less.years[0].state->subtraction_medical_care_insurance == less.years[0].medical_premiums);
  CHECK(less.years[0].state->tax > y.state->tax);
  // Checked like the other amounts.
  doc["deductions"]["medical_insurance_premiums"] = "-1";
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("deductions.medical_insurance_premiums"));
}

TEST_CASE("plan: a homestead credit with Roth withdrawals counted as household income", "[plan][wisconsin][homestead]") {
  // 71, single, Social Security 15,000, a Roth account and nothing else;
  // spending 20,000; property tax 2,000. No income tax. Roth pays the
  // 5,000 shortfall less the homestead credit, and that Roth withdrawal is
  // household income: with none counted the credit would be 676 (Roth
  // 4,324); with 4,324, household income 19,324 gives 380 (Roth 4,620);
  // with 4,620, 19,620 gives 356 (Roth 4,644), the same Table A step
  // (19,560-19,675: 1,015; 1,460 - 1,015 = 445; Table B 440-450: 356).
  const auto doc = nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2026, "filing_status": "single", "state": "us-wi",
    "people": [{"name": "Kim", "birth_date": "1955-06-01", "roth_balance": "100000",
                "social_security_annual": "15000", "social_security_start_year": 2020}],
    "magi_history": {"2024": {"magi": "20000", "filing_status": "single"},
                     "2025": {"magi": "20000", "filing_status": "single"}},
    "spending": "20000", "investment_return": "0.04", "ss_cola": "0.02",
    "deductions": {"property_tax": "2000"}})");
  const auto r = run(doc);
  const auto& y = r.years[0];
  REQUIRE(y.state);
  CHECK(y.people[0].roth_withdrawal == Money::dollars(4644));
  CHECK(y.household.income.roth_distributions == Money::dollars(4644));
  CHECK(y.state->homestead_household_income == Money::dollars(19644));
  CHECK(y.state->homestead_credit == Money::dollars(356));
  CHECK(y.state->tax == Money::dollars(-356));
  CHECK(r.total_state == Money::dollars(-356));
  CHECK(has_note(y, "Wisconsin homestead credit 356.00 (refundable; household income 19644.00"));
}

TEST_CASE("plan: deductions are checked, and older files still load", "[plan][schedule_a]") {
  auto doc = single_doc();
  doc["deductions"] = {{"property_tax", "-1"}};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("deductions.property_tax"));
  doc["deductions"] = {{"charitable_gifts", {{"2027", "-5"}}}};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("deductions.charitable_gifts"));
  doc["deductions"] = {{"growth", "-1"}};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("deductions.growth"));
  doc["deductions"] = {{"state_income_tax", "100"}};  // figured, not entered
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("unknown field \"state_income_tax\""));
  // Growth defaults to spending_growth.
  doc["deductions"] = {{"property_tax", "3000"}};
  doc["spending"] = "0";
  doc["spending_growth"] = "0.05";
  CHECK(run(doc).years[1].household.expenses.property_tax == Money::dollars(3150));
  // An older file's amounts in wisconsin_credits are deductions; given in
  // both places, they are refused.
  doc["state"] = "us-wi";
  doc["wisconsin_credits"] = {{"property_tax", "3000"}};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("wisconsin_credits.property_tax: now in deductions"));
  doc["wisconsin_credits"] = {{"rent", "9000"}, {"rent_includes_heat", false}};
  const auto both = run(doc);  // rent alongside deductions is fine
  CHECK(both.years[0].household.wi_credit_inputs.rent_heat_not_included == Money::dollars(9000));
  CHECK(both.years[0].household.expenses.property_tax == Money::dollars(3000));
  doc.erase("deductions");
  doc["wisconsin_credits"] = {{"charitable_gifts", "2500"}};
  const Plan legacy = plan_from_json(doc);
  REQUIRE(legacy.deductions);
  CHECK(legacy.deductions->charitable_gifts.start == Money::dollars(2500));
}

TEST_CASE("plan: year-by-year recurring_income maps alongside scalars", "[plan][recurring]") {
  auto doc = single_doc();
  doc["end_year"] = 2028;
  doc["recurring_income"] = {
      {"wages", {{"2026", "90000"}, {"2027", "45000"}}},
      {"pensions_annuities", {{"2027", "12000"}, {"2028", "12000"}}},
      {"taxable_interest", "2000"},
      {"us_government_interest", {{"2026", "500"}, {"2028", "1000"}}},
      {"ordinary_dividends", {{"2026", "4000"}, {"2027", "3000"}}},
      {"qualified_dividends", {{"2026", "3000"}, {"2027", "2000"}}},
      {"long_term_capital_gains", {{"2028", "5000"}}},
      {"adjustments", {{"2026", "3000"}}},
  };
  doc["spending"] = "50000";
  doc["cash_balance"] = "10000";
  doc["cash_return"] = "0";
  const auto r = run(doc);
  REQUIRE(r.years.size() == 3);

  // 2026: wages 90k, pension 0, interest 2k (500 US gov), divs 4k (3k qual), adjustments 3k
  CHECK(r.years[0].household.income.wages == Money::dollars(90000));
  CHECK(r.years[0].household.income.pensions_annuities == Money{});
  CHECK(r.years[0].household.income.taxable_interest == Money::dollars(2000));
  CHECK(r.years[0].household.income.us_government_interest == Money::dollars(500));
  CHECK(r.years[0].household.income.ordinary_dividends == Money::dollars(4000));
  CHECK(r.years[0].household.income.qualified_dividends == Money::dollars(3000));
  CHECK(r.years[0].household.income.long_term_capital_gains == Money{});
  CHECK(r.years[0].household.income.adjustments == Money::dollars(3000));

  // 2027: wages 45k, pension 12k, interest 2k (0 US gov), divs 3k (2k qual), adjustments 0
  CHECK(r.years[1].household.income.wages == Money::dollars(45000));
  CHECK(r.years[1].household.income.pensions_annuities == Money::dollars(12000));
  CHECK(r.years[1].household.income.taxable_interest == Money::dollars(2000));
  CHECK(r.years[1].household.income.us_government_interest == Money{});
  CHECK(r.years[1].household.income.ordinary_dividends == Money::dollars(3000));
  CHECK(r.years[1].household.income.qualified_dividends == Money::dollars(2000));
  CHECK(r.years[1].household.income.adjustments == Money{});

  // 2028: wages 0 (unlisted), pension 12k, interest 2k (1000 US gov), divs 0, LTCG 5k
  CHECK(r.years[2].household.income.wages == Money{});
  CHECK(r.years[2].household.income.pensions_annuities == Money::dollars(12000));
  CHECK(r.years[2].household.income.us_government_interest == Money::dollars(1000));
  CHECK(r.years[2].household.income.ordinary_dividends == Money{});
  CHECK(r.years[2].household.income.long_term_capital_gains == Money::dollars(5000));

  // Validation errors on by-year recurring_income maps
  auto bad = single_doc();
  bad["recurring_income"] = {{"wages", {{"2026", "-100"}}}};
  CHECK_THROWS_WITH(plan_from_json(bad), ContainsSubstring("recurring_income.wages"));

  bad = single_doc();
  bad["recurring_income"] = {{"taxable_interest", {{"2026", "500"}}}, {"us_government_interest", {{"2026", "600"}}}};
  CHECK_THROWS_WITH(plan_from_json(bad), ContainsSubstring("us_government_interest exceeds taxable_interest"));

  bad = single_doc();
  bad["recurring_income"] = {{"ordinary_dividends", {{"2026", "1000"}}}, {"qualified_dividends", {{"2026", "1500"}}}};
  CHECK_THROWS_WITH(plan_from_json(bad), ContainsSubstring("qualified_dividends exceeds ordinary_dividends"));
}

TEST_CASE("plan: single-person working to retired transition with 401(k) contributions", "[plan][retirement]") {
  // Retires 2027-06-30 (6 working months in 2027), starts with $100k trad / $20k Roth, 10% return.
  // Scalar annual wages $120k, pre-tax trad 401(k) $24k, Roth 401(k) $6k, employer match $6k.
  const auto doc = nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2028, "filing_status": "single",
    "people": [{
      "name": "Morgan", "birth_date": "1964-03-15",
      "traditional_balance": "100000", "roth_balance": "20000",
      "retirement_date": "2027-06-30",
      "wages": "120000",
      "traditional_contribution": "24000",
      "roth_contribution": "6000",
      "employer_match": "6000"
    }],
    "spending": "40000", "cash_balance": "10000", "cash_return": "0",
    "investment_return": "0.10", "ss_cola": "0.02"
  })");
  const auto r = run(doc);
  REQUIRE(r.years.size() == 3);

  // 2026 (full working year):
  // Gross wages 120k, trad contrib 24k -> taxable wages 96k (Form 1040 line 1a).
  // Roth contrib 6k stays in taxable wages; employer match 6k is not taxable.
  // Take-home cash_in = 120k - 24k - 6k = 90k.
  const auto& y26 = r.years[0];
  CHECK(y26.people[0].wages == Money::dollars(120000));
  CHECK(y26.people[0].traditional_contribution == Money::dollars(24000));
  CHECK(y26.people[0].roth_contribution == Money::dollars(6000));
  CHECK(y26.people[0].employer_match == Money::dollars(6000));
  CHECK(y26.household.income.wages == Money::dollars(96000));
  // Balances: start grows 10%, then contributions added at year end.
  // Traditional: 100k * 1.10 + 24k + 6k = 140k.
  // Roth: 20k * 1.10 + 6k = 28k.
  CHECK(y26.people[0].traditional_end == Money::dollars(140000));
  CHECK(y26.people[0].roth_end == Money::dollars(28000));
  // Cash: 10k start + 90k take-home - 40k spending - federal tax.
  CHECK(y26.cash_end == Money::dollars(10000) + Money::dollars(90000) - Money::dollars(40000) - y26.total_tax);
  CHECK_FALSE(has_note(y26, "retires"));

  // 2027 (retires 2027-06-30 -> 6 working months, prorated 6/12):
  const auto& y27 = r.years[1];
  CHECK(y27.people[0].wages == Money::dollars(60000));
  CHECK(y27.people[0].traditional_contribution == Money::dollars(12000));
  CHECK(y27.people[0].roth_contribution == Money::dollars(3000));
  CHECK(y27.people[0].employer_match == Money::dollars(3000));
  CHECK(y27.household.income.wages == Money::dollars(48000));
  // Traditional: 140k * 1.10 + 12k + 3k = 169k.
  // Roth: 28k * 1.10 + 3k = 33.8k.
  CHECK(y27.people[0].traditional_end == Money::dollars(169000));
  CHECK(y27.people[0].roth_end == Money::dollars(33800));
  CHECK(has_note(y27, "Morgan retires 2027-06-30"));

  // 2028 (fully retired -> 0 wages and 0 contributions):
  const auto& y28 = r.years[2];
  CHECK(y28.people[0].wages == Money{});
  CHECK(y28.people[0].traditional_contribution == Money{});
  CHECK(y28.people[0].roth_contribution == Money{});
  CHECK(y28.people[0].employer_match == Money{});
  CHECK(y28.household.income.wages == Money{});

  // Retiring on the 1st of a month means retired before that month starts:
  // 2027-07-01 gives 6 working months (same as 2027-06-30); 2027-01-01 gives 0.
  auto doc_first = doc;
  doc_first["people"][0]["retirement_date"] = "2027-07-01";
  CHECK(run(doc_first).years[1].people[0].wages == Money::dollars(60000));
  doc_first["people"][0]["retirement_date"] = "2027-01-01";
  CHECK(run(doc_first).years[1].people[0].wages == Money{});

  // Explicit by-year amounts are not double-prorated in the retirement year (supports front-loading),
  // but still drop to 0 in fully retired years.
  auto doc_front = doc;
  doc_front["people"][0]["wages"] = {{"2026", "120000"}, {"2027", "70000"}, {"2028", "50000"}};
  doc_front["people"][0]["traditional_contribution"] = {{"2026", "23500"}, {"2027", "23500"}};
  doc_front["people"][0].erase("roth_contribution");
  doc_front["people"][0].erase("employer_match");
  const auto r_front = run(doc_front);
  CHECK(r_front.years[1].people[0].wages == Money::dollars(70000));
  CHECK(r_front.years[1].people[0].traditional_contribution == Money::dollars(23500));
  CHECK(r_front.years[1].household.income.wages == Money::dollars(46500));
  CHECK(r_front.years[2].people[0].wages == Money{});
}

TEST_CASE("plan: staggered spouse retirements and death_date interaction in a single MFJ plan", "[plan][retirement]") {
  // Primary (Alex) retires 2027-06-30; Spouse (Sam) retires 2029-01-01 (works all of 2026-2028).
  const auto doc = nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2029, "filing_status": "mfj",
    "people": [
      {"name": "Alex", "birth_date": "1963-04-01", "traditional_balance": "200000",
       "retirement_date": "2027-06-30", "wages": "100000", "traditional_contribution": "20000"},
      {"name": "Sam", "birth_date": "1965-08-01", "traditional_balance": "150000",
       "retirement_date": "2029-01-01", "wages": "80000", "traditional_contribution": "10000",
       "employer_match": "4000"}
    ],
    "investment_return": "0.05", "ss_cola": "0.02"
  })");
  const auto r = run(doc);
  REQUIRE(r.years.size() == 4);

  // 2026: both work full year -> taxable wages (100k - 20k) + (80k - 10k) = 150k
  CHECK(r.years[0].household.income.wages == Money::dollars(150000));
  // 2027: Alex works 6 months (50k - 10k = 40k), Sam works full year (70k) -> 110k
  CHECK(r.years[1].people[0].wages == Money::dollars(50000));
  CHECK(r.years[1].people[1].wages == Money::dollars(80000));
  CHECK(r.years[1].household.income.wages == Money::dollars(110000));
  CHECK(has_note(r.years[1], "Alex retires 2027-06-30"));
  // 2028: Alex retired (0), Sam still working full year (70k) -> 70k
  CHECK(r.years[2].people[0].wages == Money{});
  CHECK(r.years[2].people[1].wages == Money::dollars(80000));
  CHECK(r.years[2].household.income.wages == Money::dollars(70000));
  // 2029: both retired -> 0
  CHECK(r.years[3].household.income.wages == Money{});
  CHECK(has_note(r.years[3], "Sam retires 2029-01-01"));

  // Death before retirement_date cuts off wages/contributions at the month of death.
  auto doc_death = doc;
  doc_death["people"][1]["death_date"] = "2027-03-15";
  const auto r_death = run(doc_death);
  // Sam works 3 months in 2027: wages 80k * 3/12 = 20k, trad contrib 10k * 3/12 = 2500, match 4k * 3/12 = 1000.
  CHECK(r_death.years[1].people[1].wages == Money::dollars(20000));
  CHECK(r_death.years[1].people[1].traditional_contribution == Money::dollars(2500));
  CHECK(r_death.years[1].people[1].employer_match == Money::dollars(1000));
  // 2028: Sam is deceased, 0 wages.
  CHECK(r_death.years[2].people[1].wages == Money{});
}

TEST_CASE("plan: per-person retirement and contribution validation errors", "[plan][retirement]") {
  auto doc = single_doc();
  doc["people"][0]["retirement_date"] = "1950-01-01";  // before birth_date 1955-06-01
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("retirement_date: before birth_date"));

  doc = single_doc();
  doc["people"][0]["wages"] = "-100";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("wages"));

  doc = single_doc();
  doc["people"][0]["wages"] = "20000";
  doc["people"][0]["traditional_contribution"] = "15000";
  doc["people"][0]["roth_contribution"] = "10000";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("traditional_contribution + roth_contribution exceeds wages"));

  doc = single_doc();
  doc["people"][0]["employer_match"] = {{"2026", "-1"}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("employer_match"));

  // Social Security earnings test note does not fire if wages stop before claiming SS.
  auto ss_doc = nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2028, "filing_status": "single",
    "people": [{
      "name": "Casey", "birth_date": "1964-06-15", "traditional_balance": "100000",
      "retirement_date": "2026-12-31", "wages": "80000",
      "social_security_pia": "2500", "social_security_claim_age": "64"
    }],
    "investment_return": "0.05", "ss_cola": "0.02"
  })");
  const auto r_ss = run(ss_doc);
  for (const auto& y : r_ss.years) {
    CHECK_FALSE(has_note(y, "earnings test"));
  }
}

namespace {

// A synthetic single person born 1961-06-15 (Medicare eligibility 2026-06),
// plan 2026-2031, with MAGI on record for every lookback year.
nlohmann::json defer_doc() {
  auto doc = nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2031, "filing_status": "single",
    "people": [{"name": "Robin", "birth_date": "1961-06-15", "traditional_balance": "300000",
                "retirement_date": "2029-03-31", "wages": "90000"}],
    "magi_history": {"2024": {"magi": "60000", "filing_status": "single"},
                     "2025": {"magi": "60000", "filing_status": "single"}},
    "investment_return": "0.04", "ss_cola": "0.02"
  })");
  for (int y = 2026; y <= 2031; ++y) {
    doc["magi_history"][std::to_string(y)] = {{"magi", "60000"}, {"filing_status", "single"}};
  }
  return doc;
}

int medicare_months(const PlanResult& r, std::size_t year_index, std::size_t person = 0) {
  return r.years[year_index].people[person].irmaa.months_on_medicare;
}

}  // namespace

TEST_CASE("plan: Medicare deferred until retirement past 65", "[plan][medicare]") {
  auto doc = defer_doc();
  const auto base = run(doc);
  // Without deferral: 7 months in 2026 (June-December), then 12.
  CHECK(medicare_months(base, 0) == 7);
  CHECK(medicare_months(base, 1) == 12);

  doc["people"][0]["defer_medicare_until_retirement"] = true;
  const auto r = run(doc);
  REQUIRE(r.years.size() == 6);
  // Works through 2029-03-31, so Medicare starts 2029-04: 0 months in 2026-2028.
  for (std::size_t i = 0; i < 3; ++i) {
    CHECK(medicare_months(r, i) == 0);
    CHECK_FALSE(r.years[i].people[0].irmaa.on_medicare());
    CHECK(r.years[i].medical_premiums == Money{});
    CHECK(r.years[i].irmaa_surcharge == Money{});
    CHECK_FALSE(r.years[i].irmaa_unknown);
    CHECK(has_note(r.years[i], "Robin: Medicare deferred past 65 (starts 2029-04)"));
  }
  // 2029: April-December = 9 months, prorated Part B premium and IRMAA.
  CHECK(medicare_months(r, 3) == 9);
  REQUIRE(r.years[3].people[0].irmaa.computed());
  CHECK(r.years[3].people[0].irmaa.year().months_on_medicare == 9);
  CHECK(r.years[3].medical_premiums == Money::from_cents(base.years[3].medical_premiums.cents() * 9 / 12));
  CHECK(r.years[3].irmaa_part_d == Money::from_cents(base.years[3].irmaa_part_d.cents() * 9 / 12));
  CHECK(has_note(r.years[3], "Robin: Medicare starts 2029-04 (deferred past 65), 9 months this year"));
  // Afterward: full years, same as without deferral.
  for (std::size_t i = 4; i < 6; ++i) {
    CHECK(medicare_months(r, i) == 12);
    CHECK(r.years[i].medical_premiums == base.years[i].medical_premiums);
    CHECK_FALSE(has_note(r.years[i], "Medicare"));
  }

  // Retiring on the 1st: retired before that month starts, so Medicare starts that month.
  doc["people"][0]["retirement_date"] = "2029-04-01";
  CHECK(medicare_months(run(doc), 3) == 9);
  // Retiring on December 31: Medicare starts the next January.
  doc["people"][0]["retirement_date"] = "2028-12-31";
  const auto r_dec = run(doc);
  CHECK(medicare_months(r_dec, 2) == 0);
  CHECK(medicare_months(r_dec, 3) == 12);
}

TEST_CASE("plan: explicit medicare_start_year and medicare_start_month", "[plan][medicare]") {
  auto doc = defer_doc();
  doc["people"][0]["medicare_start_year"] = 2029;
  // Month defaults to 1: all 12 months of 2029.
  auto r = run(doc);
  CHECK(medicare_months(r, 0) == 0);
  CHECK(medicare_months(r, 2) == 0);
  CHECK(medicare_months(r, 3) == 12);
  CHECK(medicare_months(r, 4) == 12);

  doc["people"][0]["medicare_start_month"] = 10;
  r = run(doc);
  CHECK(medicare_months(r, 2) == 0);
  CHECK(medicare_months(r, 3) == 3);
  CHECK(medicare_months(r, 4) == 12);
  CHECK(has_note(r.years[3], "Robin: Medicare starts 2029-10 (deferred past 65), 3 months this year"));

  // The usual month itself changes nothing.
  doc["people"][0]["medicare_start_year"] = 2026;
  doc["people"][0]["medicare_start_month"] = 6;
  CHECK(medicare_months(run(doc), 0) == 7);
}

TEST_CASE("plan: early retirement with defer_medicare_until_retirement starts Medicare at 65", "[plan][medicare]") {
  auto doc = defer_doc();
  doc["people"][0]["retirement_date"] = "2023-06-30";  // retired at 62
  const auto base = run(doc);
  doc["people"][0]["defer_medicare_until_retirement"] = true;
  const auto r = run(doc);
  for (std::size_t i = 0; i < r.years.size(); ++i) {
    CHECK(medicare_months(r, i) == medicare_months(base, i));
    CHECK(r.years[i].medical_premiums == base.years[i].medical_premiums);
    CHECK_FALSE(has_note(r.years[i], "Medicare"));
  }
}

TEST_CASE("plan: staggered spouses, one deferring Medicare while working past 65", "[plan][medicare]") {
  auto doc = nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2031, "filing_status": "mfj",
    "people": [
      {"name": "Alex", "birth_date": "1961-02-10", "traditional_balance": "300000",
       "retirement_date": "2026-02-01"},
      {"name": "Sam", "birth_date": "1961-09-20", "traditional_balance": "200000",
       "retirement_date": "2029-06-30", "wages": "80000", "defer_medicare_until_retirement": true}
    ],
    "magi_history": {},
    "investment_return": "0.04", "ss_cola": "0.02"
  })");
  for (int y = 2024; y <= 2031; ++y) {
    doc["magi_history"][std::to_string(y)] = {{"magi", "60000"}, {"filing_status", "mfj"}};
  }
  const auto r = run(doc);
  auto alex_only = doc;
  alex_only["people"][1]["medicare_part_d"] = true;
  // Alex: born on no special day, 65 in 2026-02, retired 2026-02-01: usual Medicare.
  // Sam: eligibility 2026-09, deferred to 2029-07.
  for (std::size_t i = 0; i < 3; ++i) {
    CHECK(medicare_months(r, i, 0) > 0);
    CHECK(medicare_months(r, i, 1) == 0);
    CHECK(has_note(r.years[i], "Sam: Medicare deferred past 65 (starts 2029-07)"));
    CHECK_FALSE(has_note(r.years[i], "Alex: Medicare"));
  }
  CHECK(medicare_months(r, 3, 1) == 6);
  CHECK(medicare_months(r, 4, 1) == 12);

  // Compare with Sam never on Medicare in 2027 (deferral) against Alex alone:
  // the household pays one person's premiums and IRMAA.
  auto single = doc;
  single["people"][1].erase("defer_medicare_until_retirement");
  single["people"][1]["medicare_start_year"] = 2032;
  const auto r_alex = run(single);
  CHECK(r.years[1].medical_premiums == r_alex.years[1].medical_premiums);
  CHECK(r.years[1].irmaa_surcharge == r_alex.years[1].irmaa_surcharge);
  auto neither = doc;
  neither["people"][0]["medicare_start_year"] = 2032;
  neither["people"][1].erase("defer_medicare_until_retirement");
  neither["people"][1]["medicare_start_year"] = 2032;
  CHECK(run(neither).years[1].medical_premiums == Money{});
  CHECK(r.years[1].medical_premiums > Money{});
}

TEST_CASE("plan: Medicare deferral and Marketplace coverage, death, and missing MAGI", "[plan][medicare]") {
  auto doc = defer_doc();
  doc["people"][0]["defer_medicare_until_retirement"] = true;
  doc["health_premium_growth"] = "0.05";
  doc["people"][0]["marketplace_benchmark_premium"] = "700";
  const auto r = run(doc);
  // Marketplace coverage still ends the month before usual Medicare (2026-06):
  // deferral for employer coverage does not extend it.
  CHECK(r.years[0].people[0].marketplace_months == 5);
  for (std::size_t i = 1; i < r.years.size(); ++i) CHECK(r.years[i].people[0].marketplace_months == 0);

  // Without Marketplace configured, deferral adds none.
  CHECK(run(defer_doc()).years[1].people[0].marketplace_months == 0);

  // Death before the deferred start: no Medicare months in the year of death.
  auto joint = nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2030, "filing_status": "mfj",
    "people": [
      {"name": "Alex", "birth_date": "1961-06-15", "traditional_balance": "300000",
       "retirement_date": "2029-03-31", "defer_medicare_until_retirement": true,
       "death_date": "2028-05-10"},
      {"name": "Sam", "birth_date": "1962-03-03", "traditional_balance": "200000"}
    ],
    "magi_history": {},
    "investment_return": "0.04", "ss_cola": "0.02"
  })");
  for (int y = 2024; y <= 2030; ++y) {
    joint["magi_history"][std::to_string(y)] = {{"magi", "60000"}, {"filing_status", "mfj"}};
  }
  const auto rd = run(joint);
  CHECK(medicare_months(rd, 2, 0) == 0);
  auto joint_usual = joint;
  joint_usual["people"][0].erase("defer_medicare_until_retirement");
  const auto ru = run(joint_usual);
  CHECK(medicare_months(ru, 2, 0) > 0);
  CHECK(rd.years[2].medical_premiums < ru.years[2].medical_premiums);

  // Deferral asked for, but retired before 65: nothing is deferred, and a
  // death while on Medicare gives no deferral note.
  auto early = joint;
  early["people"][0]["retirement_date"] = "2023-06-30";
  early["people"][0]["death_date"] = "2028-05-10";
  const auto re = run(early);
  auto early_usual = early;
  early_usual["people"][0].erase("defer_medicare_until_retirement");
  const auto reu = run(early_usual);
  CHECK(medicare_months(re, 2, 0) == medicare_months(reu, 2, 0));
  CHECK(medicare_months(re, 2, 0) > 0);
  for (const auto& y : re.years) CHECK_FALSE(has_note(y, "Alex: Medicare"));

  // Deferred with no MAGI on record: not "unknown", since nobody deferred is on Medicare.
  auto nomagi = defer_doc();
  nomagi["people"][0]["defer_medicare_until_retirement"] = true;
  nomagi["magi_history"] = nlohmann::json::object();
  const auto rn = run(nomagi);
  CHECK_FALSE(rn.years[1].irmaa_unknown);
}

TEST_CASE("plan: Medicare deferral validation errors", "[plan][medicare]") {
  auto doc = defer_doc();
  doc["people"][0].erase("retirement_date");
  doc["people"][0]["defer_medicare_until_retirement"] = true;
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("defer_medicare_until_retirement: needs retirement_date"));

  doc = defer_doc();
  doc["people"][0]["medicare_start_month"] = 3;
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("medicare_start_month: needs medicare_start_year"));

  for (int m : {0, 13}) {
    doc = defer_doc();
    doc["people"][0]["medicare_start_year"] = 2029;
    doc["people"][0]["medicare_start_month"] = m;
    CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("medicare_start_month: 1 to 12"));
  }

  doc = defer_doc();
  doc["people"][0]["medicare_start_year"] = 2029;
  doc["people"][0]["defer_medicare_until_retirement"] = true;
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("not both"));

  doc = defer_doc();
  doc["people"][0]["medicare_start_year"] = 2026;
  doc["people"][0]["medicare_start_month"] = 5;  // usual start is 2026-06
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("before Medicare eligibility at 65 (2026-06)"));
  doc["people"][0]["medicare_start_year"] = 2025;
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("before Medicare eligibility"));

  doc = defer_doc();
  doc["people"][0]["defer_medicare_until_retirement"] = "yes";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("defer_medicare_until_retirement: true or false"));

  doc = defer_doc();
  doc["people"][0]["medicare_start_year"] = "2029";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("medicare_start_year: a whole number"));
}

TEST_CASE("plan: Form SSA-44 uses the current year's MAGI after work stops", "[plan][ssa44]") {
  auto doc = single_doc();
  doc["end_year"] = 2029;
  doc["magi_history"] = {{"2024", {{"magi", "190000"}, {"filing_status", "single"}}},
                         {"2025", {{"magi", "190000"}, {"filing_status", "single"}}}};
  const auto base = run(doc);
  const auto& b26 = base.years[0];
  REQUIRE(b26.people[0].irmaa.computed());
  CHECK(b26.people[0].irmaa.year().tier > 0);
  CHECK(b26.irmaa_surcharge > Money{});
  CHECK_FALSE(b26.ssa44_override);
  CHECK(b26.federal.irmaa_magi < Money::dollars(109000));

  doc["ssa44_override_years"] = {2026};
  const auto r = run(doc);
  const auto& y26 = r.years[0];
  CHECK(y26.ssa44_override);
  REQUIRE(y26.people[0].irmaa.computed());
  CHECK(y26.people[0].irmaa.year().lookback_tax_year == 2026);
  CHECK(y26.people[0].irmaa.year().tier == 0);
  CHECK(y26.irmaa_surcharge == Money{});
  CHECK(has_note(y26, "Form SSA-44: IRMAA uses this year's MAGI"));
  CHECK(has_note(y26, "instead of the MAGI from 2024"));
  // Other years keep the lookback.
  CHECK_FALSE(r.years[1].ssa44_override);
  CHECK(r.years[1].people[0].irmaa.year().lookback_tax_year == 2025);
  CHECK(r.years[1].irmaa_surcharge == base.years[1].irmaa_surcharge);
  // 2028 is set by 2026's MAGI as usual.
  CHECK(r.years[2].people[0].irmaa.year().lookback_tax_year == 2026);
  CHECK(r.total_irmaa < base.total_irmaa);
}

TEST_CASE("plan: each try at an SSA-44 year starts from the year's Wisconsin gift carryover",
          "[plan][ssa44][wisconsin][carryover]") {
  auto doc = single_doc();
  doc["end_year"] = 2027;
  doc["state"] = "us-wi";
  // The year's own MAGI is high, so the first try (no surcharge) is not
  // consistent and the year is figured again.
  doc["recurring_income"]["pensions_annuities"] = "300000";
  doc["deductions"] = nlohmann::json::parse(R"({"charitable_carryover": {"2022": "5000"}})");
  doc["ssa44_override_years"] = {2026};
  const auto r = run(doc);
  const auto& y = r.years[0];
  REQUIRE(y.ssa44_override);
  CHECK(y.irmaa_surcharge > Money{});  // from the second try
  REQUIRE(y.state);
  CHECK(y.state->gifts_carryover_in == Money::dollars(5000));
  CHECK(y.state->gifts_carryover_used == Money::dollars(5000));
  REQUIRE(y.federal.schedule_a);
  CHECK(y.federal.schedule_a->gifts_carryover_in == Money::dollars(5000));
  CHECK(y.wi_charitable_carryover_next.empty());
}

TEST_CASE("plan: Form SSA-44 for the survivor after a death", "[plan][ssa44][survivor]") {
  auto doc = couple_doc();  // Ash dies April 2026
  // A pension only in 2026 makes that joint year's MAGI high, so 2028's lookback is high.
  doc["recurring_income"] = {{"pensions_annuities", {{"2026", "300000"}}}};
  const auto base = run(doc);
  CHECK(base.years[2].irmaa_surcharge > Money{});
  doc["ssa44_override_years"] = {2027, 2028};
  const auto r = run(doc);
  for (std::size_t i : {std::size_t{1}, std::size_t{2}}) {
    const auto& y = r.years[i];
    CHECK(y.filing.status == FilingStatus::Single);
    CHECK(y.ssa44_override);
    REQUIRE(y.people[1].irmaa.computed());
    CHECK(y.people[1].irmaa.year().lookback_tax_year == y.year);
    CHECK(y.people[1].irmaa.year().tier <= base.years[i].people[1].irmaa.year().tier);
    CHECK(y.irmaa_surcharge <= base.years[i].irmaa_surcharge);
  }
  CHECK(r.years[2].irmaa_surcharge < base.years[2].irmaa_surcharge);
  CHECK(r.years[2].irmaa_surcharge == Money{});
  CHECK(has_note(r.years[2], "instead of the MAGI from 2026, tier 0"));
  CHECK_FALSE(r.years[3].ssa44_override);
  // 2029 and 2030 follow 2027 and 2028 MAGI as usual.
  CHECK(r.years[3].people[1].irmaa.year().lookback_tax_year == 2027);
}

TEST_CASE("plan: SSA-44 years, conversions, the IRMAA ceiling and spending", "[plan][ssa44]") {
  auto doc = single_doc();
  doc["end_year"] = 2028;
  doc["conversions"] = {{"strategy", "fill_bracket"}, {"fill_rate", "0.22"}, {"max_irmaa_tier", 0}};
  const auto base = run(doc);
  REQUIRE(base.years[0].irmaa_cap_premium_year);
  CHECK(*base.years[0].irmaa_cap_premium_year == 2028);

  // 2026 is an SSA-44 year: its ceiling protects 2026 itself.
  doc["ssa44_override_years"] = {2026};
  auto r = run(doc);
  REQUIRE(r.years[0].irmaa_cap_premium_year);
  CHECK(*r.years[0].irmaa_cap_premium_year == 2026);
  CHECK(r.years[0].federal.irmaa_magi <= *r.years[0].irmaa_magi_cap);

  // 2028 is an SSA-44 year: 2026's MAGI does not set 2028's IRMAA, so no IRMAA ceiling in 2026.
  doc["ssa44_override_years"] = {2028};
  r = run(doc);
  CHECK_FALSE(r.years[0].irmaa_magi_cap);
  CHECK(r.years[0].conversion_stopped_by == "bracket");
  CHECK(r.years[0].people[0].conversion > base.years[0].people[0].conversion);
  const auto& y28 = r.years[2];
  CHECK(y28.ssa44_override);
  REQUIRE(y28.people[0].irmaa.computed());
  CHECK(y28.people[0].irmaa.year().lookback_tax_year == 2028);

  // Two consecutive SSA-44 years, with spending.
  doc["ssa44_override_years"] = {2027, 2028};
  doc["spending"] = "60000";
  doc["cash_balance"] = "10000";
  r = run(doc);
  CHECK(r.years[1].ssa44_override);
  CHECK(r.years[2].ssa44_override);
  for (std::size_t i : {std::size_t{1}, std::size_t{2}}) {
    const auto& y = r.years[i];
    REQUIRE(y.people[0].irmaa.computed());
    CHECK(y.people[0].irmaa.year().lookback_tax_year == y.year);
    CHECK_FALSE(y.irmaa_unknown);
  }
  CHECK(r.total_unfunded == Money{});
}

TEST_CASE("plan: ssa44_override_years is checked; omitted means unchanged", "[plan][ssa44]") {
  auto doc = single_doc();
  doc["ssa44_override_years"] = "2026";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("expected an array"));
  doc["ssa44_override_years"] = {"2026"};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("years are integers"));
  doc["ssa44_override_years"] = {2026.5};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("years are integers"));
  doc["ssa44_override_years"] = {2026, 2026};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("listed twice"));
  doc["ssa44_override_years"] = {2025};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("is not a plan year"));
  doc["ssa44_override_years"] = {2028};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("is not a plan year"));

  doc["ssa44_override_years"] = nlohmann::json::array();
  const auto empty = run(doc);
  doc.erase("ssa44_override_years");
  const auto omitted = run(doc);
  CHECK(empty.total == omitted.total);
  CHECK(empty.total_irmaa == omitted.total_irmaa);
  for (const auto& y : omitted.years) CHECK_FALSE(y.ssa44_override);
}

TEST_CASE("plan: SSA-44 IRMAA follows the withdrawals that fund spending and the surcharge", "[plan][ssa44][spending]") {
  auto doc = single_doc();
  doc["end_year"] = 2026;
  doc["people"][0]["traditional_balance"] = "900000";
  doc["investment_return"] = "0";
  doc["spending"] = "95000";
  doc["cash_balance"] = "0";
  doc["ssa44_override_years"] = {2026};
  auto r = run(doc);
  REQUIRE(r.years[0].people[0].irmaa.computed());
  CHECK(r.years[0].people[0].irmaa.year().lookback_tax_year == 2026);
  CHECK(r.years[0].people[0].irmaa.year().tier == 0);
  CHECK(r.years[0].irmaa_surcharge == Money{});

  // More spending: the withdrawals that fund it, and the surcharge, lift MAGI into tier 1.
  doc["spending"] = "100000";
  r = run(doc);
  const auto& y = r.years[0];
  REQUIRE(y.people[0].irmaa.computed());
  CHECK(y.federal.irmaa_magi > Money::dollars(109000));
  CHECK(y.people[0].irmaa.year().tier == 1);
  CHECK(y.irmaa_surcharge > Money{});
  CHECK(y.unfunded == Money{});
  CHECK(has_note(y, "tier 1"));
}

TEST_CASE("plan: Form SSA-44 in a year with Medicare deferred past 65", "[plan][ssa44][medicare]") {
  // Synthetic couple, mfj. Alex (65 in 2026-02) is on Medicare as usual.
  // Sam (65 in 2026-09) works until 2029-06-30 and defers Medicare to 2029-07.
  // High MAGI on record for 2024-2025, so the lookback gives a surcharge.
  auto doc = nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2031, "filing_status": "mfj",
    "people": [
      {"name": "Alex", "birth_date": "1961-02-10", "traditional_balance": "300000",
       "retirement_date": "2026-02-01"},
      {"name": "Sam", "birth_date": "1961-09-20", "traditional_balance": "200000",
       "retirement_date": "2029-06-30", "wages": "240000", "defer_medicare_until_retirement": true}
    ],
    "magi_history": {"2024": {"magi": "300000", "filing_status": "mfj"},
                     "2025": {"magi": "300000", "filing_status": "mfj"}},
    "investment_return": "0.04", "ss_cola": "0.02",
    "conversions": {"strategy": "fixed", "amounts": {"2029": "150000"}}
  })");
  const auto deferred = run(doc);
  doc["ssa44_override_years"] = {2027, 2029};
  const auto r = run(doc);

  // Sam not on Medicare at all (start pushed past the plan): Alex alone.
  auto alex_only = doc;
  alex_only["people"][1].erase("defer_medicare_until_retirement");
  alex_only["people"][1]["medicare_start_year"] = 2032;
  const auto ra = run(alex_only);
  // Sam on Medicare from the usual month.
  auto both = doc;
  both["people"][1].erase("defer_medicare_until_retirement");
  const auto rb = run(both);

  // 2027: SSA-44 year, Sam deferred all year. Only Alex pays IRMAA, from 2027's own MAGI.
  const auto& y27 = r.years[1];
  CHECK(y27.ssa44_override);
  CHECK(medicare_months(r, 1, 1) == 0);
  CHECK_FALSE(y27.people[1].irmaa.on_medicare());
  CHECK_FALSE(y27.irmaa_unknown);
  REQUIRE(y27.people[0].irmaa.computed());
  CHECK(y27.people[0].irmaa.year().lookback_tax_year == 2027);
  CHECK(y27.people[0].irmaa.year().tier > 0);
  CHECK(y27.irmaa_surcharge > Money{});
  CHECK(y27.irmaa_surcharge == ra.years[1].irmaa_surcharge);
  CHECK(y27.medical_premiums == ra.years[1].medical_premiums);
  CHECK(y27.irmaa_surcharge < deferred.years[1].irmaa_surcharge);
  CHECK(has_note(y27, "Sam: Medicare deferred past 65 (starts 2029-07)"));
  CHECK(has_note(y27, "Form SSA-44: IRMAA uses this year's MAGI"));

  // 2029: SSA-44 year, Sam's Medicare starts 2029-07: 6 months, prorated.
  const auto& y29 = r.years[3];
  CHECK(y29.ssa44_override);
  CHECK(medicare_months(r, 3, 1) == 6);
  REQUIRE(y29.people[1].irmaa.computed());
  CHECK(y29.people[1].irmaa.year().lookback_tax_year == 2029);
  CHECK(y29.people[1].irmaa.year().tier > 0);
  CHECK(medicare_months(rb, 3, 1) == 12);
  CHECK(y29.irmaa_surcharge > ra.years[3].irmaa_surcharge);
  CHECK(y29.irmaa_surcharge < rb.years[3].irmaa_surcharge);
  const Money sam_half = Money::from_cents((rb.years[3].irmaa_surcharge.cents() - ra.years[3].irmaa_surcharge.cents()) / 2);
  CHECK(y29.irmaa_surcharge == ra.years[3].irmaa_surcharge + sam_half);
  CHECK(has_note(y29, "Sam: Medicare starts 2029-07 (deferred past 65), 6 months this year"));

  // With spending, the withdrawals that fund the surcharge feed back into
  // the SSA-44 MAGI, so the year is figured again until they agree. Sam's
  // deferred months must count in that check too: the settled surcharge is
  // still Alex's alone in 2027 and Alex's plus Sam's 6 months in 2029.
  auto spend = doc;
  spend["spending"] = "150000";
  spend["cash_balance"] = "20000";
  const auto rs = run(spend);
  auto spend_alex = alex_only;
  spend_alex["spending"] = "150000";
  spend_alex["cash_balance"] = "20000";
  const auto rsa = run(spend_alex);
  auto spend_both = both;
  spend_both["spending"] = "150000";
  spend_both["cash_balance"] = "20000";
  const auto rsb = run(spend_both);
  CHECK(rs.years[1].ssa44_override);
  CHECK(medicare_months(rs, 1, 1) == 0);
  CHECK(rs.years[1].irmaa_surcharge > Money{});
  CHECK(rs.years[1].irmaa_surcharge == rsa.years[1].irmaa_surcharge);
  CHECK(rs.years[3].ssa44_override);
  CHECK(medicare_months(rs, 3, 1) == 6);
  CHECK(rs.years[3].irmaa_surcharge > rsa.years[3].irmaa_surcharge);
  CHECK(rs.years[3].irmaa_surcharge < rsb.years[3].irmaa_surcharge);
  for (const auto& y : rs.years) CHECK_FALSE(y.irmaa_unknown);

  // Years without SSA-44 keep the lookback and the deferral.
  CHECK_FALSE(r.years[2].ssa44_override);
  CHECK(medicare_months(r, 2, 1) == 0);
  CHECK(r.years[2].irmaa_surcharge == deferred.years[2].irmaa_surcharge);
}

TEST_CASE("multi-bucket: single cash_buckets and brokerage_buckets match legacy bit-for-bit", "[plan][buckets]") {
  const nlohmann::json base_doc = nlohmann::json::parse(R"({
    "start_year": 2026,
    "end_year": 2028,
    "filing_status": "mfj",
    "state": "us-wi",
    "people": [
      {"name": "Alex", "birth_date": "1959-06-15", "traditional_balance": "400000", "roth_balance": "100000",
       "rmd_applicable_age": 73, "social_security_annual": "28000", "social_security_start_year": 2026},
      {"name": "Jordan", "birth_date": "1960-04-10", "traditional_balance": "200000", "roth_balance": "50000",
       "social_security_annual": "20000", "social_security_start_year": 2026}
    ],
    "magi_history": {
      "2024": {"magi": "120000", "filing_status": "mfj"},
      "2025": {"magi": "120000", "filing_status": "mfj"}
    },
    "conversions": {"strategy": "fill_bracket", "fill_rate": "0.12"},
    "investment_return": "0.06",
    "ss_cola": "0.02",
    "spending": "95000",
    "spending_growth": "0.02",
    "ending_traditional_tax_rate": "0.22",
    "ending_capital_gains_tax_rate": "0.15"
  })");

  nlohmann::json legacy = base_doc;
  legacy["cash_balance"] = "40000";
  legacy["cash_return"] = "0.04";
  legacy["brokerage"] = {
      {"balance", "250000"},
      {"basis", "150000"},
      {"dividend_yield", "0.02"},
      {"qualified_share", "0.85"},
      {"price_return", "0.05"},
  };

  nlohmann::json multi = base_doc;
  multi["cash_buckets"] = nlohmann::json::array({
      {{"name", "Bank Cash"}, {"balance", "40000"}, {"interest_rate", "0.04"}, {"tax_treatment", "ordinary"}},
  });
  multi["brokerage_buckets"] = nlohmann::json::array({
      {{"name", "Core Equity"},
       {"balance", "250000"},
       {"basis", "150000"},
       {"tax_treatment", "taxable_equity"},
       {"dividend_yield", "0.02"},
       {"qualified_share", "0.85"},
       {"price_return", "0.05"}},
  });

  const Plan p_leg = plan_from_json(legacy);
  const Plan p_mul = plan_from_json(multi);
  const PlanResult r_leg = run_plan(p_leg, retiretier::test::rules_dir());
  const PlanResult r_mul = run_plan(p_mul, retiretier::test::rules_dir());

  REQUIRE(r_leg.years.size() == r_mul.years.size());
  for (std::size_t i = 0; i < r_leg.years.size(); ++i) {
    const auto& yl = r_leg.years[i];
    const auto& ym = r_mul.years[i];
    CHECK(ym.cash_start == yl.cash_start);
    CHECK(ym.cash_interest == yl.cash_interest);
    CHECK(ym.cash_end == yl.cash_end);
    CHECK(ym.brokerage_start == yl.brokerage_start);
    CHECK(ym.dividends == yl.dividends);
    CHECK(ym.brokerage_interest == Money{});
    CHECK(ym.brokerage_sale == yl.brokerage_sale);
    CHECK(ym.realized_gain == yl.realized_gain);
    CHECK(ym.brokerage_end == yl.brokerage_end);
    CHECK(ym.brokerage_basis_end == yl.brokerage_basis_end);
    CHECK(ym.federal.total_federal_tax() == yl.federal.total_federal_tax());
    REQUIRE(ym.state.has_value());
    REQUIRE(yl.state.has_value());
    CHECK(ym.state->tax == yl.state->tax);
    CHECK(ym.irmaa_surcharge == yl.irmaa_surcharge);
    CHECK(ym.total_tax == yl.total_tax);
    REQUIRE(ym.cash_buckets.size() == 1u);
    CHECK(ym.cash_buckets[0].end == ym.cash_end);
    REQUIRE(ym.brokerage_buckets.size() == 1u);
    CHECK(ym.brokerage_buckets[0].end == ym.brokerage_end);
    CHECK(ym.brokerage_buckets[0].basis_end == ym.brokerage_basis_end);
  }
  CHECK(r_mul.ending_cash == r_leg.ending_cash);
  CHECK(r_mul.ending_brokerage == r_leg.ending_brokerage);
  CHECK(r_mul.ending_brokerage_basis == r_leg.ending_brokerage_basis);
  CHECK(r_mul.ending_after_tax == r_leg.ending_after_tax);
}

TEST_CASE("multi-bucket: treasury cash/brokerage exempt from Wisconsin state tax, identical federal tax", "[plan][buckets]") {
  const nlohmann::json base_doc = nlohmann::json::parse(R"({
    "start_year": 2026,
    "end_year": 2026,
    "filing_status": "single",
    "state": "us-wi",
    "people": [
      {"name": "Pat", "birth_date": "1964-05-01", "traditional_balance": "100000", "roth_balance": "0"}
    ],
    "recurring_income": {"pensions_annuities": "60000"},
    "investment_return": "0.05",
    "ss_cola": "0.02",
    "spending": "50000",
    "spending_growth": "0"
  })");

  nlohmann::json ord_doc = base_doc;
  ord_doc["cash_buckets"] = nlohmann::json::array({
      {{"name", "Bank Savings"}, {"balance", "200000"}, {"interest_rate", "0.05"}, {"tax_treatment", "ordinary"}},
  });

  nlohmann::json trs_doc = base_doc;
  trs_doc["cash_buckets"] = nlohmann::json::array({
      {{"name", "Treasury MMF"}, {"balance", "200000"}, {"interest_rate", "0.05"}, {"tax_treatment", "treasury"}},
  });

  const PlanResult r_ord = run_plan(plan_from_json(ord_doc), retiretier::test::rules_dir());
  const PlanResult r_trs = run_plan(plan_from_json(trs_doc), retiretier::test::rules_dir());
  const auto& yo = r_ord.years[0];
  const auto& yt = r_trs.years[0];

  CHECK(yo.cash_interest == Money::dollars(10000));
  CHECK(yt.cash_interest == Money::dollars(10000));
  CHECK(yo.household.income.taxable_interest == Money::dollars(10000));
  CHECK(yo.household.income.us_government_interest == Money{});
  CHECK(yt.household.income.taxable_interest == Money::dollars(10000));
  CHECK(yt.household.income.us_government_interest == Money::dollars(10000));
  // Federal tax and MAGI are identical.
  CHECK(yt.federal.total_federal_tax() == yo.federal.total_federal_tax());
  CHECK(yt.federal.irmaa_magi == yo.federal.irmaa_magi);
  // Wisconsin subtracts the $10,000 Treasury interest, lowering state tax.
  REQUIRE(yo.state.has_value());
  REQUIRE(yt.state.has_value());
  CHECK(yt.state->subtraction_us_government_interest == Money::dollars(10000));
  CHECK(yo.state->subtraction_us_government_interest == Money{});
  CHECK(yt.state->tax < yo.state->tax);

  // Same behavior when held as a treasury brokerage_bucket.
  nlohmann::json brok_trs = base_doc;
  brok_trs["brokerage_buckets"] = nlohmann::json::array({
      {{"name", "Brokerage Treasury MMF"}, {"balance", "200000"}, {"interest_rate", "0.05"}, {"tax_treatment", "treasury"}},
  });
  const PlanResult r_bt = run_plan(plan_from_json(brok_trs), retiretier::test::rules_dir());
  const auto& ybt = r_bt.years[0];
  CHECK(ybt.brokerage_interest == Money::dollars(10000));
  CHECK(ybt.dividends == Money{});
  CHECK(ybt.federal.total_federal_tax() == yo.federal.total_federal_tax());
  REQUIRE(ybt.state.has_value());
  CHECK(ybt.state->subtraction_us_government_interest == Money::dollars(10000));
  CHECK(ybt.state->tax == yt.state->tax);
}

TEST_CASE("multi-bucket: municipal bond fund federal tax-exempt, state_tax_exempt flag, counts in SS provisional & IRMAA MAGI",
          "[plan][buckets]") {
  // Single filer on Medicare with Social Security + pension near IRMAA tier 1 cliff.
  // Adding $20,000 of municipal bond interest is federal tax-exempt (and excluded from NIIT),
  // taxed by Wisconsin only when state_tax_exempt is false, AND counts toward both
  // Social Security provisional income and IRMAA MAGI!
  const nlohmann::json base_doc = nlohmann::json::parse(R"({
    "start_year": 2026,
    "end_year": 2026,
    "filing_status": "single",
    "state": "us-wi",
    "people": [
      {"name": "Casey", "birth_date": "1959-03-15", "traditional_balance": "0", "roth_balance": "0",
       "rmd_applicable_age": 73, "social_security_annual": "30000", "social_security_start_year": 2026}
    ],
    "recurring_income": {"pensions_annuities": "80000"},
    "ssa44_override_years": [2026],
    "investment_return": "0.05",
    "ss_cola": "0.02",
    "spending": "60000",
    "spending_growth": "0"
  })");

  nlohmann::json no_muni = base_doc;
  no_muni["brokerage_buckets"] = nlohmann::json::array({
      {{"name", "Zero Yield"}, {"balance", "400000"}, {"interest_rate", "0"}, {"tax_treatment", "ordinary"}},
  });

  nlohmann::json ord_doc = base_doc;
  ord_doc["brokerage_buckets"] = nlohmann::json::array({
      {{"name", "Corp Bond"}, {"balance", "400000"}, {"interest_rate", "0.05"}, {"tax_treatment", "ordinary"}},
  });

  nlohmann::json muni_nat = base_doc;
  muni_nat["brokerage_buckets"] = nlohmann::json::array({
      {{"name", "National Muni"},
       {"balance", "400000"},
       {"interest_rate", "0.05"},
       {"tax_treatment", "municipal"},
       {"state_tax_exempt", false}},
  });

  nlohmann::json muni_wi = base_doc;
  muni_wi["brokerage_buckets"] = nlohmann::json::array({
      {{"name", "In-State Muni"},
       {"balance", "400000"},
       {"interest_rate", "0.05"},
       {"tax_treatment", "municipal"},
       {"state_tax_exempt", true}},
  });

  const PlanResult r0 = run_plan(plan_from_json(no_muni), retiretier::test::rules_dir());
  const PlanResult ro = run_plan(plan_from_json(ord_doc), retiretier::test::rules_dir());
  const PlanResult rn = run_plan(plan_from_json(muni_nat), retiretier::test::rules_dir());
  const PlanResult rw = run_plan(plan_from_json(muni_wi), retiretier::test::rules_dir());

  const auto& y0 = r0.years[0];
  const auto& yo = ro.years[0];
  const auto& yn = rn.years[0];
  const auto& yw = rw.years[0];

  // Municipal interest is federal tax-exempt (same fed tax for national vs in-state, strictly below ordinary).
  CHECK(yn.federal.total_federal_tax() == yw.federal.total_federal_tax());
  CHECK(yn.federal.total_federal_tax() < yo.federal.total_federal_tax());
  CHECK(yn.household.income.tax_exempt_interest == Money::dollars(20000));
  CHECK(yn.household.income.tax_exempt_interest_wi_exempt == Money{});
  CHECK(yw.household.income.tax_exempt_interest == Money::dollars(20000));
  CHECK(yw.household.income.tax_exempt_interest_wi_exempt == Money::dollars(20000));

  // State tax: national muni adds $20k back for WI; in-state muni does not.
  REQUIRE(yn.state.has_value());
  REQUIRE(yw.state.has_value());
  CHECK(yn.state->addition_state_municipal_interest == Money::dollars(20000));
  CHECK(yw.state->addition_state_municipal_interest == Money{});
  CHECK(yw.state->tax < yn.state->tax);

  // Critical US tax law: municipal interest DOES increase SS provisional income and IRMAA MAGI!
  CHECK(yn.federal.provisional_income == y0.federal.provisional_income + Money::dollars(20000));
  CHECK(yw.federal.provisional_income == yn.federal.provisional_income);
  CHECK(yn.federal.irmaa_magi == y0.federal.irmaa_magi + Money::dollars(20000));
  CHECK(yw.federal.irmaa_magi == yn.federal.irmaa_magi);
  CHECK(yn.federal.irmaa_magi == yo.federal.irmaa_magi);
  // And crossing an IRMAA cliff raises the IRMAA surcharge even though the interest is federal tax-exempt!
  CHECK(yn.irmaa_surcharge > y0.irmaa_surcharge);
  CHECK(yw.irmaa_surcharge == yn.irmaa_surcharge);
}

TEST_CASE("multi-bucket: brokerage withdrawal_priority, proportional basis, realized LTCG, and dividend mix",
          "[plan][buckets]") {
  const nlohmann::json doc = nlohmann::json::parse(R"({
    "start_year": 2026,
    "end_year": 2027,
    "filing_status": "single",
    "people": [
      {"name": "Taylor", "birth_date": "1964-08-01", "traditional_balance": "100000", "roth_balance": "50000"}
    ],
    "investment_return": "0.05",
    "ss_cola": "0.02",
    "spending": "60000",
    "spending_growth": "0",
    "cash_buckets": [
      {"name": "Checking", "balance": "0", "interest_rate": "0", "tax_treatment": "ordinary"}
    ],
    "brokerage_buckets": [
      {"name": "Low-Basis Equity", "balance": "100000", "basis": "20000", "tax_treatment": "taxable_equity",
       "dividend_yield": "0.02", "qualified_share": "0.80", "price_return": "0.06", "withdrawal_priority": 20},
      {"name": "Treasury MMF", "balance": "30000", "tax_treatment": "treasury",
       "interest_rate": "0.04", "withdrawal_priority": 1},
      {"name": "High-Basis Equity", "balance": "60000", "basis": "54000", "tax_treatment": "taxable_equity",
       "dividend_yield": "0.03", "qualified_share": "1.0", "price_return": "0.05", "withdrawal_priority": 10}
    ]
  })");

  const PlanResult r = run_plan(plan_from_json(doc), retiretier::test::rules_dir());
  const auto& y1 = r.years[0];
  REQUIRE(y1.brokerage_buckets.size() == 3u);

  // Payouts in year 1:
  // Low-Basis Equity: $2,000 dividends ($1,600 qualified)
  // Treasury MMF: $1,200 treasury interest
  // High-Basis Equity: $1,800 dividends ($1,800 qualified)
  CHECK(y1.dividends == Money::dollars(3800));
  CHECK(y1.brokerage_interest == Money::dollars(1200));
  CHECK(y1.household.income.ordinary_dividends == Money::dollars(3800));
  CHECK(y1.household.income.qualified_dividends == Money::dollars(3400));
  CHECK(y1.household.income.us_government_interest == Money::dollars(1200));

  // Need ~$55,000 from brokerage: priority 1 (Treasury MMF, $30,000) drawn completely first,
  // then priority 10 (High-Basis Equity, $60,000) covers the rest, priority 20 untouched!
  const auto& low_b = y1.brokerage_buckets[0];
  const auto& trs_b = y1.brokerage_buckets[1];
  const auto& high_b = y1.brokerage_buckets[2];
  CHECK(trs_b.sale == Money::dollars(30000));
  CHECK(trs_b.realized_gain == Money{});
  CHECK(trs_b.end == Money{});
  CHECK(high_b.sale > Money::dollars(20000));
  CHECK(high_b.sale < Money::dollars(60000));
  // High-Basis Equity has 90% basis, so realized gain is exactly 10% of its sale.
  CHECK(high_b.realized_gain == multiply(high_b.sale, Decimal::parse("0.10")));
  CHECK(low_b.sale == Money{});
  CHECK(low_b.realized_gain == Money{});
  CHECK(low_b.end == Money::dollars(106000));  // $100,000 * 1.06

  // Aggregate totals equal exact sums across buckets.
  CHECK(y1.brokerage_sale == low_b.sale + trs_b.sale + high_b.sale);
  CHECK(y1.realized_gain == low_b.realized_gain + trs_b.realized_gain + high_b.realized_gain);
  CHECK(y1.brokerage_end == low_b.end + trs_b.end + high_b.end);
  CHECK(y1.brokerage_basis_end == low_b.basis_end + trs_b.basis_end + high_b.basis_end);
}

TEST_CASE("multi-bucket: cash_buckets withdrawal_priority, surplus deposit, and real-dollar deflation",
          "[plan][buckets]") {
  const nlohmann::json doc = nlohmann::json::parse(R"({
    "start_year": 2026,
    "end_year": 2027,
    "filing_status": "single",
    "people": [
      {"name": "Morgan", "birth_date": "1964-01-15", "traditional_balance": "50000", "roth_balance": "0"}
    ],
    "recurring_income": {
      "pensions_annuities": {"2026": "10000", "2027": "90000"}
    },
    "investment_return": "0.05",
    "ss_cola": "0.02",
    "inflation": "0.03",
    "spending": "30000",
    "spending_growth": "0",
    "cash_buckets": [
      {"name": "Checking", "balance": "20000", "interest_rate": "0.01", "tax_treatment": "ordinary", "withdrawal_priority": 2},
      {"name": "Reserve MMF", "balance": "15000", "interest_rate": "0.04", "tax_treatment": "treasury", "withdrawal_priority": 1}
    ]
  })");

  const Plan p = plan_from_json(doc);
  const PlanResult r = run_plan(p, retiretier::test::rules_dir());

  // Year 1 (2026): deficit ~ $20k -> Reserve MMF (priority 1) drained first ($15,000), then Checking (priority 2).
  const auto& y1 = r.years[0];
  REQUIRE(y1.cash_buckets.size() == 2u);
  CHECK(y1.cash_buckets[1].withdrawal == Money::dollars(15000));
  CHECK(y1.cash_buckets[1].end == Money{});
  CHECK(y1.cash_buckets[0].withdrawal > Money{});
  CHECK(y1.cash_buckets[0].deposit == Money{});
  CHECK(y1.cash_end == y1.cash_buckets[0].end + y1.cash_buckets[1].end);

  // Year 2 (2027): big pension surplus -> deposited into first cash bucket ("Checking").
  const auto& y2 = r.years[1];
  CHECK(y2.cash_buckets[0].deposit > Money::dollars(30000));
  CHECK(y2.cash_buckets[0].withdrawal == Money{});
  CHECK(y2.cash_buckets[1].deposit == Money{});
  CHECK(y2.cash_end == y2.cash_buckets[0].end + y2.cash_buckets[1].end);

  // Real-dollar deflation keeps bucket sums consistent.
  const PlanResult real = to_start_year_dollars(p, r, plan_inflation(p));
  CHECK(real.years[1].cash_buckets[0].end < r.years[1].cash_buckets[0].end);
}

TEST_CASE("multi-bucket: validation rejects ambiguous, duplicate, negative, and invalid configs", "[plan][buckets]") {
  const nlohmann::json base = nlohmann::json::parse(R"({
    "start_year": 2026,
    "end_year": 2026,
    "filing_status": "single",
    "people": [{"name": "Sam", "birth_date": "1964-01-01", "traditional_balance": "100000", "roth_balance": "0"}],
    "investment_return": "0.05",
    "ss_cola": "0.02",
    "spending": "40000",
    "spending_growth": "0"
  })");

  // Ambiguous legacy + multi-bucket cash.
  {
    auto d = base;
    d["cash_balance"] = "10000";
    d["cash_buckets"] = nlohmann::json::array({{{"name", "A"}, {"balance", "10000"}}});
    CHECK_THROWS_AS(plan_from_json(d), std::invalid_argument);
  }
  {
    auto d = base;
    d["cash_return"] = "0.03";
    d["cash_buckets"] = nlohmann::json::array({{{"name", "A"}, {"balance", "10000"}}});
    CHECK_THROWS_AS(plan_from_json(d), std::invalid_argument);
  }
  // Ambiguous legacy + multi-bucket brokerage.
  {
    auto d = base;
    d["brokerage"] = {{"balance", "10000"}, {"basis", "10000"}, {"dividend_yield", "0"}, {"price_return", "0"}};
    d["brokerage_buckets"] = nlohmann::json::array({{{"name", "A"}, {"balance", "10000"}}});
    CHECK_THROWS_AS(plan_from_json(d), std::invalid_argument);
  }
  // Missing spending.
  {
    auto d = base;
    d.erase("spending");
    d["cash_buckets"] = nlohmann::json::array({{{"name", "A"}, {"balance", "10000"}}});
    CHECK_THROWS_AS(plan_from_json(d), std::invalid_argument);
  }
  {
    auto d = base;
    d.erase("spending");
    d["brokerage_buckets"] = nlohmann::json::array({{{"name", "A"}, {"balance", "10000"}}});
    CHECK_THROWS_AS(plan_from_json(d), std::invalid_argument);
  }
  // Duplicate names.
  {
    auto d = base;
    d["cash_buckets"] = nlohmann::json::array({{{"name", "Same"}, {"balance", "1000"}}, {{"name", "Same"}, {"balance", "2000"}}});
    CHECK_THROWS_AS(plan_from_json(d), std::invalid_argument);
  }
  {
    auto d = base;
    d["brokerage_buckets"] = nlohmann::json::array({{{"name", "Dup"}, {"balance", "1000"}}, {{"name", "Dup"}, {"balance", "2000"}}});
    CHECK_THROWS_AS(plan_from_json(d), std::invalid_argument);
  }
  // Empty name.
  {
    auto d = base;
    d["cash_buckets"] = nlohmann::json::array({{{"name", ""}, {"balance", "1000"}}});
    CHECK_THROWS_AS(plan_from_json(d), std::invalid_argument);
  }
  // Negative balance / basis.
  {
    auto d = base;
    d["cash_buckets"] = nlohmann::json::array({{{"name", "Neg"}, {"balance", "-100"}}});
    CHECK_THROWS_AS(plan_from_json(d), std::invalid_argument);
  }
  {
    auto d = base;
    d["brokerage_buckets"] = nlohmann::json::array({{{"name", "NegBasis"}, {"balance", "1000"}, {"basis", "-1"}}});
    CHECK_THROWS_AS(plan_from_json(d), std::invalid_argument);
  }
  // Invalid tax_treatment.
  {
    auto d = base;
    d["cash_buckets"] = nlohmann::json::array({{{"name", "Bad"}, {"balance", "1000"}, {"tax_treatment", "unknown"}}});
    CHECK_THROWS_AS(plan_from_json(d), std::invalid_argument);
  }
  // taxable_equity not allowed in cash_buckets.
  {
    auto d = base;
    d["cash_buckets"] = nlohmann::json::array({{{"name", "Eq"}, {"balance", "1000"}, {"tax_treatment", "taxable_equity"}}});
    CHECK_THROWS_AS(plan_from_json(d), std::invalid_argument);
  }
  // state_tax_exempt only on municipal.
  {
    auto d = base;
    d["cash_buckets"] = nlohmann::json::array({{{"name", "Ord"}, {"balance", "1000"}, {"tax_treatment", "ordinary"}, {"state_tax_exempt", true}}});
    CHECK_THROWS_AS(plan_from_json(d), std::invalid_argument);
  }
  {
    auto d = base;
    d["brokerage_buckets"] = nlohmann::json::array({{{"name", "Trs"}, {"balance", "1000"}, {"tax_treatment", "treasury"}, {"state_tax_exempt", true}}});
    CHECK_THROWS_AS(plan_from_json(d), std::invalid_argument);
  }
  // Both dividend_yield and interest_rate.
  {
    auto d = base;
    d["brokerage_buckets"] = nlohmann::json::array({{{"name", "Both"}, {"balance", "1000"}, {"dividend_yield", "0.02"}, {"interest_rate", "0.03"}}});
    CHECK_THROWS_AS(plan_from_json(d), std::invalid_argument);
  }
  // qualified_share on non-equity brokerage bucket.
  {
    auto d = base;
    d["brokerage_buckets"] = nlohmann::json::array({{{"name", "Muni"}, {"balance", "1000"}, {"tax_treatment", "municipal"}, {"qualified_share", "0.5"}}});
    CHECK_THROWS_AS(plan_from_json(d), std::invalid_argument);
  }
}


TEST_CASE("plan: lump-sum pension rollover into Traditional IRA is tax-free and raises future RMDs",
          "[plan][pension_rollover]") {
  // Person born 1954-06-01: turns 72 in 2026 (no RMD yet under SECURE 2.0, applicable age 73),
  // turns 73 in 2027 (first RMD year, based on 2026 year-end traditional balance).
  const auto base_doc = nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2028, "filing_status": "single",
    "people": [{
      "name": "Jordan", "birth_date": "1954-06-01",
      "traditional_balance": "100000", "roth_balance": "20000"
    }],
    "investment_return": "0.05", "ss_cola": "0.02"
  })");
  auto rollover_doc = base_doc;
  rollover_doc["people"][0]["pension_lump_sum"] = {{"year", 2026}, {"amount", "200000"}};

  const auto r_base = run(base_doc);
  const auto r_roll = run(rollover_doc);
  REQUIRE(r_roll.years.size() == 3);

  // In rollover year 2026: zero AGI/MAGI/federal/state/IRMAA/NIIT impact; balance grows by 5% then adds $200k.
  const auto& y26_b = r_base.years[0];
  const auto& y26_r = r_roll.years[0];
  CHECK(y26_r.people[0].pension_lump_sum == Money::dollars(200000));
  CHECK(y26_r.federal.agi == y26_b.federal.agi);
  CHECK(y26_r.federal.irmaa_magi == y26_b.federal.irmaa_magi);
  CHECK(y26_r.federal.niit == y26_b.federal.niit);
  CHECK(y26_r.federal.total_federal_tax() == y26_b.federal.total_federal_tax());
  CHECK(y26_r.total_tax == y26_b.total_tax);
  CHECK(y26_r.people[0].traditional_end == Money::dollars(105000) + Money::dollars(200000));
  CHECK(has_note(y26_r, "Jordan pension lump-sum rollover 200000.00 into traditional IRA (tax-free)"));

  // In 2027 (age 73, first RMD year): prior year-end balance is $305,000 vs $105,000 -> higher RMD!
  CHECK(r_roll.years[1].people[0].traditional_start == Money::dollars(305000));
  CHECK(r_roll.years[1].people[0].rmd > r_base.years[1].people[0].rmd);
  CHECK(r_roll.years[1].people[0].pension_lump_sum == Money{});

  // Variants comparison: monthly annuity pension vs. lump-sum rollover into Traditional IRA.
  const auto cmp_doc = nlohmann::json::parse(R"({
    "name": "annuity",
    "start_year": 2026, "end_year": 2028, "filing_status": "single",
    "people": [{
      "name": "Jordan", "birth_date": "1954-06-01",
      "traditional_balance": "100000", "roth_balance": "20000"
    }],
    "recurring_income": {"pensions_annuities": "18000"},
    "investment_return": "0.05", "ss_cola": "0.02",
    "variants": [{
      "name": "lump-sum-rollover",
      "patch": {
        "recurring_income": {"pensions_annuities": "0"},
        "people": [{
          "name": "Jordan", "birth_date": "1954-06-01",
          "traditional_balance": "100000", "roth_balance": "20000",
          "pension_lump_sum": {"year": 2026, "amount": "250000"}
        }]
      }
    }]
  })");
  const auto named = plans_from_json(cmp_doc);
  REQUIRE(named.size() == 2);
  const auto res_annuity = run_plan(named[0].plan, retiretier::test::rules_dir());
  const auto res_lump = run_plan(named[1].plan, retiretier::test::rules_dir());
  CHECK(res_annuity.years[0].federal.agi == Money::dollars(18000));
  CHECK(res_lump.years[0].federal.agi == Money{});
  CHECK(res_lump.years[0].people[0].traditional_end == Money::dollars(355000));

  // Validation: negative amount, year out of range, year after death_date.
  auto bad = base_doc;
  bad["people"][0]["pension_lump_sum"] = {{"year", 2026}, {"amount", "-100"}};
  CHECK_THROWS_WITH(plan_from_json(bad), ContainsSubstring("pension_lump_sum.amount"));

  bad = base_doc;
  bad["people"][0]["pension_lump_sum"] = {{"year", 2030}, {"amount", "100000"}};
  CHECK_THROWS_WITH(plan_from_json(bad), ContainsSubstring("pension_lump_sum.year"));

  auto bad_death = nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2029, "filing_status": "mfj",
    "people": [
      {"name": "Alex", "birth_date": "1960-01-01", "traditional_balance": "100000",
       "death_date": "2027-05-01", "pension_lump_sum": {"year": 2028, "amount": "50000"}},
      {"name": "Sam", "birth_date": "1962-01-01", "traditional_balance": "100000"}
    ],
    "investment_return": "0.05", "ss_cola": "0.02"
  })");
  CHECK_THROWS_WITH(plan_from_json(bad_death), ContainsSubstring("after death_date"));
}

TEST_CASE("plan: per-account expected returns (traditional_return and roth_return)", "[plan][returns]") {
  const auto base_doc = nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2027, "filing_status": "single",
    "people": [{
      "name": "Taylor", "birth_date": "1964-01-01",
      "traditional_balance": "100000", "roth_balance": "50000"
    }],
    "investment_return": "0.06", "ss_cola": "0.02"
  })");

  // Omitting overrides (or setting them to null) is bit-for-bit identical to investment_return.
  auto null_doc = base_doc;
  null_doc["people"][0]["traditional_return"] = nullptr;
  null_doc["people"][0]["roth_return"] = nullptr;
  const auto r_base = run(base_doc);
  const auto r_null = run(null_doc);
  CHECK(r_base.ending_traditional == r_null.ending_traditional);
  CHECK(r_base.ending_roth == r_null.ending_roth);
  CHECK(r_base.total == r_null.total);

  // Distinct traditional_return (4%) and roth_return (10%) compound independently.
  auto split_doc = base_doc;
  split_doc["people"][0]["traditional_return"] = "0.04";
  split_doc["people"][0]["roth_return"] = "0.10";
  const auto r_split = run(split_doc);
  // 2026: trad = 100k * 1.04 = 104k; roth = 50k * 1.10 = 55k.
  CHECK(r_split.years[0].people[0].traditional_end == Money::dollars(104000));
  CHECK(r_split.years[0].people[0].roth_end == Money::dollars(55000));
  // 2027: trad = 104k * 1.04 = 108,160; roth = 55k * 1.10 = 60,500.
  CHECK(r_split.years[1].people[0].traditional_end == Money::dollars(108160));
  CHECK(r_split.years[1].people[0].roth_end == Money::dollars(60500));

  // Stress-test returns_by_year overrides per-account return overrides for that year.
  auto p_stress = plan_from_json(split_doc);
  p_stress.returns_by_year[2026] = YearReturns{Decimal::parse("-0.10"), Decimal{}, Decimal{}};
  const auto r_stress = run_plan(p_stress, retiretier::test::rules_dir());
  CHECK(r_stress.years[0].people[0].traditional_end == Money::dollars(90000));
  CHECK(r_stress.years[0].people[0].roth_end == Money::dollars(45000));

  // Validation: invalid return rate rejected.
  auto bad = base_doc;
  bad["people"][0]["traditional_return"] = "-1.5";
  CHECK_THROWS_AS(plan_from_json(bad), std::invalid_argument);
  bad = base_doc;
  bad["people"][0]["roth_return"] = "2.0";
  CHECK_THROWS_AS(plan_from_json(bad), std::invalid_argument);
}

TEST_CASE("plan: working-year FICA payroll taxes and Wisconsin married-couple credit integration",
          "[plan][payroll][wisconsin]") {
  // Synthetic MFJ Wisconsin couple:
  // Alex: $220,000 gross wages, $20,000 pre-tax 401(k) -> W-2 Box 1 = $200,000, retires 2027-01-01 (works 2026 only).
  // Sam:  $100,000 gross wages, $10,000 pre-tax 401(k) -> W-2 Box 1 = $90,000, works 2026-2027.
  const auto doc = nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2027, "filing_status": "mfj", "state": "us-wi",
    "people": [
      {"name": "Alex", "birth_date": "1968-03-01", "traditional_balance": "100000",
       "retirement_date": "2027-01-01", "wages": "220000", "traditional_contribution": "20000"},
      {"name": "Sam", "birth_date": "1969-07-01", "traditional_balance": "100000",
       "retirement_date": "2028-01-01", "wages": "100000", "traditional_contribution": "10000"}
    ],
    "spending": "80000", "cash_balance": "50000", "cash_return": "0",
    "investment_return": "0.05", "ss_cola": "0.02"
  })");
  const auto plan = plan_from_json(doc);
  const auto r = run_plan(plan, retiretier::test::rules_dir());
  REQUIRE(r.years.size() == 2);

  // 2026: FICA uses gross wages ($220k and $100k; pre-tax 401(k) does NOT reduce FICA!).
  // Alex OASDI = 6.2% * $184,500 = $11,439.00; Sam OASDI = 6.2% * $100,000 = $6,200.00 -> total OASDI = $17,639.00.
  // Medicare = 1.45% * ($220k + $100k) = $4,640.00.
  // Additional Medicare (MFJ threshold $250k) = 0.9% * ($320k - $250k) = $630.00.
  // Total 2026 payroll = $22,909.00.
  const auto& y26 = r.years[0];
  CHECK(y26.payroll.oasdi == Money::dollars(17639));
  CHECK(y26.payroll.medicare == Money::dollars(4640));
  CHECK(y26.payroll.additional_medicare == Money::dollars(630));
  CHECK(y26.payroll_tax == Money::dollars(22909));
  CHECK(y26.total_tax == y26.federal.total_federal_tax() + y26.state->tax + y26.irmaa_surcharge + y26.payroll_tax);
  // Wisconsin married-couple credit: both spouses have taxable earned income >= $16k -> $480.
  REQUIRE(y26.state);
  CHECK(y26.state->married_couple_credit == Money::dollars(480));
  CHECK(has_note(y26, "married couple 480.00"));
  // Cash flow deducts payroll tax too: start $50k + take-home ($200k + $90k) - spending $80k - total_tax.
  CHECK(y26.cash_end == Money::dollars(50000) + Money::dollars(290000) - Money::dollars(80000) - y26.total_tax);

  // 2027: Alex retired ($0 wages), Sam earns $100k gross ($90k taxable).
  // OASDI = 6.2% * $100,000 = $6,200; Medicare = 1.45% * $100,000 = $1,450; Additional Medicare = $0 -> $7,650.
  // Single earner in 2027 -> WI married-couple credit = $0!
  const auto& y27 = r.years[1];
  CHECK(y27.payroll_tax == Money::dollars(7650));
  REQUIRE(y27.state);
  CHECK(y27.state->married_couple_credit == Money{});
  CHECK(r.total_payroll == Money::dollars(22909 + 7650));

  // Real-dollar deflation deflates payroll_tax and total_payroll.
  const auto real = to_start_year_dollars(plan, r, Decimal::parse("0.03"));
  CHECK(real.years[0].payroll_tax == y26.payroll_tax);
  CHECK(real.years[1].payroll_tax < y27.payroll_tax);
  CHECK(real.total_payroll == real.years[0].payroll_tax + real.years[1].payroll_tax);
}

TEST_CASE("plan: WBS 8.14 cash bucket ring-fence (exclude_from_withdrawals)", "[plan][buckets]") {
  // Synthetic single filer: $100,000 earmarked House Fund (ring-fenced, 4% treasury),
  // $20,000 Checking (ordinary, 1%), $200,000 Brokerage (all basis), $60,000 spending,
  // $30,000 Roth conversion (so taxes + spending exceed Checking and must draw from Brokerage,
  // never touching House Fund).
  const nlohmann::json base_doc = nlohmann::json::parse(R"({
    "name": "ring-fenced",
    "start_year": 2026,
    "end_year": 2027,
    "filing_status": "single",
    "state": "us-wi",
    "people": [
      {"name": "Pat", "birth_date": "1964-06-01", "traditional_balance": "200000", "roth_balance": "50000"}
    ],
    "conversions": {"strategy": "fixed", "amounts": {"2026": "30000", "2027": "30000"}},
    "investment_return": "0.05",
    "ss_cola": "0.02",
    "spending": "60000",
    "spending_growth": "0",
    "cash_buckets": [
      {"name": "House Fund", "balance": "100000", "interest_rate": "0.04", "tax_treatment": "treasury",
       "withdrawal_priority": 1, "exclude_from_withdrawals": true},
      {"name": "Checking", "balance": "20000", "interest_rate": "0.01", "tax_treatment": "ordinary",
       "withdrawal_priority": 2}
    ],
    "brokerage": {"balance": "200000", "basis": "200000", "dividend_yield": "0", "price_return": "0"},
    "variants": [
      {
        "name": "unrestricted",
        "patch": {
          "cash_buckets": [
            {"name": "House Fund", "balance": "100000", "interest_rate": "0.04", "tax_treatment": "treasury",
             "withdrawal_priority": 1, "exclude_from_withdrawals": false},
            {"name": "Checking", "balance": "20000", "interest_rate": "0.01", "tax_treatment": "ordinary",
             "withdrawal_priority": 2}
          ]
        }
      }
    ]
  })");

  const auto plans = plans_from_json(base_doc);
  REQUIRE(plans.size() == 2u);
  const PlanResult rf = run_plan(plans[0].plan, retiretier::test::rules_dir());
  const PlanResult un = run_plan(plans[1].plan, retiretier::test::rules_dir());

  // Year 1 (2026): House Fund earns $4,000 interest (taxed federally, WI-exempt), compounds to $104,000,
  // zero withdrawal; Checking ($20,000) is drained; Brokerage covers the rest.
  const auto& y1 = rf.years[0];
  REQUIRE(y1.cash_buckets.size() == 2u);
  CHECK(y1.cash_buckets[0].exclude_from_withdrawals == true);
  CHECK(y1.cash_buckets[0].start == Money::dollars(100000));
  CHECK(y1.cash_buckets[0].interest == Money::dollars(4000));
  CHECK(y1.cash_buckets[0].withdrawal == Money{});
  CHECK(y1.cash_buckets[0].end == Money::dollars(104000));
  // Brokerage sales are sized to whole dollars, so Checking is drained to < $1.
  CHECK(y1.cash_buckets[1].withdrawal > Money::dollars(19999));
  CHECK(y1.cash_buckets[1].end < Money::dollars(1));
  CHECK(y1.cash_end == y1.cash_buckets[0].end + y1.cash_buckets[1].end);
  CHECK(y1.brokerage_sale > Money::dollars(40000));
  // House Fund interest IS still taxed federally and subtracted as US gov interest on WI.
  CHECK(y1.household.income.us_government_interest == Money::dollars(4000));
  CHECK(y1.household.income.taxable_interest == Money::dollars(4200));

  // Year 2 (2027): House Fund compounds again ($104,000 * 1.04 = $108,160), still untouched.
  const auto& y2 = rf.years[1];
  CHECK(y2.cash_buckets[0].start == Money::dollars(104000));
  CHECK(y2.cash_buckets[0].interest == Money::dollars(4160));
  CHECK(y2.cash_buckets[0].withdrawal == Money{});
  CHECK(y2.cash_buckets[0].end == Money::dollars(108160));
  CHECK(rf.ending_cash == y2.cash_buckets[0].end + y2.cash_buckets[1].end);
  CHECK(y2.cash_buckets[1].end < Money::dollars(1));

  // Unrestricted variant drains House Fund first (priority 1) and sells much less brokerage.
  CHECK(un.years[0].cash_buckets[0].exclude_from_withdrawals == false);
  CHECK(un.years[0].cash_buckets[0].withdrawal > Money::dollars(50000));
  CHECK(un.years[0].brokerage_sale == Money{});

  // Surplus cash deposits into first non-excluded bucket (Checking), not ring-fenced House Fund.
  nlohmann::json surplus_doc = base_doc;
  surplus_doc.erase("variants");
  surplus_doc["spending"] = "10000";
  surplus_doc["recurring_income"] = {{"pensions_annuities", "50000"}};
  const PlanResult sr = run_plan(plan_from_json(surplus_doc), retiretier::test::rules_dir());
  CHECK(sr.years[0].cash_buckets[0].deposit == Money{});
  CHECK(sr.years[0].cash_buckets[0].end == Money::dollars(104000));
  CHECK(sr.years[0].cash_buckets[1].deposit > Money{});

  // All cash buckets excluded: spending draws directly from brokerage, preserving all cash.
  nlohmann::json all_excl = base_doc;
  all_excl.erase("variants");
  all_excl["cash_buckets"][1]["exclude_from_withdrawals"] = true;
  const PlanResult ae = run_plan(plan_from_json(all_excl), retiretier::test::rules_dir());
  CHECK(ae.years[0].cash_buckets[0].withdrawal == Money{});
  CHECK(ae.years[0].cash_buckets[1].withdrawal == Money{});
  // Whole-dollar brokerage sale may leave < $1 rounding surplus deposited into bucket 0.
  CHECK(ae.years[0].cash_buckets[0].end == Money::dollars(104000) + ae.years[0].cash_buckets[0].deposit);
  CHECK(ae.years[0].cash_buckets[0].deposit < Money::dollars(1));
  CHECK(ae.years[0].cash_buckets[1].end == Money::dollars(20200));

  // Validation rejects non-boolean exclude_from_withdrawals.
  nlohmann::json bad = base_doc;
  bad.erase("variants");
  bad["cash_buckets"][0]["exclude_from_withdrawals"] = "yes";
  CHECK_THROWS_AS(plan_from_json(bad), std::invalid_argument);
}

TEST_CASE("plan: WBS 8.16 pension_lump_sum pre-rollover crediting_rate and as_of_year", "[plan][pension]") {
  const nlohmann::json base_doc = nlohmann::json::parse(R"({
    "name": "fixed",
    "start_year": 2026,
    "end_year": 2030,
    "filing_status": "single",
    "people": [
      {
        "name": "Riley",
        "birth_date": "1964-04-15",
        "traditional_balance": "100000",
        "roth_balance": "0",
        "pension_lump_sum": {"year": 2029, "amount": "200000"}
      }
    ],
    "investment_return": "0.05",
    "ss_cola": "0.02",
    "variants": [
      {
        "name": "credited_from_start",
        "patch": {
          "people": [
            {
              "name": "Riley",
              "birth_date": "1964-04-15",
              "traditional_balance": "100000",
              "roth_balance": "0",
              "pension_lump_sum": {"year": 2029, "amount": "200000", "crediting_rate": "0.04"}
            }
          ]
        }
      },
      {
        "name": "credited_from_2025",
        "patch": {
          "people": [
            {
              "name": "Riley",
              "birth_date": "1964-04-15",
              "traditional_balance": "100000",
              "roth_balance": "0",
              "pension_lump_sum": {"year": 2029, "amount": "200000", "crediting_rate": "0.04", "as_of_year": 2025}
            }
          ]
        }
      },
      {
        "name": "as_of_rollover_year",
        "patch": {
          "people": [
            {
              "name": "Riley",
              "birth_date": "1964-04-15",
              "traditional_balance": "100000",
              "roth_balance": "0",
              "pension_lump_sum": {"year": 2029, "amount": "200000", "crediting_rate": "0.04", "as_of_year": 2029}
            }
          ]
        }
      }
    ]
  })");

  const auto plans = plans_from_json(base_doc);
  REQUIRE(plans.size() == 4u);

  const PlanResult r_fixed = run_plan(plans[0].plan, retiretier::test::rules_dir());
  const PlanResult r_start = run_plan(plans[1].plan, retiretier::test::rules_dir());
  const PlanResult r_2025 = run_plan(plans[2].plan, retiretier::test::rules_dir());
  const PlanResult r_same = run_plan(plans[3].plan, retiretier::test::rules_dir());

  // 2029 is index 3 (2026=0, 2027=1, 2028=2, 2029=3).
  // Plain {"year", "amount"}: exact $200,000.00.
  CHECK(r_fixed.years[3].people[0].pension_lump_sum == Money::dollars(200000));
  // Default as_of_year = start_year (2026): 3 years at 4% -> $200,000 * 1.04^3 = $224,972.80.
  CHECK(r_start.years[3].people[0].pension_lump_sum == Money::from_cents(22497280));
  // Explicit as_of_year = 2025: 4 years at 4% -> $224,972.80 * 1.04 = $233,971.71.
  CHECK(r_2025.years[3].people[0].pension_lump_sum == Money::from_cents(23397171));
  // as_of_year == year (0 years): exact $200,000.00.
  CHECK(r_same.years[3].people[0].pension_lump_sum == Money::dollars(200000));

  // Direct rollover stays 100% tax-free (zero federal tax / AGI / MAGI impact).
  CHECK(r_start.years[3].federal.total_federal_tax() == r_fixed.years[3].federal.total_federal_tax());
  CHECK(r_start.years[3].federal.agi == r_fixed.years[3].federal.agi);
  CHECK(r_start.years[3].people[0].traditional_end - r_fixed.years[3].people[0].traditional_end ==
        Money::from_cents(2497280));

  // Validation checks.
  nlohmann::json bad = base_doc;
  bad.erase("variants");
  bad["people"][0]["pension_lump_sum"]["crediting_rate"] = "-0.01";
  CHECK_THROWS_AS(plan_from_json(bad), std::invalid_argument);

  bad["people"][0]["pension_lump_sum"]["crediting_rate"] = "0.04";
  bad["people"][0]["pension_lump_sum"]["as_of_year"] = 2030;  // after rollover year 2029
  CHECK_THROWS_AS(plan_from_json(bad), std::invalid_argument);

  bad["people"][0]["pension_lump_sum"]["as_of_year"] = 1900;  // > 100 years before rollover year
  CHECK_THROWS_AS(plan_from_json(bad), std::invalid_argument);

  bad["people"][0]["pension_lump_sum"]["as_of_year"] = "2026";  // not integer
  CHECK_THROWS_AS(plan_from_json(bad), std::invalid_argument);
}

TEST_CASE("plan: WBS 8.17 I-bond federal interest deferral until redemption (pro-rata, full, ring-fenced)",
          "[plan][buckets][ibond]") {
  // 1. Unredeemed I-bond: 2 years with sufficient pension income so no cash is drawn.
  //    Federal taxable interest = $0, WI tax unaffected, interest compounds into deferred_interest_end.
  const nlohmann::json hold_doc = nlohmann::json::parse(R"({
    "start_year": 2026,
    "end_year": 2027,
    "filing_status": "single",
    "state": "us-wi",
    "people": [
      {"name": "Morgan", "birth_date": "1964-05-01", "traditional_balance": "0", "roth_balance": "0"}
    ],
    "recurring_income": {"pensions_annuities": "80000"},
    "investment_return": "0.05",
    "ss_cola": "0.02",
    "spending": "50000",
    "spending_growth": "0",
    "cash_buckets": [
      {"name": "Checking", "balance": "10000", "interest_rate": "0", "tax_treatment": "ordinary",
       "withdrawal_priority": 1},
      {"name": "Series I Bonds", "balance": "50000", "accrued_interest": "5000", "interest_rate": "0.04",
       "tax_treatment": "i_bond", "withdrawal_priority": 2}
    ]
  })");

  const PlanResult rh = run_plan(plan_from_json(hold_doc), retiretier::test::rules_dir());
  REQUIRE(rh.years.size() == 2u);
  // 2026: $50,000 * 4% = $2,000 interest -> balance $52,000, deferred $5,000 + $2,000 = $7,000; $0 federal interest!
  CHECK(rh.years[0].cash_buckets[1].interest == Money::dollars(2000));
  CHECK(rh.years[0].cash_buckets[1].withdrawal == Money{});
  CHECK(rh.years[0].cash_buckets[1].redeemed_interest == Money{});
  CHECK(rh.years[0].cash_buckets[1].deferred_interest_end == Money::dollars(7000));
  CHECK(rh.years[0].cash_buckets[1].end == Money::dollars(52000));
  CHECK(rh.years[0].household.income.taxable_interest == Money{});
  CHECK(rh.years[0].household.income.us_government_interest == Money{});
  // 2027: $52,000 * 4% = $2,080 -> balance $54,080, deferred $9,080; still $0 federal interest!
  CHECK(rh.years[1].cash_buckets[1].interest == Money::dollars(2080));
  CHECK(rh.years[1].cash_buckets[1].redeemed_interest == Money{});
  CHECK(rh.years[1].cash_buckets[1].deferred_interest_end == Money::dollars(9080));
  CHECK(rh.years[1].cash_buckets[1].end == Money::dollars(54080));
  CHECK(rh.years[1].household.income.taxable_interest == Money{});

  // 2. Full redemption in a single year: I-bond ($20,000 balance, $5,000 accrued_interest, 0% rate)
  //    with $100,000 Roth (drawn to exact cents after cash). Spending = $65,000 with $40,000 pension ->
  //    drains exact $20,000 I-bond, recognizing exact $5,000 federal taxable interest AND $5,000 US gov interest (WI-exempt).
  const nlohmann::json full_doc = nlohmann::json::parse(R"({
    "start_year": 2026,
    "end_year": 2026,
    "filing_status": "single",
    "state": "us-wi",
    "people": [
      {"name": "Morgan", "birth_date": "1964-05-01", "traditional_balance": "0", "roth_balance": "100000"}
    ],
    "recurring_income": {"pensions_annuities": "40000"},
    "investment_return": "0.05",
    "ss_cola": "0.02",
    "spending": "65000",
    "spending_growth": "0",
    "cash_buckets": [
      {"name": "Series I Bonds", "balance": "20000", "accrued_interest": "5000", "interest_rate": "0",
       "tax_treatment": "i_bond", "withdrawal_priority": 1}
    ]
  })");
  const PlanResult rf = run_plan(plan_from_json(full_doc), retiretier::test::rules_dir());
  const auto& yf = rf.years[0];
  CHECK(yf.cash_buckets[0].withdrawal == Money::dollars(20000));
  CHECK(yf.cash_buckets[0].redeemed_interest == Money::dollars(5000));
  CHECK(yf.cash_buckets[0].deferred_interest_end == Money{});
  CHECK(yf.cash_buckets[0].end == Money{});
  CHECK(yf.household.income.taxable_interest == Money::dollars(5000));
  CHECK(yf.household.income.us_government_interest == Money::dollars(5000));
  REQUIRE(yf.state.has_value());
  CHECK(yf.state->subtraction_us_government_interest == Money::dollars(5000));
  CHECK(yf.unfunded == Money{});

  // 3. Partial redemption: $100,000 I-bond with $25,000 accrued_interest (25% interest share), 0% rate,
  //    $60,000 pension, $90,000 spending -> withdraws shortfall (> $30k because of federal tax on redeemed interest),
  //    and redeemed_interest == round(withdrawal * 25000 / 100000), self-consistent with federal tax!
  const nlohmann::json part_doc = nlohmann::json::parse(R"({
    "start_year": 2026,
    "end_year": 2026,
    "filing_status": "single",
    "state": "us-wi",
    "people": [
      {"name": "Morgan", "birth_date": "1964-05-01", "traditional_balance": "0", "roth_balance": "0"}
    ],
    "recurring_income": {"pensions_annuities": "60000"},
    "investment_return": "0.05",
    "ss_cola": "0.02",
    "spending": "90000",
    "spending_growth": "0",
    "cash_buckets": [
      {"name": "Series I Bonds", "balance": "100000", "accrued_interest": "25000", "interest_rate": "0",
       "tax_treatment": "i_bond", "withdrawal_priority": 1}
    ]
  })");
  const PlanResult rp = run_plan(plan_from_json(part_doc), retiretier::test::rules_dir());
  const auto& yp = rp.years[0];
  CHECK(yp.unfunded == Money{});
  CHECK(yp.cash_buckets[0].withdrawal > Money::dollars(30000));
  CHECK(yp.cash_buckets[0].withdrawal < Money::dollars(100000));
  // Pro-rata share is 25% of withdrawal (within 1 cent rounding).
  const Money expected_ri = Money::from_cents((yp.cash_buckets[0].withdrawal.cents() + 2) / 4);
  CHECK(yp.cash_buckets[0].redeemed_interest == expected_ri);
  CHECK(yp.household.income.taxable_interest == yp.cash_buckets[0].redeemed_interest);
  CHECK(yp.household.income.us_government_interest == yp.cash_buckets[0].redeemed_interest);
  CHECK(yp.cash_buckets[0].deferred_interest_end == Money::dollars(25000) - yp.cash_buckets[0].redeemed_interest);
  CHECK(yp.cash_buckets[0].end == Money::dollars(100000) - yp.cash_buckets[0].withdrawal);

  // 4. Combined ring-fence + I-bond: excluded from withdrawals, compounds tax-deferred untouched.
  nlohmann::json rf_ibond = full_doc;
  rf_ibond["cash_buckets"][0]["exclude_from_withdrawals"] = true;
  rf_ibond["cash_buckets"][0]["interest_rate"] = "0.05";
  const PlanResult rfi = run_plan(plan_from_json(rf_ibond), retiretier::test::rules_dir());
  CHECK(rfi.years[0].cash_buckets[0].withdrawal == Money{});
  CHECK(rfi.years[0].cash_buckets[0].redeemed_interest == Money{});
  CHECK(rfi.years[0].cash_buckets[0].deferred_interest_end == Money::dollars(6000));
  CHECK(rfi.years[0].cash_buckets[0].end == Money::dollars(21000));
  CHECK(rfi.years[0].household.income.taxable_interest == Money{});

  // 5. Validation checks.
  nlohmann::json bad = hold_doc;
  bad["cash_buckets"][1]["accrued_interest"] = "60000";  // > balance
  CHECK_THROWS_AS(plan_from_json(bad), std::invalid_argument);

  bad["cash_buckets"][1]["accrued_interest"] = "-100";
  CHECK_THROWS_AS(plan_from_json(bad), std::invalid_argument);

  bad["cash_buckets"][1]["accrued_interest"] = "1000";
  bad["cash_buckets"][1]["state_tax_exempt"] = true;  // invalid on i_bond
  CHECK_THROWS_AS(plan_from_json(bad), std::invalid_argument);

  nlohmann::json bad_ord = hold_doc;
  bad_ord["cash_buckets"][0]["accrued_interest"] = "100";  // invalid on ordinary
  CHECK_THROWS_AS(plan_from_json(bad_ord), std::invalid_argument);

  nlohmann::json bad_brok = hold_doc;
  bad_brok["brokerage_buckets"] = nlohmann::json::array({
      {{"name", "Bad IBond"}, {"balance", "10000"}, {"interest_rate", "0.04"}, {"tax_treatment", "i_bond"}},
  });
  CHECK_THROWS_AS(plan_from_json(bad_brok), std::invalid_argument);
}

TEST_CASE("plan: estate tax on a one-person estate", "[plan][estate]") {
  const auto balances = [](const PlanYear& y) {
    Money t;
    for (const auto& p : y.people) t += p.traditional_end + p.roth_end;
    return t;
  };
  const Decimal forty = Decimal::parse("0.40");
  // One person: the basic exclusion, published for 2026 and 2027.
  auto doc = single_doc();
  doc["people"][0]["traditional_balance"] = "16000000";
  auto r = run(doc);
  REQUIRE(r.years.size() == 2);
  const PlanYear& y0 = r.years[0];
  CHECK(y0.estate_exclusion == Money::dollars(15'000'000));
  CHECK(r.years[1].estate_exclusion == Money::dollars(15'480'000));
  CHECK(y0.estate == balances(y0));
  CHECK(y0.estate_deductions == Money{});
  CHECK(y0.estate_taxable == y0.estate);
  // Both amounts are in the 40% row: the tax is 40% of the excess.
  CHECK(y0.estate_tax == multiply(y0.estate - Money::dollars(15'000'000), forty));
  CHECK(r.years[1].estate_tax == multiply(r.years[1].estate - Money::dollars(15'480'000), forty));
  REQUIRE(r.estate_over_exclusion_from);
  CHECK(*r.estate_over_exclusion_from == 2026);
  CHECK(r.ending_estate == r.years[1].estate);
  CHECK(r.ending_estate_tax == r.years[1].estate_tax);
  CHECK(has_note(y0, "estate tax: " + y0.estate_tax.to_string() + " if the estate passed at year-end: estate of " +
                         y0.estate.to_string() + ", taxable estate " + y0.estate.to_string() +
                         "; the unified credit covers 15000000.00 (15000000.00 exclusion); top rate 40%; " +
                         y0.estate_tax_on_ird.to_string() +
                         " of it is due to the traditional balances, which heirs deduct as they take them out (IRC "
                         "691(c)); a planning estimate: see an estate attorney"));
  // Without the traditional balance the estate is under the exclusion: all
  // of the tax is due to it.
  CHECK(y0.estate_tax_on_ird == y0.estate_tax);

  // Under it: no tax, no note, no flag; the figures are still reported.
  doc["people"][0]["traditional_balance"] = "400000";
  r = run(doc);
  CHECK_FALSE(r.estate_over_exclusion_from);
  CHECK_FALSE(has_note(r.years[0], "estate tax"));
  CHECK(r.years[0].estate_tax == Money{});
  CHECK(r.years[0].estate == balances(r.years[0]));

  // Other assets, grown each year, count too.
  doc["estate"] = {{"other_assets", "15000000"}, {"growth", "0.03"}};
  r = run(doc);
  CHECK(r.years[0].estate == balances(r.years[0]) + Money::dollars(15'000'000));
  CHECK(r.years[1].estate == balances(r.years[1]) + Money::dollars(15'450'000));
  CHECK(r.years[0].estate_tax == multiply(r.years[0].estate - Money::dollars(15'000'000), forty));
  CHECK(has_note(r.years[0], "(other assets 15000000.00), taxable estate"));

  // A late spouse's unused exclusion adds to a one-person plan's, up to
  // the basic exclusion (IRC 2010(c)(4)(A)).
  doc["estate"]["unused_exclusion_from_spouse"] = "5000000";
  r = run(doc);
  CHECK(r.years[0].estate_exclusion == Money::dollars(20'000'000));
  CHECK_FALSE(r.estate_over_exclusion_from);
  doc["estate"]["unused_exclusion_from_spouse"] = "16000000";
  r = run(doc);
  CHECK(r.years[0].estate_exclusion == Money::dollars(30'000'000));
}

TEST_CASE("plan: estate tax deductions for debts, expenses and charity", "[plan][estate]") {
  auto doc = single_doc();
  doc["people"][0]["traditional_balance"] = "400000";
  doc["spending"] = "0";
  doc["spending_growth"] = "0.02";
  doc["estate"] = {{"other_assets", "18000000"},
                   {"debts_and_expenses", "100000"},
                   {"charitable_bequest", "200000"},
                   {"charitable_share", "0.10"}};
  const auto r = run(doc);
  const PlanYear& y0 = r.years[0];
  REQUIRE(y0.estate_tax > Money{});
  const Money net = y0.estate - Money::dollars(100'000);
  const Money charity = Money::dollars(200'000) + multiply(net - Money::dollars(200'000), Decimal::parse("0.10"));
  CHECK(y0.estate_charity == charity);
  CHECK(y0.estate_deductions == Money::dollars(100'000) + charity);
  CHECK(y0.estate_taxable == y0.estate - y0.estate_deductions);
  CHECK(y0.estate_tax == multiply(y0.estate_taxable - Money::dollars(15'000'000), Decimal::parse("0.40")));
  CHECK(has_note(y0, ", less deductions of " + y0.estate_deductions.to_string() +
                         " (debts and expenses 100000.00, charity " + charity.to_string() + "), taxable estate"));
  // The amounts grow with spending_growth.
  const PlanYear& y1 = r.years[1];
  const Money net1 = y1.estate - Money::dollars(102'000);
  CHECK(y1.estate_charity == Money::dollars(204'000) + multiply(net1 - Money::dollars(204'000), Decimal::parse("0.10")));
  CHECK(r.ending_estate_charity == y1.estate_charity);

  // All to charity: no tax.
  doc["estate"]["charitable_share"] = "1";
  const auto all = run(doc);
  CHECK(all.years[0].estate_taxable == Money{});
  CHECK(all.years[0].estate_tax == Money{});
  CHECK_FALSE(all.estate_over_exclusion_from);
}

TEST_CASE("plan: the estate tax due to the traditional balance (IRC 691(c))", "[plan][estate][heir]") {
  const Decimal forty = Decimal::parse("0.40");
  auto doc = single_doc();
  doc["end_year"] = 2026;
  doc["spending"] = "0";
  doc["people"][0]["traditional_balance"] = "1000000";
  // Made-up: other assets put the estate over the exclusion with or
  // without the traditional balance, so all of it is taxed at 40%.
  doc["estate"] = {{"other_assets", "16000000"}};
  auto r = run(doc);
  const PlanYear& y = r.years[0];
  const Money trad = y.people[0].traditional_end;
  REQUIRE(y.estate_tax > Money{});
  CHECK(y.estate_tax_on_ird == multiply(trad, forty));
  CHECK(r.ending_estate_tax_on_ird == y.estate_tax_on_ird);
  // Heirs deduct it from what they take out (24% default rate).
  HeirEstateSummary h = heir_estate(plan_from_json(doc), r);
  CHECK(h.ird_deduction == y.estate_tax_on_ird);
  CHECK(h.traditional_heir_tax == multiply(trad - h.ird_deduction, Decimal::parse("0.24")));
  CHECK(h.net_after_tax_estate == h.gross_ending - h.traditional_heir_tax - h.estate_tax);

  // A charitable share is figured again without the traditional balance
  // (Reg. 1.691(c)-1(a)(2)): 90% of each dollar is taxed.
  doc["estate"] = {{"other_assets", "18000000"}, {"charitable_share", "0.10"}};
  r = run(doc);
  const Money expected = multiply(multiply(r.years[0].people[0].traditional_end, Decimal::parse("0.9")), forty);
  CHECK(r.years[0].estate_tax_on_ird >= expected - Money::from_cents(1));
  CHECK(r.years[0].estate_tax_on_ird <= expected + Money::from_cents(1));

  // Without the traditional balance the estate is under the exclusion: the
  // part of it over the exclusion is all that's due to it.
  doc["estate"] = {{"other_assets", "14500000"}};
  r = run(doc);
  REQUIRE(r.years[0].estate_tax > Money{});
  CHECK(r.years[0].estate_tax_on_ird == r.years[0].estate_tax);
  CHECK(r.years[0].estate_tax_on_ird < multiply(r.years[0].people[0].traditional_end, forty));

  // No estate tax: nothing to deduct.
  doc["estate"] = {{"other_assets", "1000000"}};
  r = run(doc);
  CHECK(r.years[0].estate_tax_on_ird == Money{});
  CHECK(heir_estate(plan_from_json(doc), r).ird_deduction == Money{});
}

TEST_CASE("plan: lifetime taxable gifts use up the exclusion", "[plan][estate]") {
  auto doc = single_doc();
  doc["people"][0]["traditional_balance"] = "400000";
  doc["estate"] = {{"other_assets", "13600000"}, {"prior_taxable_gifts", {{"Sam", "2000000"}}}};
  auto r = run(doc);
  const PlanYear& y0 = r.years[0];
  // Without the gifts the estate is under 15,000,000; with them, the
  // tentative tax on the estate plus the gifts is over the credit.
  REQUIRE(y0.estate < Money::dollars(15'000'000));
  CHECK(y0.estate_adjusted_taxable_gifts == Money::dollars(2'000'000));
  CHECK(y0.estate_tax == multiply(y0.estate + Money::dollars(2'000'000) - Money::dollars(15'000'000),
                                  Decimal::parse("0.40")));
  CHECK(has_note(y0, ", plus adjusted taxable gifts of 2000000.00;"));

  // Gifts over the exclusion: gift tax was due on the excess during life;
  // the estate tax is then the tentative tax on the estate over the gifts.
  doc["estate"]["prior_taxable_gifts"]["Sam"] = "16000000";
  r = run(doc);
  CHECK(r.years[0].estate_tax == multiply(r.years[0].estate, Decimal::parse("0.40")));
  CHECK(has_note(r.years[0], "the taxable gifts are over the exclusion, so gift tax was due on them during life "
                             "(not modeled)"));

  doc["estate"]["prior_taxable_gifts"] = {{"Nobody", "1"}};
  CHECK_THROWS_AS(plan_from_json(doc), std::invalid_argument);
  doc["estate"]["prior_taxable_gifts"] = {{"Sam", "-1"}};
  CHECK_THROWS_AS(plan_from_json(doc), std::invalid_argument);
}

TEST_CASE("plan: gifts over the annual exclusion are taxable gifts", "[plan][estate]") {
  auto doc = couple_doc();
  doc["end_year"] = 2027;
  doc["people"][0].erase("death_date");
  doc["spending"] = "0";
  doc["cash_balance"] = "500000";
  // Split between the two (IRC 2513): 50,000 each, less 2 x 19,000.
  doc["life_events"] = {{{"year", 2026}, {"kind", "gift"}, {"label", "Kids"}, {"amount", "100000"}, {"donees", 2}}};
  auto r = run(doc);
  CHECK(r.years[0].taxable_gifts == Money::dollars(24'000));
  CHECK(r.years[0].event_cash_out == Money::dollars(100'000));
  CHECK(has_note(r.years[0], "gift (Kids): 100000.00 to 2 people, split between Ash and Kit (IRC 2513); annual "
                             "exclusion 19000.00 a person; taxable gift: Ash 12000.00 (adjusted taxable gifts now "
                             "12000.00), Kit 12000.00 (adjusted taxable gifts now 12000.00)"));
  // Both living: the survivor (Kit) adds Ash's exclusion less Ash's gifts,
  // and Kit's own gifts count in Kit's estate.
  CHECK(r.years[0].estate_exclusion == Money::dollars(30'000'000 - 12'000));
  CHECK(r.years[0].estate_adjusted_taxable_gifts == Money::dollars(12'000));
  // 2027: the annual exclusion is 20,000.
  CHECK(r.years[1].estate_exclusion == Money::dollars(2 * 15'480'000 - 12'000));

  // From one giver, within the exclusion: no taxable gift.
  doc["life_events"][0]["donor"] = "Kit";
  doc["life_events"][0]["amount"] = "38000";
  r = run(doc);
  CHECK(r.years[0].taxable_gifts == Money{});
  CHECK(has_note(r.years[0], "gift (Kids): 38000.00 to 2 people from Kit; annual exclusion 19000.00 a person; no "
                             "taxable gift"));

  // Over the estate's exclusion, with gifts: the tax counts them.
  doc["people"][0]["traditional_balance"] = "31000000";
  doc["life_events"][0]["amount"] = "1038000";  // Kit gives 1,000,000 over the exclusions
  r = run(doc);
  const PlanYear& y0 = r.years[0];
  CHECK(y0.taxable_gifts == Money::dollars(1'000'000));
  CHECK(y0.estate_exclusion == Money::dollars(30'000'000));  // Ash gave nothing
  CHECK(y0.estate_tax == multiply(y0.estate + Money::dollars(1'000'000) - Money::dollars(30'000'000),
                                  Decimal::parse("0.40")));
  CHECK(has_note(y0, "(two 15000000.00 exclusions: the first spouse's unused part carries to the survivor only if "
                     "elected on an estate tax return at the first death)"));

  // Checked.
  doc["life_events"][0]["donor"] = "Nobody";
  CHECK_THROWS_AS(plan_from_json(doc), std::invalid_argument);
  doc["life_events"][0]["donor"] = "Kit";
  doc["life_events"][0]["donees"] = 0;
  CHECK_THROWS_AS(plan_from_json(doc), std::invalid_argument);
  doc["life_events"][0]["donees"] = 1;
  doc["life_events"][0]["kind"] = "one_off_expense";
  CHECK_THROWS_AS(plan_from_json(doc), std::invalid_argument);  // donor is only for a gift
}

TEST_CASE("plan: estate tax for a couple, before and after a death", "[plan][estate]") {
  auto doc = couple_doc();
  doc["end_year"] = 2027;
  doc["people"][0].erase("death_date");
  doc["people"][0]["traditional_balance"] = "20000000";
  // Both living: two exclusions, the first spouse's carried to the survivor.
  auto r = run(doc);
  CHECK(r.years[0].estate_exclusion == Money::dollars(30'000'000));
  CHECK(r.years[0].estate_tax == Money{});
  CHECK_FALSE(r.estate_over_exclusion_from);
  doc["people"][0]["traditional_balance"] = "31000000";
  r = run(doc);
  REQUIRE(r.estate_over_exclusion_from);
  CHECK(r.years[0].estate_tax ==
        multiply(r.years[0].estate - Money::dollars(30'000'000), Decimal::parse("0.40")));
  CHECK(has_note(r.years[0], "(two 15000000.00 exclusions: the first spouse's unused part carries to the survivor "
                             "only if elected on an estate tax return at the first death)"));
  // The first to die gave taxable gifts: less of their exclusion carries.
  doc["estate"] = {{"prior_taxable_gifts", {{"Ash", "4000000"}}}};
  r = run(doc);
  CHECK(r.years[0].estate_exclusion == Money::dollars(26'000'000));
  CHECK(r.years[0].estate_adjusted_taxable_gifts == Money{});
  CHECK(has_note(r.years[0], "(15000000.00 exclusion and the first spouse's unused 11000000.00 (after their taxable "
                             "gifts), carried to the survivor"));
  doc.erase("estate");

  // A death in 2026: the survivor's own plus the spouse's of the year of
  // death, which is not indexed after it.
  doc["people"][0]["death_date"] = "2026-04-20";
  r = run(doc);
  CHECK(r.years[0].estate_exclusion == Money::dollars(30'000'000));
  CHECK(r.years[1].estate_exclusion == Money::dollars(15'480'000 + 15'000'000));
  CHECK(has_note(r.years[1], "(15480000.00 exclusion and the spouse's unused 15000000.00)"));
  // With the deceased's gifts, the amount fixed at the death is less.
  doc["estate"] = {{"prior_taxable_gifts", {{"Ash", "4000000"}}}};
  r = run(doc);
  CHECK(r.years[1].estate_exclusion == Money::dollars(15'480'000 + 11'000'000));
  // A gift by the deceased after the year of death is refused.
  doc["spending"] = "0";
  doc["life_events"] = {{{"year", 2027}, {"kind", "gift"}, {"amount", "50000"}, {"donor", "Ash"}}};
  CHECK_THROWS_AS(plan_from_json(doc), std::invalid_argument);
  // Unnamed, after the death: the survivor gives it.
  doc["life_events"][0].erase("donor");
  r = run(doc);
  CHECK(has_note(r.years[1], "gift (gift): 50000.00 to 1 person from Kit; annual exclusion 20000.00 a person; "
                             "taxable gift: Kit 30000.00"));
  CHECK(r.years[1].estate_adjusted_taxable_gifts == Money::dollars(30'000));
}

TEST_CASE("plan: estate input is checked", "[plan][estate]") {
  auto doc = couple_doc();
  doc["estate"] = {{"unused_exclusion_from_spouse", "1000000"}};
  CHECK_THROWS_AS(run(doc), std::invalid_argument);  // a couple's is figured at the death
  doc["estate"] = {{"other_assets", "-1"}};
  CHECK_THROWS_AS(run(doc), std::invalid_argument);
  doc["estate"] = {{"other_assets", "5000000"}, {"growth", "-1"}};
  CHECK_THROWS_AS(run(doc), std::invalid_argument);  // other assets would turn negative
  doc["estate"]["growth"] = "-0.5";
  CHECK_NOTHROW(run(doc));
  doc["estate"] = {{"home", "500000"}};
  CHECK_THROWS_AS(plan_from_json(doc), std::invalid_argument);
  doc["estate"] = {{"charitable_share", "1.5"}};
  CHECK_THROWS_AS(plan_from_json(doc), std::invalid_argument);
  doc["estate"] = {{"debts_and_expenses", "-1"}};
  CHECK_THROWS_AS(plan_from_json(doc), std::invalid_argument);
}

TEST_CASE("plan: home sale IRC 121 exclusion MFJ under and over 500k", "[plan][real_estate]") {
  // Base MFJ couple plan with spending and cash.
  auto base_doc = couple_doc();
  base_doc["end_year"] = 2027;
  base_doc["people"][0].erase("death_date");
  base_doc["spending"] = "60000";
  base_doc["cash_balance"] = "100000";
  base_doc["cash_return"] = "0";
  const auto baseline = run(base_doc);

  // Case 1: Primary residence gain ($360K) under $500K MFJ exclusion -> $0 taxable gain.
  auto doc_under = base_doc;
  doc_under["life_events"] = nlohmann::json::array({
      {{"year", 2026},
       {"label", "Sell primary home"},
       {"kind", "home_sale"},
       {"sale_price", "700000"},
       {"adjusted_basis", "300000"},
       {"selling_costs", "40000"},
       {"primary_residence", true},
       {"section_121_eligible", true},
       {"destination", "cash"}},
  });
  Trace trace_under;
  const auto r_under = run_plan(plan_from_json(doc_under), test::rules_dir(), &trace_under);
  CHECK(r_under.years[0].home_sale_gain_excluded == Money::dollars(360'000));
  CHECK(r_under.years[0].home_sale_gain_taxable == Money{});
  CHECK(r_under.years[0].event_cash_in == Money::dollars(660'000));
  CHECK(r_under.years[0].federal.total_federal_tax() == baseline.years[0].federal.total_federal_tax());
  CHECK(r_under.years[0].cash_end == baseline.years[0].cash_end + Money::dollars(660'000));
  bool cited_joint = false;
  for (const auto& u : trace_under.uses()) {
    if (u.rule_id == "fed.home_sale.exclusion.joint") cited_joint = true;
  }
  CHECK(cited_joint);

  auto doc_over_base = [&]() { auto d = base_doc; d["state"] = "us-wi"; return d; };
  // Case 2: Primary residence gain ($740K) over $500K MFJ exclusion -> $240K taxable LTCG (+ NIIT + WI state).
  auto doc_over = base_doc;
  doc_over["life_events"] = nlohmann::json::array({
      {{"year", 2026},
       {"label", "Sell high-gain home"},
       {"kind", "home_sale"},
       {"sale_price", "1200000"},
       {"adjusted_basis", "400000"},
       {"selling_costs", "60000"},
       {"primary_residence", true},
       {"section_121_eligible", true},
       {"destination", "cash"}},
  });
  doc_over["state"] = "us-wi";
  const auto wi_base = run(doc_over_base());
  const auto r_over = run(doc_over);
  CHECK(r_over.years[0].home_sale_gain_excluded == Money::dollars(500'000));
  CHECK(r_over.years[0].home_sale_gain_taxable == Money::dollars(240'000));
  CHECK(r_over.years[0].event_cash_in == Money::dollars(1'140'000));
  // The taxable gain is in AGI; with Social Security, AGI can rise by more
  // than the gain itself (more of the benefits become taxable).
  CHECK(r_over.years[0].federal.agi >= wi_base.years[0].federal.agi + Money::dollars(240'000));
  CHECK(r_over.years[0].federal.total_federal_tax() > baseline.years[0].federal.total_federal_tax());
  CHECK(r_over.years[0].federal.niit > Money{});
  REQUIRE(r_over.years[0].state.has_value());
  CHECK(r_over.years[0].state->tax > wi_base.years[0].state->tax);

  // Case 3: Non-primary residence -> $0 exclusion, full $180K taxable LTCG.
  auto doc_non_primary = base_doc;
  doc_non_primary["life_events"] = nlohmann::json::array({
      {{"year", 2026},
       {"label", "Sell vacation cottage"},
       {"kind", "home_sale"},
       {"sale_price", "500000"},
       {"adjusted_basis", "300000"},
       {"selling_costs", "20000"},
       {"primary_residence", false},
       {"section_121_eligible", true},
       {"destination", "cash"}},
  });
  const auto r_non_primary = run(doc_non_primary);
  CHECK(r_non_primary.years[0].home_sale_gain_excluded == Money{});
  CHECK(r_non_primary.years[0].home_sale_gain_taxable == Money::dollars(180'000));

  // Case 4: Sale at a loss -> $0 gain, $0 exclusion, personal loss not deductible.
  auto doc_loss = base_doc;
  doc_loss["life_events"] = nlohmann::json::array({
      {{"year", 2026},
       {"label", "Sell at loss"},
       {"kind", "home_sale"},
       {"sale_price", "400000"},
       {"adjusted_basis", "450000"},
       {"selling_costs", "20000"},
       {"primary_residence", true},
       {"section_121_eligible", true}},
  });
  const auto r_loss = run(doc_loss);
  CHECK(r_loss.years[0].home_sale_gain_excluded == Money{});
  CHECK(r_loss.years[0].home_sale_gain_taxable == Money{});
  CHECK(r_loss.years[0].federal.agi == baseline.years[0].federal.agi);
}

TEST_CASE("plan: home sale IRC 121 exclusion single 250k", "[plan][real_estate]") {
  auto doc = couple_doc();
  doc["end_year"] = 2026;
  doc["filing_status"] = "single";
  doc["people"].erase(1);
  doc["people"][0].erase("death_date");
  doc["spending"] = "50000";
  doc["cash_balance"] = "100000";
  doc["life_events"] = nlohmann::json::array({
      {{"year", 2026},
       {"label", "Single primary sale"},
       {"kind", "home_sale"},
       {"sale_price", "650000"},
       {"adjusted_basis", "300000"},
       {"selling_costs", "30000"},
       {"primary_residence", true},
       {"section_121_eligible", true}},
  });
  Trace tr;
  const auto r = run_plan(plan_from_json(doc), test::rules_dir(), &tr);
  CHECK(r.years[0].home_sale_gain_excluded == Money::dollars(250'000));
  CHECK(r.years[0].home_sale_gain_taxable == Money::dollars(70'000));
  bool cited_other = false;
  for (const auto& u : tr.uses()) {
    if (u.rule_id == "fed.home_sale.exclusion.other") cited_other = true;
  }
  CHECK(cited_other);
}

TEST_CASE("plan: home purchase with mortgage amortization and brokerage funding", "[plan][real_estate]") {
  auto doc = couple_doc();
  doc["end_year"] = 2028;
  doc["people"][0].erase("death_date");
  doc["spending"] = "50000";
  doc["cash_balance"] = "80000";
  doc["cash_return"] = "0";
  doc["brokerage"] = {{"balance", "400000"}, {"basis", "200000"}, {"dividend_yield", "0"}, {"price_return", "0.05"}};
  doc["life_events"] = nlohmann::json::array({
      {{"year", 2026},
       {"label", "Buy retirement home"},
       {"kind", "home_purchase"},
       {"purchase_price", "600000"},
       {"down_payment", "120000"},
       {"closing_costs", "15000"},
       {"mortgage", {{"id", "new_home"}, {"principal", "480000"}, {"annual_rate", "0.06"}, {"term_years", 30}}}},
  });
  const auto r = run(doc);
  REQUIRE(r.years.size() == 3);
  CHECK(r.years[0].event_cash_out == Money::dollars(135'000));
  // Cash ($80K) was not enough for $135K closing + $50K spending + mortgage P&I -> brokerage was tapped.
  CHECK(r.years[0].brokerage_sale > Money{});
  CHECK(r.years[0].realized_gain > Money{});
  // Exact integer-cent amortization conservation each year.
  Money prev_bal = Money::dollars(480'000);
  for (const auto& y : r.years) {
    CHECK(y.mortgage_payment > Money{});
    CHECK(y.mortgage_payment == y.mortgage_interest + y.mortgage_principal);
    CHECK(prev_bal - y.mortgage_principal == y.mortgage_balance_end);
    CHECK(y.mortgage_balance_end < prev_bal);
    prev_bal = y.mortgage_balance_end;
  }
  CHECK(r.ending_mortgage_balance == r.years.back().mortgage_balance_end);
}

TEST_CASE("plan: downsizing (paired sale + purchase) and early mortgage payoff", "[plan][real_estate]") {
  auto doc = couple_doc();
  doc["end_year"] = 2028;
  doc["people"][0].erase("death_date");
  doc["spending"] = "60000";
  doc["cash_balance"] = "300000";
  doc["cash_return"] = "0";
  doc["mortgages"] = nlohmann::json::array({
      {{"id", "old_home"}, {"principal", "200000"}, {"annual_rate", "0.05"}, {"term_years", 15}},
  });
  // Year 1 (2026): scheduled P&I on old_home.
  // Year 2 (2027): sell old_home (pays off remaining mortgage) + buy smaller home for $500K cash + $10K closing.
  doc["life_events"] = nlohmann::json::array({
      {{"year", 2027},
       {"label", "Sell family home"},
       {"kind", "home_sale"},
       {"sale_price", "900000"},
       {"adjusted_basis", "350000"},
       {"selling_costs", "50000"},
       {"primary_residence", true},
       {"section_121_eligible", true},
       {"mortgage_id", "old_home"},
       {"destination", "cash"}},
      {{"year", 2027},
       {"label", "Buy downsized condo"},
       {"kind", "home_purchase"},
       {"purchase_price", "500000"},
       {"down_payment", "500000"},
       {"closing_costs", "10000"}},
  });
  const auto r = run(doc);
  REQUIRE(r.years.size() == 3);
  // Year 2026: mortgage amortizes normally.
  CHECK(r.years[0].mortgage_payment > Money{});
  CHECK(r.years[0].mortgage_balance_end > Money{});
  const Money bal_before_sale = r.years[0].mortgage_balance_end;
  // Year 2027: mortgage paid off at sale -> $0 P&I and $0 ending balance in 2027 and 2028.
  CHECK(r.years[1].mortgage_payment == Money{});
  CHECK(r.years[1].mortgage_balance_end == Money{});
  CHECK(r.years[2].mortgage_payment == Money{});
  CHECK(r.years[2].mortgage_balance_end == Money{});
  CHECK(r.years[1].home_sale_gain_excluded == Money::dollars(500'000));
  CHECK(r.years[1].home_sale_gain_taxable == Money{});
  CHECK(r.years[1].event_cash_in == Money::dollars(850'000) - bal_before_sale);
  CHECK(r.years[1].event_cash_out == Money::dollars(510'000));
  CHECK(r.ending_mortgage_balance == Money{});

  // Standalone early mortgage payoff in 2027 (no sale).
  auto doc_payoff = doc;
  doc_payoff["life_events"] = nlohmann::json::array({
      {{"year", 2027}, {"label", "Pay off mortgage early"}, {"kind", "mortgage_payoff"}, {"mortgage_id", "old_home"}},
  });
  const auto rp = run(doc_payoff);
  CHECK(rp.years[0].mortgage_payment > Money{});
  CHECK(rp.years[1].event_cash_out == rp.years[0].mortgage_balance_end);
  CHECK(rp.years[1].mortgage_payment == Money{});
  CHECK(rp.years[1].mortgage_balance_end == Money{});
  CHECK(rp.years[2].mortgage_payment == Money{});
}

TEST_CASE("plan: cash-to-brokerage deployment, one-off expense/inflow, real dollars, and report", "[plan][real_estate]") {
  auto doc = couple_doc();
  doc["end_year"] = 2027;
  doc["people"][0].erase("death_date");
  doc["spending"] = "50000";
  doc["cash_balance"] = "500000";
  doc["cash_return"] = "0";
  doc["brokerage"] = {{"balance", "200000"}, {"basis", "150000"}, {"dividend_yield", "0"}, {"price_return", "0.10"}};
  doc["life_events"] = nlohmann::json::array({
      {{"year", 2026}, {"label", "Deploy house fund"}, {"kind", "cash_to_brokerage"}, {"amount", "300000"}},
      {{"year", 2026}, {"label", "Kitchen remodel"}, {"kind", "one_off_expense"}, {"amount", "50000"}},
      {{"year", 2027}, {"label", "Family inheritance"}, {"kind", "one_off_inflow"}, {"amount", "150000"}, {"destination", "brokerage"}},
  });
  const Plan plan = plan_from_json(doc);
  const auto r = run_plan(plan, test::rules_dir());
  REQUIRE(r.years.size() == 2);
  // 2026: $300K cash->brokerage + $50K expense; brokerage grows from ($200K + $300K) * 1.10 = $550K; basis = $450K.
  CHECK(r.years[0].event_cash_out == Money::dollars(350'000));
  CHECK(r.years[0].event_brokerage_deposit == Money::dollars(300'000));
  CHECK(r.years[0].brokerage_sale == Money{});
  CHECK(r.years[0].brokerage_end == Money::dollars(550'000));
  CHECK(r.years[0].brokerage_basis_end == Money::dollars(450'000));
  // 2027: $150K inflow to brokerage -> ($550K + $150K) * 1.10 = $770K; basis = $600K.
  CHECK(r.years[1].event_brokerage_deposit == Money::dollars(150'000));
  CHECK(r.years[1].brokerage_end == Money::dollars(770'000));
  CHECK(r.years[1].brokerage_basis_end == Money::dollars(600'000));

  // Real-dollars deflation covers new fields.
  const auto real = to_start_year_dollars(plan, r, Decimal::parse("0.03"));
  CHECK(real.years[0].event_cash_out == r.years[0].event_cash_out);  // start year k = 0
  CHECK(real.years[1].event_brokerage_deposit < r.years[1].event_brokerage_deposit);  // k = 1

  // Report JSON & self-contained HTML include life-event fields and zero external links.
  const auto data = report_data({{"base", plan}}, {r});
  CHECK(data["plans"][0]["has_life_events"] == true);
  CHECK(data["plans"][0]["years"][0]["event_cash_out"] == Money::dollars(350'000).cents());
  CHECK(data["plans"][0]["years"][0]["event_brokerage_deposit"] == Money::dollars(300'000).cents());
  const std::string html = report_html(data);
  CHECK(html.find("Events net") != std::string::npos);
  CHECK(html.find("Deploy house fund") != std::string::npos);
}

TEST_CASE("plan: brokerage lots: average, fifo and hifo", "[plan][brokerage][lots]") {
  auto doc = single_doc();
  doc["end_year"] = 2026;
  doc["spending"] = "0";
  // Made-up lots: an old low-basis lot, one at cost, one under water
  // bought last year (short-term at the start of 2026).
  doc["brokerage"] = {{"price_return", "0"},
                      {"planned_sales", {{"2026", "30000"}}},
                      {"lots",
                       {{{"acquired", 2010}, {"balance", "50000"}, {"basis", "10000"}},
                        {{"acquired", 2024}, {"balance", "30000"}, {"basis", "30000"}},
                        {{"acquired", 2025}, {"balance", "20000"}, {"basis", "25000"}}}}};
  // Average cost (the default): 30,000 of 100,000 at basis 65,000.
  auto r = run(doc);
  CHECK(r.years[0].brokerage_sale == Money::dollars(30000));
  CHECK(r.years[0].realized_gain == Money::dollars(30000 - 19500));
  CHECK(r.years[0].realized_short_term_gain == Money{});
  CHECK(r.years[0].brokerage_basis_end == Money::dollars(65000 - 19500));

  // Fifo: the 2010 lot first.
  doc["brokerage"]["lot_method"] = "fifo";
  r = run(doc);
  CHECK(r.years[0].realized_gain == Money::dollars(30000 - 6000));
  CHECK(r.years[0].realized_short_term_gain == Money{});
  CHECK(r.years[0].brokerage_basis_end == Money::dollars(59000));

  // Hifo: the 2025 lot (cost 1.25 for its value), all of it, a short-term
  // loss; then 10,000 of the 2024 lot at cost.
  doc["brokerage"]["lot_method"] = "hifo";
  r = run(doc);
  const PlanYear& y = r.years[0];
  CHECK(y.realized_short_term_gain == Money::dollars(-5000));
  CHECK(y.realized_gain == Money{});
  CHECK(y.household.income.short_term_capital_gains == Money::dollars(-5000));
  CHECK(y.household.income.long_term_capital_gains == Money{});
  CHECK(y.brokerage_end == Money::dollars(70000));
  CHECK(y.brokerage_basis_end == Money::dollars(30000));

  // The lots' totals are the balance and basis; others given must agree.
  doc["brokerage"]["balance"] = "100000";
  CHECK_NOTHROW(plan_from_json(doc));
  doc["brokerage"]["balance"] = "90000";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("is not the lots' total of 100000.00"));
  doc["brokerage"].erase("balance");
  doc["brokerage"]["lots"][0]["acquired"] = 2026;
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("the year before start_year"));
  doc["brokerage"]["lots"][0]["acquired"] = 2010;
  doc["brokerage"]["lot_method"] = "lifo";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("expected average, fifo or hifo"));
  doc["brokerage"]["lot_method"] = "hifo";
  doc["brokerage"]["harvest_losses"] = "1.5";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("harvest_losses"));
}

TEST_CASE("plan: tax-loss harvesting at year-end", "[plan][brokerage][lots]") {
  auto doc = single_doc();
  doc["spending"] = "0";
  doc["brokerage"] = {{"price_return", "-0.20"},
                      {"lot_method", "fifo"},
                      {"harvest_losses", "0.05"},
                      {"lots", {{{"acquired", 2020}, {"balance", "100000"}, {"basis", "100000"}}}}};
  auto r = run(doc);
  const PlanYear& y0 = r.years[0];
  // Down 20%: a 20,000 long-term loss, harvested; the basis is the value.
  CHECK(y0.harvested_loss == Money::dollars(-20000));
  CHECK(y0.harvested_loss_short_term == Money{});
  CHECK(y0.household.income.long_term_capital_gains == Money::dollars(-20000));
  CHECK(y0.federal.capital_gain_or_loss == Money::dollars(-3000));
  CHECK(y0.brokerage_end == Money::dollars(80000));
  CHECK(y0.brokerage_basis_end == Money::dollars(80000));
  CHECK(has_note(y0, "brokerage: harvested a loss of 20000.00 at year-end, reinvested in a similar fund (not "
                     "substantially identical: no wash sale, IRC 1091)"));
  // 2027: the replacement, bought at the end of 2026, is down again and
  // held only a year: a short-term loss.
  const PlanYear& y1 = r.years[1];
  CHECK(y1.harvested_loss == Money::dollars(-16000));
  CHECK(y1.harvested_loss_short_term == Money::dollars(-16000));
  CHECK(has_note(y1, "brokerage: harvested a loss of 16000.00 (short-term 16000.00) at year-end"));

  // Average cost: the whole account, long-term.
  doc["brokerage"]["lot_method"] = "average";
  r = run(doc);
  CHECK(r.years[1].harvested_loss == Money::dollars(-16000));
  CHECK(r.years[1].harvested_loss_short_term == Money{});

  // Under the threshold: no harvest.
  doc["brokerage"]["price_return"] = "-0.03";
  r = run(doc);
  CHECK(r.years[0].harvested_loss == Money{});
  CHECK(r.years[0].brokerage_basis_end == Money::dollars(100000));
}

TEST_CASE("plan: tax-gain harvesting fills the 0% bracket", "[plan][brokerage][lots]") {
  auto doc = single_doc();
  doc["end_year"] = 2026;
  doc["spending"] = "0";
  doc["brokerage"] = {{"price_return", "0"},
                      {"harvest_gains", true},
                      {"lots", {{{"acquired", 2015}, {"balance", "200000"}, {"basis", "50000"}}}}};
  // Without harvesting, for comparison.
  auto plain = doc;
  plain["brokerage"].erase("harvest_gains");
  const auto r0 = run(plain);
  REQUIRE(r0.years[0].federal.taxable_income < Money::dollars(49450));

  const auto r = run(doc);
  const PlanYear& y = r.years[0];
  REQUIRE(y.harvested_gain > Money{});
  // Up to the top of the 0% bracket (single, 2026), to the dollar: taxable
  // income rises by at most $1.85 for each $1 of gain (Social Security).
  CHECK(y.federal.taxable_income <= Money::dollars(49450));
  CHECK(y.federal.taxable_income > Money::dollars(49450 - 2));
  CHECK(y.household.income.long_term_capital_gains == y.harvested_gain);
  CHECK(y.brokerage_end == Money::dollars(200000));
  CHECK(y.brokerage_basis_end == Money::dollars(50000) + y.harvested_gain);
  CHECK(has_note(y, "brokerage: harvested " + y.harvested_gain.to_string() +
                        " of long-term gain at year-end in the 0% bracket, bought back at once (basis raised)"));

  // A lot bought in the year is short-term at its end: not harvested for
  // gains (the 2015 lot here has none).
  doc["brokerage"]["lot_method"] = "fifo";
  doc["brokerage"]["price_return"] = "0.10";
  doc["brokerage"]["lots"][0] = {{"acquired", 2015}, {"balance", "1000"}, {"basis", "1100"}};
  doc["cash_balance"] = "200000";
  doc["life_events"] = {{{"year", 2026}, {"kind", "cash_to_brokerage"}, {"amount", "100000"}}};
  const auto short_lot = run(doc);
  CHECK(short_lot.years[0].brokerage_end == Money::dollars(111100));
  CHECK(short_lot.years[0].harvested_gain == Money{});
}

TEST_CASE("plan: brokerage bucket lots and harvesting", "[plan][brokerage][lots]") {
  auto doc = single_doc();
  doc["end_year"] = 2026;
  doc["spending"] = "0";
  doc["brokerage_buckets"] = {
      {{"name", "Index fund"},
       {"price_return", "-0.10"},
       {"lot_method", "hifo"},
       {"harvest_losses", "0"},
       {"lots",
        {{{"acquired", 2012}, {"balance", "60000"}, {"basis", "20000"}},
         {{"acquired", 2022}, {"balance", "40000"}, {"basis", "50000"}}}}},
      {{"name", "Treasury MMF"}, {"balance", "10000"}, {"tax_treatment", "treasury"}, {"interest_rate", "0.04"}}};
  auto r = run(doc);
  const auto& b = r.years[0].brokerage_buckets[0];
  // The 2022 lot ends at 36,000 against 50,000: harvested; the 2012 lot
  // (54,000 against 20,000) is not.
  CHECK(b.harvested_loss == Money::dollars(-14000));
  CHECK(b.end == Money::dollars(90000));
  CHECK(b.basis_end == Money::dollars(56000));
  CHECK(r.years[0].harvested_loss == Money::dollars(-14000));
  CHECK(has_note(r.years[0], "Index fund: harvested a loss of 14000.00 at year-end"));
  // Only a taxable equity bucket has lots.
  doc["brokerage_buckets"][1]["lot_method"] = "fifo";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("only for taxable_equity buckets"));
}

TEST_CASE("plan: no harvesting in the year of a death; lots step up", "[plan][brokerage][lots][survivor]") {
  auto doc = couple_doc();
  doc["end_year"] = 2027;
  doc["spending"] = "0";
  doc["brokerage"] = {{"price_return", "-0.10"},
                      {"lot_method", "fifo"},
                      {"harvest_losses", "0"},
                      {"step_up_at_death", "full"},
                      {"lots",
                       {{{"acquired", 2015}, {"balance", "50000"}, {"basis", "20000"}},
                        {{"acquired", 2021}, {"balance", "50000"}, {"basis", "70000"}}}}};
  const auto r = run(doc);
  // 2026, the year of Ash's death: no harvest; each lot steps up to its
  // value.
  CHECK(r.years[0].harvested_loss == Money{});
  CHECK(r.years[0].brokerage_basis_end == Money::dollars(90000));
  CHECK(has_note(r.years[0], "brokerage basis stepped up (full) to 90000.00 at year-end value"));
  // 2027: down again, harvested, long-term (inherited).
  CHECK(r.years[1].harvested_loss == Money::dollars(-9000));
  CHECK(r.years[1].harvested_loss_short_term == Money{});
}

TEST_CASE("plan: survivor benefit reduced before survivor full retirement age (annual amounts)",
          "[plan][survivor][social_security]") {
  // Made-up couple: Ash dies in 2026 with 30,000 a year; Kit, younger, has
  // no benefit of their own yet.
  auto doc = couple_doc();
  doc["end_year"] = 2034;
  doc["people"][1]["birth_date"] = "1966-07-15";
  doc["people"][1].erase("social_security_annual");
  doc["people"][1].erase("social_security_start_year");
  // Ash's benefit with COLAs in a year, from the same plan without the death.
  auto alive = doc;
  alive["people"][0].erase("death_date");
  const auto unreduced = run(alive);
  const auto full_in = [&](int year) { return unreduced.years[static_cast<std::size_t>(year - 2026)].people[0].social_security; };
  // The reduction for starting `early` months before survivor full
  // retirement age: 28.5% x early / 84 (60 to 67), rounded up to 10 cents.
  const auto reduced = [](Money full, int early) {
    const std::int64_t num = full.cents() * 285 * early;
    const std::int64_t den = 1000 * 84;
    const std::int64_t cut = (num + den * 10 - 1) / (den * 10) * 10;
    return full - Money::from_cents(cut);
  };

  // Kit is 60 from July 2026, so starts in January 2027, 78 months before
  // 67 (July 2033): reduced for all of them, the same share each year.
  auto r = run(doc);
  CHECK(r.years[1].people[1].social_security == reduced(full_in(2027), 78));
  CHECK(r.years[2].people[1].social_security == reduced(full_in(2028), 78));
  CHECK(has_note(r.years[1], "Kit takes the larger survivor benefit from 2027-01, " +
                                 reduced(full_in(2027), 78).to_string() + " a year (" + full_in(2027).to_string() +
                                 " reduced for 78 months before survivor full retirement age 67)"));

  // Waiting to 67: nothing until July 2033, then the full benefit.
  doc["people"][1]["survivor_benefit_age"] = "67";
  r = run(doc);
  CHECK(r.years[1].people[1].social_security == Money{});
  CHECK(r.years[6].people[1].social_security == Money{});  // 2032
  const Money half = full_in(2033) - Money::from_cents(full_in(2033).cents() / 2);
  CHECK(r.years[7].people[1].social_security == half);  // July to December
  CHECK(r.years[8].people[1].social_security == full_in(2034));
  CHECK(has_note(r.years[7], "Kit takes the larger survivor benefit from 2033-07, " + full_in(2033).to_string() + " a year"));

  // Under 60 at the death: from the month they reach 60, at the most reduction.
  doc["people"][1].erase("survivor_benefit_age");
  doc["people"][1]["birth_date"] = "1970-03-15";
  doc["end_year"] = 2031;
  r = run(doc);
  CHECK(r.years[3].people[1].social_security == Money{});  // 2029
  const Money at_60 = reduced(full_in(2030), 84);
  CHECK(r.years[4].people[1].social_security == Money::from_cents((at_60.cents() * 10 * 2 + 12) / 24));  // March on
  CHECK(r.years[5].people[1].social_security == reduced(full_in(2031), 84));

  // A larger own benefit: kept, and said so.
  doc["people"][1]["birth_date"] = "1966-07-15";
  doc["people"][1]["social_security_annual"] = "29000";
  doc["people"][1]["social_security_start_year"] = 2026;
  r = run(doc);
  CHECK(has_note(r.years[1], "Kit: own benefit is larger than the survivor benefit (2027-01)"));
  auto own_only = doc;
  own_only["people"][0].erase("death_date");
  CHECK(r.years[1].people[1].social_security == run(own_only).years[1].people[1].social_security);
}

TEST_CASE("plan: survivor benefit of a deceased who claimed early or hadn't claimed (annual amounts)",
          "[plan][survivor][social_security]") {
  // Made-up couple; Kit, past survivor full retirement age, has a small
  // benefit of their own.
  auto doc = couple_doc();
  doc["end_year"] = 2028;
  // Ash's annual amount with COLAs in a year, from the same plan without the
  // death and with the benefit started.
  const auto full_in = [&](const nlohmann::json& d, int year) {
    auto alive = d;
    alive["people"][0].erase("death_date");
    alive["people"][0]["social_security_start_year"] = 2016;
    return run(alive).years[static_cast<std::size_t>(year - 2026)].people[0].social_security;
  };
  const auto dime_down = [](std::int64_t cents) { return Money::from_cents(cents / 10 * 10); };

  // Claimed at 62 (born 1950-02-02, 62 in February 2012), 48 months early:
  // the full benefit is 4/3 of what they were paid, and the survivor gets
  // 82.5% of it.
  doc["people"][0]["birth_date"] = "1950-02-02";
  doc["people"][0]["social_security_start_year"] = 2012;
  const Money paid27 = full_in(doc, 2027);
  const Money pia27 = Money::from_cents((paid27.cents() * 4 + 1) / 3);
  auto r = run(doc);
  CHECK(r.years[1].people[1].social_security == dime_down(pia27.cents() * 825 / 1000));
  CHECK(has_note(r.years[1], "Kit takes the larger survivor benefit from 2027-01, "));
  CHECK(has_note(r.years[1], "(from Ash's full benefit of " + pia27.to_string() +
                                 "; they claimed early; limited to the larger of Ash's benefit and 82.5% of their full benefit)"));

  // Hadn't claimed, planning to at 70 in 2030 (FRA 67 in May 2027: 36
  // credits, 24%), and died before full retirement age: the full benefit.
  doc["people"][0]["birth_date"] = "1960-05-15";
  doc["people"][0]["social_security_start_year"] = 2030;
  const Money planned27 = full_in(doc, 2027);
  r = run(doc);
  CHECK(r.years[0].people[0].social_security == Money{});
  const Money pia = Money::from_cents((planned27.cents() * 100 + 62) / 124);
  CHECK(r.years[1].people[1].social_security == pia);
  CHECK(has_note(r.years[1], "(from Ash's full benefit of " + pia.to_string() + "; they hadn't claimed)"));
  CHECK(r.years[2].people[1].social_security > r.years[1].people[1].social_security);  // COLA
}

TEST_CASE("plan: spending guardrails", "[plan][guardrails]") {
  // Made-up: 40,000 a year from 400,000, growing 3%.
  auto doc = single_doc();
  doc["end_year"] = 2028;
  doc["spending"] = "40000";
  doc["spending_growth"] = "0.03";
  doc["spending_guardrails"] = {{"band", "0.20"}, {"adjustment", "0.10"}};
  const auto with_return = [&](const nlohmann::json& d, const char* r2026) {
    Plan p = plan_from_json(d);
    p.returns_by_year[2026] = YearReturns{Decimal::parse(r2026), Decimal{}, Decimal{}};
    return run_plan(p, test::rules_dir());
  };

  // On the plan's own returns nothing changes, even spending far too much:
  // guardrails answer returns other than the plan's.
  auto r = run(doc);
  CHECK(r.years[1].spending == Money::parse("41200"));
  CHECK(r.years[2].spending == Money::parse("42436"));
  auto lavish = doc;
  lavish["spending"] = "200000";
  CHECK(run(lavish).spending_cuts == 0);
  CHECK(with_return(doc, "0.04").spending_cuts == 0);

  // A 40% loss: 41,200 over what is left is well over 12%; cut by 10%, and
  // the cut amount grows from then on.
  r = with_return(doc, "-0.40");
  CHECK(r.years[0].spending == Money::parse("40000"));
  CHECK(r.years[1].spending == Money::parse("37080"));
  CHECK(has_note(r.years[1], "spending cut 10% to 37080.00 (withdrawal rate "));
  CHECK(has_note(r.years[1], " on the plan's own returns)"));
  CHECK(r.spending_cuts == 2);  // 2028 is still over the band, so cut again

  // A 60% gain: under 8%, raised by 10%.
  r = with_return(doc, "0.60");
  CHECK(r.years[1].spending == Money::parse("45320"));
  CHECK(has_note(r.years[1], "spending raised 10% to 45320.00"));

  // No raise after a losing year: 40,000 stays, then the cut.
  doc["spending_guardrails"]["no_raise_after_loss"] = true;
  r = with_return(doc, "-0.40");
  CHECK(r.years[1].spending == Money::parse("36000"));
  CHECK(has_note(r.years[1], "spending not raised after a year with a -40% investment return; spending cut 10% to 36000.00"));

  // Input checks.
  doc["spending_guardrails"]["band"] = "0";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("spending_guardrails.band: above 0 and below 1"));
  doc["spending_guardrails"] = nlohmann::json::object();  // 20% and 10% by default
  CHECK(plan_from_json(doc).spending_guardrails->band == Decimal::parse("0.2"));
  CHECK(plan_from_json(doc).spending_guardrails->adjustment == Decimal::parse("0.1"));
  doc["spending_guardrails"] = {{"band", "0.2"}, {"adjustment", "1"}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("spending_guardrails.adjustment: above 0 and below 1"));
  doc["spending_guardrails"] = {{"band", "0.2"}, {"adjustment", "0.1"}, {"no_raise_after_loss", "yes"}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("no_raise_after_loss: true or false"));
  doc["spending_guardrails"] = {{"band", "0.2"}, {"adjustment", "0.1"}};
  doc.erase("spending");
  doc.erase("spending_growth");
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("spending_guardrails need spending"));
}

TEST_CASE("plan: inflation by year", "[plan][inflation]") {
  // Made-up: everything assumes 2.5% inflation; 2028 has 8%.
  auto doc = single_doc();
  doc["end_year"] = 2030;
  doc["spending"] = "40000";
  doc["spending_growth"] = "0.025";
  doc["ss_cola"] = "0.025";
  doc["inflation"] = "0.025";
  doc["rules_growth"] = {{"cpi_u", "0.025"}, {"chained_cpi_u", "0.025"}};
  const auto steady = run(doc);
  doc["inflation_by_year"] = {{"2028", "0.08"}};
  const auto r = run(doc);
  const auto grown = [](Money m, const char* rate) { return m + multiply(m, Decimal::parse(rate)); };
  // Through 2028 nothing changes; growing into 2029, 8% instead of 2.5%.
  CHECK(r.years[2].spending == steady.years[2].spending);
  CHECK(r.years[3].spending == grown(r.years[2].spending, "0.08"));
  CHECK(r.years[4].spending == grown(r.years[3].spending, "0.025"));
  CHECK(r.years[3].people[0].social_security == grown(r.years[2].people[0].social_security, "0.08"));
  // 2029's projected rules are indexed by it too.
  CHECK(r.years[3].federal.standard_deduction > steady.years[3].federal.standard_deduction);
  CHECK(r.years[2].federal.standard_deduction == steady.years[2].federal.standard_deduction);

  // 2026's inflation moves spending into 2027, but 2027's COLA is published.
  doc["inflation_by_year"] = {{"2026", "0.08"}};
  const auto early = run(doc);
  CHECK(early.years[1].spending == grown(early.years[0].spending, "0.08"));
  CHECK(early.years[1].people[0].social_security == steady.years[1].people[0].social_security);

  // Input checks.
  doc["inflation_by_year"] = {{"2031", "0.03"}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("inflation_by_year 2031: not a plan year"));
  doc["inflation_by_year"] = {{"2027", "-0.6"}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("above -50%"));
  doc["inflation_by_year"] = {{"20x7", "0.03"}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("is not a year"));
}

TEST_CASE("plan: guardrails with inflation by year", "[plan][guardrails][inflation]") {
  // Made-up. Returns that match the plan's own at the inflation that
  // happened (a 5% return with 2.5% assumed is 10.12% in an 8% year) leave
  // spending alone.
  auto doc = single_doc();
  doc["end_year"] = 2030;
  doc["spending"] = "40000";
  doc["spending_growth"] = "0.025";
  doc["inflation"] = "0.025";
  doc["investment_return"] = "0.05";
  doc["rules_growth"] = {{"cpi_u", "0.025"}, {"chained_cpi_u", "0.025"}};
  doc["spending_guardrails"] = {{"band", "0.05"}, {"adjustment", "0.10"}};
  doc["inflation_by_year"] = {{"2027", "0.08"}, {"2028", "0.08"}};
  Plan p = plan_from_json(doc);
  for (int y = 2026; y <= 2030; ++y) {
    const Decimal i = p.inflation_by_year.count(y) ? p.inflation_by_year.at(y) : Decimal::parse("0.025");
    p.returns_by_year[y] = YearReturns{shifted_rate(Decimal::parse("0.05"), i, Decimal::parse("0.025")), Decimal{}, Decimal{}};
  }
  auto r = run_plan(p, test::rules_dir());
  CHECK(r.spending_cuts == 0);
  CHECK(r.spending_raises == 0);
  // The same returns with no inflation by year look like a windfall.
  p.inflation_by_year.clear();
  r = run_plan(p, test::rules_dir());
  CHECK(r.spending_raises > 0);
}

TEST_CASE("a variant's description is its note", "[plan][variants]") {
  std::ifstream in(std::string(RETIRETIER_SOURCE_DIR) + "/docs/example-compare.json");
  auto doc = nlohmann::json::parse(in);
  doc["description"] = "the base";
  doc["variants"][1]["description"] = "a note";
  const auto plans = retiretier::plans_from_json(doc);
  CHECK(plans[0].note == "the base");
  CHECK(plans[1].note.empty());
  CHECK(plans[2].note == "a note");
  doc["variants"][1]["description"] = 3;
  CHECK_THROWS_AS(retiretier::plans_from_json(doc), std::invalid_argument);
}

TEST_CASE("a variant can become the base plan without changing any plan", "[plan][variants]") {
  using nlohmann::json;
  // What each plan in a document says, by name.
  const auto said = [](const json& doc) {
    std::map<std::string, json> out;
    json base = doc;
    for (const char* key : {"name", "description", "variants"}) base.erase(key);
    out[doc.value("name", std::string("base"))] = base;
    for (const auto& v : doc["variants"]) {
      json plan = base;
      plan.merge_patch(v.value("patch", json::object()));
      out[v["name"]] = plan;
    }
    return out;
  };
  for (const char* file : {"example-compare", "example-aca", "example-brokerage", "example-guardrails",
                           "example-asset-mix", "example-stress"}) {
    std::ifstream in(std::string(RETIRETIER_SOURCE_DIR) + "/docs/" + file + ".json");
    const json doc = json::parse(in);
    for (std::size_t i = 0; i < doc["variants"].size(); ++i) {
      INFO(file << " variant " << i);
      const json swapped = retiretier::with_variant_as_base(doc, i);
      CHECK(swapped["name"] == doc["variants"][i]["name"]);
      CHECK(swapped["variants"][i]["name"] == doc["name"]);
      CHECK(said(swapped) == said(doc));
      CHECK_NOTHROW(retiretier::plans_from_json(swapped));
      // And back again.
      CHECK(said(retiretier::with_variant_as_base(swapped, i)) == said(doc));
    }
    CHECK_THROWS_AS(retiretier::with_variant_as_base(doc, doc["variants"].size()), std::invalid_argument);
  }

  // Notes go with their plans; a removed object comes back whole.
  const json doc = {{"name", "now"},
                    {"description", "n"},
                    {"a", {{"x", 1}, {"y", 2}}},
                    {"variants", {{{"name", "without"}, {"description", "w"}, {"patch", {{"a", nullptr}}}},
                                  {{"name", "part"}, {"patch", {{"a", {{"x", nullptr}}}}}}}}};
  const json swapped = retiretier::with_variant_as_base(doc, 0);
  CHECK(swapped["description"] == "w");
  CHECK(swapped["variants"][0]["description"] == "n");
  CHECK(said(swapped) == said(doc));
  // null in the base can't be written as a patch.
  json with_null = doc;
  with_null["a"]["z"] = nullptr;
  CHECK_THROWS_AS(retiretier::with_variant_as_base(with_null, 0), std::invalid_argument);
}
