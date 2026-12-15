#include <catch2/catch_test_macros.hpp>

#include <stdexcept>

#include "../test_support.hpp"
#include "retiretier/federal_tax.hpp"

using retiretier::FilingStatus;
using retiretier::Money;

TEST_CASE("2027 MFJ tax at bracket edges", "[federal]") {
  const auto rs = retiretier::Rules::untraced(retiretier::test::federal_2027());
  const auto tax = [&](const char* ti) {
    return retiretier::federal_income_tax(rs, FilingStatus::MarriedJoint, Money::parse(ti)).to_string();
  };
  CHECK(tax("0") == "0.00");
  CHECK(tax("25600") == "2560.00");
  CHECK(tax("25601") == "2560.12");
  CHECK(tax("104050") == "11974.00");
  CHECK(tax("1000000") == "289640.00");  // 213,290.50 + 37% of 206,350
}

TEST_CASE("2027 standard deduction with additional amounts", "[federal]") {
  const auto rs = retiretier::Rules::untraced(retiretier::test::federal_2027());
  CHECK(retiretier::standard_deduction(rs, FilingStatus::MarriedJoint, 0) == Money::dollars(33200));
  CHECK(retiretier::standard_deduction(rs, FilingStatus::MarriedJoint, 2) == Money::dollars(36600));
  CHECK(retiretier::standard_deduction(rs, FilingStatus::Single, 1) == Money::dollars(18700));
  CHECK_THROWS(retiretier::standard_deduction(rs, FilingStatus::Single, 5));
  CHECK_THROWS(retiretier::standard_deduction(rs, FilingStatus::Single, 3));
  CHECK_THROWS(retiretier::standard_deduction(rs, FilingStatus::HeadOfHousehold, 3));
  CHECK_THROWS(retiretier::standard_deduction(rs, FilingStatus::MarriedJoint, -1));
  CHECK(retiretier::standard_deduction(rs, FilingStatus::MarriedJoint, 4) == Money::dollars(40000));
}

TEST_CASE("tax computation records the rules it used", "[federal][provenance]") {
  const auto& rs = retiretier::test::federal_2027();
  retiretier::Trace trace;
  (void)retiretier::federal_income_tax(retiretier::Rules{rs, trace}, FilingStatus::Single, Money::dollars(50000));
  REQUIRE(trace.uses().size() == 1);
  const auto& use = trace.uses()[0];
  CHECK(use.rule_id == "fed.brackets.single");
  CHECK(use.kind == "published");
  CHECK(use.jurisdiction == "us-federal");
  CHECK(use.rules_tax_year == 2027);
  CHECK_FALSE(use.stale);
  CHECK(rs.reference(use.refs.at(0)).document_id == "Rev. Proc. 2026-35");
}

TEST_CASE("Tax Table rows use the midpoint", "[federal]") {
  const auto rs = retiretier::Rules::untraced(retiretier::test::federal_2027());
  const auto sched = retiretier::schedule_from_rule(rs, "fed.brackets.single");
  CHECK(retiretier::tax_table_amount(Money::dollars(3), sched) == Money{});
  CHECK(retiretier::tax_table_amount(Money::dollars(7), sched) == Money::dollars(1));
  CHECK_THROWS(retiretier::tax_table_amount(Money::dollars(100000), sched));
}

TEST_CASE("Wisconsin 2026 schedule", "[state]") {
  const auto wi_set = retiretier::RuleSet::load_file(retiretier::test::rules_dir() / "us-wi" / "2026.json");
  const auto wi = retiretier::Rules::untraced(wi_set);
  CHECK(retiretier::state_tax_from_rule(wi, "wi.brackets.mfj", Money::dollars(20150)).to_string() == "705.25");
  CHECK(retiretier::state_tax_from_rule(wi, "wi.brackets.mfj", Money::dollars(100000)).to_string() == "4495.31");
}

