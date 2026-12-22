#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "../test_support.hpp"
#include "retiretier/federal_tax.hpp"
#include "retiretier/projection.hpp"

using Catch::Matchers::ContainsSubstring;
using nlohmann::json;
using retiretier::Decimal;
using retiretier::FilingStatus;
using retiretier::Money;
using retiretier::ProjectionAssumptions;
using retiretier::Rounding;
using retiretier::RuleSet;
using retiretier::Rules;
using retiretier::RulesError;

namespace {
ProjectionAssumptions rates(const char* cpi, const char* chained, const char* part_b, const char* awi) {
  return {Decimal::parse(cpi), Decimal::parse(chained), Decimal::parse(part_b), Decimal::parse(awi), {}};
}

const RuleSet& fed_2027() { return retiretier::test::federal_2027(); }

bool mentions(const std::vector<std::string>& problems, const std::string& needle) {
  return std::any_of(problems.begin(), problems.end(),
                     [&](const std::string& p) { return p.find(needle) != std::string::npos; });
}

json doc_with_rule(json rule) {
  return json{{"schema_version", 1},
              {"jurisdiction", "us-federal"},
              {"tax_year", 2026},
              {"status", "published"},
              {"references",
               {{"r1",
                 {{"ref_id", "r1"},
                  {"source_type", "irc_section"},
                  {"title", "T"},
                  {"document_id", "IRC"},
                  {"publisher", "Congress"},
                  {"url", "https://example.gov/x"},
                  {"effective_tax_year", 2026},
                  {"retrieved", "2026-12-15"},
                  {"locator", "s"}}}}},
              {"rules", json::array({rule})}};
}

json usd_rule(const char* id, json indexing) {
  return {{"rule_id", id},        {"value", "6000"},    {"unit", "usd"},       {"effective_year", 2026},
          {"kind", "statutory"},  {"indexing", indexing}, {"refs", {"r1"}}};
}
}  // namespace

TEST_CASE("rounding to a statutory multiple", "[projection]") {
  using retiretier::round_to_multiple;
  const Money d25 = Money::dollars(25);
  CHECK(round_to_multiple(Money::parse("13179.52"), d25, Rounding::Down) == Money::dollars(13175));
  CHECK(round_to_multiple(Money::parse("13175.01"), d25, Rounding::Up) == Money::dollars(13200));
  CHECK(round_to_multiple(Money::dollars(13175), d25, Rounding::Up) == Money::dollars(13175));
  CHECK(round_to_multiple(Money::dollars(237500), Money::dollars(1000), Rounding::Nearest) == Money::dollars(238000));
  CHECK(round_to_multiple(Money::parse("237499.99"), Money::dollars(1000), Rounding::Nearest) ==
        Money::dollars(237000));
  CHECK(round_to_multiple(Money::parse("235.28"), Money::parse("0.10"), Rounding::Nearest) == Money::parse("235.30"));
  CHECK(round_to_multiple(Money::parse("-10.01"), Money::dollars(5), Rounding::Down) == Money::dollars(-15));
  CHECK_THROWS(round_to_multiple(Money::dollars(1), Money{}, Rounding::Down));
}

TEST_CASE("an amount grows yearly, then takes the statutory rounding", "[projection]") {
  // 12,800 x 1.03 = 13,184; x 1.03 = 13,579.52; down to $25 = 13,575.
  CHECK(retiretier::project_amount(Money::dollars(12800), Decimal::parse("0.03"), 2, Money::dollars(25),
                                 Rounding::Down) == Money::dollars(13575));
  CHECK(retiretier::project_amount(Money::dollars(12800), Decimal{}, 5, Money::dollars(25), Rounding::Down) ==
        Money::dollars(12800));
  // Zero growth leaves an off-grid published amount alone ...
  CHECK(retiretier::project_amount(Money::dollars(24925), Decimal{}, 3, Money::dollars(50), Rounding::Down) ==
        Money::dollars(24925));
  // ... but any growth applies the statutory rounding.
  CHECK(retiretier::project_amount(Money::dollars(24925), Decimal::parse("0.01"), 1, Money::dollars(50),
                                 Rounding::Down) == Money::dollars(25150));  // 25,174.25
  CHECK_THROWS(retiretier::project_amount(Money::dollars(1), Decimal{}, -1, Money::dollars(1), Rounding::Down));
}

