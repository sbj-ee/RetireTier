#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <stdexcept>
#include <string>

#include "../test_support.hpp"
#include "retiretier/federal_tax.hpp"
#include "retiretier/filing.hpp"
#include "retiretier/irmaa.hpp"
#include "retiretier/plan.hpp"
#include "retiretier/projection.hpp"
#include "retiretier/senior_deduction.hpp"
#include "retiretier/social_security_tax.hpp"

using Catch::Matchers::ContainsSubstring;
using retiretier::Date;
using retiretier::Filing;
using retiretier::FilingStatus;
using retiretier::Money;
using retiretier::Rules;
using retiretier::RulesError;

namespace {
const Filing kSingle{FilingStatus::Single, false};
const Filing kHoh{FilingStatus::HeadOfHousehold, false};
const Filing kQss{FilingStatus::QualifyingSurvivingSpouse, false};
const Filing kMfj{FilingStatus::MarriedJoint, false};
const Filing kMfsApart{FilingStatus::MarriedSeparate, false};
const Filing kMfsTogether{FilingStatus::MarriedSeparate, true};

Rules fed() { return Rules::untraced(retiretier::test::federal_2027()); }
}  // namespace

TEST_CASE("filing status keys include the qualifying surviving spouse", "[filing]") {
  for (const char* key : {"single", "mfj", "mfs", "hoh", "qss"}) {
    CHECK(retiretier::status_key(retiretier::parse_filing_status(key)) == key);
  }
  CHECK_THROWS(retiretier::parse_filing_status("widow"));
  CHECK(retiretier::is_married(FilingStatus::MarriedJoint));
  CHECK(retiretier::is_married(FilingStatus::MarriedSeparate));
  CHECK_FALSE(retiretier::is_married(FilingStatus::QualifyingSurvivingSpouse));
}

TEST_CASE("one threshold column serves Social Security and IRMAA", "[filing]") {
  using retiretier::threshold_column;
  CHECK(threshold_column(kMfj) == "joint");
  CHECK(threshold_column(kSingle) == "individual");
  CHECK(threshold_column(kHoh) == "individual");
  CHECK(threshold_column(kQss) == "individual");
  CHECK(threshold_column(kMfsApart) == "individual");
  CHECK(threshold_column(kMfsTogether) == "mfs_lived_with_spouse");
  CHECK_THROWS_AS(threshold_column(Filing{FilingStatus::MarriedJoint, true}), std::invalid_argument);
  CHECK_THROWS_AS(threshold_column(Filing{FilingStatus::Single, true}), std::invalid_argument);
}

TEST_CASE("lived_with_spouse on a non-mfs filing explains it is mfs only", "[filing]") {
  const std::string expected =
      "lived_with_spouse is only valid for mfs (Married Filing Separately) and should be omitted/unset for mfj and "
      "other filing statuses";
  for (const auto status : {FilingStatus::MarriedJoint, FilingStatus::Single, FilingStatus::HeadOfHousehold,
                            FilingStatus::QualifyingSurvivingSpouse}) {
    CHECK_THROWS_WITH(threshold_column(Filing{status, true}), ContainsSubstring(expected));
  }
  CHECK_THROWS_WITH(threshold_column(Filing{FilingStatus::MarriedJoint, true}), ContainsSubstring("(status is mfj)"));
}

TEST_CASE("lived_with_spouse on a non-mfs plan or magi_history entry explains it is mfs only", "[filing][plan]") {
  const std::string expected =
      "lived_with_spouse is only valid for mfs (Married Filing Separately) and should be omitted/unset for mfj and "
      "other filing statuses";
  const auto base = [] {
    return nlohmann::json::parse(R"({
      "start_year": 2026, "end_year": 2027, "filing_status": "mfj",
      "people": [{"name": "Sam", "birth_date": "1951-06-01", "traditional_balance": "400000"},
                 {"name": "Jo", "birth_date": "1952-06-01", "traditional_balance": "300000"}],
      "magi_history": {"2024": {"magi": "50000", "filing_status": "mfj"},
                       "2025": {"magi": "50000", "filing_status": "mfj"}},
      "investment_return": "0.04"
    })");
  };

  // Plan level: mfj with lived_with_spouse set.
  auto plan_doc = base();
  plan_doc["lived_with_spouse"] = true;
  CHECK_THROWS_WITH(run_plan(retiretier::plan_from_json(plan_doc), retiretier::test::rules_dir()), ContainsSubstring(expected));

  // magi_history entry: a prior year filed mfj with lived_with_spouse set.
  auto magi_doc = base();
  magi_doc["magi_history"]["2024"]["lived_with_spouse"] = true;
  CHECK_THROWS_WITH(run_plan(retiretier::plan_from_json(magi_doc), retiretier::test::rules_dir()), ContainsSubstring(expected));

  // mfs with the flag is valid.
  auto mfs_doc = base();
  mfs_doc["filing_status"] = "mfs";
  mfs_doc["people"].erase(1);
  mfs_doc["lived_with_spouse"] = true;
  mfs_doc["magi_history"]["2024"] = {{"magi", "50000"}, {"filing_status", "mfs"}, {"lived_with_spouse", true}};
  CHECK_NOTHROW(run_plan(retiretier::plan_from_json(mfs_doc), retiretier::test::rules_dir()));
}

