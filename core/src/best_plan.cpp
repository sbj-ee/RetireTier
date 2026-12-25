#include "retiretier/best_plan.hpp"

#include <algorithm>
#include <exception>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>
#include <utility>

#include "retiretier/claiming.hpp"
#include "retiretier/real_dollars.hpp"

namespace retiretier {

using nlohmann::json;

namespace {

// Traditional money left at the end, when the plan doesn't say how it will be taxed.
const char* const kAssumedTaxRate = "0.22";

using Ages = std::pair<std::vector<AgeYM>, std::optional<AgeYM>>;  // PlanChoice::claim_ages, survivor_age

Ages ages_of(const PlanChoice& c) { return {c.claim_ages, c.survivor_age}; }

void set_ages(Plan& p, const Ages& ages, std::optional<std::size_t> survivor) {
  for (std::size_t i = 0; i < ages.first.size(); ++i) p.people[i].social_security_claim_age = ages.first[i];
  if (ages.second && survivor) p.people[*survivor].survivor_benefit_age = ages.second;
}

std::optional<std::size_t> survivor_of(const Plan& plan) {
  for (std::size_t i = 0; i < plan.people.size(); ++i) {
    if (plan.people[i].late_spouse) return i;
    if (plan.people[i].death_date && plan.people.size() == 2) return 1 - i;
  }
  return std::nullopt;
}

bool by_pia(const Plan& plan) { return !plan.people.empty() && plan.people[0].social_security_pia.has_value(); }

// The claiming ages still open to a person: whole ages 62 to 70 from the
// plan's first month, the first of them, and the plan's own. Only the plan's
// own when they have claimed already. For someone who dies in the plan, ages
// after the death all come to not claiming: one is enough.
std::vector<AgeYM> open_claim_ages(const Plan& plan, std::size_t i) {
  const PlanPerson& p = plan.people[i];
  const AgeYM own = *p.social_security_claim_age;
  const AgeYM at_start = age_in_month(p.birth, YearMonth{plan.start_year, 1});
  if (own < at_start) return {own};
  std::vector<AgeYM> ages{own};
  const AgeYM first = std::max(at_start, AgeYM{62, 0});
  if (first <= AgeYM{70, 0}) ages.push_back(first);
  for (int y = 62; y <= 70; ++y) {
    if (first < AgeYM{y, 0}) ages.push_back(AgeYM{y, 0});
  }
  std::sort(ages.begin(), ages.end());
  ages.erase(std::unique(ages.begin(), ages.end()), ages.end());
  if (p.death_date) {
    const AgeYM last = age_in_month(p.birth, YearMonth{p.death_date->year, p.death_date->month});
    const auto after = std::find_if(ages.begin(), ages.end(), [&](const AgeYM& a) { return last < a; });
    if (after != ages.end()) ages.erase(after + 1, ages.end());
    if (std::find(ages.begin(), ages.end(), own) == ages.end()) ages.push_back(own);
  }
  return ages;
}

// The strategy with the plan's milestones as these ages make them: "until
// Social Security" ends with the claiming age.
Strategy with_window(Strategy s, const std::vector<ConversionWindow>& windows) {
  if (s.window.name.empty()) return s;
  const auto same = std::find_if(windows.begin(), windows.end(),
                                 [&](const ConversionWindow& w) { return w.name == s.window.name; });
  s.window = same == windows.end() ? ConversionWindow{} : *same;
  return s;
}

std::string key_of(const PlanChoice& c) {
  std::string key = c.strategy.label();
  for (const auto& a : c.claim_ages) key += "|" + a.to_string();
  if (c.survivor_age) key += "|s" + c.survivor_age->to_string();
  return key;
}

class Search {
 public:
  Search(const Plan& plan, const BestPlanSpec& spec, RulesCache& rules)
      : plan_(plan), spec_(spec), rules_(rules), survivor_(survivor_of(plan)), strategies_(spec.strategies) {
    strategies_.window_names.clear();
  }

