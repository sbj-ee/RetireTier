#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <type_traits>

#include "../test_support.hpp"
#include "retiretier/rules.hpp"

using nlohmann::json;
using retiretier::RuleSet;
using retiretier::RulesError;

namespace {
json minimal_doc() {
  return json::parse(R"({
    "schema_version": 1,
    "jurisdiction": "us-federal",
    "tax_year": 2027,
    "status": "published",
    "references": {
      "r1": {
        "ref_id": "r1", "source_type": "irs_rev_proc", "title": "T", "document_id": "Rev. Proc. X",
        "publisher": "Internal Revenue Service", "url": "https://www.irs.gov/x.pdf",
        "effective_tax_year": 2027, "retrieved": "2026-12-14", "locator": "Section 1"
      }
    },
    "rules": [
      {"rule_id": "a.b", "value": "100", "unit": "usd", "effective_year": 2027, "kind": "published",
       "indexing": "none", "refs": ["r1"]}
    ]
  })");
}

bool mentions(const std::vector<std::string>& problems, const std::string& needle) {
  return std::any_of(problems.begin(), problems.end(),
                     [&](const std::string& p) { return p.find(needle) != std::string::npos; });
}
}  // namespace

TEST_CASE("a minimal valid rules document loads", "[rules]") {
  const auto rs = RuleSet::from_json(minimal_doc());
  retiretier::Trace trace;
  CHECK(retiretier::Rules(rs, trace).money("a.b") == retiretier::Money::dollars(100));
  REQUIRE(trace.uses().size() == 1);
  CHECK(trace.uses()[0].refs == std::vector<std::string>{"r1"});
}

TEST_CASE("a rule without a reference fails validation", "[rules]") {
  auto doc = minimal_doc();
  doc["rules"][0]["refs"] = json::array();
  CHECK(mentions(retiretier::validate_rules_json(doc), "has no reference"));
  doc["rules"][0].erase("refs");
  CHECK(mentions(retiretier::validate_rules_json(doc), "has no reference"));
  CHECK_THROWS_AS(RuleSet::from_json(doc), RulesError);
}

TEST_CASE("a rule citing an unknown reference fails", "[rules]") {
  auto doc = minimal_doc();
  doc["rules"][0]["refs"] = json::array({"nope"});
  CHECK(mentions(retiretier::validate_rules_json(doc), "unknown reference 'nope'"));
}

TEST_CASE("references must carry every required field", "[rules]") {
  for (const char* field : {"source_type", "title", "document_id", "publisher", "url", "retrieved", "locator",
                            "effective_tax_year"}) {
    auto doc = minimal_doc();
    doc["references"]["r1"].erase(field);
    INFO("removed " << field);
    CHECK(mentions(retiretier::validate_rules_json(doc), field));
  }
  auto doc = minimal_doc();
  doc["references"]["r1"]["url"] = "http://www.irs.gov/x.pdf";
  CHECK(mentions(retiretier::validate_rules_json(doc), "https"));
  doc = minimal_doc();
  doc["references"]["r1"]["source_type"] = "blog";
  CHECK(mentions(retiretier::validate_rules_json(doc), "unknown source_type"));
  doc = minimal_doc();
  doc["references"]["r1"]["retrieved"] = "2026-13-01";
  CHECK(mentions(retiretier::validate_rules_json(doc), "retrieved"));
}

TEST_CASE("values and kinds are checked", "[rules]") {
  auto doc = minimal_doc();
  doc["rules"][0]["value"] = "1.234";
  CHECK(mentions(retiretier::validate_rules_json(doc), "more than 2 decimals"));
  doc = minimal_doc();
  doc["rules"][0]["kind"] = "projected";
  CHECK(mentions(retiretier::validate_rules_json(doc), "method"));
  doc = minimal_doc();
  doc["rules"].push_back(doc["rules"][0]);
  CHECK(mentions(retiretier::validate_rules_json(doc), "duplicate"));
}

TEST_CASE("every shipped rules file validates", "[rules]") {
  int files = 0;
  for (const auto& dir : std::filesystem::directory_iterator(retiretier::test::rules_dir())) {
    if (!dir.is_directory() || dir.path().filename() == "schema") continue;
    for (const auto& f : std::filesystem::directory_iterator(dir.path())) {
      INFO(f.path().string());
      CHECK(retiretier::validate_rules_json(retiretier::test::read_json(f.path())).empty());
      ++files;
    }
  }
  CHECK(files >= 4);
}

TEST_CASE("pending Wisconsin 2027 falls back to 2026 and is marked stale", "[rules]") {
  const auto rs = RuleSet::load_for_year(retiretier::test::rules_dir(), "us-wi", 2027);
  CHECK(rs.tax_year() == 2026);
  CHECK(rs.stale());
  CHECK_THAT(rs.stale_reason(), Catch::Matchers::ContainsSubstring("pending"));
  const auto current = RuleSet::load_for_year(retiretier::test::rules_dir(), "us-wi", 2026);
  CHECK_FALSE(current.stale());
}

