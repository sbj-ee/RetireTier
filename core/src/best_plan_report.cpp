#include "retiretier/best_plan_report.hpp"

#include <algorithm>
#include <array>

#include "retiretier/claiming.hpp"
#include "retiretier/medicare.hpp"
#include "retiretier/version.hpp"

namespace retiretier {

namespace {

std::string escape(const std::string& text) {
  std::string out;
  for (char c : text) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      default: out += c;
    }
  }
  return out;
}

// 0.12 -> "12%", 0.045 -> "4.5%".
std::string rate_text(const Decimal& rate) {
  Money hundredths = multiply(Money::dollars(100), rate);  // cents: hundredths of a percent
  std::string s = hundredths.to_string();
  while (s.back() == '0') s.pop_back();
  if (s.back() == '.') s.pop_back();
  return s + "%";
}

std::string month_text(YearMonth m) {
  static constexpr std::array<const char*, 12> names{"January", "February", "March",     "April",   "May",      "June",
                                                     "July",    "August",   "September", "October", "November", "December"};
  return std::string(names.at(static_cast<std::size_t>(m.month - 1))) + " " + std::to_string(m.year);
}

std::string age_text(const AgeYM& a) {
  if (a.months == 0) return std::to_string(a.years);
  return std::to_string(a.years) + " and " + std::to_string(a.months) + (a.months == 1 ? " month" : " months");
}

const char* filing_text(FilingStatus s) {
  switch (s) {
    case FilingStatus::Single: return "single";
    case FilingStatus::MarriedJoint: return "married filing jointly";
    case FilingStatus::MarriedSeparate: return "married filing separately";
    case FilingStatus::HeadOfHousehold: return "head of household";
    case FilingStatus::QualifyingSurvivingSpouse: return "qualifying surviving spouse";
  }
  return "";
}

class Page {
 public:
  void heading(const std::string& t) { out_ += "<h2>" + escape(t) + "</h2>\n"; }
  void paragraph(const std::string& t) { out_ += "<p>" + escape(t) + "</p>\n"; }
  void list(const std::vector<std::string>& items) {
    out_ += "<ul>\n";
    for (const auto& i : items) out_ += "<li>" + escape(i) + "</li>\n";
    out_ += "</ul>\n";
  }
  // The first column is text, the rest figures.
  void table(const std::vector<std::string>& head, const std::vector<std::vector<std::string>>& rows) {
    out_ += "<table border=\"1\" cellspacing=\"0\" cellpadding=\"4\" width=\"100%\">\n<thead><tr>";
    for (std::size_t i = 0; i < head.size(); ++i) out_ += cell("th", head[i], i);
    out_ += "</tr></thead>\n<tbody>\n";
    for (const auto& row : rows) {
      out_ += "<tr>";
      for (std::size_t i = 0; i < row.size(); ++i) out_ += cell("td", row[i], i);
      out_ += "</tr>\n";
    }
    out_ += "</tbody></table>\n";
  }
  void raw(const std::string& html) { out_ += html; }
  const std::string& html() const { return out_; }

 private:
  static std::string cell(const char* tag, const std::string& text, std::size_t column) {
    return std::string("<") + tag + " align=\"" + (column == 0 ? "left" : "right") + "\">" + escape(text) + "</" + tag + ">";
  }
  std::string out_;
};

}  // namespace

std::string dollar_text(Money m) {
  const std::int64_t cents = m.cents();
  const std::int64_t whole = ((cents < 0 ? -cents : cents) + 50) / 100;
  std::string digits = std::to_string(whole);
  for (std::size_t at = digits.size(); at > 3;) digits.insert(at -= 3, ",");
  return (cents < 0 && whole > 0 ? "-$" : "$") + digits;
}

std::string part_name(BestPlanResult::Part::What what) {
  switch (what) {
    case BestPlanResult::Part::What::SocialSecurity: return "Social Security ages";
    case BestPlanResult::Part::What::Conversions: return "Roth conversions";
    case BestPlanResult::Part::What::Withdrawals: return "Withdrawals";
  }
  return "";
}