  // Runs the choices not run yet, in parallel.
  void run(const std::vector<PlanChoice>& choices) {
    std::vector<std::size_t> todo;
    for (const auto& c : choices) {
      if (!seen_.insert(key_of(c)).second) continue;
      todo.push_back(runs_.size());
      runs_.push_back(BestPlanRun{c, {}, {}});
    }
    std::atomic<std::size_t> next{0};
    std::exception_ptr failure;
    std::mutex failure_mutex;
    const auto work = [&] {
      for (std::size_t k = next++; k < todo.size(); k = next++) {
        BestPlanRun& run = runs_[todo[k]];
        try {
          if (spec_.cancel && *spec_.cancel) throw BestPlanCancelled();
          const Plan p = apply_choice(plan_, run.choice);
          try {
            run.measures = measure_run(p, run_plan(p, rules_), spec_.inflation);
          } catch (const std::exception& e) {
            throw std::invalid_argument("best plan: " + key_of(run.choice) + ": " + e.what());
          }
          run.measures.strategy = run.choice.strategy;
          if (spec_.done) ++*spec_.done;
        } catch (...) {
          std::lock_guard lock(failure_mutex);
          if (!failure) failure = std::current_exception();
          next = todo.size();
        }
      }
    };
    unsigned threads = spec_.threads ? spec_.threads : std::max(1u, std::thread::hardware_concurrency());
    threads = static_cast<unsigned>(std::min<std::size_t>(threads, std::max<std::size_t>(todo.size(), 1)));
    std::vector<std::thread> pool;
    for (unsigned t = 1; t < threads; ++t) pool.emplace_back(work);
    work();
    for (auto& t : pool) t.join();
    if (failure) std::rethrow_exception(failure);
  }

  // Best first; among equals, the first tried.
  std::vector<const BestPlanRun*> ranked() const {
    std::vector<const BestPlanRun*> out;
    for (const auto& r : runs_) out.push_back(&r);
    std::stable_sort(out.begin(), out.end(), [](const BestPlanRun* a, const BestPlanRun* b) {
      return ranks_ahead(a->measures, b->measures);
    });
    return out;
  }

  const std::vector<ConversionWindow>& windows(const Ages& ages) {
    const auto it = windows_.find(ages);
    if (it != windows_.end()) return it->second;
    Plan p = plan_;
    set_ages(p, ages, survivor_);
    return windows_.emplace(ages, conversion_windows(p, rules_)).first->second;
  }

  std::vector<PlanChoice> every_strategy(const Ages& ages) {
    Plan p = plan_;
    set_ages(p, ages, survivor_);
    std::vector<PlanChoice> out;
    for (auto& s : strategy_combinations(p, strategies_, rules_)) out.push_back({s, ages.first, ages.second});
    return out;
  }

  std::size_t count() const { return runs_.size(); }

