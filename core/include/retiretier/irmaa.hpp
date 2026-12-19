#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "retiretier/date.hpp"
#include "retiretier/filing.hpp"
#include "retiretier/money.hpp"
#include "retiretier/rules.hpp"

namespace retiretier {

struct IrmaaTier {
  int tier = 0;               // 0 = no adjustment
  Money part_b_monthly_addon;  // per person, per month
  Money part_d_monthly_addon;  // the same, for Part D (drug coverage)
};

// Tier from irmaa.partb.tiers.<threshold_column(filing)>, and the Part D
// add-on from irmaa.partd.tiers.<the same>, which must have the same
// thresholds (CMS publishes one set for both).
IrmaaTier irmaa_tier(Rules rules, const Filing& filing, Money magi);

// Household MAGI as reported on the tax return for one tax year.
struct MagiRecord {
  Money magi;  // AGI + tax-exempt interest
  Filing filing;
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
  Money monthly_addon;          // Part B
  Money annual_addon;           // monthly_addon * months
  Money annual_part_b_premium;  // (standard + addon) * months
  Money part_d_monthly_addon;   // paid with the Part D plan's premium, which is not modeled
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

  // For a plan that defers Medicare past 65: this person's Medicare months
  // in the premium year become months (0 makes the result NotOnMedicare).
  // The annual amounts are scaled to the new count.
  void set_months_on_medicare(int months);

 private:
  friend IrmaaResult irmaa_for_person(Rules, const Person&, int,
                                      const std::map<int, MagiRecord>&, bool,
                                      std::optional<int>);
  IrmaaYear year_;
};

// Per-person IRMAA for one premium year. Each spouse is evaluated on their
// own Medicare start; the household MAGI from (premium_year - lookback)
// picks the tier. The result says whether the person is not on Medicare
// that year, is on Medicare but has no usable MAGI record, or has a computed
// tier (see IrmaaStatus). With magi_tax_year (Form SSA-44: a life-changing
// event lets SSA use a more recent year, here the premium year itself), the
// tier comes from that year's MAGI in the map instead, with no fallback.
IrmaaResult irmaa_for_person(Rules rules, const Person& person, int premium_year,
                             const std::map<int, MagiRecord>& magi_by_tax_year,
                             bool allow_fallback = true,
                             std::optional<int> magi_tax_year = std::nullopt);

}  // namespace retiretier
