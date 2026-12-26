#include "retiretier/plan_comparison.hpp"

#include <algorithm>
#include <functional>
#include <stdexcept>

#include "retiretier/best_plan_report.hpp"
#include "retiretier/real_dollars.hpp"
#include "retiretier/state_tax.hpp"

namespace retiretier {

namespace {

// 0.12 -> "12%", 0.045 -> "4.5%".
std::string rate_text(const Decimal& rate) {
  std::string s = multiply(Money::dollars(100), rate).to_string();
  while (s.back() == '0') s.pop_back();
  if (s.back() == '.') s.pop_back();
  return s + "%";
}

std::string age_text(const AgeYM& a) {
  std::string s = std::to_string(a.years);
  if (a.months != 0) s += " and " + std::to_string(a.months) + (a.months == 1 ? " month" : " months");
  return s;
}

std::string joined(const std::vector<std::string>& parts) {
  std::string out;
  for (const auto& p : parts) out += (out.empty() ? "" : ", ") + p;
  return out;
}

// One part per person, with the name when there are two.
std::string per_person(const Plan& plan, const std::function<std::string(const PlanPerson&)>& text) {
  std::vector<std::string> parts;
  for (const auto& p : plan.people) {
    if (const std::string t = text(p); !t.empty()) parts.push_back(plan.people.size() > 1 ? p.name + " " + t : t);
  }
  return parts.empty() ? "none" : joined(parts);
}

std::string conversions_text(const Plan& plan) {
  const ConversionStrategy& c = plan.conversions;
  std::string out;
  if (c.kind == ConversionStrategy::Kind::Fixed && !c.fixed_by_year.empty()) {
    out = "amounts set by year";
  } else if (c.kind == ConversionStrategy::Kind::FillBracket) {
    out = "up to the " + rate_text(c.fill_rate) + " bracket";
    if (c.max_irmaa_tier) {
      out += *c.max_irmaa_tier == 0 ? ", staying out of IRMAA" : ", within IRMAA tier " + std::to_string(*c.max_irmaa_tier);
    }
    if (c.max_aca_income_percent) out += ", keeping income under " + std::to_string(*c.max_aca_income_percent) + "% of the poverty line";
  } else {
    return "none";
  }
  if (c.first_year || c.last_year) {
    out += ", " + std::to_string(c.first_year.value_or(plan.start_year)) + " to " + std::to_string(c.last_year.value_or(plan.end_year));
  }
  return out;
}

std::string withdrawals_text(const Plan& plan) {
  std::string out = plan.withdrawal_order == WithdrawalOrder::TraditionalFirst ? "traditional accounts first" : "brokerage account first";
  const WithdrawalLimits& w = plan.withdrawal_limits;
  if (w.any()) out += ", within limits";
  return out;
}

std::string spending_text(const Plan& plan) {
  if (!plan.spending) return "not set";
  std::string out = dollar_text(*plan.spending) + " in " + std::to_string(plan.start_year);
  if (!plan.spending_growth.is_zero()) out += ", growing " + rate_text(plan.spending_growth);
  if (plan.spending_guardrails) out += ", with guardrails";
  return out;
}

// Covers more of the spending, or as much and leaves more.
bool is_ahead(const PlanComparison& c, std::size_t a, std::size_t b) {
  return c.unfunded[a] != c.unfunded[b] ? c.unfunded[a] < c.unfunded[b] : c.left[a] > c.left[b];
}

template <typename Get>
bool all_same(const std::vector<ComparedPlan>& plans, Get get) {
  return std::all_of(plans.begin(), plans.end(), [&](const ComparedPlan& p) { return get(p) == get(plans.front()); });
}

}  // namespace

PlanComparison compare_plans(const std::vector<ComparedPlan>& plans) {
  if (plans.size() < 2) throw std::invalid_argument("comparing needs two or more plans");
  PlanComparison out;
  out.first_year = plans.front().plan.start_year;
  out.last_year = plans.front().plan.end_year;
  for (const auto& p : plans) {
    out.first_year = std::max(out.first_year, p.plan.start_year);
    out.last_year = std::min(out.last_year, p.plan.end_year);
  }
  if (out.first_year > out.last_year) throw std::invalid_argument("these plans have no year in common");
  const auto with_inflation = std::count_if(plans.begin(), plans.end(), [](const ComparedPlan& p) { return !plan_inflation(p.plan).is_zero(); });
  out.real = with_inflation == static_cast<std::ptrdiff_t>(plans.size());
  out.after_tax = std::all_of(plans.begin(), plans.end(), [](const ComparedPlan& p) { return p.plan.ending_traditional_tax_rate.has_value(); });

  std::vector<Money> start, tax, spending, social_security, conversions;
  for (const auto& p : plans) {
    const PlanResult r = out.real ? to_base_year_dollars(p.plan, p.result, plan_inflation(p.plan), out.first_year) : p.result;
    Money s0, left, unfunded, t, sp, ss, conv;
    for (const auto& y : r.years) {
      if (y.year < out.first_year || y.year > out.last_year) continue;
      unfunded += y.unfunded;
      t += y.total_tax;
      sp += y.spending;
      for (const auto& py : y.people) {
        ss += py.social_security;
        conv += py.conversion;
        if (y.year == out.first_year) s0 += py.traditional_start + py.roth_start;
      }
      if (y.year == out.first_year) s0 += y.cash_start + y.brokerage_start;
      if (y.year != out.last_year) continue;
      if (out.after_tax) {
        left = *after_tax_value(p.plan, y);
      } else {
        for (const auto& py : y.people) left += py.traditional_end + py.roth_end;
        left += y.cash_end + y.brokerage_end;
      }
    }
    start.push_back(s0);
    out.left.push_back(left);
    out.unfunded.push_back(unfunded);
    tax.push_back(t);
    spending.push_back(sp);
    social_security.push_back(ss);
    conversions.push_back(conv);
  }

  const auto row = [&](std::vector<ComparisonRow>& rows, std::string label, std::vector<std::string> cells) {
    ComparisonRow r{std::move(label), std::move(cells), {}, false};
    r.differs = std::any_of(r.cells.begin(), r.cells.end(), [&](const std::string& c) { return c != r.cells.front(); });
    rows.push_back(std::move(r));
  };
  const auto money_row = [&](std::string label, const std::vector<Money>& amounts) {
    std::vector<std::string> cells;
    for (Money m : amounts) cells.push_back(dollar_text(m));
    row(out.results, std::move(label), std::move(cells));
    out.results.back().amounts = amounts;
  };
  const std::string first = std::to_string(out.first_year), last = std::to_string(out.last_year);
  money_row("Left at the end of " + last + (out.after_tax ? ", after tax" : ""), out.left);
  money_row("Spending not covered", out.unfunded);
  money_row("Spending", spending);
  money_row("Tax and IRMAA", tax);
  money_row("Social Security received", social_security);
  money_row("Converted to Roth", conversions);
  money_row("Savings at the start of " + first, start);

  const auto input = [&](std::string label, const std::function<std::string(const Plan&)>& text) {
    std::vector<std::string> cells;
    for (const auto& p : plans) cells.push_back(text(p.plan));
    row(out.inputs, std::move(label), std::move(cells));
  };
  input("People", [](const Plan& p) {
    std::vector<std::string> parts;
    for (const auto& q : p.people) parts.push_back(q.name + " (born " + std::to_string(q.birth.year) + ")");
    return joined(parts);
  });
  input("Years", [](const Plan& p) { return std::to_string(p.start_year) + " to " + std::to_string(p.end_year); });
  input("Spending a year", spending_text);
  input("Social Security from", [](const Plan& p) {
    return per_person(p, [](const PlanPerson& q) {
      if (q.social_security_claim_age) return "at " + age_text(*q.social_security_claim_age);
      return q.social_security_start_year ? "in " + std::to_string(*q.social_security_start_year) : std::string();
    });
  });
  input("Survivor benefit from", [](const Plan& p) {
    return per_person(p, [](const PlanPerson& q) {
      return q.survivor_benefit_age ? "at " + age_text(*q.survivor_benefit_age) : std::string();
    });
  });
  input("Roth conversions", conversions_text);
  input("Spending paid from", withdrawals_text);
  input("Return on retirement accounts", [](const Plan& p) { return rate_text(p.investment_return); });
  input("Inflation", [](const Plan& p) { return rate_text(plan_inflation(p)); });
  input("Tax rate on what is left", [](const Plan& p) {
    return p.ending_traditional_tax_rate ? rate_text(*p.ending_traditional_tax_rate) : std::string("not set");
  });
  input("State tax", [](const Plan& p) { return p.state ? std::string(state_display_name(*p.state)) : std::string("none"); });
  input("A death in the plan", [](const Plan& p) {
    return per_person(p, [](const PlanPerson& q) { return q.death_date ? "in " + std::to_string(q.death_date->year) : std::string(); });
  });

  // Not like for like.
  // Growing and taking out inflation rounds each year: a dollar a year is the same.
  const auto [least, most] = std::minmax_element(spending.begin(), spending.end());
  const bool same_spending = *most - *least <= Money::dollars(out.last_year - out.first_year + 1);
  if (!all_same(plans, [](const ComparedPlan& p) { return p.plan.start_year; }) ||
      !all_same(plans, [](const ComparedPlan& p) { return p.plan.end_year; })) {
    out.cautions.push_back("The plans cover different years. The results are for " +
                           (first == last ? first : first + " to " + last) + ", the years they share.");
  }
  if (!same_spending) out.cautions.push_back("The plans spend different amounts, so more left can simply mean less spent.");
  if (std::any_of(start.begin(), start.end(), [&](Money m) { return m != start.front(); })) {
    out.cautions.push_back("The plans start " + first + " with different savings.");
  }
  if (!all_same(plans, [](const ComparedPlan& p) { return p.plan.investment_return; }) ||
      !all_same(plans, [](const ComparedPlan& p) { return plan_inflation(p.plan); })) {
    out.cautions.push_back("The plans assume different returns or inflation, so part of the difference is the assumption, not the choice.");
  }
  if (!out.real && with_inflation > 0) {
    out.cautions.push_back("Not every plan sets inflation, so amounts are in dollars of each year.");
  }
  const auto with_rate = std::count_if(plans.begin(), plans.end(), [](const ComparedPlan& p) { return p.plan.ending_traditional_tax_rate.has_value(); });
  if (!out.after_tax) {
    out.cautions.push_back(std::string(with_rate > 0 ? "Not every plan sets" : "The plans don't set") +
                           " a tax rate on what is left, so traditional money counts in full, before the tax it will owe.");
  } else if (!all_same(plans, [](const ComparedPlan& p) { return *p.plan.ending_traditional_tax_rate; })) {
    out.cautions.push_back("The plans use different tax rates on what is left.");
  }

  if (same_spending) {
    const auto ahead = [&](std::size_t a, std::size_t b) { return is_ahead(out, a, b); };
    std::size_t top = 0;
    for (std::size_t i = 1; i < plans.size(); ++i) {
      if (ahead(i, top)) top = i;
    }
    bool alone = true;
    for (std::size_t i = 0; i < plans.size(); ++i) alone = alone && (i == top || ahead(top, i));
    if (alone) out.best = top;
  }
  return out;
}

std::string comparison_summary(const std::vector<ComparedPlan>& plans, const PlanComparison& c) {
  if (!c.best) return "No plan is clearly ahead.";
  const std::size_t best = *c.best;
  std::size_t second = best == 0 ? 1 : 0;
  for (std::size_t i = 0; i < plans.size(); ++i) {
    if (i != best && is_ahead(c, i, second)) second = i;
  }
  const std::string next = plans.at(second).label + (plans.size() > 2 ? ", the next best." : ".");
  if (c.unfunded[best] < c.unfunded[second]) {
    return plans.at(best).label + " covers " + dollar_text(c.unfunded[second] - c.unfunded[best]) + " more of its spending than " + next;
  }
  return plans.at(best).label + " leaves the most at the end of " + std::to_string(c.last_year) + ": " +
         dollar_text(c.left[best] - c.left[second]) + " more than " + next;
}

}  // namespace retiretier