 private:
  const Plan& plan_;
  const BestPlanSpec& spec_;
  RulesCache& rules_;
  const std::optional<std::size_t> survivor_;
  SearchSpec strategies_;
  std::vector<BestPlanRun> runs_;
  std::set<std::string> seen_;
  std::map<Ages, std::vector<ConversionWindow>> windows_;
};

// Every combination of the ages open in the plan; the plan's own first.
std::vector<Ages> open_ages(const Plan& plan, RulesCache& rules) {
  if (!by_pia(plan)) return {Ages{}};
  std::vector<std::vector<AgeYM>> claims{{}};
  Ages own;
  for (std::size_t i = 0; i < plan.people.size(); ++i) {
    own.first.push_back(*plan.people[i].social_security_claim_age);
    std::vector<std::vector<AgeYM>> longer;
    for (const auto& c : claims) {
      for (const auto& a : open_claim_ages(plan, i)) {
        longer.push_back(c);
        longer.back().push_back(a);
      }
    }
    claims = std::move(longer);
  }
  std::vector<std::optional<AgeYM>> survivor{std::nullopt};
  if (const auto timing = survivor_timing(plan, rules)) {
    survivor.assign(timing->ages.begin(), timing->ages.end());
    own.second = timing->plan_age;
  }
  std::vector<Ages> out{own};
  for (const auto& c : claims) {
    for (const auto& s : survivor) {
      if (Ages{c, s} != own) out.push_back({c, s});
    }
  }
  return out;
}

// Ages spread over the choices: the plan's own, and the earliest, latest and
// middle of each person's in every combination.
std::vector<Ages> spread_ages(const std::vector<Ages>& all) {
  const std::size_t people = all.front().first.size();
  std::vector<std::set<AgeYM>> picks(people + 1);
  for (std::size_t i = 0; i <= people; ++i) {
    std::set<AgeYM> ages;
    for (const auto& a : all) {
      if (i < people) {
        ages.insert(a.first[i]);
      } else if (a.second) {
        ages.insert(*a.second);
      }
    }
    if (ages.empty()) continue;
    const std::vector<AgeYM> sorted(ages.begin(), ages.end());
    picks[i] = {sorted.front(), sorted.back()};
    if (i < people) picks[i].insert(sorted[sorted.size() / 2]);
  }
  std::vector<Ages> out;
  for (std::size_t k = 0; k < all.size(); ++k) {
    bool spread = !all[k].second || picks[people].count(*all[k].second) > 0;
    for (std::size_t i = 0; i < people; ++i) spread = spread && picks[i].count(all[k].first[i]) > 0;
    if (k == 0 || spread) out.push_back(all[k]);
  }
  return out;
}

std::vector<ValueAt> value_at_horizons(const Plan& plan, RulesCache& rules, const std::optional<Decimal>& inflation) {
  Plan longer = plan;
  longer.end_year += 5;
  std::vector<ValueAt> out;
  PlanResult r;
  try {
    r = run_plan(longer, rules);
  } catch (const std::exception&) {  // the rules or tables may not reach that far
    longer = plan;
    r = run_plan(plan, rules);
  }
  if (inflation) r = to_start_year_dollars(longer, r, *inflation);
  Money unfunded;
  for (const auto& y : r.years) {
    unfunded += y.unfunded;
    const int from_end = plan.end_year - y.year;
    if (from_end != 10 && from_end != 5 && from_end != 0 && from_end != -5) continue;
    out.push_back({y.year, *after_tax_value(longer, y), unfunded});
  }
  return out;
}

}  // namespace

Plan apply_choice(const Plan& plan, const PlanChoice& choice) {
  Plan p = apply_strategy(plan, choice.strategy);
  set_ages(p, ages_of(choice), survivor_of(plan));
  return p;
}

json choice_patch(const json& doc, const PlanChoice& choice) {
  json from = doc;
  for (const char* key : {"name", "description", "variants"}) from.erase(key);
  json to = from;
  const Strategy& s = choice.strategy;
  json conversions = from.value("conversions", json::object());
  for (const char* key : {"amounts", "fill_rate", "max_irmaa_tier", "max_aca_income_percent"}) conversions.erase(key);
  conversions["strategy"] = s.fill_rate ? "fill_bracket" : "none";
  if (s.fill_rate) {
    conversions["fill_rate"] = s.fill_rate->to_string();
    if (s.max_irmaa_tier) conversions["max_irmaa_tier"] = *s.max_irmaa_tier;
    if (s.max_aca_income_percent) conversions["max_aca_income_percent"] = *s.max_aca_income_percent;
    if (!s.window.name.empty()) {
      conversions["first_year"] = s.window.first_year;
      conversions["last_year"] = s.window.last_year;
    }
  }
  if (from.contains("conversions") || s.fill_rate) to["conversions"] = conversions;
  to.erase("withdrawal_limits");
  if (s.limit_withdrawals) {
    json limits = json::object();
    if (s.max_irmaa_tier) limits["max_irmaa_tier"] = *s.max_irmaa_tier;
    if (s.max_aca_income_percent) limits["max_aca_income_percent"] = *s.max_aca_income_percent;
    to["withdrawal_limits"] = limits;
  }
  const char* order = s.withdrawal_order == WithdrawalOrder::TraditionalFirst ? "traditional_first" : "brokerage_first";
  if (from.value("withdrawal_order", "brokerage_first") != order) to["withdrawal_order"] = order;
  for (std::size_t i = 0; i < choice.claim_ages.size(); ++i) {
    json& p = to.at("people").at(i);
    if (parse_age_ym(p.at("social_security_claim_age").get<std::string>()) != choice.claim_ages[i]) {
      p["social_security_claim_age"] = choice.claim_ages[i].to_string();
    }
  }
  if (const auto who = survivor_of(plan_from_json(from)); who && choice.survivor_age) {
    to["people"][*who]["survivor_benefit_age"] = choice.survivor_age->to_string();
  }
  return merge_patch_between(from, to);
}

BestPlanResult find_best_plan(const Plan& given, const BestPlanSpec& spec, RulesCache& rules) {
  validate_plan(given);
  BestPlanResult out;
  Plan plan = given;
  if (!plan.ending_traditional_tax_rate) {
    out.assumed_tax_rate = Decimal::parse(kAssumedTaxRate);
    plan.ending_traditional_tax_rate = out.assumed_tax_rate;
  }

  const std::vector<Ages> all_ages = open_ages(plan, rules);
  Search search(plan, spec, rules);
  const auto run_all_at = [&](const std::vector<Ages>& ages) {
    std::vector<PlanChoice> choices;
    for (const auto& a : ages) {
      auto more = search.every_strategy(a);
      choices.insert(choices.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
    }
    search.run(choices);
  };
  out.tried_all = search.every_strategy(all_ages.front()).size() * all_ages.size() <= std::max<std::size_t>(spec.try_all, 1);
  if (out.tried_all) {
    run_all_at(all_ages);
  } else {
    run_all_at(spread_ages(all_ages));
    // The leading few of each kind, so one good pairing can't hide another.
    constexpr std::size_t kLeaders = 3;
    for (int round = 0; round < 6; ++round) {
      const std::string before = key_of(search.ranked().front()->choice);
      const std::size_t tried = search.count();
      // Keyed without a window's years, which follow the ages.
      std::map<std::string, Strategy> strategies;
      for (const auto* r : search.ranked()) {
        Strategy s = r->choice.strategy;
        s.window.first_year = s.window.last_year = 0;
        strategies.emplace(s.label(), r->choice.strategy);
        if (strategies.size() == kLeaders) break;
      }
      std::vector<PlanChoice> choices;
      for (const auto& [name, s] : strategies) {
        for (const auto& a : all_ages) choices.push_back({with_window(s, search.windows(a)), a.first, a.second});
      }
      search.run(choices);
      std::vector<Ages> ages;
      for (const auto* r : search.ranked()) {
        const Ages a = ages_of(r->choice);
        if (std::find(ages.begin(), ages.end(), a) == ages.end()) ages.push_back(a);
        if (ages.size() == kLeaders) break;
      }
      run_all_at(ages);
      if (search.count() == tried || key_of(search.ranked().front()->choice) == before) break;
    }
  }
  out.tried = search.count();

  const auto ranked = search.ranked();
  out.best = *ranked.front();
  // The best with other ages, and the best with another strategy that does
  // something different.
  const auto alternative = [&](const std::function<bool(const BestPlanRun&)>& other) {
    const auto it = std::find_if(ranked.begin(), ranked.end(), [&](const BestPlanRun* r) {
      return other(*r) && !same_results(r->measures, out.best.measures);
    });
    if (it != ranked.end()) out.alternatives.push_back(**it);
  };
  alternative([&](const BestPlanRun& r) { return ages_of(r.choice) != ages_of(out.best.choice); });
  alternative([&](const BestPlanRun& r) {
    return ages_of(r.choice) == ages_of(out.best.choice) && r.choice.strategy.label() != out.best.choice.strategy.label();
  });
  std::stable_sort(out.alternatives.begin(), out.alternatives.end(),
                   [](const BestPlanRun& a, const BestPlanRun& b) { return ranks_ahead(a.measures, b.measures); });

  out.as_written.measures = measure_run(plan, run_plan(plan, rules), spec.inflation);
  out.as_written.choice.claim_ages = all_ages.front().first;
  out.as_written.choice.survivor_age = all_ages.front().second;
  out.as_written.horizons = value_at_horizons(plan, rules, spec.inflation);
  out.improves = ranks_ahead(out.best.measures, out.as_written.measures);
  out.best_plan = apply_choice(plan, out.best.choice);
  out.best_result = run_plan(out.best_plan, rules);
  out.best.horizons = value_at_horizons(out.best_plan, rules, spec.inflation);
  for (auto& a : out.alternatives) a.horizons = value_at_horizons(apply_choice(plan, a.choice), rules, spec.inflation);

  // Each part put back to the plan's own.
  const auto part = [&](BestPlanResult::Part::What what, const Plan& without) {
    const SearchRun m = measure_run(without, run_plan(without, rules), spec.inflation);
    if (same_results(m, out.best.measures)) return;
    out.parts.push_back({what, out.best.measures.value - m.value, m.unfunded});
  };
  if (ages_of(out.best.choice) != all_ages.front()) {
    Plan p = out.best_plan;
    set_ages(p, all_ages.front(), survivor_of(plan));
    part(BestPlanResult::Part::What::SocialSecurity, p);
  }
  Plan p = out.best_plan;
  p.conversions = plan.conversions;
  part(BestPlanResult::Part::What::Conversions, p);
  p = out.best_plan;
  p.withdrawal_limits = plan.withdrawal_limits;
  p.withdrawal_order = plan.withdrawal_order;
  part(BestPlanResult::Part::What::Withdrawals, p);
  std::stable_sort(out.parts.begin(), out.parts.end(), [](const auto& a, const auto& b) {
    if (a.unfunded != b.unfunded) return a.unfunded > b.unfunded;
    return a.worth > b.worth;
  });
  return out;
}

}  // namespace retiretier
