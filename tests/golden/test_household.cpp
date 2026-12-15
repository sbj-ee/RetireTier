// Constructed household golden test: the staggered-Medicare joint couple.
#include <catch2/catch_test_macros.hpp>

#include <map>
#include <string>

#include "../test_support.hpp"
#include "retiretier/household_tax.hpp"
#include "retiretier/irmaa.hpp"
#include "retiretier/medicare.hpp"
#include "retiretier/projection.hpp"
#include "retiretier/rmd.hpp"
#include "retiretier/wisconsin_tax.hpp"

using namespace retiretier;


TEST_CASE("staggered-Medicare joint couple", "[golden][household][irmaa]") {
  const auto doc = test::read_json(test::source_dir() / "tests/golden/household/staggered-medicare-joint-couple.json");
  const auto rule_set = RuleSet::load_file(test::source_dir() / doc["rules_file"].get<std::string>());
  const auto rules = Rules::untraced(rule_set);

  std::map<std::string, Person> people;
  for (const auto& p : doc["people"]) {
    people[p["name"]] = Person{p["name"], Date::parse(p["birth_date"].get<std::string>())};
  }
  std::map<int, MagiRecord> magi;
  for (const auto& [year, rec] : doc["magi"].items()) {
    magi[std::stoi(year)] = MagiRecord{Money::parse(rec["magi"].get<std::string>()),
                                       test::filing_for_column(rec["filing"].get<std::string>())};
  }
  const auto& exp = doc["expected"];

  for (const auto& [name, start] : exp["medicare_start"].items()) {
    INFO(name);
    CHECK(medicare_start(rules, people.at(name).birth).to_string() == start.get<std::string>());
  }
  for (const auto& [name, r] : exp["rmd"].items()) {
    INFO(name);
    const auto age = rmd_applicable_age(rules, people.at(name).birth);
    REQUIRE(age);
    CHECK(age->years == r["applicable_age_years"].get<int>());
    CHECK(first_rmd_year(people.at(name).birth, *age) == r["first_rmd_year"].get<int>());
    CHECK(required_beginning_date(people.at(name).birth, *age).to_string() ==
          r["required_beginning_date"].get<std::string>());
  }
  for (const auto& e : exp["irmaa"]) {
    const std::string who = e["person"];
    const int year = e["premium_year"];
    INFO(who << " " << year);
    const auto got = irmaa_for_person(rules, people.at(who), year, magi);
    if (e.value("none", false)) {
      CHECK(got.status == IrmaaStatus::NotOnMedicare);  // not "MissingMagi"
      continue;
    }
    REQUIRE(got.computed());
    CHECK(got.year().lookback_tax_year == e["lookback_tax_year"].get<int>());
    CHECK(got.year().tier == e["tier"].get<int>());
    CHECK(got.year().months_on_medicare == e["months"].get<int>());
    CHECK(got.year().annual_addon.to_string() == e["annual_addon"].get<std::string>());
    CHECK(got.year().annual_part_b_premium.to_string() == e["annual_part_b_premium"].get<std::string>());
    CHECK(got.year().used_fallback == e["used_fallback"].get<bool>());

    // The fixture applies 2027 values to later years by hand. Resolving
    // that premium year in constant dollars must give the same answer, and
    // the trace must say the tier table was projected.
    const auto year_rules = resolve_rules(test::rules_dir(), "us-federal", year,
                                          ProjectionAssumptions::constant_dollars());
    Trace trace;
    const auto resolved = irmaa_for_person(Rules{year_rules, trace}, people.at(who), year, magi);
    REQUIRE(resolved.computed());
    CHECK(resolved.year().tier == got.year().tier);
    CHECK(resolved.year().annual_part_b_premium == got.year().annual_part_b_premium);
    CHECK(trace.any_projected() == (year > 2027));
  }
}

