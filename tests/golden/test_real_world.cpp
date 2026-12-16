// Real-world golden tests: published, fully worked cases from official
// sources. Each fixture in tests/golden/real_world/ records its source,
// assumptions and tolerance; this runner dispatches on "calc".
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <map>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "../test_support.hpp"
#include "retiretier/federal_tax.hpp"
#include "retiretier/irmaa.hpp"
#include "retiretier/rmd.hpp"
#include "retiretier/social_security_tax.hpp"
#include "retiretier/wisconsin_tax.hpp"

using namespace retiretier;
using nlohmann::json;

namespace {
std::filesystem::path case_dir() { return test::source_dir() / "tests/golden/real_world"; }

std::vector<std::filesystem::path> fixture_files() {
  std::vector<std::filesystem::path> out;
  for (const auto& e : std::filesystem::directory_iterator(case_dir())) {
    if (e.path().extension() == ".json") out.push_back(e.path());
  }
  std::sort(out.begin(), out.end());
  return out;
}

bool within(Money got, Money want, std::int64_t tolerance_cents) {
  return std::llabs(got.cents() - want.cents()) <= tolerance_cents;
}

std::string str(const json& j) { return j.get<std::string>(); }

void run_case(const json& c) {
  const auto rule_set = RuleSet::load_file(test::source_dir() / str(c["rules_file"]));
  const auto rules = Rules::untraced(rule_set);
  const std::int64_t tol = c["tolerance_cents"].get<std::int64_t>();
  const std::string calc = c["calc"];
  const auto& in = c["inputs"];
  const auto& exp = c["expected"];

  if (calc == "rmd_amount") {
    const Decimal divisor = uniform_lifetime_divisor(rules, in["age"].get<int>());
    CHECK(divisor == Decimal::parse(str(exp["divisor"])));
    const Money got = rmd_amount(Money::parse(str(in["prior_year_end_balance"])), divisor);
    INFO("got " << got.to_string() << " want " << str(exp["rmd"]));
    CHECK(within(got, Money::parse(str(exp["rmd"])), tol));
  } else if (calc == "rmd_schedule") {
    const Date birth = Date::parse(str(in["birth_date"]));
    const auto age = rmd_applicable_age(rules, birth);
    REQUIRE(age);
    CHECK(age->years == exp["applicable_age_years"].get<int>());
    CHECK(first_rmd_year(birth, *age) == exp["first_rmd_year"].get<int>());
    CHECK(required_beginning_date(birth, *age).to_string() == str(exp["required_beginning_date"]));
  } else if (calc == "ss_taxable") {
    const SsTaxInput input{Money::parse(str(in["net_benefits"])), Money::parse(str(in["other_income"])),
                           Money::parse(str(in["adjustments"])), test::filing_for_column(str(in["filing"]))};
    const auto got = taxable_social_security(rules, input);
    INFO("taxable " << got.taxable_benefits.to_string() << " provisional " << got.provisional_income.to_string());
    CHECK(within(got.taxable_benefits, Money::parse(str(exp["taxable_benefits"])), tol));
    if (exp.contains("provisional_income")) {
      CHECK(within(got.provisional_income, Money::parse(str(exp["provisional_income"])), tol));
    }
  } else if (calc == "tax_table_single") {
    const auto sched = schedule_from_rule(rules, "fed.brackets." + str(in["filing_status"]));
    const Money got = tax_table_amount(Money::parse(str(in["taxable_income"])), sched);
    CHECK(within(got, Money::parse(str(exp["tax"])), tol));
  } else if (calc == "tax_table_csv") {
    std::ifstream csv(case_dir() / str(in["csv"]));
    REQUIRE(csv);
    std::string line;
    std::getline(csv, line);  // header
    const std::vector<std::string> cols = exp["columns"].get<std::vector<std::string>>();
    std::vector<Schedule> sched;
    for (const auto& col : cols) sched.push_back(schedule_from_rule(rules, "fed.brackets." + col));
    int rows = 0;
    int mismatches = 0;
    while (std::getline(csv, line)) {
      if (line.empty()) continue;
      std::stringstream ss(line);
      std::string field;
      std::vector<std::int64_t> v;
      while (std::getline(ss, field, ',')) v.push_back(std::stoll(field));
      REQUIRE(v.size() == 2 + cols.size());
      ++rows;
      for (std::size_t k = 0; k < cols.size(); ++k) {
        const Money got = tax_table_amount(Money::dollars(v[0]), sched[k]);
        if (!within(got, Money::dollars(v[2 + k]), tol)) {
          ++mismatches;
          UNSCOPED_INFO("row " << v[0] << "-" << v[1] << " " << cols[k] << ": got " << got.to_string()
                               << " published " << v[2 + k]);
        }
      }
    }
    CHECK(rows == exp["rows"].get<int>());
    CHECK(mismatches == 0);
  } else if (calc == "bracket_base_amounts") {
    for (const auto& row : exp["base_amounts"]) {
      const auto sched = schedule_from_rule(rules, str(row["rule_id"]));
      const Money got = bracket_base_amount(sched, row["bracket_index"].get<std::size_t>());
      INFO(str(row["rule_id"]) << " bracket " << row["bracket_index"] << ": got " << got.to_string());
      CHECK(within(got, Money::parse(str(row["base"])), tol));
    }
  } else if (calc == "standard_deduction") {
    for (const auto& a : exp["amounts"]) {
      const auto status = parse_filing_status(str(a["filing_status"]));
      const Money got = standard_deduction(rules, status, a["boxes"].get<int>());
      INFO(str(a["filing_status"]) << " boxes " << a["boxes"] << ": got " << got.to_string());
      CHECK(within(got, Money::parse(str(a["amount"])), tol));
    }
  } else if (calc == "irmaa_table") {
    const Money standard = rules.money("medicare.partb.standard_premium");
    for (const auto& l : exp["lookups"]) {
      const auto t = irmaa_tier(rules, test::filing_for_column(str(l["filing"])), Money::parse(str(l["magi"])));
      INFO(str(l["filing"]) << " MAGI " << str(l["magi"]));
      CHECK(t.tier == l["tier"].get<int>());
      CHECK(t.part_b_monthly_addon == Money::parse(str(l["monthly_addon"])));
      if (l.contains("total_monthly_premium")) {
        CHECK(standard + t.part_b_monthly_addon == Money::parse(str(l["total_monthly_premium"])));
      }
    }
  } else if (calc == "irmaa_lookback") {
    std::map<int, MagiRecord> magi;
    for (const auto& [y, rec] : in["magi"].items()) {
      magi[std::stoi(y)] = MagiRecord{Money::parse(str(rec["magi"])), test::filing_for_column(str(rec["filing"]))};
    }
    const Person p{"case", Date::parse(str(in["birth_date"]))};
    const auto got = irmaa_for_person(rules, p, in["premium_year"].get<int>(), magi);
    REQUIRE(got.computed());
    CHECK(got.year().lookback_tax_year == exp["lookback_tax_year"].get<int>());
    CHECK(got.year().tier == exp["tier"].get<int>());
  } else if (calc == "wi_school_property_tax_credit_tables") {
    // Each row at its lowest amount and one cent below the next row.
    const auto credit = [&](const char* field, Money amount) {
      const std::string f = field;
      WisconsinCreditInputs rent;
      if (f == "rent_heat_included") rent.rent_heat_included = amount;
      if (f == "rent_heat_not_included") rent.rent_heat_not_included = amount;
      return school_property_tax_credit(rules, FilingStatus::Single, f == "property_tax" ? amount : Money{}, rent);
    };
    const auto check_row = [&](const char* field, const json& row, const char* column) {
      const Money want = Money::parse(str(row[column]));
      const Money low = Money::parse(str(row["at_least"]));
      INFO(field << " " << str(row["at_least"]) << " " << column);
      CHECK(credit(field, low) == want);
      if (row.contains("less_than")) {
        CHECK(credit(field, Money::parse(str(row["less_than"])) - Money::from_cents(1)) == want);
      } else {
        CHECK(credit(field, low * 10) == want);  // "or more"
      }
    };
    std::size_t rows = 0;
    for (const auto& row : exp["renter"]) {
      check_row("rent_heat_included", row, "heat_included");
      check_row("rent_heat_not_included", row, "heat_not_included");
      ++rows;
    }
    check_row("rent_heat_included", exp["renter_or_more"], "heat_included");
    check_row("rent_heat_not_included", exp["renter_or_more"], "heat_not_included");
    for (const auto& row : exp["homeowner"]) {
      check_row("property_tax", row, "credit");
      ++rows;
    }
    check_row("property_tax", exp["homeowner_or_more"], "credit");
    CHECK(rows == 225);
  } else if (calc == "wi_homestead_credit_tables") {
    // Each row at its lowest amount and one cent below the next row.
    using Table = Money (*)(Rules, Money);
    const auto check = [&](Table table, const char* name, const json& rows, const json& below, const json& more) {
      const Money cent = Money::from_cents(1);
      const Money first = Money::parse(str(below["less_than"]));
      INFO(name << " below " << str(below["less_than"]));
      CHECK(table(rules, Money{}) == Money::parse(str(below["amount"])));
      CHECK(table(rules, first - cent) == Money::parse(str(below["amount"])));
      Money expect_from = first;
      for (const auto& row : rows) {
        const Money low = Money::parse(str(row["at_least"]));
        const Money want = Money::parse(str(row["amount"]));
        INFO(name << " " << str(row["at_least"]));
        CHECK(low == expect_from);  // the rows leave no gaps
        CHECK(table(rules, low) == want);
        expect_from = Money::parse(str(row["less_than"]));
        CHECK(table(rules, expect_from - cent) == want);
      }
      CHECK(Money::parse(str(more["at_least"])) == expect_from);
      CHECK(table(rules, expect_from) == Money::parse(str(more["amount"])));
      CHECK(table(rules, expect_from * 10) == Money::parse(str(more["amount"])));
      return rows.size();
    };
    CHECK(check(&homestead_table_a, "A", exp["table_a"], exp["table_a_below"], exp["table_a_or_more"]) == 145);
    CHECK(check(&homestead_table_b, "B", exp["table_b"], exp["table_b_below"], exp["table_b_or_more"]) == 146);
  } else {
    FAIL("unknown calc '" << calc << "'");
  }
}
}  // namespace

