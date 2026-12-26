#pragma once

#include <optional>
#include <string>
#include <vector>

#include "retiretier/plan.hpp"
#include "retiretier/projection.hpp"

// Strategy search: the same plan run with every combination of conversion
// and withdrawal settings, ranked by what is left at the end.

namespace retiretier {

// Years conversions may happen. An empty name keeps the plan's own
// conversions.first_year and last_year; any other sets both.
struct ConversionWindow {
  std::string name;  // "", "until Social Security", "before Medicare", "until RMDs", "after Marketplace", "2026-2030"
  int first_year = 0;
  int last_year = 0;
  // "" for the plan's own; "until RMDs (2026-2034)"; "in 2026-2030".
  std::string label() const;
};

// One combination of settings. Applied to a plan by apply_strategy().
struct Strategy {
  std::optional<Decimal> fill_rate;  // unset: no conversions
  ConversionWindow window;           // with a fill rate
  std::optional<int> max_irmaa_tier;  // the conversions' IRMAA cap (and the withdrawals', with limit_withdrawals)
  std::optional<int> max_aca_income_percent;  // the same for the premium tax credit line
  bool limit_withdrawals = false;  // apply the caps to spending withdrawals too (withdrawal_limits)
  WithdrawalOrder withdrawal_order = WithdrawalOrder::BrokerageFirst;

  // "fill 12% until RMDs (2026-2034), IRMAA tier 0, ACA 400%, withdrawals limited, traditional first"
  std::string label() const;
};

// The plan with these settings. Conversions keep the plan's first_year and
// last_year unless the window names years; the other conversion and
// withdrawal-limit settings are replaced.
Plan apply_strategy(const Plan& plan, const Strategy& s);

// Conversion windows from the plan's milestones, by name: "plan" (its own
// years), "ss" (until the first Social Security year), "medicare" (until the
// year before the first Medicare year), "rmd" (until the year before the
// first RMD year), "after-marketplace" (from the first year with no
// Marketplace coverage), or "YYYY-YYYY". In a joint plan the earlier
// person's milestone counts. Empty names: "plan" and every milestone that
// leaves at least one plan year, other than the whole plan, without
// repeating another's years. A named window that leaves no years is an error.
std::vector<ConversionWindow> conversion_windows(const Plan& plan, RulesCache& rules,
                                                 const std::vector<std::string>& names = {});

struct SearchSpec {
  // Each list is a dimension; an unset entry is "none". Empty lists take
  // the defaults: fill rates none, 10, 12, 22, 24%; IRMAA none, 0, 1; ACA
  // none and 400% when anyone has Marketplace coverage, else none; limiting
  // withdrawals no and yes with spending, else no; withdrawal order the
  // plan's, and both with a brokerage account.
  std::vector<std::optional<Decimal>> fill_rates;
  std::vector<std::optional<int>> irmaa_tiers;
  std::vector<std::optional<int>> aca_percents;
  std::vector<bool> limit_withdrawals;
  std::vector<WithdrawalOrder> withdrawal_orders;
  // Conversion windows to try with each fill rate, by name (see
  // conversion_windows); empty: the defaults.
  std::vector<std::string> window_names;
  unsigned threads = 0;  // 0: hardware concurrency
  // Set: figures in start-year dollars at this inflation (real_dollars.hpp).
  // The ranking is the same either way.
  std::optional<Decimal> inflation;
};

// The combinations a spec asks for on this plan, simplest first.
std::vector<Strategy> strategy_combinations(const Plan& plan, const SearchSpec& spec, RulesCache& rules);

struct SearchRun {
  Strategy strategy;
  Money value;  // after tax at the end (ending_after_tax), or the total of the ending balances without a rate
  Money tax;    // lifetime: federal, state and IRMAA
  Money unfunded;
  Money ending_traditional;
  Money ending_roth;
  int roth_years = 0;  // years with a Roth withdrawal brought forward by a limit
  // Other combinations with exactly the same results (a cap that never
  // binds changes nothing), in the order tried.
  std::vector<Strategy> alike;
};

struct SearchResult {
  bool after_tax = false;  // value is after tax (ending_traditional_tax_rate set)
  // Best first: runs that fund every year, by value (then less tax), then
  // the rest by less unfunded. Combinations with the same results share a
  // run (SearchRun::alike); the first tried, the simplest, names it.
  // Combinations that repeat another by construction (caps with nothing to
  // cap, limits with no caps) are not tried.
  std::vector<SearchRun> runs;
  std::size_t combinations = 0;  // tried
  SearchRun as_written;  // the plan as written, with the same measures
  std::size_t as_written_rank = 0;  // 1-based: its place among runs (tied with a run: that run's)
};

// A run's figures (with `inflation`, in start-year dollars); its strategy is unset.
SearchRun measure_run(const Plan& plan, const PlanResult& nominal, const std::optional<Decimal>& inflation);
bool same_results(const SearchRun& a, const SearchRun& b);

// Runs every combination (in parallel). A combination the plan rejects is
// an error naming it.
SearchResult search_strategies(const Plan& plan, const SearchSpec& spec, RulesCache& rules);

// True when run a ranks ahead of run b.
bool ranks_ahead(const SearchRun& a, const SearchRun& b);

}  // namespace retiretier