TEST_CASE("Roth conversion household, 2027 joint", "[golden][household][tax]") {
  const auto doc = test::read_json(test::source_dir() / "tests/golden/household/roth-conversion-2027-mfj.json");
  const auto rule_set = RuleSet::load_file(test::source_dir() / doc["rules_file"].get<std::string>());

  const auto apply = [](HouseholdIncome& in, const nlohmann::json& fields) {
    const std::map<std::string, Money HouseholdIncome::*> slots{
        {"wages", &HouseholdIncome::wages},
        {"taxable_interest", &HouseholdIncome::taxable_interest},
        {"tax_exempt_interest", &HouseholdIncome::tax_exempt_interest},
        {"pensions_annuities", &HouseholdIncome::pensions_annuities},
        {"ira_distributions", &HouseholdIncome::ira_distributions},
        {"qualified_charitable_distributions", &HouseholdIncome::qualified_charitable_distributions},
        {"roth_conversions", &HouseholdIncome::roth_conversions},
        {"other_ordinary_income", &HouseholdIncome::other_ordinary_income},
        {"social_security_benefits", &HouseholdIncome::social_security_benefits},
        {"adjustments", &HouseholdIncome::adjustments}};
    for (const auto& [k, v] : fields.items()) in.*(slots.at(k)) = Money::parse(v.get<std::string>());
  };

  for (const auto& s : doc["scenarios"]) {
    INFO(s["name"].get<std::string>());
    HouseholdYear h;
    h.tax_year = 2027;
    h.filing = Filing{FilingStatus::MarriedJoint, false};
    h.primary = Filer{Date::parse(doc["people"]["primary"]["birth_date"].get<std::string>()), false};
    h.spouse = Filer{Date::parse(doc["people"]["spouse"]["birth_date"].get<std::string>()), false};
    apply(h.income, doc["base_income"]);
    apply(h.income, s["income"]);

    Trace trace;
    const auto t = federal_household_tax(Rules{rule_set, trace}, h);
    const auto& e = s["expected"];
    const auto m = [&](const char* k) { return Money::parse(e[k].get<std::string>()); };
    CHECK(t.taxable_social_security == m("taxable_social_security"));
    CHECK(t.agi == m("agi"));
    CHECK(t.deduction == m("deduction"));
    CHECK(t.senior_deduction == m("senior_deduction"));
    CHECK(t.taxable_income == m("taxable_income"));
    CHECK(t.federal_income_tax == m("federal_income_tax"));
    CHECK(t.irmaa_magi == m("irmaa_magi"));
    CHECK_FALSE(trace.any_projected());
  }
}

TEST_CASE("Wisconsin household, 2026 joint", "[golden][household][wisconsin]") {
  const auto doc = test::read_json(test::source_dir() / "tests/golden/household/wisconsin-2026-mfj.json");
  const auto fed_set = RuleSet::load_file(test::source_dir() / doc["federal_rules_file"].get<std::string>());
  const auto wi_set = RuleSet::load_file(test::source_dir() / doc["wisconsin_rules_file"].get<std::string>());
  const std::map<std::string, Money HouseholdIncome::*> slots{
      {"taxable_interest", &HouseholdIncome::taxable_interest},
      {"us_government_interest", &HouseholdIncome::us_government_interest},
      {"tax_exempt_interest", &HouseholdIncome::tax_exempt_interest},
      {"ira_distributions", &HouseholdIncome::ira_distributions},
      {"roth_conversions", &HouseholdIncome::roth_conversions},
      {"social_security_benefits", &HouseholdIncome::social_security_benefits}};

  for (const auto& s : doc["scenarios"]) {
    INFO(s["name"].get<std::string>());
    const auto& people = doc["people"][s["people"].get<std::string>()];
    HouseholdYear h;
    h.tax_year = 2026;
    h.filing = Filing{FilingStatus::MarriedJoint, false};
    h.primary = Filer{Date::parse(people["primary"].get<std::string>()), false};
    h.spouse = Filer{Date::parse(people["spouse"].get<std::string>()), false};
    for (const auto* fields : {&doc["base_income"], &s["income"]}) {
      for (const auto& [k, v] : fields->items()) h.income.*(slots.at(k)) = Money::parse(v.get<std::string>());
    }
    WisconsinOptions options;
    options.roth_conversions_qualify_for_retirement_subtraction = s["conversions_count"].get<bool>();

    const auto fed = federal_household_tax(Rules::untraced(fed_set), h);
    Trace trace;
    const auto wi = wisconsin_household_tax(Rules{wi_set, trace}, h, fed, options);
    const auto& e = s["expected"];
    const auto m = [&](const char* k) { return Money::parse(e[k].get<std::string>()); };
    CHECK(fed.federal_income_tax == m("federal_income_tax"));
    CHECK(wi.subtraction_retirement == m("retirement_subtraction"));
    CHECK(wi.wisconsin_income == m("wisconsin_income"));
    CHECK(wi.standard_deduction == m("wi_standard_deduction"));
    CHECK(wi.exemptions == m("wi_exemptions"));
    CHECK(wi.taxable_income == m("wi_taxable_income"));
    CHECK(wi.tax == m("wi_tax"));
    CHECK(wi.credits_barred);
    CHECK_FALSE(trace.any_projected());
  }
}