TEST_CASE("negative taxable income is an error, not $0", "[federal][state]") {
  const auto rs = retiretier::Rules::untraced(retiretier::test::federal_2027());
  const auto wi_set = retiretier::RuleSet::load_file(retiretier::test::rules_dir() / "us-wi" / "2026.json");
  const auto wi = retiretier::Rules::untraced(wi_set);
  CHECK_THROWS_AS(retiretier::federal_income_tax(rs, FilingStatus::MarriedJoint, Money::parse("-500")),
                  std::invalid_argument);
  CHECK_THROWS_AS(retiretier::state_tax_from_rule(wi, "wi.brackets.mfj", Money::parse("-0.01")), std::invalid_argument);
  CHECK_THROWS_AS(retiretier::income_tax(rs, FilingStatus::Single, Money::parse("-1")), std::invalid_argument);
  CHECK(retiretier::income_tax(rs, FilingStatus::Single, Money{}) == Money{});  // zero is fine
}

TEST_CASE("income_tax picks the schedule for the rule set's jurisdiction", "[federal][state]") {
  const auto fed = retiretier::Rules::untraced(retiretier::test::federal_2027());
  const auto wi_set = retiretier::RuleSet::load_file(retiretier::test::rules_dir() / "us-wi" / "2026.json");
  const auto wi = retiretier::Rules::untraced(wi_set);
  CHECK(retiretier::bracket_rule_id(fed, FilingStatus::MarriedJoint) == "fed.brackets.mfj");
  CHECK(retiretier::bracket_rule_id(wi, FilingStatus::HeadOfHousehold) == "wi.brackets.hoh");
  CHECK(retiretier::income_tax(fed, FilingStatus::MarriedJoint, Money::parse("25601")).to_string() == "2560.12");
  // Wisconsin MFJ values from the published-schedule test above.
  CHECK(retiretier::income_tax(wi, FilingStatus::MarriedJoint, Money::dollars(20150)).to_string() == "705.25");
  CHECK(retiretier::income_tax(wi, FilingStatus::MarriedJoint, Money::dollars(100000)).to_string() == "4495.31");
  retiretier::Trace trace;
  (void)retiretier::income_tax(retiretier::Rules{wi_set, trace}, FilingStatus::Single, Money::dollars(40000));
  REQUIRE(trace.uses().size() == 1);
  CHECK(trace.uses()[0].rule_id == "wi.brackets.single");
}

TEST_CASE("income_tax on a pending rule set with no schedule is an error", "[federal][state]") {
  // 2027 Wisconsin is pending: it carries no rates of its own.
  const auto pending = retiretier::RuleSet::load_file(retiretier::test::rules_dir() / "us-wi" / "2027.json");
  CHECK_THROWS(retiretier::income_tax(retiretier::Rules::untraced(pending), FilingStatus::Single, Money::dollars(1)));
}

TEST_CASE("2026 federal rules (Rev. Proc. 2025-32)", "[federal][2026]") {
  const auto rs = retiretier::Rules::untraced(retiretier::test::federal_2026());
  CHECK(retiretier::standard_deduction(rs, FilingStatus::MarriedJoint, 0) == Money::dollars(32200));
  CHECK(retiretier::standard_deduction(rs, FilingStatus::MarriedJoint, 2) == Money::dollars(35500));
  CHECK(retiretier::standard_deduction(rs, FilingStatus::Single, 1) == Money::dollars(18150));
  // Published base amounts: MFJ $24,800 -> $2,480; top bracket $768,700 -> $206,583.50.
  CHECK(retiretier::income_tax(rs, FilingStatus::MarriedJoint, Money::dollars(24800)).to_string() == "2480.00");
  CHECK(retiretier::income_tax(rs, FilingStatus::MarriedJoint, Money::dollars(768700)).to_string() == "206583.50");
  CHECK(retiretier::income_tax(rs, FilingStatus::Single, Money::dollars(640600)).to_string() == "192979.25");
  retiretier::Trace trace;
  (void)retiretier::income_tax(retiretier::Rules{retiretier::test::federal_2026(), trace}, FilingStatus::Single,
                             Money::dollars(50000));
  CHECK(retiretier::test::federal_2026().reference(trace.uses().at(0).refs.at(0)).document_id == "Rev. Proc. 2025-32");
}