std::vector<std::string> choice_steps(const Plan& plan, const PlanChoice& choice, RulesCache& rules) {
  std::vector<std::string> out;
  const Rules fed = Rules::untraced(rules.get("us-federal", plan.start_year, plan.rules_growth));
  const YearMonth start{plan.start_year, 1};
  const auto timing = choice.survivor_age ? survivor_timing(plan, rules) : std::nullopt;
  for (std::size_t i = 0; i < choice.claim_ages.size(); ++i) {
    const PlanPerson& p = plan.people[i];
    const AgeYM age = choice.claim_ages[i];
    const YearMonth from = retirement_entitlement_month(fed, p.birth, age);
    if (p.death_date && !(from < YearMonth{p.death_date->year, p.death_date->month})) {
      out.push_back(p.name + " doesn't claim Social Security before their death in the plan.");
    } else if (p.social_security_pia == Money{}) {
      continue;  // no benefit of their own
    } else if (from < start) {
      out.push_back(p.name + " keeps the Social Security they already receive.");
    } else {
      out.push_back(p.name + " claims " + (timing && timing->person == i ? "their own Social Security" : "Social Security") + " at " +
                    age_text(age) + ", from " + month_text(from) + ".");
    }
  }
  if (timing) {
    const PlanPerson& p = plan.people[timing->person];
    const YearMonth from = month_reaching(p.birth, *choice.survivor_age);
    if (from < start) {
      out.push_back(p.name + " keeps the survivor benefit they already receive.");
    } else if (*choice.survivor_age == timing->earliest) {
      out.push_back(p.name + " takes the survivor benefit as soon as it can start, in " + month_text(from) +
                    ", if it is larger.");
    } else {
      out.push_back(p.name + " waits to take the survivor benefit until " + age_text(*choice.survivor_age) + ", from " +
                    month_text(from) + ".");
    }
  }
  const Strategy& s = choice.strategy;
  const auto caps = [&] {
    std::string t;
    if (s.max_irmaa_tier) {
      t = *s.max_irmaa_tier == 0 ? "below the income where Medicare premiums go up (IRMAA)"
                                 : "within IRMAA tier " + std::to_string(*s.max_irmaa_tier) + " for Medicare premiums";
    }
    if (s.max_aca_income_percent) {
      t += (t.empty() ? "" : " and ") + std::string("within ") + std::to_string(*s.max_aca_income_percent) +
           "% of the poverty line for the Marketplace premium tax credit";
    }
    return t;
  };
  if (s.fill_rate) {
    int first = plan.conversions.first_year.value_or(plan.start_year);
    int last = plan.conversions.last_year.value_or(plan.end_year);
    if (!s.window.name.empty()) {
      first = s.window.first_year;
      last = s.window.last_year;
    }
    std::string t = (first == last ? "In " + std::to_string(first)
                                   : "Each year from " + std::to_string(first) + " to " + std::to_string(last)) +
                    ", convert traditional money to Roth up to the top of the " + rate_text(*s.fill_rate) +
                    " federal tax bracket";
    if (const std::string c = caps(); !c.empty()) t += ", staying " + c;
    out.push_back(t + ".");
  } else {
    out.push_back("Make no Roth conversions.");
  }
  if (plan.spending) {
    if (plan.has_brokerage()) {
      out.push_back(s.withdrawal_order == WithdrawalOrder::TraditionalFirst
                        ? "When cash runs out, pay for spending from traditional accounts before the brokerage account."
                        : "When cash runs out, pay for spending from the brokerage account before traditional accounts.");
    }
    if (s.limit_withdrawals) {
      out.push_back("Keep withdrawals for spending " + caps() + ", using Roth money for the rest.");
    }
  }
  return out;
}

std::vector<std::string> different_steps(const Plan& plan, const PlanChoice& choice, const PlanChoice& from,
                                         RulesCache& rules) {
  const auto known = choice_steps(plan, from, rules);
  std::vector<std::string> out;
  for (auto& step : choice_steps(plan, choice, rules)) {
    if (std::find(known.begin(), known.end(), step) == known.end()) out.push_back(std::move(step));
  }
  if (from.strategy.limit_withdrawals && !choice.strategy.limit_withdrawals) {
    out.push_back("Withdrawals for spending aren't held to a limit.");
  }
  return out;
}

