#include <catch2/catch_test_macros.hpp>

#include "../test_support.hpp"
#include "retiretier/rmd.hpp"

using retiretier::Date;

TEST_CASE("RMD applicable age by birth date", "[rmd]") {
  const auto rs = retiretier::Rules::untraced(retiretier::test::federal_2027());
  const auto age = [&](Date d) { return retiretier::rmd_applicable_age(rs, d); };
  CHECK(age(Date{1949, 6, 30})->years == 70);
  CHECK(age(Date{1949, 6, 30})->months == 6);
  CHECK(age(Date{1949, 7, 1})->years == 72);
  CHECK(age(Date{1951, 1, 1})->years == 73);
  CHECK(age(Date{1958, 12, 31})->years == 73);
  CHECK_FALSE(age(Date{1959, 6, 1}).has_value());  // reserved in the regulations
  CHECK(age(Date{1960, 1, 1})->years == 75);
  CHECK(age(Date{1969, 8, 15})->years == 75);
}

TEST_CASE("first RMD year and required beginning date", "[rmd]") {
  const auto rs = retiretier::Rules::untraced(retiretier::test::federal_2027());
  const Date born_1969{1969, 8, 15};
  const auto a = retiretier::rmd_applicable_age(rs, born_1969);
  REQUIRE(a);
  CHECK(retiretier::first_rmd_year(born_1969, *a) == 2044);
  CHECK(retiretier::required_beginning_date(born_1969, *a) == Date{2045, 4, 1});
  // 70 1/2: born 1949-03-15 reaches 70 1/2 on 2019-09-15.
  const auto half = retiretier::rmd_applicable_age(rs, Date{1949, 3, 15});
  REQUIRE(half);
  CHECK(retiretier::first_rmd_year(Date{1949, 3, 15}, *half) == 2019);
  CHECK(retiretier::first_rmd_year(Date{1949, 6, 30}, *half) == 2019);
}

TEST_CASE("Uniform Lifetime divisors", "[rmd]") {
  const auto rs = retiretier::Rules::untraced(retiretier::test::federal_2027());
  CHECK(retiretier::uniform_lifetime_divisor(rs, 72).to_string() == "27.4");
  CHECK(retiretier::uniform_lifetime_divisor(rs, 75).to_string() == "24.6");
  CHECK(retiretier::uniform_lifetime_divisor(rs, 96).to_string() == "8.4");
  CHECK(retiretier::uniform_lifetime_divisor(rs, 120).to_string() == "2.0");
  CHECK(retiretier::uniform_lifetime_divisor(rs, 125).to_string() == "2.0");
  CHECK_THROWS(retiretier::uniform_lifetime_divisor(rs, 70));
}
