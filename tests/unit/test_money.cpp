#include <catch2/catch_test_macros.hpp>

#include "tierline/money.hpp"

using tierline::Money;

TEST_CASE("Money parses and prints exactly", "[money]") {
  CHECK(Money::parse("1234.56").cents() == 123456);
  CHECK(Money::parse("$1,234.5").cents() == 123450);
  CHECK(Money::parse("-0.07").cents() == -7);
  CHECK(Money::parse("25000").cents() == 2500000);
  CHECK(Money::parse("0.1").to_string() == "0.10");
  CHECK(Money::from_cents(-7).to_string() == "-0.07");
  CHECK(Money::dollars(209).to_string() == "209.00");
}

TEST_CASE("Money rejects bad input", "[money]") {
  CHECK_THROWS(Money::parse(""));
  CHECK_THROWS(Money::parse("1.234"));
  CHECK_THROWS(Money::parse("12a"));
  CHECK_THROWS(Money::parse("."));
  CHECK_THROWS(Money::parse("999999999999999999999"));
}

TEST_CASE("Money arithmetic and dollar rounding", "[money]") {
  const Money a = Money::parse("209.40");
  const Money b = Money::parse("83.70");
  CHECK((a + b).to_string() == "293.10");
  CHECK((a - b).to_string() == "125.70");
  CHECK((b * 12).to_string() == "1004.40");
  CHECK(Money::parse("2561.50").round_to_dollar().to_string() == "2562.00");
  CHECK(Money::parse("2561.49").round_to_dollar().to_string() == "2561.00");
  CHECK(Money::parse("-0.50").round_to_dollar().to_string() == "-1.00");
  CHECK(tierline::min(a, b) == b);
  CHECK(tierline::max(a, b) == a);
}
