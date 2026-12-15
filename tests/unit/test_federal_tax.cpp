#include <catch2/catch_test_macros.hpp>

#include "../test_support.hpp"
#include "tierline/federal_tax.hpp"

using tierline::FilingStatus;
using tierline::Money;

TEST_CASE("2027 MFJ tax at bracket edges", "[federal]") {
  const auto& rs = tierline::test::federal_2027();
  const auto tax = [&](const char* ti) {
    return tierline::federal_income_tax(rs, FilingStatus::MarriedJoint, Money::parse(ti)).to_string();
  };
  CHECK(tax("0") == "0.00");
  CHECK(tax("-500") == "0.00");
  CHECK(tax("25600") == "2560.00");
  CHECK(tax("25601") == "2560.12");
  CHECK(tax("104050") == "11974.00");
  CHECK(tax("1000000") == "289640.00");  // 213,290.50 + 37% of 206,350
}

TEST_CASE("2027 standard deduction with additional amounts", "[federal]") {
  const auto& rs = tierline::test::federal_2027();
  CHECK(tierline::standard_deduction(rs, FilingStatus::MarriedJoint, 0) == Money::dollars(33200));
  CHECK(tierline::standard_deduction(rs, FilingStatus::MarriedJoint, 2) == Money::dollars(36600));
  CHECK(tierline::standard_deduction(rs, FilingStatus::Single, 1) == Money::dollars(18700));
  CHECK_THROWS(tierline::standard_deduction(rs, FilingStatus::Single, 5));
}

TEST_CASE("tax computation records the rules it used", "[federal][provenance]") {
  const auto& rs = tierline::test::federal_2027();
  rs.clear_uses();
  (void)tierline::federal_income_tax(rs, FilingStatus::Single, Money::dollars(50000));
  REQUIRE(rs.uses().size() == 1);
  CHECK(rs.uses()[0].rule_id == "fed.brackets.single");
  CHECK(rs.reference(rs.uses()[0].refs.at(0)).document_id == "Rev. Proc. 2026-35");
}

TEST_CASE("Tax Table rows use the midpoint", "[federal]") {
  const auto& rs = tierline::test::federal_2027();
  const auto sched = tierline::schedule_from_rule(rs, "fed.brackets.single");
  CHECK(tierline::tax_table_amount(Money::dollars(3), sched) == Money{});
  CHECK(tierline::tax_table_amount(Money::dollars(7), sched) == Money::dollars(1));
  CHECK_THROWS(tierline::tax_table_amount(Money::dollars(100000), sched));
}

TEST_CASE("Wisconsin 2026 schedule", "[state]") {
  const auto wi = tierline::RuleSet::load_file(tierline::test::rules_dir() / "us-wi" / "2026.json");
  CHECK(tierline::state_tax_from_rule(wi, "wi.brackets.mfj", Money::dollars(20150)).to_string() == "705.25");
  CHECK(tierline::state_tax_from_rule(wi, "wi.brackets.mfj", Money::dollars(100000)).to_string() == "4495.31");
}