TEST_CASE("an age is attained the day before the birthday", "[filing]") {
  using retiretier::attained_age_by_year_end;
  CHECK(attained_age_by_year_end(Date{1961, 1, 1}, 65, 2025));  // 65 on 2025-12-31
  CHECK_FALSE(attained_age_by_year_end(Date{1961, 1, 2}, 65, 2025));
  CHECK(attained_age_by_year_end(Date{1961, 1, 2}, 65, 2026));
  CHECK(attained_age_by_year_end(Date{1960, 12, 31}, 65, 2025));
  CHECK_FALSE(attained_age_by_year_end(Date{1966, 11, 15}, 65, 2030));
  CHECK(attained_age_by_year_end(Date{1966, 11, 15}, 65, 2031));
}

TEST_CASE("a qualifying surviving spouse uses the joint brackets and deduction", "[federal][qss]") {
  for (const auto income : {Money::dollars(50000), Money::dollars(250000), Money::dollars(900000)}) {
    CHECK(retiretier::income_tax(fed(), FilingStatus::QualifyingSurvivingSpouse, income) ==
          retiretier::income_tax(fed(), FilingStatus::MarriedJoint, income));
  }
  CHECK(retiretier::bracket_rule_id(fed(), FilingStatus::QualifyingSurvivingSpouse) == "fed.brackets.mfj");
  CHECK(retiretier::standard_deduction(fed(), FilingStatus::QualifyingSurvivingSpouse, 0) == Money::dollars(33200));
  // The married additional amount ($1,700), and only the filer's own boxes.
  CHECK(retiretier::standard_deduction(fed(), FilingStatus::QualifyingSurvivingSpouse, 2) == Money::dollars(36600));
  CHECK_THROWS(retiretier::standard_deduction(fed(), FilingStatus::QualifyingSurvivingSpouse, 3));
}

TEST_CASE("Wisconsin has no qualifying surviving spouse status", "[state][qss]") {
  const auto wi = retiretier::RuleSet::load_file(retiretier::test::rules_dir() / "us-wi" / "2026.json");
  CHECK_THROWS_WITH(retiretier::income_tax(Rules::untraced(wi), FilingStatus::QualifyingSurvivingSpouse,
                                         Money::dollars(50000)),
                    ContainsSubstring("single or head of household"));
}

TEST_CASE("IRMAA columns by filing", "[irmaa][filing]") {
  const auto tier = [](const Filing& f, std::int64_t magi) {
    return retiretier::irmaa_tier(fed(), f, Money::dollars(magi)).tier;
  };
  CHECK(tier(kQss, 112000) == 0);
  CHECK(tier(kQss, 112001) == 1);
  CHECK(tier(kMfsApart, 112001) == 1);     // lived apart: the individual column
  CHECK(tier(kMfsTogether, 112001) == 4);  // lived together: its own column
  CHECK(tier(kHoh, 500000) == 5);
}

TEST_CASE("Social Security base amounts by filing", "[ss][filing]") {
  const auto taxable = [](const Filing& f) {
    // Benefits 20,000; other income 16,000: provisional income 26,000.
    return retiretier::taxable_social_security(fed(), {Money::dollars(20000), Money::dollars(16000), Money{}, f})
        .taxable_benefits;
  };
  CHECK(taxable(kQss) == Money::dollars(500));       // 50% of (26,000 - 25,000)
  CHECK(taxable(kMfsApart) == Money::dollars(500));  // lived apart all year: $25,000 base
  CHECK(taxable(kMfj) == Money{});                   // under the $32,000 joint base
  CHECK(taxable(kMfsTogether) == Money::dollars(17000));  // min(85% x 26,000, 85% x 20,000)
  CHECK_THROWS_AS(taxable(Filing{FilingStatus::Single, true}), std::invalid_argument);
}

