#include "tierline/social_security_tax.hpp"

#include <stdexcept>
#include <string>

namespace tierline {
namespace {
std::string key(SsFiling f) {
  switch (f) {
    case SsFiling::Individual: return "individual";
    case SsFiling::Joint: return "joint";
    case SsFiling::SeparateLivedWithSpouse: return "mfs_lived_with_spouse";
  }
  throw std::logic_error("unknown SS filing");
}
}  // namespace

// Mirrors IRS Pub 915 Worksheet 1 line by line (amounts in cents).
SsTaxResult taxable_social_security(const RuleSet& rules, const SsTaxInput& in) {
  const Decimal lower = rules.decimal("ss.inclusion_rate.lower");  // 50%
  const Decimal upper = rules.decimal("ss.inclusion_rate.upper");  // 85%
  SsTaxResult out;
  const Money l1 = in.net_benefits;
  if (l1 <= Money{}) return out;
  const Money l2 = multiply(l1, lower);
  const Money l6 = l2 + in.other_income;
  if (!(in.adjustments < l6)) return out;
  const Money l8 = l6 - in.adjustments;
  out.provisional_income = l8;
  const Money l18 = multiply(l1, upper);

  if (in.filing == SsFiling::SeparateLivedWithSpouse) {
    // Worksheet note: skip lines 9-16; line 17 = line 8 x 85%.
    out.taxable_benefits = min(multiply(l8, upper), l18);
    return out;
  }
  const Money l9 = rules.money("ss.base_amount." + key(in.filing));
  if (!(l9 < l8)) return out;
  const Money l10 = l8 - l9;
  const Money l11 = rules.money("ss.adjusted_base_amount." + key(in.filing)) - l9;
  const Money l12 = max(l10 - l11, Money{});
  const Money l13 = min(l10, l11);
  const Money l14 = multiply(l13, lower);
  const Money l15 = min(l2, l14);
  const Money l16 = multiply(l12, upper);
  const Money l17 = l15 + l16;
  out.taxable_benefits = min(l17, l18);
  return out;
}

}  // namespace tierline
