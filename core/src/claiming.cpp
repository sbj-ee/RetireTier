#include "retiretier/claiming.hpp"

#include "retiretier/real_dollars.hpp"

#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace retiretier {

std::vector<AgeYM> whole_claiming_ages() {
  std::vector<AgeYM> out;
  for (int y = 62; y <= 70; ++y) out.push_back(AgeYM{y, 0});
  return out;
}

ClaimingResult compare_claiming(const Plan& plan, const ClaimingSpec& spec, RulesCache& rules) {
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
  const Rules start_rules = Rules::untraced(rules.get("us-federal", plan.start_year, plan.rules_growth));
  for (const auto& p : plan.people) result.full_retirement_ages.push_back(full_retirement_age(start_rules, p.birth));

  // Every combination, first person's ages outermost.
  std::vector<std::vector<AgeYM>> combos{{}};
  for (const auto& choices : spec.ages) {
    std::vector<std::vector<AgeYM>> next;
    for (const auto& c : combos) {
      for (const auto& a : choices) {
        auto d = c;
        d.push_back(a);
        next.push_back(d);
      }
    }
    combos = std::move(next);
  }
  result.runs.resize(combos.size());

  std::atomic<std::size_t> next{0};
  std::exception_ptr failure;
  std::mutex failure_mutex;
  const auto work = [&] {
    for (std::size_t k = next++; k < combos.size(); k = next++) {
      try {
        Plan p = plan;
        for (std::size_t i = 0; i < p.people.size(); ++i) p.people[i].social_security_claim_age = combos[k][i];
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
  return result;
}

}  // namespace retiretier
