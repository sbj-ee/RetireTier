#include <catch2/catch_test_macros.hpp>

#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include "../test_support.hpp"
#include "retiretier/irmaa.hpp"
#include "retiretier/medicare.hpp"
#include "retiretier/projection.hpp"

using retiretier::Date;
using retiretier::IrmaaStatus;
using retiretier::Money;
using retiretier::YearMonth;

TEST_CASE("Medicare starts the 65th-birthday month, or the month before on the 1st", "[medicare]") {
  CHECK(retiretier::medicare_start(Date{1969, 8, 15}) == YearMonth{2034, 8});
  CHECK(retiretier::medicare_start(Date{1969, 8, 1}) == YearMonth{2034, 7});
  CHECK(retiretier::medicare_start(Date{1970, 1, 1}) == YearMonth{2034, 12});
  CHECK(retiretier::months_covered_in_year(YearMonth{2031, 11}, 2031) == 2);
  CHECK(retiretier::months_covered_in_year(YearMonth{2031, 11}, 2030) == 0);
  CHECK(retiretier::months_covered_in_year(YearMonth{2031, 11}, 2032) == 12);
}

TEST_CASE("IRMAA tier edges follow the CMS wording", "[irmaa]") {
  const auto rs = retiretier::Rules::untraced(retiretier::test::federal_2027());
  const auto tier = [&](const retiretier::Filing& f, std::int64_t magi) { return retiretier::irmaa_tier(rs, f, Money::dollars(magi)).tier; };
  CHECK(tier(retiretier::test::kJoint, 224000) == 0);
  CHECK(tier(retiretier::test::kJoint, 224001) == 1);
  CHECK(tier(retiretier::test::kJoint, 424000) == 3);
  CHECK(tier(retiretier::test::kJoint, 749999) == 4);
  CHECK(tier(retiretier::test::kJoint, 750000) == 5);
  CHECK(tier(retiretier::test::kIndividual, 499999) == 4);
  CHECK(tier(retiretier::test::kIndividual, 500000) == 5);
  CHECK(tier(retiretier::test::kMfsTogether, 112001) == 4);
  CHECK(tier(retiretier::test::kMfsTogether, 388000) == 5);
  // One cent over a "less than or equal to" bound moves up a tier.
  CHECK(retiretier::irmaa_tier(rs, retiretier::test::kIndividual, Money::parse("112000.01")).tier == 1);
}

TEST_CASE("IRMAA uses the two-year lookback, three years as fallback", "[irmaa]") {
  const auto rs = retiretier::Rules::untraced(retiretier::test::federal_2027());
  const retiretier::Person p{"P", Date{1960, 3, 10}};  // Medicare from March 2025
  std::map<int, retiretier::MagiRecord> magi;
  magi[2024] = {Money::dollars(300000), retiretier::test::kJoint};
  auto r = retiretier::irmaa_for_person(rs, p, 2027, magi);
  REQUIRE(r.computed());
  CHECK(r.year().lookback_tax_year == 2024);
  CHECK(r.year().used_fallback);
  CHECK(retiretier::irmaa_for_person(rs, p, 2027, magi, false).status == IrmaaStatus::MissingMagi);
  magi[2025] = {Money::dollars(100000), retiretier::test::kJoint};
  r = retiretier::irmaa_for_person(rs, p, 2027, magi);
  REQUIRE(r.computed());
  CHECK(r.year().lookback_tax_year == 2025);
  CHECK_FALSE(r.year().used_fallback);
  CHECK(r.year().tier == 0);
}