TEST_CASE("projecting 2027 federal rules to 2029", "[projection]") {
  const auto rs = retiretier::project_rules(fed_2027(), 2029, rates("0.03", "0.03", "0.06", "0.04"));
  const auto r = Rules::untraced(rs);
  CHECK(rs.tax_year() == 2029);
  CHECK(rs.status() == "projected");
  CHECK(rs.projected_from() == 2027);
  CHECK_THAT(rs.status_note(), ContainsSubstring("projected from 2027 (2 years)"));

  // chained CPI, down to $50: 33,200 -> 34,196 -> 35,221.88 -> 35,200.
  CHECK(r.money("fed.standard_deduction.mfj") == Money::dollars(35200));
  // Brackets: "over" grows, rates do not.
  const auto sched = retiretier::schedule_from_rule(r, "fed.brackets.single");
  CHECK(sched.at(0).start == Money{});
  CHECK(sched.at(1).start == Money::dollars(13575));
  CHECK(sched.at(1).rate == Decimal::parse("0.12"));
  // Part B premium, nearest $0.10: 209.40 -> 221.96 -> 235.28 -> 235.30.
  CHECK(r.money("medicare.partb.standard_premium") == Money::parse("235.30"));

  // IRMAA: thresholds by CPI-U to $1,000; add-ons by Part B growth to $0.10.
  const auto& joint = r.table("irmaa.partb.tiers.joint");
  CHECK(joint.at(0).at("magi_max") == "238000.00");  // 224,000 x 1.03^2 = 237,641.60
  CHECK(joint.at(1).at("monthly_addon") == "94.00");  // 83.70 -> 88.72 -> 94.04
  CHECK(joint.at(0).at("monthly_addon") == "0.00");
  CHECK(joint.back().at("magi_max").is_null());  // open-ended top tier stays open
  CHECK(joint.at(0).at("max_inclusive") == true);

  // Fixed in law: carried forward with its kind.
  CHECK(r.money("ss.base_amount.joint") == Money::dollars(32000));
  CHECK(r.get("ss.base_amount.joint").kind == "statutory");
  CHECK(r.get("rmd.uniform_lifetime").kind == "published");

  // Indexed values are marked projected and say how.
  const auto& sd = r.get("fed.standard_deduction.mfj");
  CHECK(sd.kind == "projected");
  CHECK(sd.effective_year == 2029);
  CHECK(sd.method == "projected from 2027 over 2 years (chained_cpi_u 3%/yr, rounded down to $50.00)");
  CHECK_THAT(r.get("irmaa.partb.tiers.joint").method,
             ContainsSubstring("magi_max: cpi_u 3%/yr, rounded nearest to $1000.00; monthly_addon: part_b_premium"));
  // The base value's sources stay attached.
  CHECK(sd.refs == fed_2027().find("fed.standard_deduction.mfj")->refs);
}

TEST_CASE("not_projected rules are absent and say why", "[projection]") {
  const auto rs = retiretier::project_rules(fed_2027(), 2028, ProjectionAssumptions::constant_dollars());
  CHECK_FALSE(rs.has("ss.cola"));
  REQUIRE(rs.omitted().count("ss.cola") == 1);
  CHECK_THROWS_WITH(Rules::untraced(rs).decimal("ss.cola"), ContainsSubstring("not projected"));
  CHECK_THROWS_WITH(Rules::untraced(rs).money("no.such.rule"), ContainsSubstring("no rule 'no.such.rule'"));
}

TEST_CASE("constant dollars reproduces the base year's numbers", "[projection]") {
  const auto rs = retiretier::project_rules(fed_2027(), 2032, ProjectionAssumptions::constant_dollars());
  REQUIRE(rs.rules().size() == fed_2027().rules().size() - rs.omitted().size());
  for (const auto& [id, rule] : rs.rules()) {
    INFO(id);
    const auto* original = fed_2027().find(id);
    REQUIRE(original != nullptr);
    CHECK(rule.value == original->value);
  }
  for (const char* status : {"single", "mfj", "mfs", "hoh"}) {
    const auto fs = retiretier::parse_filing_status(status);
    CHECK(retiretier::income_tax(Rules::untraced(rs), fs, Money::dollars(250000)) ==
          retiretier::income_tax(Rules::untraced(fed_2027()), fs, Money::dollars(250000)));
  }
}

