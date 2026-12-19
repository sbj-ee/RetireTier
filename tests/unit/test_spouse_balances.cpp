#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <stdexcept>
#include <string>

#include "../test_support.hpp"
#include "retiretier/plan.hpp"
#include "retiretier/real_dollars.hpp"
#include "retiretier/report.hpp"

using namespace retiretier;
using Catch::Matchers::ContainsSubstring;

namespace {

// An age-gapped couple (synthetic): Alex (primary, born 1958) and Jordan
// (born 1964). Fixed conversions of 60,000 a year, 2026-2030.
nlohmann::json couple_doc() {
  nlohmann::json amounts = nlohmann::json::object();
  for (int y = 2026; y <= 2030; ++y) amounts[std::to_string(y)] = "60000";
  return nlohmann::json{{"start_year", 2026},
                        {"end_year", 2036},
                        {"filing_status", "mfj"},
                        {"people",
                         nlohmann::json::array({{{"name", "Alex"},
                                                 {"birth_date", "1958-01-01"},
                                                 {"traditional_balance", "200000"},
                                                 {"roth_balance", "10000"}},
                                                {{"name", "Jordan"},
                                                 {"birth_date", "1964-01-01"},
                                                 {"traditional_balance", "500000"},
                                                 {"roth_balance", "20000"}}})},
                        {"conversions", {{"strategy", "fixed"}, {"amounts", amounts}}},
                        {"investment_return", "0.05"},
                        {"ss_cola", "0.02"},
                        {"inflation", "0.03"}};
}

PlanResult run(const nlohmann::json& doc) { return run_plan(plan_from_json(doc), test::rules_dir()); }

const PlanPersonYear& person(const PlanResult& r, std::size_t year_index, std::size_t who) {
  return r.years[year_index].people[who];
}

Money total_rmd(const PlanResult& r, std::size_t who) {
  Money s;
  for (const auto& y : r.years) s += y.people[who].rmd;
  return s;
}

// Every per-person field of every year, as strings, for exact comparison.
std::string fingerprint(const PlanResult& r) {
  std::string s;
  for (const auto& y : r.years) {
    s += std::to_string(y.year) + ":" + y.total_tax.to_string();
    for (const auto& p : y.people) {
      for (Money m : {p.traditional_start, p.rmd, p.withdrawal, p.conversion, p.roth_withdrawal, p.traditional_end,
                      p.roth_start, p.roth_end}) {
        s += " " + m.to_string();
      }
    }
    s += "\n";
  }
  return s;
}

void check_aggregates(const PlanResult& r) {
  for (const auto& y : r.years) {
    Money trad, roth;
    for (const auto& p : y.people) {
      trad += p.traditional_end;
      roth += p.roth_end;
    }
    CHECK(trad.cents() >= 0);
    CHECK(roth.cents() >= 0);
  }
  Money trad, roth;
  for (const auto& p : r.years.back().people) {
    trad += p.traditional_end;
    roth += p.roth_end;
  }
  CHECK(trad == r.ending_traditional);
  CHECK(roth == r.ending_roth);
}

}  // namespace

TEST_CASE("per-spouse: omitting conversions.source, or \"primary_first\", keeps results bit-for-bit", "[plan][source]") {
  const auto base = couple_doc();
  auto explicit_default = base;
  explicit_default["conversions"]["source"] = "primary_first";
  const PlanResult a = run(base);
  const PlanResult b = run(explicit_default);
  CHECK(fingerprint(a) == fingerprint(b));
  CHECK_FALSE(plan_from_json(base).conversions.source.has_value());
  CHECK(plan_from_json(explicit_default).conversions.source == "primary_first");

  // The example plan's conversions come from the primary first.
  const PlanResult c = run(base);
  CHECK(person(c, 0, 0).conversion == Money::dollars(60000));
  CHECK(person(c, 0, 1).conversion == Money{});
}

