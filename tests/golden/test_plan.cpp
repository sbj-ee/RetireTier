// Golden multi-year plan: the engine against an independent reference.
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "../test_support.hpp"
#include "retiretier/plan.hpp"

using namespace retiretier;

TEST_CASE("plan: Wisconsin couple 2026-2028, fill 12% within IRMAA tier 0", "[golden][plan]") {
  const auto doc = test::read_json(test::source_dir() / "tests/golden/plan/wisconsin-couple-2026-2028.json");
  const Plan plan = plan_from_json(doc["plan"]);
  Trace trace;
  const PlanResult r = run_plan(plan, test::rules_dir(), &trace);
  const auto m = [](const nlohmann::json& j) { return Money::parse(j.get<std::string>()); };
  const auto& expected = doc["expected"]["years"];
  REQUIRE(r.years.size() == expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const auto& e = expected[i];
    const PlanYear& y = r.years[i];
    INFO("year " << y.year);
    REQUIRE(y.year == e["year"].get<int>());
    for (std::size_t p = 0; p < y.people.size(); ++p) {
      const auto& py = y.people[p];
      INFO(py.name);
      CHECK(py.social_security == m(e["ss"][py.name]));
      CHECK(py.rmd == m(e["rmd"][py.name]));
      CHECK(py.withdrawal == py.rmd);
      CHECK(py.conversion == m(e["conversion_from"][py.name]));
      CHECK(py.traditional_end == m(e["traditional_end"][py.name]));
      CHECK(py.roth_end == m(e["roth_end"][py.name]));
    }
    CHECK(y.household.income.roth_conversions == m(e["conversion"]));
    CHECK(y.federal.taxable_social_security == m(e["taxable_ss"]));
    CHECK(y.federal.agi == m(e["agi"]));
    CHECK(y.federal.taxable_income == m(e["federal_taxable_income"]));
    CHECK(y.federal.federal_income_tax == m(e["federal_tax"]));
    CHECK(y.federal.irmaa_magi == m(e["irmaa_magi"]));
    REQUIRE(y.state);
    CHECK(y.state->wisconsin_income == m(e["wi_income"]));
    CHECK(y.state->standard_deduction == m(e["wi_standard_deduction"]));
    CHECK(y.state->tax == m(e["wi_tax"]));
    for (const auto& py : y.people) {
      REQUIRE(py.irmaa.computed());
      CHECK(py.irmaa.year().tier == e["irmaa_tier"].get<int>());
    }
    CHECK(y.irmaa_surcharge == m(e["irmaa_surcharge"]));
    CHECK_FALSE(y.irmaa_unknown);
    CHECK(y.total_tax == m(e["total_tax"]));
    CHECK(y.conversion_stopped_by == "bracket");
  }
  CHECK(r.total == m(doc["expected"]["total_tax"]));
  CHECK(r.years[0].federal_rules == "published");
  CHECK(r.years[2].federal_rules == "projected from 2027");
  CHECK(r.years[1].ss_cola_published);
  CHECK_FALSE(r.years[2].ss_cola_published);
  CHECK(r.any_projected_rules);
  CHECK(trace.any_projected());
}

