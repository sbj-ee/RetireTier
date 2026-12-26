#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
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

// How plans are stressed.
//
// Historical & Bootstrap: each historical year's returns are made real (net of
// that year's inflation) and then put back on the assumed inflation, so they
// fit a plan whose spending, COLA and bracket growth are fixed assumptions:
//   real(r)    = (1 + r) / (1 + that year's inflation) - 1
//   investment = (1 + stock_share x real(stocks) + (1 - stock_share) x real(bonds))
//                x (1 + inflation) - 1      (rebalanced every year)
//   cash       = (1 + real(bills)) x (1 + inflation) - 1
//   brokerage price return = investment - the account's dividend_yield
// An account with its own stock share (PlanPerson::traditional_stock_share,
// roth_stock_share, Brokerage::stock_share, BrokerageBucket::stock_share)
// uses it in place of stock_share.
// Each step is rounded half away from zero to 9 decimal places.
//
// With every method, `fee` comes out of each year's return on every account
// except cash (and the buckets that keep their own fixed return):
//   net = (1 + return) x (1 - fee) - 1
// before the dividend yield is taken off for a brokerage price return.
//
// Parametric: standard Monte Carlo simulation drawing independent annual
// nominal investment returns from a lognormal distribution matched to
// arithmetic mean `mean_return` and standard deviation `stddev_return`,
// seeded deterministically with `seed` (mt19937_64 + Box-Muller). When
// `stddev_return` is zero, every year equals `mean_return`. Stock shares do
// not apply: every account gets the same return.
struct StressSpec {
  enum class Method {
    Historical,  // every run of consecutive years in the history (rolling windows)
    Bootstrap,   // runs of years drawn at random, with replacement
    Parametric,  // Monte Carlo: independent annual returns from parametric distribution
  };
  Method method = Method::Historical;
  Decimal stock_share;  // 0 to 1 (Historical/Bootstrap), for accounts without their own; the rest in 10-year Treasuries
  Decimal inflation;    // assumed, every year (not with historical_inflation)
  // Historical/Bootstrap: keep each history year's nominal returns and give
  // the plan that year's inflation (Plan::inflation_by_year, against the
  // plan's own assumed inflation), instead of real returns on `inflation`.
  // Ending values in start-year dollars take out the run's own inflation.
  bool historical_inflation = false;
  int runs = 1000;      // Bootstrap and Parametric trial count
  std::uint64_t seed = 1;  // Bootstrap and Parametric: std::mt19937_64 seed
  Decimal mean_return = Decimal::parse("0.07");    // Parametric: annual nominal mean return
  Decimal stddev_return = Decimal::parse("0.12");  // Parametric: annual nominal return volatility
  Decimal fee;             // yearly, as a share of the balance: 0 to 0.1 (0.005 is 0.5%)
  unsigned threads = 0;    // 0: one per hardware thread
};

// The plan file's `stress_test`: the settings a stress test starts with. They
// are the desktop app's to use, and change no plan's figures. Fields not given
// get the app's defaults: 60% stocks and otherwise a StressSpec's. Inflation and
// threads aren't settings of the plan. Throws std::invalid_argument for an
// unknown field or a value out of range.
StressSpec stress_settings_from_json(const nlohmann::json& settings);
nlohmann::json stress_settings_to_json(const StressSpec& spec);

// The history years one run uses, in order, one per plan year (for Parametric
// runs, `years` is empty and `label` is "#1", "#2", ...).
struct ReturnSequence {
  std::string label;  // "1966-1995" (historical) or "#17" (bootstrap/parametric, from 1)
  std::vector<int> years;
};

// Historical: every window of `length` consecutive years, earliest first
// (throws if the history is shorter). Bootstrap: spec.runs sequences; each
// year is drawn independently and uniformly from the history, the three
// returns and inflation together.
std::vector<ReturnSequence> stress_sequences(const ReturnHistory& history, const StressSpec& spec, int length);

// The returns a plan gets in plan year `start_year + i` from `sequence`:
// real returns on spec.inflation, or with spec.historical_inflation the
// nominal mix (investment = stock_share x stocks + the rest x bonds; cash =
// bills).
std::map<int, YearReturns> sequence_returns(const ReturnHistory& history, const StressSpec& spec,
                                            const ReturnSequence& sequence, const Plan& plan);

