#include "retiretier/claiming.hpp"

#include "retiretier/real_dollars.hpp"

#include <algorithm>
#include <atomic>
#include <exception>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace retiretier {

std::vector<AgeYM> whole_claiming_ages() {
  std::vector<AgeYM> out;
  for (int y = 62; y <= 70; ++y) out.push_back(AgeYM{y, 0});
  return out;
}

namespace {

// The plan is fit to compare, and the horizons are inside it.
ClaimingResult start_comparison(const Plan& plan, const ClaimingSpec& spec) {
  validate_plan(plan);
  if (plan.people.empty() || !plan.people[0].social_security_pia) {
    throw std::invalid_argument("claiming: the plan needs social_security_pia and social_security_claim_age");
  }
  if (spec.ages.size() != plan.people.size()) throw std::invalid_argument("claiming: ages for each person");
  for (const auto& a : spec.ages) {
    if (a.empty()) throw std::invalid_argument("claiming: at least one age per person");
  }
  ClaimingResult result;
  result.horizons = spec.horizons.empty() ? std::vector<int>{plan.end_year} : spec.horizons;
  for (int h : result.horizons) {
    if (h < plan.start_year || h > plan.end_year) {
      throw std::invalid_argument("claiming: horizon " + std::to_string(h) + " outside " +
                                  std::to_string(plan.start_year) + "-" + std::to_string(plan.end_year));
    }
  }
  result.after_tax = plan.ending_traditional_tax_rate.has_value();
  return result;
}

// Runs the plan for every combination of `choices` (the first outermost),
// each set in a copy of the plan by `set_ages`.
void run_combinations(const Plan& plan, const ClaimingSpec& spec, RulesCache& rules,
                      const std::vector<std::vector<AgeYM>>& all_choices,
                      const std::function<void(Plan&, const std::vector<AgeYM>&)>& set_ages, ClaimingResult& result) {
  std::vector<std::vector<AgeYM>> combos{{}};
  for (const auto& choices : all_choices) {
    std::vector<std::vector<AgeYM>> longer;
    for (const auto& c : combos) {
      for (const auto& a : choices) {
        auto d = c;
        d.push_back(a);
        longer.push_back(d);
      }
    }
    combos = std::move(longer);
  }
  result.runs.resize(combos.size());

  std::atomic<std::size_t> next{0};
  std::exception_ptr failure;
  std::mutex failure_mutex;
  const auto work = [&] {
    for (std::size_t k = next++; k < combos.size(); k = next++) {
      try {
        Plan p = plan;
        set_ages(p, combos[k]);
        const PlanResult r = spec.inflation ? to_start_year_dollars(p, run_plan(p, rules), *spec.inflation)
                                            : run_plan(p, rules);
        ClaimingRun run;
        run.ages = combos[k];
        for (int horizon : result.horizons) {
          Money ss, tax, unfunded;
          for (const auto& y : r.years) {
            if (y.year > horizon) break;
            for (const auto& py : y.people) ss += py.social_security;
            tax += y.total_tax;
            unfunded += y.unfunded;
            if (y.year != horizon) continue;
            Money value;
            if (auto v = after_tax_value(p, y)) {
              value = *v;
            } else {
              for (const auto& py : y.people) value += py.traditional_end + py.roth_end;
              value += y.cash_end + y.brokerage_end;
            }
            run.value.push_back(value);
          }
          run.social_security.push_back(ss);
          run.tax.push_back(tax);
          run.unfunded.push_back(unfunded);
        }
        result.runs[k] = std::move(run);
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
}


}  // namespace

ClaimingResult compare_claiming(const Plan& plan, const ClaimingSpec& spec, RulesCache& rules) {
  ClaimingResult result = start_comparison(plan, spec);
  const Rules start_rules = Rules::untraced(rules.get("us-federal", plan.start_year, plan.rules_growth));
  for (const auto& p : plan.people) result.full_retirement_ages.push_back(full_retirement_age(start_rules, p.birth));
  run_combinations(plan, spec, rules, spec.ages,
                   [](Plan& p, const std::vector<AgeYM>& ages) {
                     for (std::size_t i = 0; i < p.people.size(); ++i) p.people[i].social_security_claim_age = ages[i];
                   },
                   result);
  return result;
}

AgeYM age_in_month(const Date& birth, YearMonth month) {
  const int months = months_between(month_reaching(birth, AgeYM{0, 0}), month);
  return AgeYM{months / 12, months % 12};
}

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

std::optional<SurvivorTiming> survivor_timing(const Plan& plan, RulesCache& rules) {
  SurvivorTiming out;
  std::optional<Date> death;
  for (std::size_t i = 0; i < plan.people.size(); ++i) {
    if (plan.people[i].late_spouse) {
      death = plan.people[i].late_spouse->death;
      out.person = i;
    } else if (plan.people[i].death_date) {
      death = plan.people[i].death_date;
      out.person = 1 - i;  // only in a joint plan
    }
  }
  if (!death) return std::nullopt;
  const PlanPerson& survivor = plan.people[out.person];
  const Rules fed = Rules::untraced(rules.get("us-federal", plan.start_year, plan.rules_growth));
  const AgeYM fra = survivor_full_retirement_age(fed, survivor.birth);
  out.earliest = age_in_month(survivor.birth,
                              earliest_survivor_month(fed, survivor.birth, YearMonth{death->year, death->month}));
  out.plan_age = std::max(out.earliest, survivor.survivor_benefit_age.value_or(out.earliest));
  out.ages = {out.plan_age};
  const AgeYM at_start = age_in_month(survivor.birth, YearMonth{plan.start_year, 1});
  const AgeYM first = std::max(out.earliest, at_start);
  // Not when they already receive it, or waiting has nothing left to add.
  if (!(out.plan_age < at_start) && first < fra) {
    out.ages.push_back(first);
    out.ages.push_back(fra);
    for (int y = first.years + 1; AgeYM{y, 0} < fra; ++y) out.ages.push_back(AgeYM{y, 0});
  }
  std::sort(out.ages.begin(), out.ages.end());
  out.ages.erase(std::unique(out.ages.begin(), out.ages.end()), out.ages.end());
  return out;
}

std::optional<SurvivorAges> compare_survivor_ages(const Plan& plan, const ClaimingSpec& spec, RulesCache& rules) {
  SurvivorAges out;
  out.result = start_comparison(plan, spec);
  const auto timing = survivor_timing(plan, rules);
  if (!timing) return std::nullopt;
  out.person = timing->person;
  out.plan_age = timing->plan_age;
  const Date& birth = plan.people[out.person].birth;
  const Rules start_rules = Rules::untraced(rules.get("us-federal", plan.start_year, plan.rules_growth));
  out.result.full_retirement_ages = {full_retirement_age(start_rules, birth),
                                     survivor_full_retirement_age(start_rules, birth)};
  if (spec.survivor_ages.empty()) {
    if (timing->ages.size() < 2) return std::nullopt;
    out.survivor_ages = timing->ages;
  } else {
    for (const AgeYM& a : spec.survivor_ages) {
      if (a < AgeYM{60, 0}) throw std::invalid_argument("claiming: survivor benefits start at 60 or later");
      out.survivor_ages.push_back(std::max(a, timing->earliest));
    }
    std::sort(out.survivor_ages.begin(), out.survivor_ages.end());
    out.survivor_ages.erase(std::unique(out.survivor_ages.begin(), out.survivor_ages.end()), out.survivor_ages.end());
  }

  out.own_ages = spec.ages[out.person];
  run_combinations(plan, spec, rules, {out.own_ages, out.survivor_ages},
                   [i = out.person](Plan& p, const std::vector<AgeYM>& a) {
                     p.people[i].social_security_claim_age = a[0];
                     p.people[i].survivor_benefit_age = a[1];
                   },
                   out.result);
  return out;
}

}  // namespace retiretier