TEST_CASE("plan: Wisconsin gifts over 50% of AGI, its carryovers, mortgage interest and IRC 68",
          "[golden][plan][wisconsin]") {
  const auto doc = test::read_json(test::source_dir() / "tests/golden/plan/wisconsin-gifts-2026-2028.json");
  const PlanResult r = run_plan(plan_from_json(doc["plan"]), test::rules_dir());
  const auto m = [](const nlohmann::json& j) { return Money::parse(j.get<std::string>()); };
  const auto& expected = doc["expected"]["years"];
  REQUIRE(r.years.size() == expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const auto& e = expected[i];
    const PlanYear& y = r.years[i];
    INFO("year " << y.year);
    REQUIRE(y.year == e["year"].get<int>());
    CHECK(y.federal.agi == m(e["agi"]));
    CHECK(y.federal.itemized == e["federal_itemized"].get<bool>());
    CHECK(y.federal.taxable_income == m(e["federal_taxable_income"]));
    CHECK(y.federal.federal_income_tax == m(e["federal_tax"]));
    CHECK(y.federal.niit == m(e["niit"]));
    CHECK(y.charitable_carryover_next.empty());
    REQUIRE(y.state);
    const auto& w = *y.state;
    CHECK(w.wisconsin_income == m(e["wi_income"]));
    CHECK(w.tax_before_credits == m(e["wi_tax_before_credits"]));
    CHECK(w.gifts_allowed == m(e["wi_gifts_allowed"]));
    CHECK(w.gifts_over_limit == m(e["wi_gifts_over_limit"]));
    CHECK(w.gifts_carryover_used == m(e["wi_gifts_carryover_used"]));
    CHECK(w.gifts_carryover_expired == m(e["wi_gifts_carryover_expired"]));
    const auto& next = e["wi_gifts_carryover_next"];
    REQUIRE(y.wi_charitable_carryover_next.size() == next.size());
    for (const auto& c : y.wi_charitable_carryover_next) {
      INFO("carried from " << c.year);
      REQUIRE(next.contains(std::to_string(c.year)));
      CHECK(c.amount == m(next[std::to_string(c.year)]));
    }
    CHECK(w.itemized_limitation == m(e["wi_itemized_limitation"]));
    REQUIRE(w.itemized_limitation_share);
    CHECK(*w.itemized_limitation_share == Decimal::parse(e["wi_itemized_limitation_share"].get<std::string>()));
    CHECK(w.itemized_total == m(e["wi_itemized_total"]));
    CHECK(w.itemized_deduction_credit == m(e["wi_itemized_deduction_credit"]));
    CHECK(w.tax == m(e["wi_tax"]));
    CHECK(y.irmaa_surcharge == m(e["irmaa_surcharge"]));
    CHECK(y.total_tax == m(e["total_tax"]));
  }
  CHECK(r.total == m(doc["expected"]["total_tax"]));
}

TEST_CASE("plan: federal gifts over 60% of AGI, the floor carried, carryovers", "[golden][plan][charitable]") {
  const auto doc = test::read_json(test::source_dir() / "tests/golden/plan/federal-gifts-2026-2028.json");
  const PlanResult r = run_plan(plan_from_json(doc["plan"]), test::rules_dir());
  const auto m = [](const nlohmann::json& j) { return Money::parse(j.get<std::string>()); };
  const auto same_carryover = [&](const std::vector<CharitableCarryover>& got, const nlohmann::json& want) {
    REQUIRE(got.size() == want.size());
    for (const auto& c : got) {
      INFO("carried from " << c.year);
      REQUIRE(want.contains(std::to_string(c.year)));
      CHECK(c.amount == m(want[std::to_string(c.year)]));
    }
  };
  const auto& expected = doc["expected"]["years"];
  REQUIRE(r.years.size() == expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const auto& e = expected[i];
    const PlanYear& y = r.years[i];
    INFO("year " << y.year);
    REQUIRE(y.year == e["year"].get<int>());
    CHECK(y.federal.agi == m(e["agi"]));
    CHECK(y.federal.itemized == e["federal_itemized"].get<bool>());
    REQUIRE(y.federal.schedule_a);
    const auto& a = *y.federal.schedule_a;
    CHECK(a.gifts_over_limit == m(e["gifts_over_limit"]));
    CHECK(a.gifts_carryover_used == m(e["gifts_carryover_used"]));
    CHECK(a.gifts_carryover_expired == m(e["gifts_carryover_expired"]));
    CHECK(a.gifts_floor == m(e["gifts_floor"]));
    CHECK(a.gifts_floor_carried == m(e["gifts_floor_carried"]));
    CHECK(a.gifts_deducted == m(e["gifts_deducted"]));
    {
      INFO("federal carryover");
      same_carryover(y.charitable_carryover_next, e["gifts_carryover_next"]);
    }
    CHECK(y.federal.taxable_income == m(e["federal_taxable_income"]));
    CHECK(y.federal.federal_income_tax == m(e["federal_tax"]));
    CHECK(y.federal.niit == m(e["niit"]));
    REQUIRE(y.state);
    const auto& w = *y.state;
    CHECK(w.gifts_allowed == m(e["wi_gifts_allowed"]));
    CHECK(w.gifts_carryover_used == m(e["wi_gifts_carryover_used"]));
    CHECK(w.gifts_carryover_expired == m(e["wi_gifts_carryover_expired"]));
    {
      INFO("Wisconsin carryover");
      same_carryover(y.wi_charitable_carryover_next, e["wi_gifts_carryover_next"]);
    }
    CHECK(w.itemized_deduction_credit == m(e["wi_itemized_deduction_credit"]));
    CHECK(w.tax == m(e["wi_tax"]));
    CHECK(y.irmaa_surcharge == m(e["irmaa_surcharge"]));
    CHECK(y.total_tax == m(e["total_tax"]));
  }
  CHECK(r.total == m(doc["expected"]["total_tax"]));
}

