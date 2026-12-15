#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "retiretier/decimal.hpp"
#include "retiretier/money.hpp"
#include "retiretier/plan.hpp"

namespace retiretier {

// One calendar year of US market history: nominal total returns and CPI
// inflation, as fractions.
struct HistoricalYear {
  int year = 0;
  Decimal stocks;     // S&P 500, dividends included
  Decimal bonds;      // 10-year Treasury bond
  Decimal bills;      // 3-month Treasury bill
  Decimal inflation;  // CPI
};

struct ReturnHistory {
  nlohmann::json source;  // where the figures come from (see data/returns)
  std::vector<HistoricalYear> years;  // consecutive
};

// Reads data/returns/us-annual.json (or a file like it). Throws
// std::invalid_argument for a malformed file: years must be consecutive and
// every return and inflation rate above -1.
ReturnHistory return_history_from_json(const nlohmann::json& doc);
ReturnHistory load_return_history(const std::filesystem::path& path);

// How plans are stressed. Each historical year's returns are made real
// (net of that year's inflation) and then put back on the assumed
// inflation, so they fit a plan whose spending, COLA and bracket growth are
// fixed assumptions:
//   real(r)    = (1 + r) / (1 + that year's inflation) - 1
//   investment = (1 + stock_share x real(stocks) + (1 - stock_share) x real(bonds))
//                x (1 + inflation) - 1      (rebalanced every year)
//   cash       = (1 + real(bills)) x (1 + inflation) - 1
//   brokerage price return = investment - the account's dividend_yield
// Each step is rounded half away from zero to 9 decimal places.
struct StressSpec {
  enum class Method {
    Historical,  // every run of consecutive years in the history (rolling windows)
    Bootstrap,   // runs of years drawn at random, with replacement
  };
  Method method = Method::Historical;
  Decimal stock_share;  // 0 to 1; the rest in 10-year Treasuries
  Decimal inflation;    // assumed, every year
  int runs = 1000;      // Bootstrap
  std::uint64_t seed = 1;  // Bootstrap: std::mt19937_64 seed
  unsigned threads = 0;    // 0: one per hardware thread
};

// The history years one run uses, in order, one per plan year.
struct ReturnSequence {
  std::string label;  // "1966-1995" (historical) or "#17" (bootstrap, from 1)
  std::vector<int> years;
};

// Historical: every window of `length` consecutive years, earliest first
// (throws if the history is shorter). Bootstrap: spec.runs sequences; each
// year is drawn independently and uniformly from the history, the three
// returns and inflation together.
std::vector<ReturnSequence> stress_sequences(const ReturnHistory& history, const StressSpec& spec, int length);

// The returns a plan gets in plan year `start_year + i` from `sequence`.
std::map<int, YearReturns> sequence_returns(const ReturnHistory& history, const StressSpec& spec,
                                            const ReturnSequence& sequence, const Plan& plan);

struct StressRun {
  Money ending_after_tax;       // nominal, at the end of the plan
  Money ending_after_tax_real;  // in start-year dollars: divided by (1 + inflation) once per plan year
  Money total_tax;
  Money total_unfunded;
  std::optional<int> first_unfunded_year;
  bool funded() const { return total_unfunded == Money{}; }
};

struct StressPlanResult {
  std::string name;
  std::vector<StressRun> runs;  // one per sequence, same order
};

struct StressResult {
  std::vector<ReturnSequence> sequences;
  std::vector<StressPlanResult> plans;
};

// Runs every plan on every sequence (the same sequences for all, so plans
// can be compared run by run). Every plan needs spending and
// ending_traditional_tax_rate, and the same start and end years.
StressResult run_stress(const std::vector<NamedPlan>& plans, const ReturnHistory& history, const StressSpec& spec,
                        const std::filesystem::path& rules_dir);

// The p-th percentile (0 < p <= 100) by nearest rank: the smallest value
// with at least p% of the values at or below it.
Money percentile(std::vector<Money> values, int p);

// One plan's runs, summarized. Ending values are after tax, in start-year
// dollars (StressRun::ending_after_tax_real).
struct StressPlanSummary {
  std::string name;
  std::size_t runs = 0;
  std::size_t funded = 0;  // runs with nothing unfunded
  // Runs that end above the first plan on the same returns; none for the
  // first plan itself.
  std::optional<std::size_t> beats_base;
  Money p10, p25, p50, p75, p90;  // ending value percentiles
  Money median_tax;               // lifetime tax, nominal
  std::size_t worst = 0;  // the run with the lowest ending value (then the most unfunded)
  std::vector<std::size_t> short_runs;  // runs with an unfunded year, in order
};
std::vector<StressPlanSummary> summarize_stress(const StressResult& result);

}  // namespace retiretier