TEST_CASE("senior deduction: $6,000 per person, phased out at 6%", "[senior]") {
  const auto ded = [](const Filing& f, int people, std::int64_t magi) {
    return retiretier::senior_deduction(fed(), f, people, Money::dollars(magi));
  };
  CHECK(ded(kSingle, 1, 75000) == Money::dollars(6000));
  CHECK(ded(kSingle, 1, 85000) == Money::dollars(5400));  // IRS example: 6% of $10,000 over
  CHECK(ded(kSingle, 1, 175000) == Money{});
  CHECK(retiretier::senior_deduction(fed(), kSingle, 1, Money::parse("174999")) == Money::parse("0.06"));
  CHECK(ded(kSingle, 1, 1000000) == Money{});  // not below zero
  CHECK(ded(kSingle, 0, 50000) == Money{});

  // Joint: $150,000 threshold, and each spouse's $6,000 is reduced.
  CHECK(ded(kMfj, 2, 150000) == Money::dollars(12000));
  CHECK(ded(kMfj, 2, 200000) == Money::dollars(6000));  // 2 x (6,000 - 3,000)
  CHECK(ded(kMfj, 1, 200000) == Money::dollars(3000));
  CHECK(ded(kMfj, 2, 250000) == Money{});

  // Surviving spouse and head of household use the $75,000 threshold.
  CHECK(ded(kQss, 1, 100000) == Money::dollars(4500));
  CHECK(ded(kHoh, 1, 100000) == Money::dollars(4500));

  // Married filing separately cannot claim it.
  CHECK(ded(kMfsApart, 1, 30000) == Money{});
  CHECK(ded(kMfsTogether, 1, 30000) == Money{});

  CHECK_THROWS(ded(kSingle, 2, 50000));
  CHECK_THROWS(ded(kMfj, 3, 50000));
  CHECK_THROWS(ded(kMfj, -1, 50000));
}

TEST_CASE("senior deduction is in the 2026 rules too", "[senior][2026]") {
  CHECK(retiretier::senior_deduction(Rules::untraced(retiretier::test::federal_2026()), kMfj, 2, Money::dollars(160000)) ==
        Money::dollars(10800));  // 2 x (6,000 - 600)
}

TEST_CASE("senior deduction ends after 2028", "[senior][projection]") {
  const auto a = retiretier::ProjectionAssumptions::constant_dollars();
  const auto y2028 = retiretier::resolve_rules(retiretier::test::rules_dir(), "us-federal", 2028, a);
  const auto y2029 = retiretier::resolve_rules(retiretier::test::rules_dir(), "us-federal", 2029, a);
  CHECK(retiretier::senior_deduction(Rules::untraced(y2028), kMfj, 2, Money::dollars(100000)) == Money::dollars(12000));
  CHECK(retiretier::senior_deduction(Rules::untraced(y2029), kMfj, 2, Money::dollars(100000)) == Money{});
  CHECK(y2029.expired("fed.senior_deduction.amount"));
  CHECK_FALSE(y2029.expired("fed.brackets.mfj"));
  // A rule set that never had the rules is an error, not $0.
  const auto brackets_only = retiretier::RuleSet::load_file(retiretier::test::rules_dir() / "us-federal" / "2025.json");
  CHECK_THROWS_AS(retiretier::senior_deduction(Rules::untraced(brackets_only), kSingle, 1, Money::dollars(1)),
                  RulesError);
}

TEST_CASE("senior deduction is traced to the statute", "[senior][trace]") {
  const auto& rs = retiretier::test::federal_2027();
  retiretier::Trace trace;
  (void)retiretier::senior_deduction(Rules{rs, trace}, kMfj, 2, Money::dollars(200000));
  REQUIRE(trace.uses().size() == 3);
  for (const auto& u : trace.uses()) {
    CHECK(u.kind == "statutory");
    CHECK(rs.reference(u.refs.at(0)).document_id == "P.L. 119-21 sec. 70103 (IRC 151(d)(5)(C))");
  }
}

TEST_CASE("a published file cannot list a rule past its sunset", "[senior][rules]") {
  auto doc = retiretier::test::read_json(retiretier::test::rules_dir() / "us-federal" / "2027.json");
  doc["tax_year"] = 2029;
  const auto problems = retiretier::validate_rules_json(doc);
  CHECK(std::any_of(problems.begin(), problems.end(), [](const std::string& p) {
    return p.find("fed.senior_deduction.amount': expired (effective_through 2028)") != std::string::npos;
  }));
}
