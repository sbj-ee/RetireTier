#include "retiretier/strategy_search.hpp"

#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <thread>

#include "retiretier/medicare.hpp"
#include "retiretier/real_dollars.hpp"
#include "retiretier/rmd.hpp"
#include "retiretier/ss_benefits.hpp"

namespace retiretier {

namespace {

std::string percent_text(const Decimal& rate) {
  // 0.12 -> "12", 0.375 -> "37.5"
  // Move the decimal point two places right in the exact text.
  std::string s = rate.to_string();
  const bool negative = !s.empty() && s[0] == '-';
  if (negative) s.erase(0, 1);
  auto dot = s.find('.');
  if (dot == std::string::npos) {
    s += ".";
    dot = s.size() - 1;
  }
  s.erase(dot, 1);
  while (s.size() < dot + 2) s += '0';
  s.insert(dot + 2, ".");
  while (s.size() > 1 && s[0] == '0' && s[1] != '.') s.erase(0, 1);
  while (s.back() == '0') s.pop_back();
  if (s.back() == '.') s.pop_back();
  return negative ? "-" + s : s;
}

bool has_marketplace(const Plan& plan) {
  return std::any_of(plan.people.begin(), plan.people.end(),
                     [](const PlanPerson& p) { return p.marketplace_benchmark_premium.has_value(); });
}

}  // namespace

SearchRun measure_run(const Plan& p, const PlanResult& nominal, const std::optional<Decimal>& inflation) {
  const PlanResult r = inflation ? to_start_year_dollars(p, nominal, *inflation) : nominal;
  SearchRun run;
  run.tax = r.total;
  run.unfunded = r.total_unfunded;
  run.ending_traditional = r.ending_traditional;
  run.ending_roth = r.ending_roth;
  run.value = r.ending_after_tax ? *r.ending_after_tax
                                 : r.ending_traditional + r.ending_roth + r.ending_cash + r.ending_brokerage;
  for (const auto& y : r.years) {
    if (y.roth_for_limit > Money{}) ++run.roth_years;
  }
  return run;
}

bool same_results(const SearchRun& a, const SearchRun& b) {
  return a.value == b.value && a.tax == b.tax && a.unfunded == b.unfunded &&
         a.ending_traditional == b.ending_traditional && a.ending_roth == b.ending_roth && a.roth_years == b.roth_years;
}

std::string ConversionWindow::label() const {
  if (name.empty()) return "";
  const std::string years = std::to_string(first_year) + "-" + std::to_string(last_year);
  if (name == years) return "in " + years;
  return name + " (" + (first_year == last_year ? std::to_string(first_year) : years) + ")";
}

std::vector<ConversionWindow> conversion_windows(const Plan& plan, RulesCache& rules,
                                                 const std::vector<std::string>& names) {
  const Rules fed = Rules::untraced(rules.get("us-federal", plan.start_year, plan.rules_growth));
  const int start = plan.start_year;
  const int end = plan.end_year;
  // The earliest year each milestone is reached by anyone (unset: never in the plan).
  std::optional<int> ss, medicare, rmd, after_marketplace;
  const auto earliest = [](std::optional<int>& m, int y) { m = m ? std::min(*m, y) : y; };
  for (const auto& p : plan.people) {
    if (p.social_security_pia && p.social_security_claim_age) {
      earliest(ss, retirement_entitlement_month(fed, p.birth, *p.social_security_claim_age).year);
    } else if (p.social_security_start_year) {
      earliest(ss, *p.social_security_start_year);
    }
    const YearMonth m = medicare_start(fed, p.birth);
    earliest(medicare, m.year);
    std::optional<ApplicableAge> age = rmd_applicable_age(fed, p.birth);
    if (!age) age = p.rmd_applicable_age;
    if (age) earliest(rmd, first_rmd_year(p.birth, *age));
    if (p.marketplace_benchmark_premium) {
      // Coverage runs to the month before Medicare: the first year without it.
      const int clear = m.month == 1 ? m.year : m.year + 1;
      after_marketplace = after_marketplace ? std::max(*after_marketplace, clear) : clear;
    }
  }
  const int own_first = plan.conversions.first_year.value_or(start);
  const int own_last = plan.conversions.last_year.value_or(end);

  std::vector<ConversionWindow> out;
  const auto add = [&](const std::string& name, int first, int last, bool asked) {
    first = std::max(first, start);
    last = std::min(last, end);
    if (first > last) {
      if (asked) throw std::invalid_argument("search: the conversion window \"" + name + "\" leaves no plan years");
      return;
    }
    const bool own = name.empty();
    for (const auto& w : out) {
      const int wf = w.name.empty() ? own_first : w.first_year;
      const int wl = w.name.empty() ? own_last : w.last_year;
      if (wf == first && wl == last) return;  // the same years as one already tried
    }
    if (!own && !asked && first == start && last == end) return;  // the whole plan, as the plan's own may be
    out.push_back(ConversionWindow{name, own ? own_first : first, own ? own_last : last});
  };
  const auto milestone = [&](const std::string& key, bool asked) {
    const auto need = [&](const std::optional<int>& m, const char* what) {
      if (!m && asked) throw std::invalid_argument(std::string("search: no ") + what + " in the plan for the window \"" + key + "\"");
      return m.has_value();
    };
    if (key == "plan") {
      add("", own_first, own_last, asked);
    } else if (key == "ss") {
      if (need(ss, "Social Security start")) add("until Social Security", start, *ss - 1, asked);
    } else if (key == "medicare") {
      if (need(medicare, "Medicare start")) add("before Medicare", start, *medicare - 1, asked);
    } else if (key == "rmd") {
      if (need(rmd, "RMD start")) add("until RMDs", start, *rmd - 1, asked);
    } else if (key == "after-marketplace") {
      if (need(after_marketplace, "Marketplace coverage")) add("after Marketplace", *after_marketplace, end, asked);
    } else {
      // YYYY-YYYY
      const auto dash = key.find('-');
      std::size_t a = 0, b = 0;
      int first = 0, last = 0;
      try {
        if (dash == std::string::npos) throw std::invalid_argument("");
        first = std::stoi(key.substr(0, dash), &a);
        last = std::stoi(key.substr(dash + 1), &b);
      } catch (const std::exception&) {
        a = 0;
      }
      if (a != dash || b != key.size() - dash - 1 || a == 0) {
        throw std::invalid_argument("search: conversion windows are plan, ss, medicare, rmd, after-marketplace or YYYY-YYYY, not \"" + key + "\"");
      }
      add(key, first, last, true);
    }
  };
  if (names.empty()) {
    for (const char* k : {"plan", "ss", "medicare", "rmd", "after-marketplace"}) milestone(k, false);
  } else {
    for (const auto& n : names) milestone(n, true);
  }
  return out;
}

std::string Strategy::label() const {
  std::string s = fill_rate ? "fill " + percent_text(*fill_rate) + "%" : "no conversions";
  if (fill_rate && !window.name.empty()) s += " " + window.label();
  if (max_irmaa_tier) s += ", IRMAA tier " + std::to_string(*max_irmaa_tier);
  if (max_aca_income_percent) s += ", ACA " + std::to_string(*max_aca_income_percent) + "%";
  if (limit_withdrawals) s += ", withdrawals limited";
  if (withdrawal_order == WithdrawalOrder::TraditionalFirst) s += ", traditional first";
  return s;
}

Plan apply_strategy(const Plan& plan, const Strategy& s) {
  Plan p = plan;
  auto& c = p.conversions;
  c.fixed_by_year.clear();
  c.max_irmaa_tier = std::nullopt;
  c.max_aca_income_percent = std::nullopt;
  if (s.fill_rate) {
    c.kind = ConversionStrategy::Kind::FillBracket;
    c.fill_rate = *s.fill_rate;
    if (!s.window.name.empty()) {
      c.first_year = s.window.first_year;
      c.last_year = s.window.last_year;
    }
    c.max_irmaa_tier = s.max_irmaa_tier;
    c.max_aca_income_percent = s.max_aca_income_percent;
  } else {
    c.kind = ConversionStrategy::Kind::None;
    c.fill_rate = Decimal{};
  }
  p.withdrawal_limits = WithdrawalLimits{};
  if (s.limit_withdrawals) {
    p.withdrawal_limits.max_irmaa_tier = s.max_irmaa_tier;
    p.withdrawal_limits.max_aca_income_percent = s.max_aca_income_percent;
  }
  p.withdrawal_order = s.withdrawal_order;
  return p;
}

bool ranks_ahead(const SearchRun& a, const SearchRun& b) {
  const bool fa = a.unfunded == Money{};
  const bool fb = b.unfunded == Money{};
  if (fa != fb) return fa;
  if (!fa && a.unfunded != b.unfunded) return a.unfunded < b.unfunded;
  if (a.value != b.value) return a.value > b.value;
  return a.tax < b.tax;
}

std::vector<Strategy> strategy_combinations(const Plan& plan, const SearchSpec& spec, RulesCache& rules) {
  const bool spending = plan.spending.has_value();
  auto fills = spec.fill_rates;
  if (fills.empty()) {
    fills = {std::nullopt, Decimal::parse("0.10"), Decimal::parse("0.12"), Decimal::parse("0.22"),
             Decimal::parse("0.24")};
  }
  auto tiers = spec.irmaa_tiers;
  if (tiers.empty()) tiers = {std::nullopt, 0, 1};
  auto acas = spec.aca_percents;
  if (acas.empty()) {
    acas = {std::nullopt};
    if (has_marketplace(plan)) acas.push_back(400);
  }
  auto limits = spec.limit_withdrawals;
  if (limits.empty()) limits = spending ? std::vector<bool>{false, true} : std::vector<bool>{false};
  auto orders = spec.withdrawal_orders;
  if (orders.empty()) {
    orders = {plan.withdrawal_order};
    if (plan.has_brokerage()) {
      orders = {WithdrawalOrder::BrokerageFirst, WithdrawalOrder::TraditionalFirst};
    }
  }
  const auto windows = conversion_windows(plan, rules, spec.window_names);
  if (std::any_of(limits.begin(), limits.end(), [](bool b) { return b; }) && !spending) {
    throw std::invalid_argument("search: limiting withdrawals needs spending");
  }

  std::vector<Strategy> combos;
  for (const auto& f : fills) {
    // Without conversions the window does not matter: one.
    const std::size_t nw = f ? windows.size() : 1;
    for (std::size_t w = 0; w < nw; ++w) {
      for (const auto& t : tiers) {
        for (const auto& a : acas) {
          for (bool l : limits) {
            for (auto o : orders) {
              const bool capped = t || a;
              // Caps with nothing to cap, and limits with no caps, repeat another combination.
              if (capped && !f && !l) continue;
              if (l && !capped) continue;
              combos.push_back(Strategy{f, f ? windows[w] : ConversionWindow{}, t, a, l, o});
            }
          }
        }
      }
    }
  }
  if (combos.empty()) throw std::invalid_argument("search: no combinations to try");
  return combos;
}

SearchResult search_strategies(const Plan& plan, const SearchSpec& spec, RulesCache& rules) {
  validate_plan(plan);
  const std::vector<Strategy> combos = strategy_combinations(plan, spec, rules);

  SearchResult result;
  result.after_tax = plan.ending_traditional_tax_rate.has_value();
  result.runs.resize(combos.size());
  std::atomic<std::size_t> next{0};
  std::exception_ptr failure;
  std::mutex failure_mutex;
  const auto work = [&] {
    for (std::size_t k = next++; k < combos.size(); k = next++) {
      try {
        const Plan p = apply_strategy(plan, combos[k]);
        PlanResult r;
        try {
          r = run_plan(p, rules);
        } catch (const std::exception& e) {
          throw std::invalid_argument("search: " + combos[k].label() + ": " + e.what());
        }
        result.runs[k] = measure_run(p, r, spec.inflation);
        result.runs[k].strategy = combos[k];
      } catch (...) {
        std::lock_guard lock(failure_mutex);
        if (!failure) failure = std::current_exception();
        next = combos.size();
      }
    }
  };
  unsigned threads = spec.threads ? spec.threads : std::max(1u, std::thread::hardware_concurrency());
  threads = static_cast<unsigned>(std::min<std::size_t>(threads, combos.size()));
  std::vector<std::thread> pool;
  for (unsigned t = 1; t < threads; ++t) pool.emplace_back(work);
  work();
  for (auto& t : pool) t.join();
  if (failure) std::rethrow_exception(failure);

  result.combinations = combos.size();
  std::stable_sort(result.runs.begin(), result.runs.end(), ranks_ahead);
  // Merge runs with the same results. Equal results sort next to each
  // other unless only the endings differ, so compare with every kept run.
  std::vector<SearchRun> merged;
  for (auto& run : result.runs) {
    auto same = std::find_if(merged.begin(), merged.end(), [&](const SearchRun& m) { return same_results(m, run); });
    if (same == merged.end()) {
      merged.push_back(std::move(run));
    } else {
      same->alike.push_back(run.strategy);
    }
  }
  result.runs = std::move(merged);
  result.as_written = measure_run(plan, run_plan(plan, rules), spec.inflation);
  result.as_written_rank = 1;
  for (const auto& r : result.runs) {
    if (ranks_ahead(r, result.as_written)) ++result.as_written_rank;
  }
  return result;
}

}  // namespace retiretier