TEST_CASE("investment income: gains rates, NIIT, Wisconsin exclusion", "[golden][household][tax]") {
  const auto doc = test::read_json(test::source_dir() / "tests/golden/household/investment-income-2026.json");
  const auto fed_set = RuleSet::load_file(test::source_dir() / doc["federal_rules_file"].get<std::string>());
  const auto wi_set = RuleSet::load_file(test::source_dir() / doc["wisconsin_rules_file"].get<std::string>());
  const std::map<std::string, Money HouseholdIncome::*> slots{
      {"taxable_interest", &HouseholdIncome::taxable_interest},
      {"ordinary_dividends", &HouseholdIncome::ordinary_dividends},
      {"qualified_dividends", &HouseholdIncome::qualified_dividends},
      {"long_term_capital_gains", &HouseholdIncome::long_term_capital_gains},
      {"short_term_capital_gains", &HouseholdIncome::short_term_capital_gains},
      {"ira_distributions", &HouseholdIncome::ira_distributions},
      {"roth_conversions", &HouseholdIncome::roth_conversions},
      {"social_security_benefits", &HouseholdIncome::social_security_benefits}};
  for (const auto& s : doc["scenarios"]) {
    INFO(s["name"].get<std::string>());
    HouseholdYear h;
    h.tax_year = 2026;
    h.filing = Filing{parse_filing_status(s["filing_status"].get<std::string>()), false};
    h.primary = Filer{Date::parse(s["births"][0].get<std::string>()), false};
    if (s["births"].size() > 1) h.spouse = Filer{Date::parse(s["births"][1].get<std::string>()), false};
    for (const auto& [k, v] : s["income"].items()) h.income.*(slots.at(k)) = Money::parse(v.get<std::string>());
    const auto fed = federal_household_tax(Rules::untraced(fed_set), h);
    const auto wi = wisconsin_household_tax(Rules::untraced(wi_set), h, fed);
    const auto& e = s["expected"];
    const auto m = [&](const char* k) { return Money::parse(e[k].get<std::string>()); };
    CHECK(fed.agi == m("agi"));
    CHECK(fed.taxable_social_security == m("taxable_social_security"));
    CHECK(fed.taxable_income == m("taxable_income"));
    CHECK(fed.ordinary_taxable_income == m("ordinary_taxable_income"));
    CHECK(fed.taxed_at_0 == m("taxed_at_0"));
    CHECK(fed.taxed_at_15 == m("taxed_at_15"));
    CHECK(fed.taxed_at_20 == m("taxed_at_20"));
    CHECK(fed.federal_income_tax == m("federal_income_tax"));
    CHECK(fed.net_investment_income == m("net_investment_income"));
    CHECK(fed.niit == m("niit"));
    CHECK(wi.subtraction_capital_gain == m("wi_capital_gain_subtraction"));
    CHECK(wi.subtraction_retirement == m("wi_retirement_subtraction"));
    CHECK(wi.wisconsin_income == m("wisconsin_income"));
    CHECK(wi.standard_deduction == m("wi_standard_deduction"));
    CHECK(wi.taxable_income == m("wi_taxable_income"));
    CHECK(wi.tax == m("wi_tax"));
  }
}

