#pragma once

#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <vector>
#include <string>

#include "retiretier/decimal.hpp"
#include "retiretier/money.hpp"
#include "retiretier/rules.hpp"

namespace retiretier {

// Annual growth rates used to project indexed rule values into years with
// no published rules file. These are scenario assumptions, not rules: they
// never live in the rules files. All zero (the default) is "constant
// dollars": every indexed value stays at its last published amount.
//
//   cpi_u           CPI-U (IRMAA thresholds, Wisconsin brackets)
//   chained_cpi_u   chained CPI-U (federal brackets, standard deduction)
//   part_b_premium  Medicare Part B premium growth (premium, deductible,
//                   IRMAA add-ons); follows program cost, not CPI
//   part_d_premium  Part D IRMAA add-ons, which follow the Part D base
//                   beneficiary premium (growth capped at 6% a year
//                   through 2029 by the Inflation Reduction Act)
//   awi             national average wage index (Social Security wage
//                   base, earnings test, quarter of coverage)
//
// Inflation that changes from year to year: `inflation_by_year` gives the
// inflation during a year, against `assumed_inflation`, the inflation the
// rates above assume. Growing into year Y after a year Y - 1 listed there,
// every rate g becomes (1 + g) x (1 + that inflation) / (1 + assumed) - 1
// (shifted_rate): indexing follows the inflation that happened.
struct ProjectionAssumptions {
  Decimal cpi_u;
  Decimal chained_cpi_u;
  Decimal part_b_premium;
  Decimal awi;
  Decimal part_d_premium;
  std::map<int, Decimal> inflation_by_year{};
  Decimal assumed_inflation{};

  static ProjectionAssumptions constant_dollars() { return {}; }
  // The rate for an index name used in rules files; throws RulesError for
  // an unknown name.
  const Decimal& rate_for(const std::string& index) const;
  // The same for growing into `year`, shifted by inflation_by_year.
  Decimal rate_for(const std::string& index, int year) const;
  // True when inflation_by_year shifts growth into some year after `from`
  // through `to`.
  bool varies(int from, int to) const;
  // "cpi_u 2.5%, chained_cpi_u 2.3%, ..." for method strings and reports.
  std::string describe() const;
};

// (1 + rate) x (1 + actual) / (1 + assumed) - 1, rounded half away from
// zero to 9 decimal places: a growth rate assumed with `assumed` inflation,
// in a year with `actual` inflation.
Decimal shifted_rate(const Decimal& rate, const Decimal& actual, const Decimal& assumed);

enum class Rounding { Down, Up, Nearest };

// Rounds to a multiple of `to` (> 0). Nearest rounds halves away from zero.
Money round_to_multiple(Money value, Money to, Rounding mode);

// Grows `value` by `rate` per year for `years` years (rounding to the cent
// each year), then applies the statutory rounding. If the amount did not
// grow at all it is returned unchanged, so constant dollars is an exact
// identity even for a published amount that is off the rounding grid.
Money project_amount(Money value, const Decimal& rate, int years, Money to, Rounding mode);
// The same with one rate for each year, in order.
Money project_amount(Money value, const std::vector<Decimal>& rates, Money to, Rounding mode);

// Builds the rule set for `year` (> base.tax_year()) from a published or
// partial base. Per rule, by its "indexing":
//   none            carried forward unchanged (kind and refs kept)
//   not_projected   left out; looking it up says why
//   index spec(s)   grown by the matching assumption over the gap, then
//                   rounded as the statute says; kind becomes "projected"
//                   and method records how. Index "fixed" grows by the
//                   spec's own rate, set in the statute (the SALT limit's
//                   101% a year); a value grown only that way stays
//                   "statutory".
// A rule whose effective_through is before `year` is left out (expired).
// The result has status "projected" and projected_from() == base year.
RuleSet project_rules(const RuleSet& base, int year, const ProjectionAssumptions& assumptions);

// The planner's entry point: the rule set for any year.
//   - <dir>/<jurisdiction>/<year>.json exists and is not pending: load it.
//   - otherwise: project from the latest earlier year whose file is not
//     pending.
// Throws RulesError if there is no earlier usable year, or a file's
// jurisdiction / tax_year disagree with its path.
RuleSet resolve_rules(const std::filesystem::path& rules_dir, const std::string& jurisdiction, int year,
                      const ProjectionAssumptions& assumptions);

// resolve_rules, remembered: each distinct (jurisdiction, year,
// assumptions) is resolved once and kept for the cache's lifetime, so a
// plan (or the hundreds of runs of a stress test) does not re-read and
// re-project the same files. Safe to share between threads. A rules file
// changed on disk after it was read is not seen.
class RulesCache {
 public:
  explicit RulesCache(std::filesystem::path rules_dir) : dir_(std::move(rules_dir)) {}
  RulesCache(const RulesCache&) = delete;
  RulesCache& operator=(const RulesCache&) = delete;

  const std::filesystem::path& dir() const { return dir_; }
  // The reference stays valid as long as the cache. Ignores
  // assumptions.inflation_by_year.
  const RuleSet& get(const std::string& jurisdiction, int year, const ProjectionAssumptions& assumptions);
  // When assumptions.inflation_by_year shifts the projection into `year`:
  // that rule set, projected afresh from the cached base and not kept.
  // Otherwise nullopt (get gives it).
  std::optional<RuleSet> get_varying(const std::string& jurisdiction, int year,
                                     const ProjectionAssumptions& assumptions);

 private:
  std::filesystem::path dir_;
  std::mutex mutex_;
  std::map<std::string, RuleSet> sets_;
};

}  // namespace retiretier