TEST_CASE("real-world fixtures carry complete source metadata", "[golden][real_world]") {
  const auto files = fixture_files();
  REQUIRE(files.size() >= 10);
  std::set<std::string> ids;
  for (const auto& f : files) {
    const auto c = test::read_json(f);
    INFO(f.filename().string());
    CHECK(c["case_id"].get<std::string>() + ".json" == f.filename().string());
    CHECK(ids.insert(c["case_id"].get<std::string>()).second);
    for (const char* k : {"title", "url", "retrieved", "locator", "document_id", "publisher"}) {
      CHECK(c["source"].contains(k));
    }
    CHECK(str(c["source"]["url"]).rfind("https://", 0) == 0);
    CHECK(c["tolerance_cents"].is_number_integer());
    CHECK(c["assumptions"].is_array());
    CHECK(c["differences_from_retiretier_model"].is_array());
  }
}

TEST_CASE("real-world README indexes every fixture", "[golden][real_world]") {
  std::ifstream in(case_dir() / "README.md");
  REQUIRE(in);
  const std::string readme((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  for (const auto& f : fixture_files()) {
    INFO(f.filename().string());
    CHECK(readme.find(f.filename().string()) != std::string::npos);
  }
}

TEST_CASE("real-world published cases", "[golden][real_world]") {
  for (const auto& f : fixture_files()) {
    const auto c = test::read_json(f);
    DYNAMIC_SECTION(c["case_id"].get<std::string>()) { run_case(c); }
  }
}