TEST_CASE("a trace marks projected values and carries their method", "[projection][trace]") {
  const auto rs = retiretier::project_rules(fed_2027(), 2030, rates("0.025", "0.025", "0.05", "0.035"));
  retiretier::Trace trace;
  (void)retiretier::income_tax(Rules{rs, trace}, FilingStatus::MarriedJoint, Money::dollars(150000));
  REQUIRE(trace.uses().size() == 1);
  CHECK(trace.any_projected());
  CHECK_FALSE(trace.any_stale());
  CHECK(trace.uses()[0].kind == "projected");
  CHECK(trace.uses()[0].rules_tax_year == 2030);
  CHECK_THAT(trace.uses()[0].method, ContainsSubstring("chained_cpi_u 2.5%/yr"));
}

TEST_CASE("effective_through drops a rule after its sunset", "[projection]") {
  auto rule = usd_rule("fed.senior_deduction", "none");
  rule["effective_through"] = 2028;
  const auto base = RuleSet::from_json(doc_with_rule(rule));
  CHECK(retiretier::project_rules(base, 2028, {}).has("fed.senior_deduction"));
  const auto after = retiretier::project_rules(base, 2029, {});
  CHECK_FALSE(after.has("fed.senior_deduction"));
  CHECK_THROWS_WITH(Rules::untraced(after).money("fed.senior_deduction"),
                    ContainsSubstring("expired after tax year 2028"));
}

TEST_CASE("a fixed statutory rate ignores the scenario, and stays statutory", "[projection]") {
  const auto base = RuleSet::from_json(
      doc_with_rule(usd_rule("a.b", {{"index", "fixed"}, {"rate", "0.01"}, {"round", "nearest"}, {"to", "0.01"}})));
  for (const auto& a : {ProjectionAssumptions{}, rates("0.05", "0.04", "0.06", "0.03")}) {
    const auto p = retiretier::project_rules(base, 2028, a);
    const retiretier::Rule* r = p.find("a.b");
    REQUIRE(r);
    CHECK(r->value == "6120.60");  // 6,000 x 1.01 x 1.01
    CHECK(r->kind == "statutory");
    CHECK_THAT(r->method, ContainsSubstring("statutory 1%/yr"));
  }
  // Beside a scenario index, the result is projected.
  const auto mixed = RuleSet::from_json(doc_with_rule(usd_rule(
      "a.b", json::array({{{"index", "fixed"}, {"rate", "0.01"}, {"round", "nearest"}, {"to", "0.01"}},
                          {{"index", "cpi_u"}, {"round", "down"}, {"to", "50"}}}))));
  CHECK(retiretier::project_rules(mixed, 2027, rates("0.05", "0", "0", "0")).find("a.b")->kind == "projected");
}

TEST_CASE("project_rules refuses bad requests", "[projection]") {
  CHECK_THROWS_AS(retiretier::project_rules(fed_2027(), 2027, {}), RulesError);
  CHECK_THROWS_AS(retiretier::project_rules(fed_2027(), 2026, {}), RulesError);
  const auto projected = retiretier::project_rules(fed_2027(), 2028, {});
  CHECK_THROWS_WITH(retiretier::project_rules(projected, 2029, {}), ContainsSubstring("published or partial"));
  CHECK_THROWS(retiretier::project_rules(fed_2027(), 2028, rates("1.5", "0", "0", "0")));
  CHECK_THROWS(retiretier::project_rules(fed_2027(), 2028, rates("0", "-0.6", "0", "0")));
}

