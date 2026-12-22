#include <catch2/catch_test_macros.hpp>

#include <cstdint>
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


TEST_CASE("payroll_tax: FICA OASDI, Medicare, and Additional Medicare", "[federal][payroll]") {
  const auto r26 = retiretier::Rules::untraced(retiretier::test::federal_2026());
  const auto r27 = retiretier::Rules::untraced(retiretier::test::federal_2027());

  // Zero wages -> zero FICA.
  const auto z = retiretier::payroll_tax(r26, FilingStatus::Single, {Money{}});
  CHECK(z.oasdi == Money{});
  CHECK(z.medicare == Money{});
  CHECK(z.additional_medicare == Money{});
  CHECK(z.total() == Money{});

  // Single earner below 2026 OASDI cap ($184,500) and Additional Medicare threshold ($200,000).
  const auto s1 = retiretier::payroll_tax(r26, FilingStatus::Single, {Money::dollars(100000)});
  CHECK(s1.oasdi == Money::dollars(6200));
  CHECK(s1.medicare == Money::dollars(1450));
  CHECK(s1.additional_medicare == Money{});
  CHECK(s1.total() == Money::dollars(7650));

  // Single earner above both OASDI cap ($184,500) and Additional Medicare threshold ($200,000).
  // OASDI = 6.2% * 184,500 = 11,439.00; Medicare = 1.45% * 250,000 = 3,625.00;
  // Additional Medicare = 0.9% * (250,000 - 200,000) = 450.00.
  const auto s2 = retiretier::payroll_tax(r26, FilingStatus::Single, {Money::dollars(250000)});
  CHECK(s2.oasdi == Money::dollars(11439));
  CHECK(s2.medicare == Money::dollars(3625));
  CHECK(s2.additional_medicare == Money::dollars(450));
  CHECK(s2.total() == Money::dollars(15514));

  // MFJ two high earners: each spouse caps OASDI independently at $184,500.
  // Combined wages = $400,000; Additional Medicare = 0.9% * (400,000 - 250,000) = $1,350.00.
  const auto mfj2 = retiretier::payroll_tax(r26, FilingStatus::MarriedJoint,
                                            {Money::dollars(200000), Money::dollars(200000)});
  CHECK(mfj2.oasdi == Money::dollars(22878));
  CHECK(mfj2.medicare == Money::dollars(5800));
  CHECK(mfj2.additional_medicare == Money::dollars(1350));
  CHECK(mfj2.total() == Money::dollars(30028));

  // MFJ single high earner with same $400,000 household wages: only ONE OASDI cap ($11,439),
  // same Medicare ($5,800) and Additional Medicare ($1,350).
  const auto mfj1 = retiretier::payroll_tax(r26, FilingStatus::MarriedJoint, {Money::dollars(400000), Money{}});
  CHECK(mfj1.oasdi == Money::dollars(11439));
  CHECK(mfj1.medicare == Money::dollars(5800));
  CHECK(mfj1.additional_medicare == Money::dollars(1350));
  CHECK(mfj1.total() == Money::dollars(18589));

  // MFS Additional Medicare threshold is $125,000.
  const auto mfs = retiretier::payroll_tax(r26, FilingStatus::MarriedSeparate, {Money::dollars(150000)});
  CHECK(mfs.oasdi == Money::dollars(9300));
  CHECK(mfs.medicare == Money::dollars(2175));
  CHECK(mfs.additional_medicare == Money::dollars(225));

  // 2027 published OASDI wage base is $192,300 -> 6.2% * 192,300 = $11,922.60.
  const auto s27 = retiretier::payroll_tax(r27, FilingStatus::Single, {Money::dollars(200000)});
  CHECK(s27.oasdi.to_string() == "11922.60");
  CHECK(s27.medicare == Money::dollars(2900));
  CHECK(s27.additional_medicare == Money{});

  // Negative wages rejected.
  CHECK_THROWS_AS(retiretier::payroll_tax(r26, FilingStatus::Single, {Money::dollars(-1)}), std::invalid_argument);
}

TEST_CASE("estate and gift tax rate schedule (IRC 2001(c))", "[federal][estate]") {
  const auto rs = retiretier::Rules::untraced(retiretier::test::federal_2027());
  const auto sched = retiretier::schedule_from_rule(rs, "fed.estate.rate_schedule");
  const auto tax = [&](std::int64_t d) { return retiretier::tax_from_schedule(Money::dollars(d), sched); };
  // Each row's base amount, as the statute's table gives it.
  CHECK(tax(10'000) == Money::dollars(1'800));
  CHECK(tax(20'000) == Money::dollars(3'800));
  CHECK(tax(40'000) == Money::dollars(8'200));
  CHECK(tax(60'000) == Money::dollars(13'000));
  CHECK(tax(80'000) == Money::dollars(18'200));
  CHECK(tax(100'000) == Money::dollars(23'800));
  CHECK(tax(150'000) == Money::dollars(38'800));
  CHECK(tax(250'000) == Money::dollars(70'800));
  CHECK(tax(500'000) == Money::dollars(155'800));
  CHECK(tax(750'000) == Money::dollars(248'300));
  CHECK(tax(1'000'000) == Money::dollars(345'800));
  CHECK(tax(15'480'000) == Money::dollars(345'800 + 5'792'000));  // the credit on 2027's basic exclusion
  CHECK(rs.money("fed.gift.annual_exclusion") == Money::dollars(20'000));
}
