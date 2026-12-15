#include <catch2/catch_test_macros.hpp>

#include "../test_support.hpp"
#include "tierline/social_security_tax.hpp"

using tierline::Money;

TEST_CASE("Social Security taxation thresholds", "[ss]") {
  const auto rs = tierline::Rules::untraced(tierline::test::federal_2027());
  const auto taxable = [&](std::int64_t ben, std::int64_t other, const tierline::Filing& f) {
    return tierline::taxable_social_security(rs, {Money::dollars(ben), Money::dollars(other), Money{}, f})
        .taxable_benefits;
  };
  // Provisional income exactly at the joint base amount: nothing taxable.
  CHECK(taxable(20000, 22000, tierline::test::kJoint) == Money{});
  // Very high income: capped at 85% of benefits.
  CHECK(taxable(40000, 500000, tierline::test::kJoint) == Money::dollars(34000));
  // Zero benefits.
  CHECK(taxable(0, 100000, tierline::test::kJoint) == Money{});
}