TEST_CASE("resolve_rules loads published years and projects the rest", "[projection]") {
  const auto dir = retiretier::test::rules_dir();
  const auto a = ProjectionAssumptions::constant_dollars();

  const auto y2027 = retiretier::resolve_rules(dir, "us-federal", 2027, a);
  CHECK(y2027.status() == "published");
  CHECK_FALSE(y2027.projected_from());

  const auto y2026 = retiretier::resolve_rules(dir, "us-federal", 2026, a);
  CHECK(y2026.status() == "published");

  const auto y2035 = retiretier::resolve_rules(dir, "us-federal", 2035, a);
  CHECK(y2035.projected_from() == 2027);
  CHECK(y2035.tax_year() == 2035);

  // Wisconsin 2027 is pending: projected from 2026, and the note says so.
  const auto wi = retiretier::resolve_rules(dir, "us-wi", 2027, a);
  CHECK(wi.projected_from() == 2026);
  CHECK_THAT(wi.status_note(), ContainsSubstring("us-wi 2027 is pending"));
  CHECK(Rules::untraced(wi).get("wi.brackets.single").kind == "projected");

  CHECK_THROWS_WITH(retiretier::resolve_rules(dir, "us-federal", 2020, a),
                    ContainsSubstring("no earlier published year"));
  CHECK_THROWS_AS(retiretier::resolve_rules(dir, "us-zz", 2030, a), RulesError);
}

TEST_CASE("indexing is validated", "[projection][rules]") {
  const auto problems = [](json rule) { return retiretier::validate_rules_json(doc_with_rule(std::move(rule))); };
  CHECK(problems(usd_rule("a", "none")).empty());
  CHECK(problems(usd_rule("a", "not_projected")).empty());
  CHECK(problems(usd_rule("a", {{"index", "cpi_u"}, {"round", "down"}, {"to", "50"}})).empty());

  auto missing = usd_rule("a", "none");
  missing.erase("indexing");
  CHECK(mentions(problems(missing), "missing indexing"));
  CHECK(mentions(problems(usd_rule("a", "sometimes")), "\"none\" or \"not_projected\""));
  CHECK(mentions(problems(usd_rule("a", {{"index", "gdp"}, {"round", "down"}, {"to", "50"}})), "index must be"));
  CHECK(mentions(problems(usd_rule("a", {{"index", "cpi_u"}, {"round", "sideways"}, {"to", "50"}})), "round must"));
  CHECK(mentions(problems(usd_rule("a", {{"index", "cpi_u"}, {"round", "down"}, {"to", "0"}})), "positive"));
  CHECK(mentions(problems(usd_rule("a", {{"index", "cpi_u"}, {"round", "down"}, {"to", "50"}, {"fields", {"x"}}})),
                 "only to tables"));
  CHECK(mentions(problems(usd_rule("a", {{"index", "cpi_u"}, {"round", "down"}, {"to", "50"}, {"extra", 1}})),
                 "unknown key"));

  auto rate = usd_rule("a", {{"index", "cpi_u"}, {"round", "down"}, {"to", "50"}});
  rate["unit"] = "rate";
  rate["value"] = "0.05";
  CHECK(mentions(problems(rate), "only usd values"));

  json table = {{"rule_id", "fed.brackets.single"},
                {"value", json::array({{{"over", "0"}, {"rate", "0.10"}}, {{"over", "100"}, {"rate", "0.12"}}})},
                {"unit", "table"},
                {"effective_year", 2026},
                {"kind", "published"},
                {"indexing", {{"index", "chained_cpi_u"}, {"round", "down"}, {"to", "25"}}},
                {"refs", {"r1"}}};
  CHECK(mentions(problems(table), "needs 'fields'"));
  table["indexing"]["fields"] = {"over"};
  CHECK(problems(table).empty());
  table["indexing"]["fields"] = {"under"};
  CHECK(mentions(problems(table), "does not appear"));

  // "fixed": the statute's own rate, given as "rate"; no other index takes one.
  CHECK(problems(usd_rule("a", {{"index", "fixed"}, {"rate", "0.01"}, {"round", "nearest"}, {"to", "0.01"}})).empty());
  CHECK(mentions(problems(usd_rule("a", {{"index", "fixed"}, {"round", "nearest"}, {"to", "0.01"}})),
                 "needs a 'rate'"));
  CHECK(mentions(problems(usd_rule("a", {{"index", "fixed"}, {"rate", "2"}, {"round", "nearest"}, {"to", "0.01"}})),
                 "between -0.5 and 1"));
  CHECK(mentions(problems(usd_rule("a", {{"index", "cpi_u"}, {"rate", "0.01"}, {"round", "down"}, {"to", "50"}})),
                 "only for index \"fixed\""));

  auto sunset = usd_rule("a", "none");
  sunset["effective_through"] = 2025;
  CHECK(mentions(problems(sunset), "before effective_year"));
}