std::vector<std::string> best_plan_cautions(const Plan& plan, const BestPlanResult& result) {
  std::vector<std::string> out;
  int youngest = 0;  // the latest birth year among those living at the end
  const PlanPerson* last = nullptr;
  for (const auto& p : plan.people) {
    if (!p.death_date && p.birth.year > youngest) {
      youngest = p.birth.year;
      last = &p;
    }
  }
  if (last && plan.end_year - youngest < 90 && !result.best.choice.claim_ages.empty()) {
    out.push_back("The plan ends when " + last->name + " is " + std::to_string(plan.end_year - youngest) +
                  ". A plan that ends early makes claiming Social Security early look better than it may be. To plan for a "
                  "long life, set the last year to when the younger of you is 95, and search again.");
  }
  for (const auto& p : plan.people) {
    if (p.death_date) {
      out.push_back("The plan has " + p.name + " die in " + std::to_string(p.death_date->year) +
                    ", and the ages suit that. Try other years too.");
    }
  }
  if (result.assumed_tax_rate) {
    out.push_back("The plan doesn't say how traditional money left at the end will be taxed, so this takes " +
                  rate_text(*result.assumed_tax_rate) + ". A different rate can change which conversions are best.");
  }
  return out;
}

std::vector<std::string> market_check(const Plan& plan, const BestPlanResult& result, const ReturnHistory& history,
                                      const StressSpec& spec, const std::filesystem::path& rules_dir) {
  Plan current = plan;
  current.ending_traditional_tax_rate = result.best_plan.ending_traditional_tax_rate;  // perhaps assumed
  const auto s = summarize_stress(run_stress({{"current", current}, {"best", result.best_plan}}, history, spec, rules_dir));
  const StressPlanSummary& was = s.at(0);
  const StressPlanSummary& best = s.at(1);
  const auto of = [](const StressPlanSummary& p) { return std::to_string(p.funded) + " of " + std::to_string(p.runs); };
  std::vector<std::string> out;
  out.push_back("Both plans were run through the " + std::to_string(best.runs) + " periods of this length in the markets from " +
                std::to_string(history.years.front().year) + " to " + std::to_string(history.years.back().year) + ", with " +
                rate_text(spec.stock_share) + " in stocks where the plan doesn't say" +
                (spec.fee.is_zero() ? "." : ", after fees of " + rate_text(spec.fee) + " a year."));
  out.push_back("The best plan found covers all the spending in " + of(best) + "; the current plan in " + of(was) + ".");
  out.push_back("In a bad market (one in ten ends lower), it leaves " + dollar_text(best.p10) +
                " after tax; the current plan leaves " + dollar_text(was.p10) + ". Both are in " +
                std::to_string(plan.start_year) + " dollars.");
  if (was.p10 > result.best.measures.value) {
    out.push_back("Even that is more than either plan leaves at the plan's own steady return, which is low next to these past "
                  "markets. The future may not match the past.");
  }
  out.push_back("It ends ahead of the current plan in " + std::to_string(best.beats_base.value_or(0)) + " of " +
                std::to_string(best.runs) + ".");
  if (best.funded < was.funded || best.p10 < was.p10) {
    out.push_back("So the current plan holds up better in bad markets. Weigh that against what the best plan adds when "
                  "returns are steady.");
  }
  return out;
}