TEST_CASE("looking up a missing rule throws", "[rules]") {
  CHECK_THROWS_AS(retiretier::Rules::untraced(retiretier::test::federal_2027()).get("no.such.rule"), RulesError);
  CHECK(retiretier::test::federal_2027().find("no.such.rule") == nullptr);
}

namespace {
json with_table(const std::string& id, const json& value) {
  auto doc = minimal_doc();
  doc["rules"][0] = {{"rule_id", id},         {"value", value},         {"unit", "table"},
                     {"effective_year", 2027}, {"kind", "published"}, {"indexing", "none"},
                     {"refs", {"r1"}}};
  return doc;
}

json brackets(std::initializer_list<std::pair<const char*, const char*>> rows) {
  json out = json::array();
  for (const auto& [over, rate] : rows) out.push_back({{"over", over}, {"rate", rate}});
  return out;
}
}  // namespace

TEST_CASE("bracket tables are checked at load time", "[rules]") {
  const auto problems = [](const json& v) { return retiretier::validate_rules_json(with_table("fed.brackets.single", v)); };
  CHECK(problems(brackets({{"0", "0.10"}, {"12800", "0.12"}})).empty());
  CHECK(mentions(problems(brackets({{"100", "0.10"}})), "start at 0"));
  CHECK(mentions(problems(brackets({{"0", "0.10"}, {"500", "0.12"}, {"500", "0.22"}})), "ascending"));
  CHECK(mentions(problems(brackets({{"0", "1.5"}})), "between 0 and 1"));
  CHECK(mentions(problems(brackets({{"0", "-0.1"}})), "between 0 and 1"));
  CHECK(mentions(problems(json::array({{{"rate", "0.10"}}})), "'over'"));
  CHECK(mentions(problems(json::array({{{"over", "0"}}})), "'rate'"));
  CHECK(mentions(problems(json::array()), "non-empty"));
  CHECK_THROWS_AS(RuleSet::from_json(with_table("wi.brackets.mfj", brackets({{"0", "2"}}))), RulesError);
}

TEST_CASE("IRMAA tier tables are checked at load time", "[rules]") {
  const auto problems = [](const json& v) {
    return retiretier::validate_rules_json(with_table("irmaa.partb.tiers.joint", v));
  };
  const json good = json::parse(R"([
    {"tier": 0, "magi_max": "224000", "max_inclusive": true, "monthly_addon": "0.00"},
    {"tier": 1, "magi_max": null, "monthly_addon": "83.70"}])");
  CHECK(problems(good).empty());
  auto no_top = good;
  no_top[1]["magi_max"] = "300000";
  no_top[1]["max_inclusive"] = true;
  CHECK(mentions(problems(no_top), "must be open-ended"));
  auto open_middle = json::array({good[1], good[1]});
  CHECK(mentions(problems(open_middle), "only the last tier"));
  auto descending = json::array({good[0], good[0], good[1]});
  CHECK(mentions(problems(descending), "ascending"));
  auto no_inclusive = good;
  no_inclusive[0].erase("max_inclusive");
  CHECK(mentions(problems(no_inclusive), "max_inclusive"));
  auto bad_addon = good;
  bad_addon[1]["monthly_addon"] = "83.701";
  CHECK(mentions(problems(bad_addon), "monthly_addon"));
}

TEST_CASE("RMD tables are checked at load time", "[rules]") {
  const auto age = [](const json& v) { return retiretier::validate_rules_json(with_table("rmd.applicable_age", v)); };
  CHECK(age(json::parse(R"([{"born_before": "1949-07-01", "age": "70.5"}, {"reserved": true}])")).empty());
  CHECK(mentions(age(json::parse(R"([{"age": "70.3"}])")), "whole or half"));
  CHECK(mentions(age(json::parse(R"([{"born_before": "1949-13-01", "age": "72"}])")), "born_before"));
  CHECK(mentions(age(json::parse(R"([{"born_before": "1949-07-01"}])")), "'age'"));

  const auto ult = [](const json& v) { return retiretier::validate_rules_json(with_table("rmd.uniform_lifetime", v)); };
  CHECK(ult(json::parse(R"({"max_age": 73, "divisors": {"72": "27.4", "73": "26.5"}})")).empty());
  CHECK(mentions(ult(json::parse(R"({"max_age": 74, "divisors": {"72": "27.4"}})")), "max_age"));
  CHECK(mentions(ult(json::parse(R"({"max_age": 72, "divisors": {"72": "0"}})")), "positive"));
  CHECK(mentions(ult(json::parse(R"({"max_age": 72, "divisors": {"72": "27.4", "x": "1"}})")), "not an age"));
}

