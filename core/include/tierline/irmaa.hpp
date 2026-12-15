#pragma once

#include <map>
#include <optional>
#include <string>

#include "tierline/date.hpp"
#include "tierline/money.hpp"
#include "tierline/rules.hpp"

namespace tierline {

// IRMAA threshold columns. "Individual" covers single, head of household,
// qualifying surviving spouse, and married filing separately who lived
// apart from their spouse all year.
enum class IrmaaFiling { Individual, Joint, SeparateLivedWithSpouse };

std::string irmaa_key(IrmaaFiling f);  // "individual" | "joint" | "mfs_lived_with_spouse"

struct IrmaaTier {
  int tier = 0;               // 0 = no adjustment
  Money part_b_monthly_addon;  // per person, per month
};

IrmaaTier irmaa_tier(const RuleSet& rules, IrmaaFiling filing, Money magi);

// Household MAGI as reported on the tax return for one tax year.
struct MagiRecord {
  Money magi;  // AGI + tax-exempt interest
  IrmaaFiling filing = IrmaaFiling::Joint;
};

struct Person {
  std::string name;
  Date birth;
};

struct IrmaaYear {
  int premium_year = 0;
  int lookback_tax_year = 0;  // tax year whose MAGI set the tier
  bool used_fallback = false;  // three-year lookback used
  int tier = 0;
  int months_on_medicare = 0;
  Money monthly_addon;
  Money annual_addon;           // monthly_addon * months
  Money annual_part_b_premium;  // (standard + addon) * months
};

// Per-person IRMAA for one premium year. Each spouse is evaluated on their
// own Medicare start; the household MAGI from (premium_year - lookback)
// picks the tier. Returns nullopt if the person has no Medicare months that
// year or no usable MAGI record exists.
std::optional<IrmaaYear> irmaa_for_person(const RuleSet& rules, const Person& person,
                                          int premium_year,
                                          const std::map<int, MagiRecord>& magi_by_tax_year,
                                          bool allow_fallback = true);

}  // namespace tierline