TEST_CASE("IRMAA tells 'not on Medicare' apart from 'MAGI missing'", "[irmaa]") {
  const auto rs = retiretier::Rules::untraced(retiretier::test::federal_2027());
  const std::map<int, retiretier::MagiRecord> none;  // no MAGI on record at all

  // Born 1969-08-15: Medicare starts August 2034. In 2033 there are no
  // Medicare months, so no IRMAA applies and a missing MAGI is irrelevant.
  const retiretier::Person young{"Y", Date{1969, 8, 15}};
  const auto not_yet = retiretier::irmaa_for_person(rs, young, 2033, none);
  CHECK(not_yet.status == IrmaaStatus::NotOnMedicare);
  CHECK_FALSE(not_yet.on_medicare());
  CHECK_FALSE(not_yet.computed());
  CHECK(not_yet.months_on_medicare == 0);
  CHECK(not_yet.missing_tax_years.empty());
  CHECK_THROWS_AS(not_yet.year(), std::logic_error);

  // In 2034 they are on Medicare for 5 months (Aug-Dec) but there is no MAGI
  // for 2032 (or the 2031 fallback): the answer is unknown, not "no surcharge".
  const auto unknown = retiretier::irmaa_for_person(rs, young, 2034, none);
  CHECK(unknown.status == IrmaaStatus::MissingMagi);
  CHECK(unknown.on_medicare());
  CHECK_FALSE(unknown.computed());
  CHECK(unknown.months_on_medicare == 5);
  CHECK(unknown.missing_tax_years == std::vector<int>{2032, 2031});
  CHECK_THROWS_AS(unknown.year(), std::logic_error);

  // Without fallback only the two-year lookback year is reported missing.
  const auto strict = retiretier::irmaa_for_person(rs, young, 2034, none, false);
  CHECK(strict.status == IrmaaStatus::MissingMagi);
  CHECK(strict.missing_tax_years == std::vector<int>{2032});

  // MAGI for an unrelated year does not satisfy the lookback.
  std::map<int, retiretier::MagiRecord> other;
  other[2030] = {Money::dollars(50000), retiretier::test::kJoint};
  CHECK(retiretier::irmaa_for_person(rs, young, 2034, other).status == IrmaaStatus::MissingMagi);

  // With the lookback year present the result is computed.
  other[2032] = {Money::dollars(50000), retiretier::test::kJoint};
  const auto ok = retiretier::irmaa_for_person(rs, young, 2034, other);
  REQUIRE(ok.computed());
  CHECK(ok.year().tier == 0);
  CHECK(ok.year().annual_addon == Money{});
  CHECK(ok.missing_tax_years.empty());
}

TEST_CASE("2026 rules: IRMAA and Part B premium", "[irmaa][2026]") {
  const auto rs = retiretier::Rules::untraced(retiretier::test::federal_2026());
  CHECK(rs.money("medicare.partb.standard_premium") == Money::parse("202.90"));
  CHECK(retiretier::irmaa_tier(rs, retiretier::test::kJoint, Money::dollars(218000)).tier == 0);
  CHECK(retiretier::irmaa_tier(rs, retiretier::test::kJoint, Money::dollars(218001)).tier == 1);
  CHECK(retiretier::irmaa_tier(rs, retiretier::test::kIndividual, Money::dollars(499999)).tier == 4);
  CHECK(retiretier::irmaa_tier(rs, retiretier::test::kIndividual, Money::dollars(500000)).tier == 5);
  CHECK(retiretier::irmaa_tier(rs, retiretier::test::kMfsTogether, Money::dollars(391000)).tier == 5);
  // A person already on Medicare for all of 2026: 2024 MAGI sets the tier.
  const retiretier::Person p{"P", Date{1960, 3, 10}};
  std::map<int, retiretier::MagiRecord> magi;
  magi[2024] = {Money::dollars(274001), retiretier::test::kJoint};  // joint tier 2
  const auto r = retiretier::irmaa_for_person(rs, p, 2026, magi);
  REQUIRE(r.computed());
  CHECK(r.year().tier == 2);
  CHECK(r.year().months_on_medicare == 12);
  CHECK(r.year().monthly_addon == Money::parse("202.90"));
  CHECK(r.year().annual_part_b_premium == Money::parse("4869.60"));  // (202.90 + 202.90) * 12
}

TEST_CASE("an IRMAA result's trace names every rule behind it", "[irmaa][trace]") {
  const auto& rs = retiretier::test::federal_2027();
  retiretier::Trace trace;
  const std::map<int, retiretier::MagiRecord> magi{{2025, {Money::dollars(300000), retiretier::test::kJoint}}};
  const auto r = retiretier::irmaa_for_person(retiretier::Rules{rs, trace}, {"A", Date{1960, 3, 15}}, 2027, magi);
  REQUIRE(r.computed());
  std::vector<std::string> ids;
  for (const auto& u : trace.uses()) ids.push_back(u.rule_id);
  CHECK(ids == std::vector<std::string>{"medicare.eligibility_age", "irmaa.lookback_years",
                                        "irmaa.partb.tiers.joint", "irmaa.partd.tiers.joint",
                                        "medicare.partb.standard_premium"});
}

