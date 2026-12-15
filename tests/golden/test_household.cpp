// Constructed household golden test: the staggered-Medicare joint couple.
#include <catch2/catch_test_macros.hpp>

#include <map>
#include <string>

#include "../test_support.hpp"
#include "tierline/irmaa.hpp"
#include "tierline/medicare.hpp"
#include "tierline/projection.hpp"
#include "tierline/rmd.hpp"

using namespace tierline;

namespace {
IrmaaFiling parse_irmaa_filing(const std::string& s) {
  if (s == "joint") return IrmaaFiling::Joint;
  if (s == "individual") return IrmaaFiling::Individual;
  if (s == "mfs_lived_with_spouse") return IrmaaFiling::SeparateLivedWithSpouse;
  throw std::invalid_argument("bad filing " + s);
}
}  // namespace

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
                                       parse_irmaa_filing(rec["filing"].get<std::string>())};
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