TEST_CASE("per-spouse: aggregate balances equal the sum of per-person balances, nominal and real", "[plan][source]") {
  for (const char* src : {"primary_first", "older_first", "younger_first", "largest_first", "Alex", "Jordan"}) {
    auto doc = couple_doc();
    doc["conversions"]["source"] = src;
    doc["people"][0]["death_date"] = "2033-06-01";
    const Plan p = plan_from_json(doc);
    const PlanResult r = run_plan(p, test::rules_dir());
    const PlanResult real = to_start_year_dollars(p, r, plan_inflation(p));
    for (const PlanResult* res : {&r, &real}) {
      check_aggregates(*res);
      for (const auto& y : res->years) {
        REQUIRE(y.people.size() == 2);
        CHECK(y.people[0].name == "Alex");
        CHECK(y.people[1].name == "Jordan");
      }
    }
    // Real dollars are smaller than nominal in later years.
    CHECK(real.years.back().people[1].traditional_end < r.years.back().people[1].traditional_end);
    // After the year of death the deceased holds nothing.
    CHECK(r.years.back().people[0].traditional_end == Money{});
    CHECK(r.years.back().people[0].roth_end == Money{});
  }
}

TEST_CASE("per-spouse: a named source converts only from that person, into that person's Roth", "[plan][source]") {
  auto doc = couple_doc();
  doc["conversions"]["source"] = "Jordan";
  const PlanResult r = run(doc);
  for (std::size_t k = 0; k < 5; ++k) {
    CHECK(person(r, k, 0).conversion == Money{});
    CHECK(person(r, k, 1).conversion == Money::dollars(60000));
  }
  // Alex's Roth only grows from its own 10,000; Jordan's takes every conversion.
  CHECK(person(r, 0, 0).roth_end == Money::parse("10500.00"));
  CHECK(person(r, 0, 1).roth_end == Money::parse("84000.00"));
  CHECK(person(r, 0, 0).traditional_end == Money::parse("210000.00"));
  CHECK(person(r, 0, 1).traditional_end == Money::parse("462000.00"));

  // Converting from Alex's account removes Alex's later RMDs.
  auto alex = couple_doc();
  alex["conversions"]["source"] = "Alex";
  const PlanResult ra = run(alex);
  CHECK(total_rmd(ra, 0) == Money{});
  CHECK(total_rmd(r, 0) > Money::dollars(50000));

  // "primary" and "spouse" name people[0] and people[1].
  auto primary = couple_doc();
  primary["conversions"]["source"] = "primary";
  CHECK(fingerprint(run(primary)) == fingerprint(ra));
  auto spouse = couple_doc();
  spouse["conversions"]["source"] = "spouse";
  CHECK(fingerprint(run(spouse)) == fingerprint(r));
}

TEST_CASE("per-spouse: a named source caps at that person's balance without spilling over", "[plan][source]") {
  auto doc = couple_doc();
  nlohmann::json amounts = nlohmann::json::object();
  for (int y = 2026; y <= 2030; ++y) amounts[std::to_string(y)] = "250000";
  doc["conversions"]["amounts"] = amounts;
  doc["end_year"] = 2027;
  doc["conversions"]["source"] = "Alex";
  const PlanResult named = run(doc);
  CHECK(person(named, 0, 0).conversion == Money::dollars(200000));
  CHECK(person(named, 0, 1).conversion == Money{});
  CHECK(person(named, 1, 0).conversion == Money{});
  CHECK(person(named, 1, 1).conversion == Money{});
  CHECK(person(named, 0, 1).traditional_end == Money::parse("525000.00"));

  // The default spills the rest over to the spouse.
  doc["conversions"].erase("source");
  const PlanResult d = run(doc);
  CHECK(person(d, 0, 0).conversion == Money::dollars(200000));
  CHECK(person(d, 0, 1).conversion == Money::dollars(50000));
}