TEST_CASE("plan: federal AMT on large gains waives Wisconsin's IRC 68 limitation", "[golden][plan][amt]") {
  const auto doc = test::read_json(test::source_dir() / "tests/golden/plan/amt-2026-2028.json");
  const PlanResult r = run_plan(plan_from_json(doc["plan"]), test::rules_dir());
  const auto m = [](const nlohmann::json& j) { return Money::parse(j.get<std::string>()); };
  const auto& expected = doc["expected"]["years"];
  REQUIRE(r.years.size() == expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const auto& e = expected[i];
    const PlanYear& y = r.years[i];
    INFO("year " << y.year);
    REQUIRE(y.year == e["year"].get<int>());
    CHECK(y.brokerage_sale == m(e["brokerage_sale"]));
    CHECK(y.realized_gain == m(e["realized_gain"]));
    CHECK(y.federal.agi == m(e["agi"]));
    CHECK(y.federal.itemized == e["federal_itemized"].get<bool>());
    CHECK(y.federal.taxable_income == m(e["federal_taxable_income"]));
    CHECK(y.federal.federal_income_tax == m(e["federal_income_tax"]));
    CHECK(y.federal.amt.amti == m(e["amt_income"]));
    CHECK(y.federal.amt.exemption == m(e["amt_exemption"]));
    CHECK(y.federal.amt.amt == m(e["amt"]));
    CHECK(y.federal.niit == m(e["niit"]));
    REQUIRE(y.state);
    const auto& w = *y.state;
    CHECK(w.itemized_limitation_waived == (y.federal.amt.amt > Money{}));
    const auto has_note = [&](const std::string& start) {
      for (const auto& n : y.notes) {
        if (n.rfind(start, 0) == 0) return true;
      }
      return false;
    };
    CHECK(has_note("AMT " + y.federal.amt.amt.to_string() + ": AMT income"));
    CHECK(has_note("Wisconsin IRC 68 limitation waived: federal AMT is owed"));
    CHECK_FALSE(has_note("Wisconsin IRC 68 limitation: AGI over"));
    CHECK(w.itemized_limitation == m(e["wi_itemized_limitation"]));
    CHECK(w.itemized_total == m(e["wi_itemized_total"]));
    CHECK(w.itemized_deduction_credit == m(e["wi_itemized_deduction_credit"]));
    CHECK(w.tax == m(e["wi_tax"]));
    CHECK(y.total_tax == m(e["total_tax"]));
    CHECK(y.cash_end == m(e["cash_end"]));
    CHECK(y.brokerage_end == m(e["brokerage_end"]));
  }
  CHECK(r.total == m(doc["expected"]["total_tax"]));
}

TEST_CASE("plan: a $1M position sold in one year or over three", "[golden][plan][amt][brokerage]") {
  const auto doc = test::read_json(test::source_dir() / "tests/golden/plan/planned-sales-2026-2028.json");
  const auto m = [](const nlohmann::json& j) { return Money::parse(j.get<std::string>()); };
  nlohmann::json spread = doc["plan"];
  spread.merge_patch(doc["three_years"]);
  for (const auto& [name, plan] : {std::pair{"one_year", doc["plan"]}, std::pair{"three_years", spread}}) {
    INFO(name);
    const PlanResult r = run_plan(plan_from_json(plan), test::rules_dir());
    const auto& expected = doc["expected"][name];
    REQUIRE(r.years.size() == expected["years"].size());
    for (std::size_t i = 0; i < r.years.size(); ++i) {
      const auto& e = expected["years"][i];
      const PlanYear& y = r.years[i];
      INFO("year " << y.year);
      REQUIRE(y.year == e["year"].get<int>());
      CHECK(y.planned_sale == m(e["planned_sale"]));
      CHECK(y.brokerage_sale == m(e["brokerage_sale"]));
      CHECK(y.realized_gain == m(e["realized_gain"]));
      CHECK(y.federal.agi == m(e["agi"]));
      CHECK(y.federal.federal_income_tax == m(e["federal_income_tax"]));
      CHECK(y.federal.amt.amt == m(e["amt"]));
      CHECK(y.federal.niit == m(e["niit"]));
      REQUIRE(y.state);
      CHECK(y.state->tax == m(e["wi_tax"]));
      CHECK(y.total_tax == m(e["total_tax"]));
      CHECK(y.cash_end == m(e["cash_end"]));
      CHECK(y.brokerage_end == m(e["brokerage_end"]));
      CHECK(y.brokerage_basis_end == m(e["brokerage_basis_end"]));
    }
    CHECK(r.total == m(expected["total_tax"]));
  }
  // The planning point: AMT in the one-year sale only.
  CHECK(Money::parse(doc["expected"]["one_year"]["years"][0]["amt"].get<std::string>()) > Money{});
  for (const auto& y : doc["expected"]["three_years"]["years"]) CHECK(y["amt"] == "0.00");
}