TEST_CASE("inflation by year shifts the projection", "[projection][inflation]") {
  using retiretier::shifted_rate;
  // (1 + g) x (1 + actual) / (1 + assumed) - 1, to 9 places.
  CHECK(shifted_rate(Decimal::parse("0.025"), Decimal::parse("0.08"), Decimal::parse("0.025")) == Decimal::parse("0.08"));
  CHECK(shifted_rate(Decimal::parse("0.03"), Decimal::parse("0.10"), Decimal::parse("0.02")) ==
        Decimal::parse("0.110784314"));  // 1.133 / 1.02 = 1.1107843137...
  CHECK(shifted_rate(Decimal::parse("0.05"), Decimal::parse("0.02"), Decimal::parse("0.02")) == Decimal::parse("0.05"));

  // 2027's inflation is 10% against 3% assumed: growth into 2028 is 10%,
  // into 2029 3% again.
  auto a = rates("0.03", "0.03", "0.06", "0.04");
  a.assumed_inflation = Decimal::parse("0.03");
  a.inflation_by_year[2027] = Decimal::parse("0.10");
  CHECK(a.varies(2027, 2029));
  CHECK(a.varies(2027, 2028));
  CHECK_FALSE(a.varies(2028, 2029));
  CHECK(a.rate_for("chained_cpi_u", 2028) == Decimal::parse("0.1"));
  CHECK(a.rate_for("chained_cpi_u", 2029) == Decimal::parse("0.03"));
  const auto rs = retiretier::project_rules(fed_2027(), 2029, a);
  const auto r = Rules::untraced(rs);
  // 33,200 x 1.10 = 36,520; x 1.03 = 37,615.60; down to $50 = 37,600.
  CHECK(r.money("fed.standard_deduction.mfj") == Money::dollars(37600));
  // 224,000 x 1.10 x 1.03 = 253,792, nearest $1,000.
  CHECK(r.table("irmaa.partb.tiers.joint").at(0).at("magi_max") == "254000.00");
  CHECK_THAT(rs.status_note(), ContainsSubstring("shifted by inflation by year against 3% assumed"));
  CHECK_THAT(r.get("fed.standard_deduction.mfj").method, ContainsSubstring("chained_cpi_u 3%/yr shifted by inflation by year"));
  // A statutory rate is not shifted: the SALT limit's 101% a year.
  const RuleSet constant_set = retiretier::project_rules(fed_2027(), 2029, rates("0.03", "0.03", "0.06", "0.04"));
  CHECK(r.money("fed.salt.limit") == Rules::untraced(constant_set).money("fed.salt.limit"));

  // The cache: projected afresh when the years vary, otherwise the cached set.
  retiretier::RulesCache cache(retiretier::test::rules_dir());
  const auto varying = cache.get_varying("us-federal", 2029, a);
  REQUIRE(varying);
  CHECK(Rules::untraced(*varying).money("fed.standard_deduction.mfj") == Money::dollars(37600));
  CHECK_FALSE(cache.get_varying("us-federal", 2027, a));  // published
  auto later = a;
  later.inflation_by_year = {{2029, Decimal::parse("0.10")}};
  CHECK_FALSE(cache.get_varying("us-federal", 2029, later));  // only moves 2030
  // get ignores inflation_by_year.
  CHECK(Rules::untraced(cache.get("us-federal", 2029, a)).money("fed.standard_deduction.mfj") ==
        Rules::untraced(cache.get("us-federal", 2029, rates("0.03", "0.03", "0.06", "0.04"))).money("fed.standard_deduction.mfj"));
}