TEST_CASE("per-spouse: older_first, younger_first and largest_first draw order and spillover", "[plan][source]") {
  auto doc = couple_doc();
  nlohmann::json amounts = nlohmann::json::object();
  amounts["2026"] = "250000";
  doc["conversions"]["amounts"] = amounts;

  doc["conversions"]["source"] = "older_first";
  const PlanResult older = run(doc);
  CHECK(person(older, 0, 0).conversion == Money::dollars(200000));
  CHECK(person(older, 0, 1).conversion == Money::dollars(50000));

  doc["conversions"]["source"] = "younger_first";
  const PlanResult younger = run(doc);
  CHECK(person(younger, 0, 0).conversion == Money{});
  CHECK(person(younger, 0, 1).conversion == Money::dollars(250000));

  doc["conversions"]["source"] = "largest_first";
  const PlanResult largest = run(doc);
  CHECK(person(largest, 0, 0).conversion == Money{});
  CHECK(person(largest, 0, 1).conversion == Money::dollars(250000));

  // The older spouse listed second: older_first then differs from the default.
  auto swapped = couple_doc();
  std::swap(swapped["people"][0], swapped["people"][1]);
  swapped["conversions"]["amounts"] = amounts;
  const PlanResult d = run(swapped);
  CHECK(person(d, 0, 0).conversion == Money::dollars(250000));  // primary (Jordan) first
  CHECK(person(d, 0, 1).conversion == Money{});
  swapped["conversions"]["source"] = "older_first";
  const PlanResult o = run(swapped);
  CHECK(person(o, 0, 1).conversion == Money::dollars(200000));  // Alex, older
  CHECK(person(o, 0, 0).conversion == Money::dollars(50000));
}

TEST_CASE("per-spouse: the source changes whose RMDs come later for an age-gapped couple", "[plan][source]") {
  const PlanResult d = run(couple_doc());
  auto younger = couple_doc();
  younger["conversions"]["source"] = "younger_first";
  const PlanResult y = run(younger);
  // Default (Alex first) empties Alex's account before Alex's RMDs start.
  CHECK(total_rmd(d, 0) == Money{});
  // younger_first leaves Alex's account alone, so Alex has RMDs from 73.
  CHECK(total_rmd(y, 0) > Money::dollars(50000));
  CHECK(total_rmd(y, 1) == Money{});
  Money conv_d, conv_y;
  for (const auto& yr : d.years) conv_d += yr.people[0].conversion + yr.people[1].conversion;
  for (const auto& yr : y.years) conv_y += yr.people[0].conversion + yr.people[1].conversion;
  CHECK(conv_d == conv_y);  // the same total is converted, from different accounts
}

TEST_CASE("per-spouse: conversions.source in variants", "[plan][source]") {
  auto doc = couple_doc();
  doc["variants"] = nlohmann::json::array(
      {{{"name", "younger"}, {"patch", {{"conversions", {{"source", "younger_first"}}}}}},
       {{"name", "jordan"}, {"patch", {{"conversions", {{"source", "Jordan"}}}}}},
       {{"name", "bad"}, {"patch", {{"conversions", {{"source", "nobody"}}}}}}});
  CHECK_THROWS_WITH(plans_from_json(doc), ContainsSubstring("variant \"bad\""));
  doc["variants"].erase(2);
  const auto plans = plans_from_json(doc);
  REQUIRE(plans.size() == 3);
  CHECK_FALSE(plans[0].plan.conversions.source.has_value());
  CHECK(plans[1].plan.conversions.source == "younger_first");
  CHECK(plans[2].plan.conversions.source == "Jordan");
  const PlanResult base = run_plan(plans[0].plan, test::rules_dir());
  const PlanResult y = run_plan(plans[1].plan, test::rules_dir());
  CHECK(person(base, 0, 0).conversion == Money::dollars(60000));
  CHECK(person(y, 0, 1).conversion == Money::dollars(60000));
  CHECK(person(run_plan(plans[2].plan, test::rules_dir()), 0, 1).conversion == Money::dollars(60000));

  // A variant can clear the source with null.
  auto with = couple_doc();
  with["conversions"]["source"] = "younger_first";
  with["variants"] = nlohmann::json::array({{{"name", "default"}, {"patch", {{"conversions", {{"source", nullptr}}}}}}});
  const auto cleared = plans_from_json(with);
  CHECK_FALSE(cleared[1].plan.conversions.source.has_value());
  CHECK(fingerprint(run_plan(cleared[1].plan, test::rules_dir())) == fingerprint(base));
}

