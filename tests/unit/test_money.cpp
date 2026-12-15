#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>
#include <stdexcept>

#include "retiretier/money.hpp"

using retiretier::Money;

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
  CHECK_THROWS(Money::parse("-"));
  CHECK_THROWS(Money::parse("1..2"));
}

TEST_CASE("Money accepts thousands commas only where they belong", "[money]") {
  CHECK(Money::parse("1,234,567.89").cents() == 123456789);
  CHECK(Money::parse("-$12,345").cents() == -1234500);
  CHECK(Money::parse("  42.10 ").cents() == 4210);
  CHECK(Money::parse(".5").cents() == 50);
  CHECK_THROWS(Money::parse("1,2,3"));
  CHECK_THROWS(Money::parse("1234,567"));
  CHECK_THROWS(Money::parse(",123"));
  CHECK_THROWS(Money::parse("123,"));
  CHECK_THROWS(Money::parse("1 000"));
  CHECK_THROWS(Money::parse("$$5"));
}

TEST_CASE("Money arithmetic that would overflow throws", "[money]") {
  const Money big = Money::from_cents(std::numeric_limits<std::int64_t>::max());
  CHECK_THROWS_AS(big + Money::from_cents(1), std::overflow_error);
  CHECK_THROWS_AS(-big - Money::from_cents(2), std::overflow_error);
  CHECK_THROWS_AS(big * 2, std::overflow_error);
  CHECK_THROWS_AS(-Money::from_cents(std::numeric_limits<std::int64_t>::min()), std::overflow_error);
  CHECK_THROWS_AS(Money::dollars(std::numeric_limits<std::int64_t>::max() / 10), std::overflow_error);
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
  CHECK(retiretier::min(a, b) == b);
  CHECK(retiretier::max(a, b) == a);
}
