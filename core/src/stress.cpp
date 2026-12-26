#include "retiretier/stress.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
#include <fstream>
#include <limits>
#include <mutex>
#include <random>
#include <stdexcept>
#include <thread>

#include "retiretier/int128.hpp"
#include "retiretier/real_dollars.hpp"

namespace retiretier {
namespace {

using detail::i128;
constexpr std::int64_t kNano = 1'000'000'000;  // returns are computed at 9 decimal places
constexpr std::int64_t kMinReturnNano = -999'999'999;  // strictly above -1
constexpr std::int64_t kMaxReturnNano = 100'000'000'000;  // +10,000% safety cap

i128 to_nano(const Decimal& d) {
  i128 v = d.units();
  for (int s = d.scale(); s < Decimal::kMaxScale; ++s) v *= 10;
  return v;
}

Decimal from_nano(i128 v) { return Decimal::from_units(detail::to_i64(v), Decimal::kMaxScale); }

double to_double(const Decimal& d) {
  return static_cast<double>(to_nano(d)) / static_cast<double>(kNano);
}

// (1 + r) / (1 + inflation) - 1, in nano units.
i128 real_nano(const Decimal& r, const Decimal& inflation) {
  return detail::round_div((kNano + to_nano(r)) * kNano, kNano + to_nano(inflation)) - kNano;
}

// (1 + real) x (1 + inflation) - 1, in nano units.
i128 nominal_nano(i128 real, const Decimal& inflation) {
  return detail::round_div((kNano + real) * (kNano + to_nano(inflation)), kNano) - kNano;
}

const char* method_name(StressSpec::Method m) {
  return m == StressSpec::Method::Parametric ? "parametric"
         : m == StressSpec::Method::Bootstrap ? "bootstrap"
                                              : "historical";
}

// What a return leaves after a yearly fee: (1 + r) x (1 - fee) - 1, in nano units.
i128 after_fee(i128 r, const Decimal& fee) {
  if (fee.is_zero()) return r;
  return detail::round_div((kNano + r) * (kNano - to_nano(fee)), kNano) - kNano;
}

void require_fee(const Decimal& fee) {
  if (fee < Decimal{} || Decimal::parse("0.1") < fee) {
    throw std::invalid_argument("stress: the yearly fee must be between 0 and 0.1 (0.005 is 0.5%)");
  }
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

// Uniform double in (0, 1] using 53 bits of mt19937_64 output, portable
// across standard libraries.
double uniform_open_closed(std::mt19937_64& rng) {
  constexpr double kInv2Pow53 = 1.0 / 9007199254740992.0;  // 2^-53
  return (static_cast<double>(rng() >> 11) + 1.0) * kInv2Pow53;
}

// Portable Box-Muller standard normal generator on top of mt19937_64.
struct StandardNormal {
  bool has_spare = false;
  double spare = 0.0;

  double next(std::mt19937_64& rng) {
    if (has_spare) {
      has_spare = false;
      return spare;
    }
    const double u1 = uniform_open_closed(rng);
    const double u2 = uniform_open_closed(rng);
    constexpr double kTwoPi = 6.283185307179586476925286766559;
    const double mag = std::sqrt(-2.0 * std::log(u1));
    const double angle = kTwoPi * u2;
    spare = mag * std::sin(angle);
    has_spare = true;
    return mag * std::cos(angle);
  }
};

Money total_balance_end(const PlanYear& y) {
  Money total = y.cash_end + y.brokerage_end;
  for (const auto& p : y.people) total += p.traditional_end + p.roth_end;
  return total;
}

// Stocks as a share of the money in `y` (to 0.1%), or before the first year
// without it; nullopt when there is none.
std::optional<Decimal> stocks_of_total(const Plan& plan, const Decimal& others, const PlanYear* y) {
  Money total = y ? y->cash_end : plan.cash_balance;
  if (!y) {
    for (const auto& b : plan.cash_buckets) total += b.balance;
  }
  i128 stocks = 0;  // cents x nano
  const auto add = [&](Money balance, const std::optional<Decimal>& own) {
    total += balance;
    stocks += static_cast<i128>(balance.cents()) * to_nano(own.value_or(others));
  };
  for (std::size_t i = 0; i < plan.people.size(); ++i) {
    const auto& p = plan.people[i];
    add(y ? y->people[i].traditional_end : p.traditional_balance, p.traditional_stock_share);
    add(y ? y->people[i].roth_end : p.roth_balance, p.roth_stock_share);
  }
  for (std::size_t i = 0; i < plan.brokerage_buckets.size(); ++i) {
    const auto& b = plan.brokerage_buckets[i];
    const bool mixed = b.tax_treatment == BucketTaxTreatment::TaxableEquity;
    add(y ? y->brokerage_buckets[i].end : b.balance, mixed ? b.stock_share : Decimal{});
  }
  if (plan.brokerage_buckets.empty()) {
    add(y ? y->brokerage_end : (plan.brokerage ? plan.brokerage->balance : Money{}),
        plan.brokerage ? plan.brokerage->stock_share : std::nullopt);
  }
  if (!(total > Money{})) return std::nullopt;
  return Decimal::from_units(
      detail::to_i64(detail::round_div(stocks, static_cast<i128>(total.cents()) * (kNano / 1000))), 3);
}

Money percentile_sorted(const std::vector<Money>& sorted, int p) {
  const std::size_t n = sorted.size();
  const std::size_t rank = (static_cast<std::size_t>(p) * n + 99) / 100;  // ceil(p n / 100), at least 1
  return sorted[rank - 1];
}

void validate_stress_plans(const std::vector<NamedPlan>& plans) {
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
}

// With `yearly_real` (each run's balances in start-year dollars, at its
// own inflation), the real bands are its percentiles; otherwise the
// nominal ones deflated at `inflation`.
void compute_bands(StressResult& result, const std::vector<Money>& yearly_balances, std::size_t num_years,
                   int start_year, const Decimal& inflation, const std::vector<Money>& yearly_real) {
  const std::size_t runs = result.sequences.size();
  if (runs == 0 || num_years == 0) return;
  const Deflator deflator(inflation, start_year, start_year + static_cast<int>(num_years) - 1);
  std::vector<Money> col(runs);
  for (std::size_t p = 0; p < result.plans.size(); ++p) {
    auto& bands = result.plans[p].bands;
    bands.resize(num_years);
    for (std::size_t yi = 0; yi < num_years; ++yi) {
      for (std::size_t r = 0; r < runs; ++r) {
        col[r] = yearly_balances[(p * runs + r) * num_years + yi];
      }
      std::sort(col.begin(), col.end());
      const int yr = start_year + static_cast<int>(yi);
      YearPercentileBand b;
      b.year = yr;
      b.p10 = percentile_sorted(col, 10);
      b.p25 = percentile_sorted(col, 25);
      b.p50 = percentile_sorted(col, 50);
      b.p75 = percentile_sorted(col, 75);
      b.p90 = percentile_sorted(col, 90);
      if (yearly_real.empty()) {
        b.p10_real = deflator.end_of_year(b.p10, yr);
        b.p25_real = deflator.end_of_year(b.p25, yr);
        b.p50_real = deflator.end_of_year(b.p50, yr);
        b.p75_real = deflator.end_of_year(b.p75, yr);
        b.p90_real = deflator.end_of_year(b.p90, yr);
      } else {
        for (std::size_t r = 0; r < runs; ++r) col[r] = yearly_real[(p * runs + r) * num_years + yi];
        std::sort(col.begin(), col.end());
        b.p10_real = percentile_sorted(col, 10);
        b.p25_real = percentile_sorted(col, 25);
        b.p50_real = percentile_sorted(col, 50);
        b.p75_real = percentile_sorted(col, 75);
        b.p90_real = percentile_sorted(col, 90);
      }
      bands[yi] = b;
    }
  }
}

template <typename MakeReturns, typename MakeInflation>
StressResult execute_stress_runs(const std::vector<NamedPlan>& plans, std::vector<ReturnSequence> sequences,
                                 const StressSpec& spec, const std::filesystem::path& rules_dir,
                                 MakeReturns&& make_returns, MakeInflation&& make_inflation) {
  const Plan& base = plans.front().plan;
  const std::size_t num_years = static_cast<std::size_t>(base.end_year - base.start_year + 1);
  const std::size_t runs = sequences.size();

  StressResult result;
  result.sequences = std::move(sequences);
  const Decimal one_plus_inflation = from_nano(kNano + to_nano(spec.inflation));
  for (const auto& np : plans) {
    result.plans.push_back({np.name, std::vector<StressRun>(runs), {}, np.plan.spending_guardrails.has_value(), {},
                            own_stock_shares(np.plan), {}, {}});
    if (!result.plans.back().own_stock_shares.empty() && spec.method != StressSpec::Method::Parametric) {
      result.plans.back().stocks_at_start = stocks_of_total(np.plan, spec.stock_share, nullptr);
    }
    Money planned = np.plan.spending.value_or(Money{});
    Money& total = result.plans.back().planned_spending_real;
    for (int y = np.plan.start_year; y <= np.plan.end_year; ++y) {
      Money real = planned;
      for (int k = np.plan.start_year; k < y; ++k) real = divide(real, one_plus_inflation);
      total += real;
      planned += multiply(planned, np.plan.spending_growth);
    }
  }

  std::vector<Money> yearly_balances(plans.size() * runs * num_years);
  std::vector<Money> yearly_real(spec.historical_inflation ? plans.size() * runs * num_years : 0);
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
        plan.returns_by_year = make_returns(r, plan);
        if (spec.historical_inflation) plan.inflation_by_year = make_inflation(r, plan);
        const PlanResult pr = run_plan(plan, rules);
        StressRun run;
        run.ending_after_tax = *pr.ending_after_tax;
        run.ending_after_tax_real = run.ending_after_tax;
        std::optional<Deflator> own;
        if (spec.historical_inflation) {
          own.emplace(Decimal{}, plan.start_year, plan.end_year, plan.start_year, plan.inflation_by_year);
        }
        for (std::size_t i = 0; i < pr.years.size(); ++i) {
          const Money balance = total_balance_end(pr.years[i]);
          yearly_balances[(p * runs + r) * num_years + i] = balance;
          if (own) {
            const auto it = plan.inflation_by_year.find(pr.years[i].year);
            run.ending_after_tax_real = divide(run.ending_after_tax_real, from_nano(kNano + to_nano(it->second)));
            yearly_real[(p * runs + r) * num_years + i] = own->end_of_year(balance, pr.years[i].year);
          } else {
            run.ending_after_tax_real = divide(run.ending_after_tax_real, one_plus_inflation);
          }
        }
        if (result.plans[p].stocks_at_start) run.stocks_at_end = stocks_of_total(plan, spec.stock_share, &pr.years.back());
        run.total_tax = pr.total;
        run.total_unfunded = pr.total_unfunded;
        run.spending_cuts = pr.spending_cuts;
        run.spending_raises = pr.spending_raises;
        for (std::size_t i = 0; i < pr.years.size(); ++i) {
          Money real = pr.years[i].spending;
          for (std::size_t k = 0; k < i; ++k) real = divide(real, one_plus_inflation);
          if (i == 0 || real < run.lowest_spending_real) run.lowest_spending_real = real;
          run.total_spending_real += real;
        }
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

  for (auto& pr : result.plans) {
    std::vector<Decimal> ends;
    for (const auto& run : pr.runs) {
      if (run.stocks_at_end) ends.push_back(*run.stocks_at_end);
    }
    if (ends.empty()) continue;
    const auto mid = ends.begin() + static_cast<std::ptrdiff_t>((ends.size() - 1) / 2);  // nearest rank
    std::nth_element(ends.begin(), mid, ends.end());
    pr.stocks_at_end = *mid;
  }
  compute_bands(result, yearly_balances, num_years, base.start_year, spec.inflation, yearly_real);
  return result;
}

}  // namespace

StressSpec stress_settings_from_json(const nlohmann::json& settings) {
  if (!settings.is_object()) throw std::invalid_argument("stress_test: expected an object");
  StressSpec spec;
  spec.stock_share = Decimal::parse("0.6");
  for (const auto& [key, value] : settings.items()) {
    const std::string at = "stress_test." + key;
    const auto rate = [&](const char* low, const char* high) {
      if (!value.is_string()) throw std::invalid_argument(at + ": rates are strings, e.g. \"0.05\"");
      Decimal d;
      try {
        d = Decimal::parse(value.get<std::string>());
      } catch (const std::exception& e) {
        throw std::invalid_argument(at + ": " + e.what());
      }
      if (d < Decimal::parse(low) || Decimal::parse(high) < d) {
        throw std::invalid_argument(at + ": must be from " + low + " to " + high);
      }
      return d;
    };
    const auto whole = [&](std::int64_t low, std::int64_t high) {
      const bool fits = value.is_number_integer() &&
                        !(value.is_number_unsigned() && value.get<std::uint64_t>() > static_cast<std::uint64_t>(high));
      if (!fits || value.get<std::int64_t>() < low || value.get<std::int64_t>() > high) {
        throw std::invalid_argument(at + ": must be a whole number from " + std::to_string(low) + " to " +
                                    std::to_string(high));
      }
      return value.get<std::int64_t>();
    };
    if (key == "stocks") {
      spec.stock_share = rate("0", "1");
    } else if (key == "fees") {
      spec.fee = rate("0", "0.1");
    } else if (key == "method") {
      const std::string name = value.is_string() ? value.get<std::string>() : std::string();
      bool known = false;
      for (const auto m : {StressSpec::Method::Historical, StressSpec::Method::Bootstrap, StressSpec::Method::Parametric}) {
        if (name != method_name(m)) continue;
        spec.method = m;
        known = true;
      }
      if (!known) throw std::invalid_argument(at + ": must be historical, bootstrap or parametric");
    } else if (key == "historical_inflation") {
      if (!value.is_boolean()) throw std::invalid_argument(at + ": true or false");
      spec.historical_inflation = value.get<bool>();
    } else if (key == "runs") {
      spec.runs = static_cast<int>(whole(10, 100000));
    } else if (key == "seed") {
      spec.seed = static_cast<std::uint64_t>(whole(1, std::numeric_limits<std::int32_t>::max()));
    } else if (key == "mean_return") {
      spec.mean_return = rate("-0.2", "0.3");
    } else if (key == "volatility") {
      spec.stddev_return = rate("0", "0.6");
    } else {
      throw std::invalid_argument("stress_test: unknown field \"" + key + "\"");
    }
  }
  return spec;
}

nlohmann::json stress_settings_to_json(const StressSpec& spec) {
  const auto rate = [](const Decimal& d) {  // "0.07", not "0.0700"
    std::string text = d.to_string();
    if (text.find('.') == std::string::npos) return text;
    text.erase(text.find_last_not_of('0') + 1);
    if (text.back() == '.') text.pop_back();
    return text;
  };
  return {{"stocks", rate(spec.stock_share)},
          {"fees", rate(spec.fee)},
          {"method", method_name(spec.method)},
          {"historical_inflation", spec.historical_inflation},
          {"runs", spec.runs},
          {"seed", spec.seed},
          {"mean_return", rate(spec.mean_return)},
          {"volatility", rate(spec.stddev_return)}};
}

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
  if (!spec.historical_inflation && !(Decimal::parse("-1") < spec.inflation)) {
    throw std::invalid_argument("stress: inflation must be above -1");
  }
  require_fee(spec.fee);
  const int first = history.years.front().year;
  std::map<int, YearReturns> out;
  for (std::size_t i = 0; i < sequence.years.size(); ++i) {
    const int idx = sequence.years[i] - first;
    if (idx < 0 || idx >= static_cast<int>(history.years.size())) {
      throw std::invalid_argument("stress: " + std::to_string(sequence.years[i]) + " is not in the return history");
    }
    const HistoricalYear& h = history.years[static_cast<std::size_t>(idx)];
    // Stocks and bonds as this test counts them, then an account's mix of the two.
    const bool nominal = spec.historical_inflation;
    const i128 stocks = nominal ? to_nano(h.stocks) : real_nano(h.stocks, h.inflation);
    const i128 bonds = nominal ? to_nano(h.bonds) : real_nano(h.bonds, h.inflation);
    const auto mix = [&](const std::optional<Decimal>& own) {
      const i128 s = to_nano(own.value_or(spec.stock_share));
      const i128 m = detail::round_div(s * stocks + (kNano - s) * bonds, kNano);
      return after_fee(nominal ? m : nominal_nano(m, spec.inflation), spec.fee);
    };
    YearReturns r;
    r.investment = from_nano(mix(std::nullopt));
    r.cash = nominal ? h.bills : from_nano(nominal_nano(real_nano(h.bills, h.inflation), spec.inflation));
    for (const auto& p : plan.people) {
      r.traditional.push_back(from_nano(mix(p.traditional_stock_share)));
      r.roth.push_back(from_nano(mix(p.roth_stock_share)));
    }
    if (plan.brokerage) {
      r.brokerage_price = from_nano(mix(plan.brokerage->stock_share) - to_nano(plan.brokerage->dividend_yield));
    }
    for (const auto& b : plan.brokerage_buckets) {
      r.brokerage_buckets.push_back(b.tax_treatment == BucketTaxTreatment::TaxableEquity
                                        ? from_nano(mix(b.stock_share) - to_nano(b.dividend_yield))
                                        : b.price_return);
    }
    out.emplace(plan.start_year + static_cast<int>(i), r);
  }
  return out;
}

std::string own_stock_shares(const Plan& plan) {
  std::string out;
  const auto add = [&](const std::string& account, const std::optional<Decimal>& share) {
    if (!share) return;
    // To 0.1%.
    const i128 tenths = detail::round_div(to_nano(*share), kNano / 1000);
    const auto whole = static_cast<long long>(tenths / 10), rest = static_cast<long long>(tenths % 10);
    out += (out.empty() ? "" : ", ") + account + " " + std::to_string(whole) +
           (rest ? "." + std::to_string(rest) : std::string()) + "%";
  };
  for (const auto& p : plan.people) {
    add(p.name + "'s traditional", p.traditional_stock_share);
    add(p.name + "'s Roth", p.roth_stock_share);
  }
  if (plan.brokerage) add("brokerage", plan.brokerage->stock_share);
  for (const auto& b : plan.brokerage_buckets) add(b.name, b.stock_share);
  return out;
}

std::map<int, Decimal> sequence_inflation(const ReturnHistory& history, const ReturnSequence& sequence,
                                          const Plan& plan) {
  const int first = history.years.front().year;
  std::map<int, Decimal> out;
  for (std::size_t i = 0; i < sequence.years.size(); ++i) {
    const int idx = sequence.years[i] - first;
    if (idx < 0 || idx >= static_cast<int>(history.years.size())) {
      throw std::invalid_argument("stress: " + std::to_string(sequence.years[i]) + " is not in the return history");
    }
    out.emplace(plan.start_year + static_cast<int>(i), history.years[static_cast<std::size_t>(idx)].inflation);
  }
  return out;
}

std::vector<std::vector<Decimal>> parametric_return_paths(const StressSpec& spec, int length) {
  if (length < 1) throw std::invalid_argument("monte carlo: plan has no years");
  if (spec.runs < 1) throw std::invalid_argument("monte carlo: runs must be at least 1");
  if (!(Decimal::parse("-1") < spec.mean_return)) {
    throw std::invalid_argument("monte carlo: mean_return must be above -1");
  }
  if (spec.stddev_return < Decimal{}) {
    throw std::invalid_argument("monte carlo: stddev_return must be at least 0");
  }
  if (!(Decimal::parse("-1") < spec.inflation)) {
    throw std::invalid_argument("monte carlo: inflation must be above -1");
  }

  std::vector<std::vector<Decimal>> paths(static_cast<std::size_t>(spec.runs),
                                          std::vector<Decimal>(static_cast<std::size_t>(length)));
  if (spec.stddev_return.is_zero()) {
    for (auto& path : paths) std::fill(path.begin(), path.end(), spec.mean_return);
    return paths;
  }

  const double m = 1.0 + to_double(spec.mean_return);
  const double sd = to_double(spec.stddev_return);
  const double var_ln = std::log1p((sd * sd) / (m * m));
  const double sigma_ln = std::sqrt(var_ln);
  const double mu_ln = std::log(m) - 0.5 * var_ln;

  std::mt19937_64 rng(spec.seed);
  StandardNormal normal;
  for (int r = 0; r < spec.runs; ++r) {
    auto& path = paths[static_cast<std::size_t>(r)];
    for (int i = 0; i < length; ++i) {
      const double z = normal.next(rng);
      const double ret = std::exp(mu_ln + sigma_ln * z) - 1.0;
      const double clamped = std::clamp(ret, -0.999999999, 100.0);
      const auto nano = static_cast<std::int64_t>(std::llround(clamped * static_cast<double>(kNano)));
      path[static_cast<std::size_t>(i)] =
          from_nano(std::clamp(nano, kMinReturnNano, kMaxReturnNano));
    }
  }
  return paths;
}

std::map<int, YearReturns> parametric_returns(const std::vector<Decimal>& path, const Plan& plan,
                                              const Decimal& fee) {
  require_fee(fee);
  std::map<int, YearReturns> out;
  for (std::size_t i = 0; i < path.size(); ++i) {
    YearReturns r;
    const i128 inv_nano = std::max<i128>(after_fee(to_nano(path[i]), fee), kMinReturnNano);
    r.investment = fee.is_zero() ? path[i] : from_nano(inv_nano);
    r.cash = plan.cash_return;
    const auto price = [&](const Decimal& yield) {
      return from_nano(std::max<i128>(inv_nano - to_nano(yield), kMinReturnNano));
    };
    if (plan.brokerage) r.brokerage_price = price(plan.brokerage->dividend_yield);
    for (const auto& b : plan.brokerage_buckets) {
      r.brokerage_buckets.push_back(b.tax_treatment == BucketTaxTreatment::TaxableEquity ? price(b.dividend_yield)
                                                                                         : b.price_return);
    }
    out.emplace(plan.start_year + static_cast<int>(i), r);
  }
  return out;
}

StressResult run_parametric_monte_carlo(const std::vector<NamedPlan>& plans, const StressSpec& spec,
                                        const std::filesystem::path& rules_dir) {
  validate_stress_plans(plans);
  const Plan& base = plans.front().plan;
  const int length = base.end_year - base.start_year + 1;
  const auto paths = parametric_return_paths(spec, length);
  std::vector<ReturnSequence> sequences;
  sequences.reserve(paths.size());
  for (std::size_t r = 0; r < paths.size(); ++r) {
    sequences.push_back({"#" + std::to_string(r + 1), {}});
  }
  if (spec.historical_inflation) throw std::invalid_argument("monte carlo: historical inflation needs the return history");
  return execute_stress_runs(
      plans, std::move(sequences), spec, rules_dir,
      [&](std::size_t r, const Plan& plan) { return parametric_returns(paths[r], plan, spec.fee); },
      [](std::size_t, const Plan&) { return std::map<int, Decimal>{}; });
}

StressResult run_stress(const std::vector<NamedPlan>& plans, const ReturnHistory& history, const StressSpec& spec,
                        const std::filesystem::path& rules_dir) {
  if (spec.method == StressSpec::Method::Parametric) {
    return run_parametric_monte_carlo(plans, spec, rules_dir);
  }
  validate_stress_plans(plans);
  const Plan& base = plans.front().plan;
  auto sequences = stress_sequences(history, spec, base.end_year - base.start_year + 1);
  // Keep a view into sequences owned by result inside execute_stress_runs:
  // capture a copy of sequences or index from result? Simpler: keep a local
  // copy of sequences before moving, or pass const ref.
  const auto seq_copy = sequences;
  return execute_stress_runs(
      plans, std::move(sequences), spec, rules_dir,
      [&](std::size_t r, const Plan& plan) { return sequence_returns(history, spec, seq_copy[r], plan); },
      [&](std::size_t r, const Plan& plan) { return sequence_inflation(history, seq_copy[r], plan); });
}

Money percentile(std::vector<Money> values, int p) {
  if (values.empty()) throw std::invalid_argument("percentile of no values");
  if (p < 1 || p > 100) throw std::invalid_argument("percentile: p must be 1 to 100");
  std::sort(values.begin(), values.end());
  return percentile_sorted(values, p);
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
    ending.reserve(runs);
    tax.reserve(runs);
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
    s.guardrails = pr.guardrails;
    s.planned_spending_real = pr.planned_spending_real;
    if (s.guardrails) {
      std::vector<Money> lowest, lifetime;
      for (const auto& run : pr.runs) {
        lowest.push_back(run.lowest_spending_real);
        lifetime.push_back(run.total_spending_real);
        if (run.spending_cuts > 0) ++s.runs_with_cuts;
        if (run.spending_raises > 0) ++s.runs_with_raises;
      }
      std::sort(lowest.begin(), lowest.end());
      s.lowest_spending_p10 = percentile_sorted(lowest, 10);
      s.lowest_spending_p50 = percentile_sorted(lowest, 50);
      s.median_spending_real = percentile(std::move(lifetime), 50);
    }
    std::sort(ending.begin(), ending.end());
    s.p10 = percentile_sorted(ending, 10);
    s.p25 = percentile_sorted(ending, 25);
    s.p50 = percentile_sorted(ending, 50);
    s.p75 = percentile_sorted(ending, 75);
    s.p90 = percentile_sorted(ending, 90);
    s.median_tax = percentile(std::move(tax), 50);
    out.push_back(std::move(s));
  }
  return out;
}

}  // namespace retiretier