std::string accountant_summary_html(const Plan& plan, const BestPlanResult& r, const AccountantSummaryOptions& options,
                                    RulesCache& rules) {
  Page page;
  const std::string start = std::to_string(plan.start_year);
  const std::string end = std::to_string(plan.end_year);
  page.raw("<h1>Retirement plan summary for review</h1>\n");
  page.paragraph((options.plan_name.empty() || options.plan_name == "base" ? "" : options.plan_name + ". ") + start + " to " + end + ". Prepared " +
                 options.date + " with RetireTier " + kVersion + ".");
  page.paragraph("This is a starting point for a conversation with an accountant or adviser, not tax, legal or investment "
                 "advice. It is an estimate from the figures and assumptions below. Please confirm it before acting on it.");
  const BestPlanRun& best = r.improves ? r.best : r.as_written;
  const std::string money_note = options.inflation ? start + " dollars" : "dollars of each year";

  page.heading(r.improves ? "What the plan suggests" : "What the plan does");
  if (r.improves) {
    page.list(choice_steps(plan, r.best.choice, rules));
  } else {
    page.paragraph("Of the choices tried, none did better than the plan as it was written.");
  }

  if (const auto cautions = best_plan_cautions(plan, r); !cautions.empty()) {
    page.paragraph("Keep in mind:");
    page.list(cautions);
  }

  page.heading("Compared with the current plan");
  const auto row = [&](const std::string& name, const BestPlanRun& run) {
    return std::vector<std::string>{name, dollar_text(run.measures.value), dollar_text(run.measures.tax),
                                    dollar_text(run.measures.unfunded)};
  };
  std::vector<std::vector<std::string>> rows{row("Current plan", r.as_written)};
  if (r.improves) rows.insert(rows.begin(), row("Suggested", r.best));
  for (const auto& a : r.alternatives) {
    std::string name = "Alternative, where different:";
    for (const auto& step : different_steps(plan, a.choice, r.best.choice, rules)) name += " " + step;
    rows.push_back(row(name, a));
  }
  page.table({"", "Left at the end of " + end + ", after tax", "Lifetime tax", "Spending not covered"}, rows);
  page.paragraph("In " + money_note + ". After tax counts traditional money less " +
                 rate_text(*r.best_plan.ending_traditional_tax_rate) + " tax" +
                 (r.assumed_tax_rate ? " (assumed: the plan doesn't give a rate)" : "") + ". " + std::to_string(r.tried) +
                 " combinations were tried" +
                 (r.tried_all ? ", all there were." : ", not all there are, so a slightly better one may exist."));
  if (r.improves && !r.parts.empty()) {
    const bool short_without =
        std::any_of(r.parts.begin(), r.parts.end(), [](const auto& p) { return p.unfunded != Money{}; });
    std::vector<std::vector<std::string>> parts;
    for (const auto& p : r.parts) {
      parts.push_back({part_name(p.what), dollar_text(p.worth)});
      if (short_without) parts.back().push_back(dollar_text(p.unfunded));
    }
    page.paragraph("What each part is worth: how much less there would be with that part left as it is in the current plan. "
                   "The parts affect each other, so they don't add up to the total.");
    std::vector<std::string> part_head{"Part", "Worth"};
    if (short_without) part_head.push_back("Spending not covered without it");
    page.table(part_head, parts);
  }
  std::vector<std::vector<std::string>> lives;
  for (std::size_t k = 0; k < best.horizons.size(); ++k) {
    const auto& h = best.horizons[k];
    std::vector<std::string> cells{"The end of " + std::to_string(h.year), dollar_text(h.value)};
    if (r.improves && k < r.as_written.horizons.size()) cells.push_back(dollar_text(r.as_written.horizons[k].value));
    lives.push_back(cells);
  }
  page.table(r.improves ? std::vector<std::string>{"If the plan ended sooner or later: left, after tax, at", "Suggested", "Current plan"}
                        : std::vector<std::string>{"If the plan ended sooner or later: left, after tax, at", "Current plan"}, lives);
  if (!options.market_check.empty()) {
    page.heading("In bad markets");
    page.list(options.market_check);
  }

  page.heading("Year by year");
  page.paragraph("Under the " + std::string(r.improves ? "suggested" : "current") +
                 " plan, in the dollars of each year, so conversions and withdrawals are the amounts to act on. "
                 "Withdrawals from traditional accounts include required distributions (RMDs).");
  const PlanResult as_is = r.improves ? PlanResult{} : run_plan(plan, rules);
  const PlanResult& result = r.improves ? r.best_result : as_is;
  std::vector<std::vector<std::string>> years;
  for (const auto& y : result.years) {
    Money ss, traditional, conversion, roth;
    for (const auto& p : y.people) {
      ss += p.social_security;
      traditional += p.withdrawal;
      conversion += p.conversion;
      roth += p.roth_withdrawal;
    }
    std::vector<std::string> cells{std::to_string(y.year), dollar_text(ss), dollar_text(traditional), dollar_text(conversion),
                                   dollar_text(roth)};
    if (plan.has_brokerage()) cells.push_back(dollar_text(y.brokerage_sale));
    cells.push_back(dollar_text(y.federal.agi));
    cells.push_back(dollar_text(y.federal.total_federal_tax()));
    const Money state_tax = y.total_tax - y.federal.total_federal_tax() - y.irmaa_surcharge - y.payroll_tax - y.early_withdrawal_penalty;
    if (plan.state) cells.push_back(dollar_text(state_tax));
    cells.push_back(y.irmaa_unknown ? "unknown" : dollar_text(y.irmaa_surcharge));
    years.push_back(std::move(cells));
  }
  std::vector<std::string> head{"Year", "Social Security", "From traditional", "Convert to Roth", "From Roth"};
  if (plan.has_brokerage()) head.push_back("Brokerage sales");
  head.insert(head.end(), {"AGI", "Federal tax"});
  if (plan.state) head.push_back("State tax");
  head.push_back("IRMAA");
  page.table(head, years);

  page.heading("What it assumes");
  std::vector<std::string> facts;
  for (const auto& p : plan.people) {
    std::string t = p.name + ", born " + std::to_string(p.birth.year) + ": " + dollar_text(p.traditional_balance) +
                    " traditional and " + dollar_text(p.roth_balance) + " Roth before " + start;
    if (p.social_security_pia) t += "; full Social Security benefit (PIA) " + dollar_text(*p.social_security_pia) + " a month";
    if (p.death_date) t += "; dies in " + std::to_string(p.death_date->year) + " in the plan";
    facts.push_back(t + ".");
  }
  facts.push_back(std::string("Filing status: ") + filing_text(plan.filing.status) +
                  (plan.state ? "; state: Wisconsin." : "; no state tax is worked out."));
  if (plan.spending) {
    facts.push_back("Spending " + dollar_text(*plan.spending) + " in " + start + ", rising " + rate_text(plan.spending_growth) +
                    " a year. Income tax is on top.");
  }
  facts.push_back("Investments return " + rate_text(plan.investment_return) + " every year, and Social Security rises " +
                  rate_text(plan.ss_cola) + " a year where the raise isn't published yet.");
  int published = 0;
  for (const auto& y : result.years) {
    if (y.federal_rules == "published") published = y.year;
  }
  facts.push_back(published ? "Tax rules are the published ones through " + std::to_string(published) +
                                  ". Later years use the same law with its amounts raised for inflation."
                            : "Tax rules are the latest published ones, with their amounts raised for inflation.");
  page.list(facts);

  page.heading("Questions to ask");
  std::vector<std::string> ask;
  const auto any = [&](const auto& test) { return std::any_of(result.years.begin(), result.years.end(), test); };
  const auto converts = std::find_if(result.years.begin(), result.years.end(), [](const PlanYear& y) {
    return std::any_of(y.people.begin(), y.people.end(), [](const PlanPersonYear& p) { return p.conversion > Money{}; });
  });
  if (converts != result.years.end()) {
    Money amount;
    for (const auto& p : converts->people) amount += p.conversion;
    ask.push_back("Is a Roth conversion of about " + dollar_text(amount) + " right for " + std::to_string(converts->year) +
                  ", given everything on this year's return? A conversion can't be undone.");
    ask.push_back("Should we make estimated tax payments or raise withholding for the conversions, and pay the tax from "
                  "money outside the retirement accounts?");
  }
  if (any([](const PlanYear& y) { return y.irmaa_surcharge > Money{} || y.irmaa_magi_cap; })) {
    ask.push_back("How close does this income come to the next Medicare premium step (IRMAA), and would a life-changing "
                  "event let us ask for relief on Form SSA-44?");
  }
  if (any([](const PlanYear& y) { return y.premium_tax_credit.has_value(); })) {
    ask.push_back("Does this income keep the Marketplace premium tax credit we expect, and what would we repay if it comes "
                  "in higher?");
  }
  if (best.choice.survivor_age) {
    ask.push_back("Do we qualify for the survivor benefit in this plan? Ask Social Security too, before filing for either "
                  "benefit.");
  } else if (!best.choice.claim_ages.empty()) {
    ask.push_back("Do the Social Security ages fit our health, family history and need for income? Social Security can "
                  "confirm the amounts.");
  }
  if (any([](const PlanYear& y) {
        return std::any_of(y.people.begin(), y.people.end(), [](const PlanPersonYear& p) { return p.rmd > Money{}; });
      })) {
    ask.push_back("Are the required distributions right, and would giving to charity straight from an IRA (a QCD) help?");
  }
  ask.push_back("What does our situation have that this leaves out: basis in a traditional IRA (Form 8606), a pension "
                "choice, a business, property in another state, or trusts and beneficiaries?");
  ask.push_back("Has the law changed since this was prepared?");
  page.list(ask);

  return "<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"utf-8\"><title>Retirement plan summary for review</title>"
         "</head>\n<body>\n" + page.html() + "</body></html>\n";
}

}  // namespace retiretier
