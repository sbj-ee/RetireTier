#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <filesystem>

#include "../test_support.hpp"
#include "tierline/rules.hpp"

using nlohmann::json;
using tierline::RuleSet;
using tierline::RulesError;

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
      {"rule_id": "a.b", "value": "100", "unit": "usd", "effective_year": 2027, "kind": "published", "refs": ["r1"]}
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
  CHECK(rs.money("a.b") == tierline::Money::dollars(100));
  REQUIRE(rs.uses().size() == 1);
  CHECK(rs.uses()[0].refs == std::vector<std::string>{"r1"});
}

TEST_CASE("a rule without a reference fails validation", "[rules]") {
  auto doc = minimal_doc();
  doc["rules"][0]["refs"] = json::array();
  CHECK(mentions(tierline::validate_rules_json(doc), "has no reference"));
  doc["rules"][0].erase("refs");
  CHECK(mentions(tierline::validate_rules_json(doc), "has no reference"));
  CHECK_THROWS_AS(RuleSet::from_json(doc), RulesError);
}

TEST_CASE("a rule citing an unknown reference fails", "[rules]") {
  auto doc = minimal_doc();
  doc["rules"][0]["refs"] = json::array({"nope"});
  CHECK(mentions(tierline::validate_rules_json(doc), "unknown reference 'nope'"));
}

TEST_CASE("references must carry every required field", "[rules]") {
  for (const char* field : {"source_type", "title", "document_id", "publisher", "url", "retrieved", "locator",
                            "effective_tax_year"}) {
    auto doc = minimal_doc();
    doc["references"]["r1"].erase(field);
    INFO("removed " << field);
    CHECK(mentions(tierline::validate_rules_json(doc), field));
  }
  auto doc = minimal_doc();
  doc["references"]["r1"]["url"] = "http://www.irs.gov/x.pdf";
  CHECK(mentions(tierline::validate_rules_json(doc), "https"));
  doc = minimal_doc();
  doc["references"]["r1"]["source_type"] = "blog";
  CHECK(mentions(tierline::validate_rules_json(doc), "unknown source_type"));
  doc = minimal_doc();
  doc["references"]["r1"]["retrieved"] = "2026-13-01";
  CHECK(mentions(tierline::validate_rules_json(doc), "retrieved"));
}

TEST_CASE("values and kinds are checked", "[rules]") {
  auto doc = minimal_doc();
  doc["rules"][0]["value"] = "1.234";
  CHECK(mentions(tierline::validate_rules_json(doc), "more than 2 decimals"));
  doc = minimal_doc();
  doc["rules"][0]["kind"] = "projected";
  CHECK(mentions(tierline::validate_rules_json(doc), "method"));
  doc = minimal_doc();
  doc["rules"].push_back(doc["rules"][0]);
  CHECK(mentions(tierline::validate_rules_json(doc), "duplicate"));
}

TEST_CASE("every shipped rules file validates", "[rules]") {
  int files = 0;
  for (const auto& dir : std::filesystem::directory_iterator(tierline::test::rules_dir())) {
    if (!dir.is_directory() || dir.path().filename() == "schema") continue;
    for (const auto& f : std::filesystem::directory_iterator(dir.path())) {
      INFO(f.path().string());
      CHECK(tierline::validate_rules_json(tierline::test::read_json(f.path())).empty());
      ++files;
    }
  }
  CHECK(files >= 4);
}

TEST_CASE("pending Wisconsin 2027 falls back to 2026 and is marked stale", "[rules]") {
  const auto rs = RuleSet::load_for_year(tierline::test::rules_dir(), "us-wi", 2027);
  CHECK(rs.tax_year() == 2026);
  CHECK(rs.stale());
  CHECK_THAT(rs.stale_reason(), Catch::Matchers::ContainsSubstring("pending"));
  const auto current = RuleSet::load_for_year(tierline::test::rules_dir(), "us-wi", 2026);
  CHECK_FALSE(current.stale());
}

TEST_CASE("looking up a missing rule throws", "[rules]") {
  CHECK_THROWS_AS(tierline::test::federal_2027().get("no.such.rule"), RulesError);
}
