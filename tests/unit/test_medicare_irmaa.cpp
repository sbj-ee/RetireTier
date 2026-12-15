#include <catch2/catch_test_macros.hpp>

#include "../test_support.hpp"
#include "tierline/irmaa.hpp"
#include "tierline/medicare.hpp"

using tierline::Date;
using tierline::IrmaaFiling;
using tierline::Money;
using tierline::YearMonth;

TEST_CASE("Medicare starts the 65th-birthday month, or the month before on the 1st", "[medicare]") {
  CHECK(tierline::medicare_start(Date{1969, 8, 15}) == YearMonth{2034, 8});
  CHECK(tierline::medicare_start(Date{1969, 8, 1}) == YearMonth{2034, 7});
  CHECK(tierline::medicare_start(Date{1970, 1, 1}) == YearMonth{2034, 12});
  CHECK(tierline::months_covered_in_year(YearMonth{2031, 11}, 2031) == 2);
  CHECK(tierline::months_covered_in_year(YearMonth{2031, 11}, 2030) == 0);
  CHECK(tierline::months_covered_in_year(YearMonth{2031, 11}, 2032) == 12);
}

TEST_CASE("IRMAA tier edges follow the CMS wording", "[irmaa]") {
  const auto& rs = tierline::test::federal_2027();
  const auto tier = [&](IrmaaFiling f, std::int64_t magi) { return tierline::irmaa_tier(rs, f, Money::dollars(magi)).tier; };
  CHECK(tier(IrmaaFiling::Joint, 224000) == 0);
  CHECK(tier(IrmaaFiling::Joint, 224001) == 1);
  CHECK(tier(IrmaaFiling::Joint, 424000) == 3);
  CHECK(tier(IrmaaFiling::Joint, 749999) == 4);
  CHECK(tier(IrmaaFiling::Joint, 750000) == 5);
  CHECK(tier(IrmaaFiling::Individual, 499999) == 4);
  CHECK(tier(IrmaaFiling::Individual, 500000) == 5);
  CHECK(tier(IrmaaFiling::SeparateLivedWithSpouse, 112001) == 4);
  CHECK(tier(IrmaaFiling::SeparateLivedWithSpouse, 388000) == 5);
  // One cent over a "less than or equal to" bound moves up a tier.
  CHECK(tierline::irmaa_tier(rs, IrmaaFiling::Individual, Money::parse("112000.01")).tier == 1);
}

TEST_CASE("IRMAA uses the two-year lookback, three years as fallback", "[irmaa]") {
  const auto& rs = tierline::test::federal_2027();
  const tierline::Person p{"P", Date{1960, 3, 10}};  // Medicare from March 2025
  std::map<int, tierline::MagiRecord> magi;
  magi[2024] = {Money::dollars(300000), IrmaaFiling::Joint};
  auto r = tierline::irmaa_for_person(rs, p, 2027, magi);
  REQUIRE(r);
  CHECK(r->lookback_tax_year == 2024);
  CHECK(r->used_fallback);
  CHECK_FALSE(tierline::irmaa_for_person(rs, p, 2027, magi, false));
  magi[2025] = {Money::dollars(100000), IrmaaFiling::Joint};
  r = tierline::irmaa_for_person(rs, p, 2027, magi);
  REQUIRE(r);
  CHECK(r->lookback_tax_year == 2025);
  CHECK_FALSE(r->used_fallback);
  CHECK(r->tier == 0);
}