TEST_CASE("household: capital losses, limits and carryovers, 2026", "[golden][household][capital]") {
  const auto doc = test::read_json(test::source_dir() / "tests/golden/household/capital-losses-2026.json");
  const auto fed_set = RuleSet::load_file(test::source_dir() / doc["federal_rules_file"].get<std::string>());
  const auto wi_set = RuleSet::load_file(test::source_dir() / doc["wisconsin_rules_file"].get<std::string>());
  const std::map<std::string, Money HouseholdIncome::*> slots{
      {"taxable_interest", &HouseholdIncome::taxable_interest},
      {"ordinary_dividends", &HouseholdIncome::ordinary_dividends},
      {"qualified_dividends", &HouseholdIncome::qualified_dividends},
      {"long_term_capital_gains", &HouseholdIncome::long_term_capital_gains},
      {"short_term_capital_gains", &HouseholdIncome::short_term_capital_gains},
      {"capital_loss_carryover_short", &HouseholdIncome::capital_loss_carryover_short},
      {"capital_loss_carryover_long", &HouseholdIncome::capital_loss_carryover_long},
      {"wi_capital_loss_carryover_short", &HouseholdIncome::wi_capital_loss_carryover_short},
      {"wi_capital_loss_carryover_long", &HouseholdIncome::wi_capital_loss_carryover_long},
      {"ira_distributions", &HouseholdIncome::ira_distributions},
      {"social_security_benefits", &HouseholdIncome::social_security_benefits}};
  REQUIRE(doc["scenarios"].size() == 8);
  for (const auto& s : doc["scenarios"]) {
    INFO(s["name"].get<std::string>());
    HouseholdYear h;
    h.tax_year = 2026;
    h.filing = Filing{parse_filing_status(s["filing_status"].get<std::string>()), false};
    h.primary = Filer{Date::parse(s["births"][0].get<std::string>()), false};
    if (s["births"].size() > 1) h.spouse = Filer{Date::parse(s["births"][1].get<std::string>()), false};
    for (const auto& [k, v] : s["income"].items()) h.income.*(slots.at(k)) = Money::parse(v.get<std::string>());
    const auto fed = federal_household_tax(Rules::untraced(fed_set), h);
    const auto wi = wisconsin_household_tax(Rules::untraced(wi_set), h, fed);
    const auto& e = s["expected"];
    const auto m = [&](const char* k) { return Money::parse(e[k].get<std::string>()); };
    CHECK(fed.net_short_term == m("net_short_term"));
    CHECK(fed.net_long_term == m("net_long_term"));
    CHECK(fed.capital_gain_or_loss == m("capital_gain_or_loss"));
    CHECK(fed.agi == m("agi"));
    CHECK(fed.taxable_social_security == m("taxable_social_security"));
    CHECK(fed.taxable_income == m("taxable_income"));
    CHECK(fed.ordinary_taxable_income == m("ordinary_taxable_income"));
    CHECK(fed.preferential_income == m("preferential_income"));
    CHECK(fed.federal_income_tax == m("federal_income_tax"));
    CHECK(fed.net_investment_income == m("net_investment_income"));
    CHECK(fed.niit == m("niit"));
    CHECK(fed.capital_loss_carryover_short_next == m("carryover_short_next"));
    CHECK(fed.capital_loss_carryover_long_next == m("carryover_long_next"));
    CHECK(wi.subtraction_capital_gain == m("wi_capital_gain_subtraction"));
    CHECK(wi.capital_gain_or_loss == m("wi_capital_gain_or_loss"));
    CHECK(wi.capital_gain_adjustment == m("wi_capital_gain_adjustment"));
    CHECK(wi.capital_loss_carryover_short_next == m("wi_carryover_short_next"));
    CHECK(wi.capital_loss_carryover_long_next == m("wi_carryover_long_next"));
    CHECK(wi.wisconsin_income == m("wisconsin_income"));
    CHECK(wi.standard_deduction == m("wi_standard_deduction"));
    CHECK(wi.taxable_income == m("wi_taxable_income"));
    CHECK(wi.tax == m("wi_tax"));
  }
}