TEST_CASE("plan: death in 2026, survivor, spending, QCDs", "[golden][plan]") {
  const auto doc = test::read_json(test::source_dir() / "tests/golden/plan/survivor-spending-2026-2028.json");
  const PlanResult r = run_plan(plan_from_json(doc["plan"]), test::rules_dir());
  const auto m = [](const nlohmann::json& j) { return Money::parse(j.get<std::string>()); };
  const auto& expected = doc["expected"]["years"];
  REQUIRE(r.years.size() == expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const auto& e = expected[i];
    const PlanYear& y = r.years[i];
    INFO("year " << y.year);
    CHECK(status_key(y.filing.status) == e["filing"].get<std::string>());
    CHECK(y.spending == m(e["spending"]));
    CHECK(y.household.income.social_security_benefits == m(e["social_security"]));
    Money spending_withdrawal, traditional_end, roth_end;
    for (const auto& py : y.people) {
      INFO(py.name);
      if (e["rmd"].contains(py.name)) {
        CHECK(py.alive);
        CHECK(py.rmd == m(e["rmd"][py.name]));
        CHECK(py.qcd == m(e["qcd"][py.name]));
      } else {
        CHECK_FALSE(py.alive);
        CHECK(py.withdrawal == Money{});
      }
      spending_withdrawal += py.spending_withdrawal;
      traditional_end += py.traditional_end;
      roth_end += py.roth_end;
      CHECK(py.roth_withdrawal == Money{});
    }
    CHECK(spending_withdrawal == m(e["spending_withdrawal"]));
    CHECK(y.household.income.roth_conversions == m(e["conversion"]));
    CHECK(y.cash_interest == m(e["cash_interest"]));
    CHECK(y.federal.agi == m(e["agi"]));
    CHECK(y.federal.taxable_social_security == m(e["taxable_ss"]));
    CHECK(y.federal.taxable_income == m(e["federal_taxable_income"]));
    CHECK(y.federal.federal_income_tax == m(e["federal_tax"]));
    REQUIRE(y.state);
    CHECK(y.state->wisconsin_income == m(e["wi_income"]));
    CHECK(y.state->tax == m(e["wi_tax"]));
    CHECK(y.irmaa_surcharge == m(e["irmaa_surcharge"]));
    CHECK(y.total_tax == m(e["total_tax"]));
    CHECK(y.cash_end == m(e["cash_end"]));
    CHECK(traditional_end == m(e["traditional_end"]));
    CHECK(roth_end == m(e["roth_end"]));
    CHECK(y.unfunded == Money{});
  }
  CHECK(r.total == m(doc["expected"]["total_tax"]));
  CHECK(r.total_unfunded == Money{});
}

