#include <catch2/catch_test_macros.hpp>

#include "retiretier/decimal.hpp"

using retiretier::Decimal;
using retiretier::Money;

TEST_CASE("Decimal parses exactly", "[decimal]") {
  const Decimal r = Decimal::parse("0.0765");
  CHECK(r.units() == 765);
  CHECK(r.scale() == 4);
  CHECK(r.to_string() == "0.0765");
  CHECK(Decimal::parse("24.6") == Decimal::parse("24.60"));
  CHECK(Decimal::parse("0.5") < Decimal::parse("0.85"));
  CHECK_THROWS(Decimal::parse("1.0000000001"));
  CHECK_THROWS(Decimal::parse("abc"));
  CHECK_THROWS(Decimal::parse("1.2.3"));
}

TEST_CASE("multiply and divide round half away from zero", "[decimal]") {
  CHECK(retiretier::multiply(Money::parse("10.05"), Decimal::parse("0.5")).to_string() == "5.03");
  CHECK(retiretier::multiply(Money::parse("-10.05"), Decimal::parse("0.5")).to_string() == "-5.03");
  CHECK(retiretier::multiply(Money::parse("5980"), Decimal::parse("0.85")).to_string() == "5083.00");
  CHECK(retiretier::divide(Money::parse("100000"), Decimal::parse("24.6")).to_string() == "4065.04");
  CHECK_THROWS(retiretier::divide(Money::parse("1"), Decimal::parse("0")));
}
