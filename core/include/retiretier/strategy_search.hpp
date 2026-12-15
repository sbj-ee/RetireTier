#pragma once

#include <optional>
#include <string>
#include <vector>

#include "retiretier/plan.hpp"
#include "retiretier/projection.hpp"

// Strategy search: the same plan run with every combination of conversion
// and withdrawal settings, ranked by what is left at the end.

namespace retiretier {

// One combination of settings. Applied to a plan by apply_strategy().
struct Strategy {
  std::optional<Decimal> fill_rate;  // unset: no conversions
  std::optional<int> max_irmaa_tier;  // the conversions' IRMAA cap (and the withdrawals', with limit_withdrawals)
  std::optional<int> max_aca_income_percent;  // the same for the premium tax credit line
  bool limit_withdrawals = false;  // apply the caps to spending withdrawals too (withdrawal_limits)
  WithdrawalOrder withdrawal_order = WithdrawalOrder::BrokerageFirst;

  // "fill 12%, IRMAA tier 0, ACA 400%, withdrawals limited, traditional first"
  std::string label() const;
};

// The plan with these settings. Conversions keep the plan's first_year and
// last_year; the other conversion and withdrawal-limit settings are replaced.
Plan apply_strategy(const Plan& plan, const Strategy& s);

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
  unsigned threads = 0;  // 0: hardware concurrency
  // Set: figures in start-year dollars at this inflation (real_dollars.hpp).
  // The ranking is the same either way.
  std::optional<Decimal> inflation;
};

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

// Runs every combination (in parallel). A combination the plan rejects is
// an error naming it.
SearchResult search_strategies(const Plan& plan, const SearchSpec& spec, RulesCache& rules);

// True when run a ranks ahead of run b.
bool ranks_ahead(const SearchRun& a, const SearchRun& b);

}  // namespace retiretier