namespace {
// A scratch rules tree under the system temp directory, removed on exit.
struct TempRules {
  std::filesystem::path root;
  TempRules() {
    root = std::filesystem::temp_directory_path() /
           ("retiretier-rules-test-" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
    std::filesystem::create_directories(root / "us-wi");
  }
  ~TempRules() { std::filesystem::remove_all(root); }
  TempRules(const TempRules&) = delete;
  TempRules& operator=(const TempRules&) = delete;
  void write(int year, const json& doc) const {
    std::ofstream(root / "us-wi" / (std::to_string(year) + ".json")) << doc.dump();
  }
};

json wi_doc(int year) {
  auto doc = minimal_doc();
  doc["jurisdiction"] = "us-wi";
  doc["tax_year"] = year;
  return doc;
}

json pending_doc(int year, int fallback) {
  auto doc = wi_doc(year);
  doc["status"] = "pending";
  doc["status_note"] = "not out yet";
  doc["fallback_tax_year"] = fallback;
  doc["rules"] = json::array();
  return doc;
}
}  // namespace

TEST_CASE("load_for_year checks the file matches its path", "[rules]") {
  TempRules t;
  auto doc = wi_doc(2026);
  doc["tax_year"] = 2025;
  t.write(2026, doc);
  CHECK_THROWS_WITH(RuleSet::load_for_year(t.root, "us-wi", 2026),
                    Catch::Matchers::ContainsSubstring("its path says us-wi 2026"));
  doc = wi_doc(2026);
  doc["jurisdiction"] = "us-federal";
  t.write(2026, doc);
  CHECK_THROWS_AS(RuleSet::load_for_year(t.root, "us-wi", 2026), RulesError);
}

TEST_CASE("load_for_year refuses a bad fallback", "[rules]") {
  TempRules t;
  t.write(2026, pending_doc(2026, 2025));
  t.write(2025, pending_doc(2025, 2024));
  CHECK_THROWS_WITH(RuleSet::load_for_year(t.root, "us-wi", 2026),
                    Catch::Matchers::ContainsSubstring("itself pending"));
  t.write(2026, pending_doc(2026, 2026));
  CHECK_THROWS_WITH(RuleSet::load_for_year(t.root, "us-wi", 2026), Catch::Matchers::ContainsSubstring("earlier"));
  t.write(2026, pending_doc(2026, 2025));
  t.write(2025, wi_doc(2025));
  const auto rs = RuleSet::load_for_year(t.root, "us-wi", 2026);
  CHECK(rs.tax_year() == 2025);
  CHECK(rs.stale());
  CHECK_THAT(rs.stale_reason(), Catch::Matchers::ContainsSubstring("not out yet"));
}

// A view over a temporary RuleSet would dangle; it must not compile.
static_assert(!std::is_constructible_v<retiretier::Rules, RuleSet&&, retiretier::Trace&>);
static_assert(std::is_constructible_v<retiretier::Rules, const RuleSet&, retiretier::Trace&>);

TEST_CASE("a trace keeps each rule once, in first-use order", "[rules][trace]") {
  const auto& rs = retiretier::test::federal_2027();
  retiretier::Trace trace;
  const retiretier::Rules rules{rs, trace};
  (void)rules.money("medicare.partb.standard_premium");
  (void)rules.integer("irmaa.lookback_years");
  (void)rules.money("medicare.partb.standard_premium");
  REQUIRE(trace.uses().size() == 2);
  CHECK(trace.uses()[0].rule_id == "medicare.partb.standard_premium");
  CHECK(trace.uses()[1].rule_id == "irmaa.lookback_years");
  CHECK(trace.uses()[1].kind == "statutory");
  trace.clear();
  CHECK(trace.empty());
  (void)rules.money("medicare.partb.standard_premium");
  CHECK(trace.uses().size() == 1);
}

TEST_CASE("the same rule from two years is two entries in one trace", "[rules][trace]") {
  retiretier::Trace trace;
  (void)retiretier::Rules(retiretier::test::federal_2026(), trace).money("medicare.partb.standard_premium");
  (void)retiretier::Rules(retiretier::test::federal_2027(), trace).money("medicare.partb.standard_premium");
  REQUIRE(trace.uses().size() == 2);
  CHECK(trace.uses()[0].rules_tax_year == 2026);
  CHECK(trace.uses()[1].rules_tax_year == 2027);
}

TEST_CASE("values from a fallback rule set are traced as stale", "[rules][trace]") {
  const auto wi = RuleSet::load_for_year(retiretier::test::rules_dir(), "us-wi", 2027);
  retiretier::Trace trace;
  (void)retiretier::Rules(wi, trace).table("wi.brackets.single");
  REQUIRE(trace.uses().size() == 1);
  CHECK(trace.uses()[0].stale);
  CHECK(trace.uses()[0].rules_tax_year == 2026);
  CHECK(trace.any_stale());
  CHECK_FALSE(trace.any_projected());
}

TEST_CASE("an untraced view and untraced lookups record nothing", "[rules][trace]") {
  const auto& rs = retiretier::test::federal_2027();
  retiretier::Trace trace;
  CHECK(retiretier::Rules::untraced(rs).trace() == nullptr);
  CHECK(retiretier::Rules::untraced(rs).money("medicare.partb.standard_premium") == retiretier::Money::parse("209.40"));
  REQUIRE(rs.find("medicare.partb.standard_premium") != nullptr);
  CHECK(trace.empty());
}
