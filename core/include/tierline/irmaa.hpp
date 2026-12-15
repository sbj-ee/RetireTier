#pragma once

#include <map>
#include <string>
#include <vector>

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

// Why irmaa_for_person produced (or did not produce) a figure. "No MAGI on
// record" is deliberately its own outcome: it must never look like "this
// person is not on Medicare" (which really means no IRMAA applies).
enum class IrmaaStatus {
  NotOnMedicare,  // no Medicare months in the premium year: no IRMAA applies
  MissingMagi,    // on Medicare, but no usable MAGI record: result unknown
  Computed,       // tier and amounts are in year()
};

struct IrmaaResult {
  IrmaaStatus status = IrmaaStatus::NotOnMedicare;
  int premium_year = 0;
  int months_on_medicare = 0;  // 0 when NotOnMedicare
  // MissingMagi only: the tax years that were looked for, in order tried
  // (the lookback year, then the fallback year when fallback was allowed).
  std::vector<int> missing_tax_years;

  bool computed() const { return status == IrmaaStatus::Computed; }
  bool on_medicare() const { return status != IrmaaStatus::NotOnMedicare; }
  // The figures. Throws std::logic_error unless status == Computed, so a
  // missing MAGI cannot be read as a $0 surcharge.
  const IrmaaYear& year() const;

 private:
  friend IrmaaResult irmaa_for_person(const RuleSet&, const Person&, int,
                                      const std::map<int, MagiRecord>&, bool);
  IrmaaYear year_;
};

// Per-person IRMAA for one premium year. Each spouse is evaluated on their
// own Medicare start; the household MAGI from (premium_year - lookback)
// picks the tier. The result says whether the person is not on Medicare
// that year, is on Medicare but has no usable MAGI record, or has a computed
// tier (see IrmaaStatus).
IrmaaResult irmaa_for_person(const RuleSet& rules, const Person& person, int premium_year,
                             const std::map<int, MagiRecord>& magi_by_tax_year,
                             bool allow_fallback = true);

}  // namespace tierline