// The accounts with their own stock share: "Ash's traditional 20%, Ash's
// Roth 90%, brokerage 60%"; empty when there are none.
std::string own_stock_shares(const Plan& plan);

// The inflation of each plan year from `sequence` (for
// spec.historical_inflation): Plan::inflation_by_year.
std::map<int, Decimal> sequence_inflation(const ReturnHistory& history, const ReturnSequence& sequence,
                                          const Plan& plan);

// Parametric Monte Carlo: generates `spec.runs` independent annual nominal
// return paths of `length` years (deterministic from `spec.seed`).
std::vector<std::vector<Decimal>> parametric_return_paths(const StressSpec& spec, int length);

// Converts one parametric annual return path into per-year returns for `plan`,
// after `fee` (StressSpec::fee).
std::map<int, YearReturns> parametric_returns(const std::vector<Decimal>& path, const Plan& plan,
                                              const Decimal& fee = {});

// Per-year ending total portfolio balance percentiles across all trials
// (traditional + Roth + brokerage + cash at year-end, in integer cents).
struct YearPercentileBand {
  int year = 0;
  Money p10, p25, p50, p75, p90;                           // nominal
  Money p10_real, p25_real, p50_real, p75_real, p90_real;  // start-year dollars
};

struct StressRun {
  Money ending_after_tax;       // nominal, at the end of the plan
  Money ending_after_tax_real;  // in start-year dollars: divided by (1 + inflation) once per plan year
                                // (each year's own with historical_inflation)
  Money total_tax;
  Money total_unfunded;
  std::optional<int> first_unfunded_year;
  // With spending: the least any year spent, in start-year dollars (divided
  // by 1 + inflation once per year after the first); and how many years
  // spending guardrails cut it.
  Money lowest_spending_real;
  Money total_spending_real;  // every year's, in start-year dollars
  int spending_cuts = 0;
  int spending_raises = 0;
  std::optional<Decimal> stocks_at_end{};  // as StressPlanResult::stocks_at_end
  bool funded() const { return total_unfunded == Money{}; }
};

struct StressPlanResult {
  std::string name;
  std::vector<StressRun> runs;            // one per sequence/trial, same order
  std::vector<YearPercentileBand> bands;  // one per plan year (start_year..end_year)
  bool guardrails = false;                // the plan has spending_guardrails
  Money planned_spending_real{};  // spending as the plan sets it, every year, in start-year dollars
  std::string own_stock_shares{};  // own_stock_shares(plan)
  // With own stock shares (not parametric): stocks as a share of all the
  // money, cash included, before the first year and at the end (the median
  // of the runs with money left). Accounts are not rebalanced against each
  // other, so it drifts: up when the accounts left to grow hold the stocks.
  std::optional<Decimal> stocks_at_start{}, stocks_at_end{};
};

struct StressResult {
  std::vector<ReturnSequence> sequences;
  std::vector<StressPlanResult> plans;
};

// Runs every plan on every sequence (the same sequences for all, so plans
// can be compared run by run). Every plan needs spending and
// ending_traditional_tax_rate, and the same start and end years.
// When spec.method == Method::Parametric, delegates to run_parametric_monte_carlo.
StressResult run_stress(const std::vector<NamedPlan>& plans, const ReturnHistory& history, const StressSpec& spec,
                        const std::filesystem::path& rules_dir);

// Runs parametric Monte Carlo on every plan without requiring a historical
// returns file. Populates runs and per-year percentile bands (nominal & real).
StressResult run_parametric_monte_carlo(const std::vector<NamedPlan>& plans, const StressSpec& spec,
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
  // Plans with spending guardrails: percentiles of each run's lowest
  // spending (StressRun::lowest_spending_real), the median of its lifetime
  // spending, and the runs with a cut or a raise.
  bool guardrails = false;
  Money lowest_spending_p10, lowest_spending_p50;
  Money median_spending_real;   // lifetime, against StressPlanResult::planned_spending_real
  Money planned_spending_real;
  std::size_t runs_with_cuts = 0, runs_with_raises = 0;
};
std::vector<StressPlanSummary> summarize_stress(const StressResult& result);

}  // namespace retiretier