TEST_CASE("plan: brokerage first, fill 12%, gains and dividends", "[golden][plan]") {
  const auto doc = test::read_json(test::source_dir() / "tests/golden/plan/brokerage-2026-2028.json");
  const PlanResult r = run_plan(plan_from_json(doc["plan"]), test::rules_dir());
  const auto m = [](const nlohmann::json& j) { return Money::parse(j.get<std::string>()); };
  const auto& expected = doc["expected"]["years"];
  REQUIRE(r.years.size() == expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const auto& e = expected[i];
    const PlanYear& y = r.years[i];
    INFO("year " << y.year);
    Money rmd, spending_withdrawal, traditional_end, roth_end;
    for (const auto& py : y.people) {
      rmd += py.rmd;
      spending_withdrawal += py.spending_withdrawal;
      traditional_end += py.traditional_end;
      roth_end += py.roth_end;
    }
    CHECK(y.spending == m(e["spending"]));
    CHECK(y.household.income.social_security_benefits == m(e["social_security"]));
    CHECK(rmd == m(e["rmd"]));
    CHECK(y.dividends == m(e["dividends"]));
    CHECK(y.household.income.qualified_dividends == m(e["qualified_dividends"]));
    CHECK(y.cash_interest == m(e["cash_interest"]));
    CHECK(y.brokerage_sale == m(e["brokerage_sale"]));
    CHECK(y.realized_gain == m(e["realized_gain"]));
    CHECK(y.household.income.long_term_capital_gains == m(e["realized_gain"]));
    CHECK(spending_withdrawal == m(e["spending_withdrawal"]));
    CHECK(y.household.income.roth_conversions == m(e["conversion"]));
    CHECK(y.federal.agi == m(e["agi"]));
    CHECK(y.federal.taxable_social_security == m(e["taxable_ss"]));
    CHECK(y.federal.taxable_income == m(e["federal_taxable_income"]));
    CHECK(y.federal.ordinary_taxable_income == m(e["ordinary_taxable_income"]));
    CHECK(y.federal.federal_income_tax == m(e["federal_income_tax"]));
    CHECK(y.federal.niit == m(e["niit"]));
    REQUIRE(y.state);
    CHECK(y.state->subtraction_capital_gain == m(e["wi_capital_gain_subtraction"]));
    CHECK(y.state->wisconsin_income == m(e["wi_income"]));
    CHECK(y.state->tax == m(e["wi_tax"]));
    for (const auto& py : y.people) {
      REQUIRE(py.irmaa.computed());
      CHECK(py.irmaa.year().tier == e["irmaa_tier"].get<int>());
    }
    CHECK(y.irmaa_surcharge == m(e["irmaa_surcharge"]));
    CHECK(y.total_tax == m(e["total_tax"]));
    CHECK(y.cash_end == m(e["cash_end"]));
    CHECK(y.brokerage_end == m(e["brokerage_end"]));
    CHECK(y.brokerage_basis_end == m(e["brokerage_basis_end"]));
    CHECK(traditional_end == m(e["traditional_end"]));
    CHECK(roth_end == m(e["roth_end"]));
    CHECK(y.conversion_stopped_by == "bracket");
    CHECK(y.unfunded == Money{});
  }
  CHECK(r.total == m(doc["expected"]["total_tax"]));
  CHECK(r.ending_brokerage == m(expected.back()["brokerage_end"]));
}

TEST_CASE("plan: brokerage losses and carryovers 2026-2028", "[golden][plan][capital]") {
  const auto doc = test::read_json(test::source_dir() / "tests/golden/plan/brokerage-losses-2026-2028.json");
  const PlanResult r = run_plan(plan_from_json(doc["plan"]), test::rules_dir());
  const auto m = [](const nlohmann::json& j) { return Money::parse(j.get<std::string>()); };
  const auto& expected = doc["expected"]["years"];
  REQUIRE(r.years.size() == expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const auto& e = expected[i];
    const PlanYear& y = r.years[i];
    INFO("year " << y.year);
    Money conversion, traditional_end, roth_end;
    for (const auto& py : y.people) {
      conversion += py.conversion;
      traditional_end += py.traditional_end;
      roth_end += py.roth_end;
    }
    CHECK(y.brokerage_sale == m(e["brokerage_sale"]));
    CHECK(y.realized_gain == m(e["realized_gain"]));
    CHECK(y.federal.capital_gain_or_loss == m(e["capital_gain_or_loss"]));
    CHECK(y.capital_loss_carryover_next.long_term == m(e["carryover_long_next"]));
    CHECK(y.capital_loss_carryover_next.short_term == Money{});
    CHECK(y.state->capital_gain_or_loss == m(e["wi_capital_gain_or_loss"]));
    CHECK(y.capital_loss_carryover_next.wi_long_term == m(e["wi_carryover_long_next"]));
    CHECK(conversion == m(e["conversion"]));
    CHECK(y.federal.agi == m(e["agi"]));
    CHECK(y.federal.federal_income_tax == m(e["federal_income_tax"]));
    CHECK(y.federal.niit == m(e["niit"]));
    CHECK(y.state->tax == m(e["wi_tax"]));
    CHECK(y.total_tax == m(e["total_tax"]));
    CHECK(y.cash_end == m(e["cash_end"]));
    CHECK(y.brokerage_end == m(e["brokerage_end"]));
    CHECK(y.brokerage_basis_end == m(e["brokerage_basis_end"]));
    CHECK(traditional_end == m(e["traditional_end"]));
    CHECK(roth_end == m(e["roth_end"]));
  }
  CHECK(r.total == m(doc["expected"]["total_tax"]));
}