TEST_CASE("per-spouse: conversions.source is validated", "[plan][source]") {
  auto doc = couple_doc();
  doc["conversions"]["source"] = "pro_rata";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("conversions.source: \"pro_rata\""));
  doc["conversions"]["source"] = "Casey";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("\"Alex\", \"Jordan\""));
  doc["conversions"]["source"] = 3;
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("conversions.source: expected a string"));

  // "spouse" needs a joint plan.
  nlohmann::json single = nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2027, "filing_status": "single",
    "people": [{"name": "Sam", "birth_date": "1958-06-01", "traditional_balance": "400000"}],
    "conversions": {"strategy": "fixed", "amounts": {"2026": "10000"}, "source": "spouse"},
    "investment_return": "0.04", "ss_cola": "0.02"})");
  CHECK_THROWS_WITH(plan_from_json(single), ContainsSubstring("conversions.source"));
  single["conversions"]["source"] = "Sam";
  CHECK(run(single).years[0].people[0].conversion == Money::dollars(10000));
}

TEST_CASE("per-spouse: a named source who has died converts nothing, without spilling over", "[plan][source][survivor]") {
  auto doc = nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2028, "filing_status": "mfj",
    "people": [
      {"name": "Pat", "birth_date": "1952-03-15", "traditional_balance": "500000", "death_date": "2026-09-10"},
      {"name": "Lee", "birth_date": "1955-08-20", "traditional_balance": "200000", "roth_balance": "30000"}],
    "conversions": {"strategy": "fixed", "amounts": {"2027": "15000", "2028": "15000"}, "source": "Pat"},
    "investment_return": "0.05", "ss_cola": "0.02"})");
  const PlanResult r = run(doc);
  for (std::size_t k = 1; k < 3; ++k) {
    CHECK(person(r, k, 0).conversion == Money{});
    CHECK(person(r, k, 1).conversion == Money{});
  }
  doc["conversions"]["source"] = "Lee";
  const PlanResult lee = run(doc);
  CHECK(person(lee, 1, 1).conversion == Money::dollars(15000));
  doc["conversions"]["source"] = "older_first";
  const PlanResult older = run(doc);
  CHECK(person(older, 1, 1).conversion == Money::dollars(15000));  // only the survivor is living
}

TEST_CASE("per-spouse: report JSON carries each person's balances, RMDs and conversions", "[report][source]") {
  auto doc = couple_doc();
  doc["conversions"]["source"] = "Jordan";
  const auto plans = plans_from_json(doc);
  const std::vector<PlanResult> results{run_plan(plans[0].plan, test::rules_dir())};
  const auto data = report_data(plans, results);
  const auto& y = data["plans"][0]["years"][0];
  REQUIRE(y["people"].size() == 2);
  CHECK(y["people"][1]["name"] == "Jordan");
  CHECK(y["people"][1]["converted"] == 6000000);
  CHECK(y["people"][0]["converted"] == 0);
  CHECK(y["people"][0]["traditional_start"] == 20000000);
  CHECK(y["people"][1]["traditional_end"] == 46200000);
  CHECK(y["people"][1]["roth_end"] == 8400000);
  CHECK(y["people"][0]["roth_end"].get<long long>() + y["people"][1]["roth_end"].get<long long>() ==
        y["roth_end"].get<long long>());
  const std::string html = report_html(data);
  const std::string open = "<script id=\"report-data\" type=\"application/json\">";
  const auto a = html.find(open);
  REQUIRE(a != std::string::npos);
  const auto embedded = nlohmann::json::parse(html.substr(a + open.size(), html.find("</script>", a) - a - open.size()));
  CHECK(embedded["plans"][0]["years"][0]["people"][1]["traditional_end"] == 46200000);
  CHECK(embedded["plans"][0]["years"][5]["people"][0].contains("rmd"));
}
