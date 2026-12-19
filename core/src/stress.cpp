#include "retiretier/stress.hpp"

#include <algorithm>
#include <atomic>
#include <exception>
#include <fstream>
#include <limits>
#include <mutex>
#include <random>
#include <stdexcept>
#include <thread>

#include "retiretier/int128.hpp"

namespace retiretier {
namespace {

using detail::i128;
constexpr std::int64_t kNano = 1'000'000'000;  // returns are computed at 9 decimal places

i128 to_nano(const Decimal& d) {
  i128 v = d.units();
  for (int s = d.scale(); s < Decimal::kMaxScale; ++s) v *= 10;
  return v;
}

Decimal from_nano(i128 v) { return Decimal::from_units(detail::to_i64(v), Decimal::kMaxScale); }

// (1 + r) / (1 + inflation) - 1, in nano units.
i128 real_nano(const Decimal& r, const Decimal& inflation) {
  return detail::round_div((kNano + to_nano(r)) * kNano, kNano + to_nano(inflation)) - kNano;
}

// (1 + real) x (1 + inflation) - 1, in nano units.
i128 nominal_nano(i128 real, const Decimal& inflation) {
  return detail::round_div((kNano + real) * (kNano + to_nano(inflation)), kNano) - kNano;
}

void require_field(const nlohmann::json& j, const std::string& key, const std::string& where) {
  if (!j.is_object() || !j.contains(key)) throw std::invalid_argument(where + ": missing " + key);
}

Decimal rate(const nlohmann::json& j, const std::string& key, const std::string& where) {
  require_field(j, key, where);
  const auto& v = j.at(key);
  if (!v.is_string()) throw std::invalid_argument(where + "." + key + ": a decimal string");
  const Decimal d = Decimal::parse(v.get<std::string>());
  if (!(Decimal::parse("-1") < d)) throw std::invalid_argument(where + "." + key + " must be above -1");
  return d;
}

// Uniform in [0, n): rejection sampling on the raw 64-bit output, so the
// draws are the same on every standard library (the distributions in
// <random> are not specified bit for bit; mt19937_64 itself is).
std::size_t uniform_index(std::mt19937_64& rng, std::size_t n) {
  const std::uint64_t m = n;
  const std::uint64_t max = std::numeric_limits<std::uint64_t>::max();
  const std::uint64_t excess = (max % m + 1) % m;  // 2^64 mod m
  for (;;) {
    const std::uint64_t x = rng();
    if (excess == 0 || x <= max - excess) return static_cast<std::size_t>(x % m);
  }
}

}  // namespace

ReturnHistory return_history_from_json(const nlohmann::json& doc) {
  ReturnHistory h;
  if (!doc.is_object()) throw std::invalid_argument("return history: not a JSON object");
  require_field(doc, "schema_version", "return history");
  require_field(doc, "source", "return history");
  require_field(doc, "years", "return history");
  if (doc.at("schema_version") != 1) {
    throw std::invalid_argument("return history: unsupported schema_version");
  }
  h.source = doc.at("source");
  const auto& years = doc.at("years");
  if (!years.is_array() || years.empty()) throw std::invalid_argument("return history: years must be a non-empty array");
  for (const auto& y : years) {
    HistoricalYear hy;
    require_field(y, "year", "years[]");
    const auto& year = y.at("year");
    if (!year.is_number_integer()) throw std::invalid_argument("years[].year: an integer");
    hy.year = year.get<int>();
    const std::string where = "years " + std::to_string(hy.year);
    hy.stocks = rate(y, "stocks", where);
    hy.bonds = rate(y, "bonds", where);
    hy.bills = rate(y, "bills", where);
    hy.inflation = rate(y, "inflation", where);
    if (!h.years.empty() && hy.year != h.years.back().year + 1) {
      throw std::invalid_argument(where + ": years must be consecutive");
    }
    h.years.push_back(hy);
  }
  return h;
}

ReturnHistory load_return_history(const std::filesystem::path& path) {
  std::ifstream in(path);
  if (!in) throw std::invalid_argument("cannot open " + path.string());
  return return_history_from_json(nlohmann::json::parse(in));
}

std::vector<ReturnSequence> stress_sequences(const ReturnHistory& history, const StressSpec& spec, int length) {
  if (history.years.empty()) throw std::invalid_argument("stress: empty return history");
  if (length < 1) throw std::invalid_argument("stress: plan has no years");
  std::vector<ReturnSequence> out;
  const auto n = static_cast<int>(history.years.size());
  if (spec.method == StressSpec::Method::Historical) {
    if (length > n) {
      throw std::invalid_argument("stress: the plan's " + std::to_string(length) + " years are more than the " +
                                  std::to_string(n) + " years of history; use bootstrap");
    }
    for (int s = 0; s + length <= n; ++s) {
      ReturnSequence seq;
      for (int i = 0; i < length; ++i) seq.years.push_back(history.years[static_cast<std::size_t>(s + i)].year);
      seq.label = std::to_string(seq.years.front()) + "-" + std::to_string(seq.years.back());
      out.push_back(std::move(seq));
    }
    return out;
  }
  if (spec.runs < 1) throw std::invalid_argument("stress: runs must be at least 1");
  std::mt19937_64 rng(spec.seed);
  for (int r = 0; r < spec.runs; ++r) {
    ReturnSequence seq;
    seq.label = "#" + std::to_string(r + 1);
    for (int i = 0; i < length; ++i) seq.years.push_back(history.years[uniform_index(rng, history.years.size())].year);
    out.push_back(std::move(seq));
  }
  return out;
}

std::map<int, YearReturns> sequence_returns(const ReturnHistory& history, const StressSpec& spec,
                                            const ReturnSequence& sequence, const Plan& plan) {
  if (spec.stock_share < Decimal{} || Decimal::parse("1") < spec.stock_share) {
    throw std::invalid_argument("stress: stock share must be between 0 and 1");
  }
  if (!(Decimal::parse("-1") < spec.inflation)) throw std::invalid_argument("stress: inflation must be above -1");
  const int first = history.years.front().year;
  const i128 s = to_nano(spec.stock_share);
  std::map<int, YearReturns> out;
  for (std::size_t i = 0; i < sequence.years.size(); ++i) {
    const int idx = sequence.years[i] - first;
    if (idx < 0 || idx >= static_cast<int>(history.years.size())) {
      throw std::invalid_argument("stress: " + std::to_string(sequence.years[i]) + " is not in the return history");
    }
    const HistoricalYear& h = history.years[static_cast<std::size_t>(idx)];
    const i128 mix = detail::round_div(s * real_nano(h.stocks, h.inflation) +
                                           (kNano - s) * real_nano(h.bonds, h.inflation),
                                       kNano);
    YearReturns r;
    const i128 investment = nominal_nano(mix, spec.inflation);
    r.investment = from_nano(investment);
    r.cash = from_nano(nominal_nano(real_nano(h.bills, h.inflation), spec.inflation));
    if (plan.brokerage) {
      r.brokerage_price = from_nano(investment - to_nano(plan.brokerage->dividend_yield));
    } else if (!plan.brokerage_buckets.empty()) {
      Decimal yield;
      for (const auto& b : plan.brokerage_buckets) {
        if (b.tax_treatment == BucketTaxTreatment::TaxableEquity) {
          yield = b.dividend_yield;
          break;
        }
      }
      r.brokerage_price = from_nano(investment - to_nano(yield));
    }
    out.emplace(plan.start_year + static_cast<int>(i), r);
  }
  return out;
}

StressResult run_stress(const std::vector<NamedPlan>& plans, const ReturnHistory& history, const StressSpec& spec,
                        const std::filesystem::path& rules_dir) {
  if (plans.empty()) throw std::invalid_argument("stress: no plans");
  const Plan& base = plans.front().plan;
  for (const auto& np : plans) {
    if (!np.plan.spending) throw std::invalid_argument(np.name + ": the stress test needs spending");
    if (!np.plan.ending_traditional_tax_rate) {
      throw std::invalid_argument(np.name + ": the stress test needs ending_traditional_tax_rate");
    }
    if (np.plan.start_year != base.start_year || np.plan.end_year != base.end_year) {
      throw std::invalid_argument(np.name + ": every plan must cover the same years");
    }
    validate_plan(np.plan);
  }
  StressResult result;
  result.sequences = stress_sequences(history, spec, base.end_year - base.start_year + 1);
  const std::size_t runs = result.sequences.size();
  for (const auto& np : plans) result.plans.push_back({np.name, std::vector<StressRun>(runs)});

  const Decimal one_plus_inflation = from_nano(kNano + to_nano(spec.inflation));
  RulesCache rules(rules_dir);  // shared: every run reads the same years
  const std::size_t tasks = plans.size() * runs;
  std::atomic<std::size_t> next{0};
  std::mutex error_mutex;
  std::exception_ptr error;
  std::atomic<bool> failed{false};
  const auto work = [&] {
    for (;;) {
      const std::size_t t = next.fetch_add(1);
      if (t >= tasks || failed.load()) return;
      const std::size_t p = t / runs;
      const std::size_t r = t % runs;
      try {
        Plan plan = plans[p].plan;
        plan.returns_by_year = sequence_returns(history, spec, result.sequences[r], plan);
        const PlanResult pr = run_plan(plan, rules);
        StressRun run;
        run.ending_after_tax = *pr.ending_after_tax;
        run.ending_after_tax_real = run.ending_after_tax;
        for (std::size_t i = 0; i < pr.years.size(); ++i) {
          run.ending_after_tax_real = divide(run.ending_after_tax_real, one_plus_inflation);
        }
        run.total_tax = pr.total;
        run.total_unfunded = pr.total_unfunded;
        for (const auto& y : pr.years) {
          if (y.unfunded > Money{}) {
            run.first_unfunded_year = y.year;
            break;
          }
        }
        result.plans[p].runs[r] = run;
      } catch (...) {
        std::lock_guard<std::mutex> lock(error_mutex);
        if (!error) error = std::current_exception();
        failed = true;
        return;
      }
    }
  };
  unsigned threads = spec.threads ? spec.threads : std::max(1u, std::thread::hardware_concurrency());
  threads = static_cast<unsigned>(std::min<std::size_t>(threads, tasks));
  std::vector<std::thread> pool;
  for (unsigned i = 1; i < threads; ++i) pool.emplace_back(work);
  work();
  for (auto& t : pool) t.join();
  if (error) std::rethrow_exception(error);
  return result;
}

Money percentile(std::vector<Money> values, int p) {
  if (values.empty()) throw std::invalid_argument("percentile of no values");
  if (p < 1 || p > 100) throw std::invalid_argument("percentile: p must be 1 to 100");
  std::sort(values.begin(), values.end());
  const std::size_t n = values.size();
  const std::size_t rank = (static_cast<std::size_t>(p) * n + 99) / 100;  // ceil(p n / 100), at least 1
  return values[rank - 1];
}

std::vector<StressPlanSummary> summarize_stress(const StressResult& result) {
  std::vector<StressPlanSummary> out;
  const std::size_t runs = result.sequences.size();
  if (result.plans.empty() || runs == 0) return out;
  const auto& base_runs = result.plans[0].runs;
  for (const auto& pr : result.plans) {
    StressPlanSummary s;
    s.name = pr.name;
    s.runs = runs;
    std::vector<Money> ending, tax;
    std::size_t beats = 0;
    for (std::size_t i = 0; i < runs; ++i) {
      const auto& run = pr.runs.at(i);
      ending.push_back(run.ending_after_tax_real);
      tax.push_back(run.total_tax);
      if (run.funded()) ++s.funded;
      if (run.ending_after_tax_real > base_runs.at(i).ending_after_tax_real) ++beats;
      if (run.first_unfunded_year) s.short_runs.push_back(i);
      const auto& w = pr.runs[s.worst];
      if (run.ending_after_tax_real < w.ending_after_tax_real ||
          (run.ending_after_tax_real == w.ending_after_tax_real && run.total_unfunded > w.total_unfunded)) {
        s.worst = i;
      }
    }
    if (&pr != &result.plans[0]) s.beats_base = beats;
    s.p10 = percentile(ending, 10);
    s.p25 = percentile(ending, 25);
    s.p50 = percentile(ending, 50);
    s.p75 = percentile(ending, 75);
    s.p90 = percentile(ending, 90);
    s.median_tax = percentile(tax, 50);
    out.push_back(std::move(s));
  }
  return out;
}

}  // namespace retiretier