TEST_CASE("plan: Social Security by claiming age", "[golden][plan][ss]") {
  const auto doc = test::read_json(test::source_dir() / "tests/golden/plan/ss-claiming-2026.json");
  REQUIRE(doc["scenarios"].size() == 8);
  for (const auto& s : doc["scenarios"]) {
    INFO(s["name"].get<std::string>());
    nlohmann::json plan{{"start_year", s["start_year"]}, {"end_year", s["end_year"]},
                        {"filing_status", s["filing_status"]}, {"investment_return", "0"},
                        {"ss_cola", s["ss_cola"]}, {"people", nlohmann::json::array()}};
    const std::string status = s["filing_status"];
    plan["magi_history"] = {{"2024", {{"magi", "80000"}, {"filing_status", status}}},
                            {"2025", {{"magi", "80000"}, {"filing_status", status}}}};
    for (const auto& p : s["people"]) {
      nlohmann::json person{{"name", p["name"]}, {"birth_date", p["birth_date"]},
                            {"social_security_pia", p["pia"]}, {"social_security_claim_age", p["claim_age"]}};
      if (p.contains("death_date")) person["death_date"] = p["death_date"];
      if (p.contains("survivor_age")) person["survivor_benefit_age"] = p["survivor_age"];
      person["rmd_applicable_age"] = 73;  // needed for 1959 births; no balances, so no RMDs
      plan["people"].push_back(person);
    }
    const PlanResult r = run_plan(plan_from_json(plan), test::rules_dir());
    std::size_t checked = 0;
    for (const auto& y : r.years) {
      for (const auto& py : y.people) {
        const auto& by_year = s["expected"][py.name];
        const std::string key = std::to_string(y.year);
        if (!by_year.contains(key)) {
          CHECK(py.social_security == Money{});
          continue;
        }
        INFO(py.name << " " << y.year);
        CHECK(py.social_security == Money::parse(by_year[key].get<std::string>()));
        ++checked;
      }
    }
    CHECK(checked > 0);
  }
}

TEST_CASE("plan: Marketplace coverage and the premium tax credit", "[golden][plan][aca]") {
  const auto doc = test::read_json(test::source_dir() / "tests/golden/plan/aca-ptc-2026.json");
  REQUIRE(doc["scenarios"].size() == 7);
  const auto money = [](const nlohmann::json& v) { return Money::parse(v.get<std::string>()); };
  for (const auto& s : doc["scenarios"]) {
    INFO(s["name"].get<std::string>());
    auto plan = s["plan"];
    plan["investment_return"] = "0";
    plan["ss_cola"] = "0";
    const std::string status = plan["filing_status"];
    plan["magi_history"] = {{"2024", {{"magi", "50000"}, {"filing_status", status}}},
                            {"2025", {{"magi", "50000"}, {"filing_status", status}}}};
    const PlanResult r = run_plan(plan_from_json(plan), test::rules_dir());
    Money credit_total;
    for (const auto& y : r.years) {
      INFO(y.year);
      const auto& x = s["expected"][std::to_string(y.year)];
      for (const auto& py : y.people) {
        if (x["months"].contains(py.name)) CHECK(py.marketplace_months == x["months"][py.name].get<int>());
      }
      if (!x["covered"].get<bool>()) {
        CHECK_FALSE(y.premium_tax_credit.has_value());
        CHECK(y.health_premiums == Money{});
        continue;
      }
      REQUIRE(y.premium_tax_credit.has_value());
      const auto& p = *y.premium_tax_credit;
      CHECK(p.income_percent == x["income_percent"].get<int>());
      CHECK(p.enrollment_premiums == money(x["premiums"]));
      CHECK(p.credit == money(x["credit"]));
      CHECK(y.health_premiums == money(x["health"]));
      if (!x["figure"].is_null()) {
        CHECK(p.applicable_figure == Decimal::parse(x["figure"].get<std::string>()));
        CHECK(p.annual_contribution == money(x["annual_contribution"]));
        CHECK(p.monthly_contribution == money(x["monthly_contribution"]));
      } else {
        CHECK_FALSE(p.eligible);
      }
      if (x.contains("conversion")) {
        Money conversion;
        for (const auto& py : y.people) conversion += py.conversion;
        CHECK(conversion == money(x["conversion"]));
        CHECK(y.conversion_stopped_by == "aca");
      }
      credit_total += p.credit;
    }
    CHECK(r.total_premium_tax_credit == credit_total);
  }
}