TEST_CASE("Part D IRMAA: the CMS tables for 2026 and 2027", "[irmaa][partd]") {
  using retiretier::irmaa_tier;
  namespace t = retiretier::test;
  // CMS fact sheets, "Medicare Part D Income-Related Monthly Adjustment Amounts".
  const auto r26 = retiretier::Rules::untraced(t::federal_2026());
  const auto r27 = retiretier::Rules::untraced(t::federal_2027());
  const std::vector<std::pair<long, const char*>> single26{
      {109000, "0.00"}, {109001, "14.50"}, {137001, "37.50"}, {171001, "60.40"}, {205001, "83.30"}, {500000, "91.00"}};
  for (const auto& [magi, addon] : single26) {
    INFO(magi);
    CHECK(irmaa_tier(r26, t::kIndividual, Money::dollars(magi)).part_d_monthly_addon == Money::parse(addon));
  }
  const std::vector<std::pair<long, const char*>> joint27{
      {224000, "0.00"}, {224001, "15.40"}, {282001, "39.70"}, {354001, "64.00"}, {424001, "88.30"}, {749999, "88.30"},
      {750000, "96.40"}};
  for (const auto& [magi, addon] : joint27) {
    INFO(magi);
    CHECK(irmaa_tier(r27, t::kJoint, Money::dollars(magi)).part_d_monthly_addon == Money::parse(addon));
  }
  CHECK(irmaa_tier(r26, t::kMfsTogether, Money::dollars(109001)).part_d_monthly_addon == Money::parse("83.30"));
  CHECK(irmaa_tier(r27, t::kMfsTogether, Money::dollars(388000)).part_d_monthly_addon == Money::parse("96.40"));
  // Part B and D come back together, same tier.
  const auto both = irmaa_tier(r27, t::kIndividual, Money::dollars(150000));
  CHECK(both.tier == 2);
  CHECK(both.part_b_monthly_addon == Money::parse("209.40"));
  CHECK(both.part_d_monthly_addon == Money::parse("39.70"));
  // irmaa_for_person carries it.
  std::map<int, retiretier::MagiRecord> magi{{2025, {Money::dollars(150000), t::kIndividual}}};
  const auto r = retiretier::irmaa_for_person(r27, {"A", Date{1958, 5, 2}}, 2027, magi);
  REQUIRE(r.computed());
  CHECK(r.year().part_d_monthly_addon == Money::parse("39.70"));
}

TEST_CASE("Part D IRMAA: tables whose tiers disagree are refused", "[irmaa][partd]") {
  auto doc = retiretier::test::read_json(retiretier::test::rules_dir() / "us-federal" / "2027.json");
  for (auto& rule : doc["rules"]) {
    if (rule["rule_id"] == "irmaa.partd.tiers.joint") rule["value"][0]["magi_max"] = "230000";
  }
  const auto rs = retiretier::RuleSet::from_json(doc);
  const auto rules = retiretier::Rules::untraced(rs);
  CHECK_NOTHROW(retiretier::irmaa_tier(rules, retiretier::test::kJoint, Money::dollars(200000)));
  CHECK_THROWS_AS(retiretier::irmaa_tier(rules, retiretier::test::kJoint, Money::dollars(226000)), retiretier::RulesError);
}

TEST_CASE("Part D IRMAA: projected with its own growth index", "[irmaa][partd][projection]") {
  retiretier::ProjectionAssumptions a;
  a.part_b_premium = retiretier::Decimal::parse("0.05");
  a.part_d_premium = retiretier::Decimal::parse("0.06");
  const auto projected = retiretier::project_rules(retiretier::test::federal_2027(), 2028, a);
  const auto rules = retiretier::Rules::untraced(projected);
  const auto tier = retiretier::irmaa_tier(rules, retiretier::test::kIndividual, Money::dollars(150000));
  // 39.70 x 1.06 = 42.082 -> 42.10; Part B 209.40 x 1.05 = 219.87 -> 219.90.
  CHECK(tier.part_d_monthly_addon == Money::parse("42.10"));
  CHECK(tier.part_b_monthly_addon == Money::parse("219.90"));
  // The index names itself in the method.
  CHECK(projected.find("irmaa.partd.tiers.individual")->method.find("monthly_addon: part_d_premium") != std::string::npos);
}
