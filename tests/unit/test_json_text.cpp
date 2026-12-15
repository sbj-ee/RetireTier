#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <fstream>
#include <sstream>

#include "../test_support.hpp"
#include "retiretier/json_text.hpp"
#include "retiretier/plan.hpp"

using namespace retiretier;
using Catch::Matchers::ContainsSubstring;
using nlohmann::json;

namespace {

std::string read_text(const std::filesystem::path& p) {
  std::ifstream in(p);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

}  // namespace

TEST_CASE("json text: changing a value rewrites only that value", "[json_text]") {
  JsonText t(R"({
  "name": "base",
  "people": [
    {"name": "Pat", "traditional_balance": "900000"},
    {"name": "Lee"}
  ],
  "spending": "70000"
})");
  t.set({"spending"}, "75000");
  t.set({"people", std::size_t{0}, "traditional_balance"}, "850000");
  t.set({"name"}, "base \"quoted\"");
  CHECK(t.text() == R"({
  "name": "base \"quoted\"",
  "people": [
    {"name": "Pat", "traditional_balance": "850000"},
    {"name": "Lee"}
  ],
  "spending": "75000"
})");
  CHECK(t.value()["spending"] == "75000");
}

TEST_CASE("json text: adding members follows the object's layout", "[json_text]") {
  JsonText t(R"({
  "start_year": 2026,
  "people": [
    {"name": "Pat"}
  ],
  "conversions": {"strategy": "none"}
})");
  t.set({"inflation"}, "0.025");                                  // own lines: a new line, same indent
  t.set({"people", std::size_t{0}, "roth_balance"}, "40000");     // inline: ", "
  t.set({"conversions", "fill_rate"}, "0.12");
  t.set({"withdrawal_limits", "max_irmaa_tier"}, 0);              // missing objects are made
  CHECK(t.text() == R"({
  "start_year": 2026,
  "people": [
    {"name": "Pat", "roth_balance": "40000"}
  ],
  "conversions": {"strategy": "none", "fill_rate": "0.12"},
  "inflation": "0.025",
  "withdrawal_limits": {"max_irmaa_tier": 0}
})");
}

TEST_CASE("json text: empty containers and appending", "[json_text]") {
  JsonText t(R"({"a": {}, "b": []})");
  t.set({"a", "x"}, 1);
  t.set({"b", std::size_t{0}}, json{{"name", "v"}});
  t.set({"b", std::size_t{1}}, "w");
  CHECK(t.text() == R"({"a": {"x": 1}, "b": [{"name": "v"}, "w"]})");
  CHECK_THROWS_WITH(t.set({"b", std::size_t{5}}, 1), ContainsSubstring("past the end"));
  CHECK_THROWS_WITH(t.set({"a", "x", "y"}, 1), ContainsSubstring("/a/x is not an object"));
  CHECK_THROWS_AS(t.set({"b", "k"}, 1), JsonTextError);
}

TEST_CASE("json text: removing takes the comma along", "[json_text]") {
  JsonText t(R"({
  "a": 1,
  "b": {"x": 1, "y": 2, "z": 3},
  "c": [1, 2, 3],
  "d": {"only": true}
})");
  t.remove({"b", "y"});        // middle
  t.remove({"b", "x"});        // first
  t.remove({"c", std::size_t{2}});
  t.remove({"d", "only"});     // the last one
  t.remove({"missing"});       // nothing
  t.remove({"a"});
  CHECK(t.text() == R"({
  "b": {"z": 3},
  "c": [1, 2],
  "d": {}
})");
  CHECK_THROWS_AS(t.remove({}), JsonTextError);
}

TEST_CASE("json text: strings, escapes and numbers survive", "[json_text]") {
  const std::string src = R"({"s": "a,b}\"]:{", "n": -1.5e3, "t": true, "z": null, "u": "é"})";
  JsonText t(src);
  CHECK(t.value()["s"] == "a,b}\"]:{");
  t.set({"t"}, false);
  CHECK(t.text() == R"({"s": "a,b}\"]:{", "n": -1.5e3, "t": false, "z": null, "u": "é"})");
  t.set({"z"}, json{{"k", json::array({1, "x"})}});
  CHECK(t.text() == R"({"s": "a,b}\"]:{", "n": -1.5e3, "t": false, "z": {"k": [1, "x"]}, "u": "é"})");
  CHECK(t.find({"z", "k", std::size_t{1}})->get<std::string>() == "x");
  CHECK(t.find({"z", "nope"}) == nullptr);
  CHECK_THROWS_WITH(JsonText("{\"a\": }"), ContainsSubstring("not valid JSON"));
}

TEST_CASE("json text: editing the example plans keeps every other line", "[json_text]") {
  for (const char* name : {"example-aca.json", "example-plan.json", "example-brokerage.json", "example-claiming.json"}) {
    INFO(name);
    const std::string src = read_text(test::source_dir() / "docs" / name);
    JsonText t(src);
    t.set({"end_year"}, t.value()["end_year"].get<int>() + 1);
    t.set({"people", std::size_t{0}, "traditional_balance"}, "123456");
    // Still a plan the engine reads, with just those changes.
    const auto plans = plans_from_json(t.value());
    CHECK(plans.front().plan.people.front().traditional_balance == Money::dollars(123456));
    // Only the lines holding them changed.
    auto lines = [](const std::string& s) {
      std::vector<std::string> out;
      std::stringstream ss(s);
      for (std::string l; std::getline(ss, l);) out.push_back(l);
      return out;
    };
    const auto before = lines(src), after = lines(t.text());
    REQUIRE(before.size() == after.size());
    int changed = 0;
    for (std::size_t i = 0; i < before.size(); ++i) changed += before[i] != after[i];
    CHECK(changed <= 2);
  }
}
