#include "retiretier/plan.hpp"
#include "retiretier/state_tax.hpp"

#include <algorithm>
#include <array>
#include <set>
#include <stdexcept>
#include <string>

#include "retiretier/federal_tax.hpp"
#include "retiretier/household_taxes.hpp"
#include "retiretier/int128.hpp"
#include "retiretier/medicare.hpp"
#include "retiretier/ss_benefits.hpp"
#include "retiretier/stress.hpp"

namespace retiretier {
namespace {

Rules view(const RuleSet& set, Trace* trace) { return trace ? Rules{set, *trace} : Rules::untraced(set); }

std::string rules_label(const RuleSet& set) {
  if (set.projected_from()) return "projected from " + std::to_string(*set.projected_from());
  return set.status();
}

Money grow(Money m, const Decimal& rate) { return m + multiply(m, rate); }

// "0.10" -> "10%", "-0.125" -> "-12.5%" (to 0.01%).
std::string rate_text(const Decimal& rate) {
  std::string t = multiply(Money::dollars(100), rate).to_string();
  if (t.find('.') != std::string::npos) {
    while (t.back() == '0') t.pop_back();
    if (t.back() == '.') t.pop_back();
  }
  return t + "%";
}

void require_non_negative(const std::string& name, Money m) {
  if (m < Money{}) throw std::invalid_argument(name + " must not be negative");
}

// Largest whole-dollar amount in [0, upper] for which fits(amount) holds,
// given fits is monotone (true, then false). Returns 0 if even 0 does not
// fit.
template <typename Fits>
Money largest_fitting(Money upper, Fits fits) {
  std::int64_t lo = 0;
  std::int64_t hi = upper.cents() / 100;
  if (!fits(Money{})) return Money{};
  if (fits(upper)) return upper;
  while (lo < hi) {  // fits(lo) holds; answer in [lo, hi]
    const std::int64_t mid = lo + (hi - lo + 1) / 2;
    if (fits(Money::dollars(mid))) {
      lo = mid;
    } else {
      hi = mid - 1;
    }
  }
  return Money::dollars(lo);
}

// Smallest whole-dollar amount in [0, upper] (or upper itself, if it is not
// whole dollars) for which funded(amount) holds, given funded is monotone
// (false, then true) and funded(upper) holds. Tax can jump as income rises
// (the premium tax credit ends past 400% of the poverty line; Wisconsin's
// IRC 68 limitation returns when more ordinary income ends federal AMT), so
// funded may turn false again for a stretch. The amount returned still
// funds the year (hi moves only to amounts that do), but may then be past
// a smaller one that also would.
template <typename Funded>
Money smallest_funding(Money upper, Funded funded) {
  std::int64_t lo = 0;
  std::int64_t hi = (upper.cents() + 99) / 100;
  while (lo < hi) {
    const std::int64_t mid = lo + (hi - lo) / 2;
    if (funded(min(Money::dollars(mid), upper))) {
      hi = mid;
    } else {
      lo = mid + 1;
    }
  }
  return min(Money::dollars(lo), upper);
}

// The basis share of a sale of `sale` from an account worth `value` with
// total basis `basis` (average cost), rounded to the cent.
Money basis_of_sale(Money sale, Money value, Money basis) {
  if (value <= Money{}) return Money{};
  if (sale >= value) return basis;
  const detail::i128 n = static_cast<detail::i128>(basis.cents()) * sale.cents();
  return Money::from_cents(detail::to_i64(detail::round_div(n, value.cents())));
}

// Tax lots of a brokerage account. Times are half-years: 2 x year is the
// start of the year (sales for spending, event deposits), 2 x year + 1
// its end (harvests). Average cost keeps one lot of the whole account.
constexpr int kLongAgo = -1000000;  // bought before the plan, long-term
struct Lot {
  int bought = kLongAgo;
  Money value;
  Money basis;
};
using Lots = std::vector<Lot>;

struct Realized {
  Money short_term;
  Money long_term;
  Money total() const { return short_term + long_term; }
};

// Held more than a year: a start-of-year purchase is long-term from the end
// of the next year, a year-end one from the start of the year after next.
bool long_term(int bought, int sold) { return sold - bought >= 3; }

Money lots_value(const Lots& lots) {
  Money t;
  for (const Lot& l : lots) t += l.value;
  return t;
}

Money lots_basis(const Lots& lots) {
  Money t;
  for (const Lot& l : lots) t += l.basis;
  return t;
}

// The starting lots: one at average cost, else the plan's lots (or the
// whole account as one lot bought before the plan).
Lots starting_lots(LotMethod method, const std::vector<BrokerageLot>& lots, Money balance, Money basis) {
  if (method == LotMethod::Average || lots.empty()) return {Lot{kLongAgo, balance, basis}};
  Lots out;
  for (const BrokerageLot& l : lots) out.push_back(Lot{2 * l.acquired, l.balance, l.basis});
  return out;
}

// The order a sale takes lots in: fifo by purchase, hifo by cost per dollar
// of value (all lots of an account move together, so that is cost per
// share), highest first; ties in lot order.
std::vector<std::size_t> sale_order(const Lots& lots, LotMethod method) {
  std::vector<std::size_t> order(lots.size());
  for (std::size_t k = 0; k < order.size(); ++k) order[k] = k;
  if (method == LotMethod::Fifo) {
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return lots[a].bought < lots[b].bought; });
  } else if (method == LotMethod::Hifo) {
    // basis_a / value_a > basis_b / value_b, without dividing; a lot worth
    // nothing sorts last.
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
      const Lot& la = lots[a];
      const Lot& lb = lots[b];
      if (la.value <= Money{} || lb.value <= Money{}) return la.value > Money{} && lb.value <= Money{};
      return static_cast<detail::i128>(la.basis.cents()) * lb.value.cents() >
             static_cast<detail::i128>(lb.basis.cents()) * la.value.cents();
    });
  }
  return order;
}

void drop_empty(Lots& lots) {
  if (lots.size() <= 1) return;
  std::erase_if(lots, [](const Lot& l) { return l.value == Money{} && l.basis == Money{}; });
  if (lots.empty()) lots.push_back(Lot{});
}

// Sells `amount` (at most the account's value) at time `when`.
Realized sell_lots(Lots& lots, LotMethod method, Money amount, int when) {
  Realized r;
  Money left = min(amount, lots_value(lots));
  for (std::size_t k : sale_order(lots, method)) {
    if (left <= Money{}) break;
    Lot& l = lots[k];
    if (l.value <= Money{}) continue;
    const Money take = min(left, l.value);
    const Money sold_basis = basis_of_sale(take, l.value, l.basis);
    const Money gain = take - sold_basis;
    if (method == LotMethod::Average || long_term(l.bought, when)) {
      r.long_term += gain;
    } else {
      r.short_term += gain;
    }
    l.value -= take;
    l.basis -= sold_basis;
    left -= take;
  }
  drop_empty(lots);
  return r;
}

// Money put in at time `when`: a new lot, or at average cost into the one.
void deposit_lots(Lots& lots, LotMethod method, Money amount, int when) {
  if (amount <= Money{}) return;
  if (method == LotMethod::Average) {
    if (lots.empty()) lots.push_back(Lot{});
    lots[0].value += amount;
    lots[0].basis += amount;
    return;
  }
  lots.push_back(Lot{when, amount, amount});
}

void grow_lots(Lots& lots, const Decimal& rate) {
  for (Lot& l : lots) l.value = grow(l.value, rate);
}

// The year-end step-up at a death: every lot's basis to its value (full),
// or halfway (the decedent's half of joint property). Inherited property is
// long-term (IRC 1223(9)); the survivor's half keeps its own holding
// period, taken as long-term too.
void step_up_lots(Lots& lots, Brokerage::StepUp step) {
  if (step == Brokerage::StepUp::None) return;
  for (Lot& l : lots) {
    if (step == Brokerage::StepUp::Full) {
      l.basis = l.value;
    } else {
      l.basis = Money::from_cents(
          detail::to_i64(detail::round_div(static_cast<detail::i128>(l.basis.cents()) + l.value.cents(), 2)));
    }
    l.bought = kLongAgo;
  }
}

// Year-end loss harvest: every lot with a loss of at least `threshold` of
// its basis is sold and the money put in a similar fund (one new lot, or
// the average-cost pool at its value). Returns the losses (negative).
Realized harvest_losses(Lots& lots, LotMethod method, const Decimal& threshold, int when) {
  Realized r;
  Money replaced;
  for (Lot& l : lots) {
    const Money loss = l.basis - l.value;
    if (loss <= Money{} || loss < multiply(l.basis, threshold)) continue;
    if (method == LotMethod::Average || long_term(l.bought, when)) {
      r.long_term -= loss;
    } else {
      r.short_term -= loss;
    }
    if (method == LotMethod::Average) {
      l.basis = l.value;
    } else {
      replaced += l.value;
      l.value = Money{};
      l.basis = Money{};
    }
  }
  if (replaced > Money{}) lots.push_back(Lot{when, replaced, replaced});
  drop_empty(lots);
  return r;
}

// The long-term gains a year-end gain harvest could realize.
Money harvestable_gain(const Lots& lots, LotMethod method, int when) {
  Money g;
  for (const Lot& l : lots) {
    if (l.value > l.basis && (method == LotMethod::Average || long_term(l.bought, when))) g += l.value - l.basis;
  }
  return g;
}

// Year-end gain harvest of up to `target` of long-term gain: lots with the
// most gain for their value first, the last one in part; what is sold is
// bought back at once (one new lot, or the average-cost pool's basis
// raised). Returns the gain realized.
Money harvest_gains(Lots& lots, LotMethod method, Money target, int when) {
  if (target <= Money{}) return Money{};
  std::vector<std::size_t> order;
  for (std::size_t k = 0; k < lots.size(); ++k) {
    const Lot& l = lots[k];
    if (l.value > l.basis && (method == LotMethod::Average || long_term(l.bought, when))) order.push_back(k);
  }
  // Lowest basis for the value first.
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    return static_cast<detail::i128>(lots[a].basis.cents()) * lots[b].value.cents() <
           static_cast<detail::i128>(lots[b].basis.cents()) * lots[a].value.cents();
  });
  Money left = target;
  Money realized;
  Money bought_back;
  for (std::size_t k : order) {
    if (left <= Money{}) break;
    Lot& l = lots[k];
    Money take = l.value;
    if (l.value - l.basis > left) {
      // The part of the lot whose gain is `left`: value x left / gain, to
      // the cent, the most whose gain (after rounding) isn't over it.
      take = Money::from_cents(detail::to_i64(static_cast<detail::i128>(left.cents()) * l.value.cents() /
                                              (l.value - l.basis).cents()));
      const auto gain_of_take = [&](Money t) { return t - basis_of_sale(t, l.value, l.basis); };
      while (take > Money{} && gain_of_take(take) > left) take -= Money::from_cents(1);
      while (take < l.value && gain_of_take(take + Money::from_cents(1)) <= left) take += Money::from_cents(1);
    }
    const Money sold_basis = basis_of_sale(take, l.value, l.basis);
    const Money gain = take - sold_basis;
    realized += gain;
    left -= gain;
    if (method == LotMethod::Average) {
      l.basis += gain;  // sold and bought back
    } else {
      l.value -= take;
      l.basis -= sold_basis;
      bought_back += take;
    }
  }
  if (bought_back > Money{}) lots.push_back(Lot{when, bought_back, bought_back});
  drop_empty(lots);
  return realized;
}

// One account's year: the start-of-year sale, the year's deposits, growth,
// then the year-end loss harvest (the gain harvest, which needs the year's
// taxes, is separate). With `death`, the step-up instead of harvesting.
struct LotYear {
  Realized sale;
  Realized harvested;  // losses
};
LotYear lots_through_year(Lots& lots, LotMethod method, const Harvesting& harvest, Money sale, Money deposit,
                          const Decimal& rate, int year, std::optional<Brokerage::StepUp> death) {
  LotYear y;
  y.sale = sell_lots(lots, method, sale, 2 * year);
  deposit_lots(lots, method, deposit, 2 * year);
  grow_lots(lots, rate);
  if (death) {
    step_up_lots(lots, *death);
  } else if (harvest.loss_threshold) {
    y.harvested = harvest_losses(lots, method, *harvest.loss_threshold, 2 * year + 1);
  }
  return y;
}

void require_share(const std::string& name, const std::optional<Decimal>& share) {
  if (share && (*share < Decimal{} || Decimal::from_int(1) < *share)) {
    throw std::invalid_argument(name + ": from 0 to 1");
  }
}

Decimal require_rate(const std::string& name, const Decimal& r) {
  if (r < Decimal{} || Decimal::parse("1") < r) throw std::invalid_argument(name + ": between 0 and 1");
  return r;
}

// Top of the federal bracket taxed at `rate` for this status; nullopt for
// the top bracket.
std::optional<Money> bracket_top(Rules rules, FilingStatus status, const Decimal& rate,
                                 const std::string& field = "conversions.fill_rate") {
  const Schedule s = schedule_from_rule(rules, bracket_rule_id(rules, status));
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i].rate == rate) {
      if (i + 1 == s.size()) return std::nullopt;
      return s[i + 1].start;
    }
  }
  throw std::invalid_argument(field + " " + rate.to_string() + " is not a " +
                              std::to_string(rules.tax_year()) + " federal bracket rate");
}

// Highest MAGI that stays within IRMAA tier `tier` (table rows are
// inclusive maxima). nullopt when the tier has no ceiling.
std::optional<Money> irmaa_tier_ceiling(Rules rules, const Filing& filing, int tier) {
  const auto& rows = rules.table("irmaa.partb.tiers." + threshold_column(filing));
  for (const auto& row : rows) {
    if (row.at("tier").get<int>() != tier) continue;
    if (!row.contains("magi_max") || row.at("magi_max").is_null()) return std::nullopt;
    Money max = Money::parse(row.at("magi_max").get<std::string>());
    if (!row.value("max_inclusive", true)) max -= Money::from_cents(1);
    return max;
  }
  throw std::invalid_argument("conversions.max_irmaa_tier " + std::to_string(tier) + " is not an IRMAA tier");
}

int age_by_dec_31(const Date& birth, int year) { return year - birth.year; }

// Takes up to `amount` from `room`, person by person in `order`; returns
// what was taken from each.
std::vector<Money> take_in_order(Money amount, const std::vector<Money>& room, const std::vector<std::size_t>& order) {
  std::vector<Money> taken(room.size());
  for (std::size_t i : order) {
    const Money t = min(amount, room[i]);
    taken[i] = t;
    amount -= t;
  }
  return taken;
}

// Whose traditional account a conversion comes from, as a draw order and
// whether what the first cannot cover spills over to the others.
struct ConversionSources {
  std::vector<std::size_t> order;
  bool spill = true;
};

ConversionSources conversion_sources(const Plan& plan, const std::vector<std::size_t>& living,
                                     const std::vector<Money>& room) {
  ConversionSources cs{living, true};
  if (!plan.conversions.source) return cs;  // original behavior: primary (or survivor) first
  const std::string& src = *plan.conversions.source;
  const auto birth = [&](std::size_t i) { return plan.people[i].birth; };
  if (src == "primary_first") return cs;
  if (src == "older_first" || src == "younger_first") {
    // Stable, so people born on the same day keep the primary-first order.
    const bool older = src == "older_first";
    std::stable_sort(cs.order.begin(), cs.order.end(), [&](std::size_t a, std::size_t b) {
      return older ? birth(a) < birth(b) : birth(b) < birth(a);
    });
    return cs;
  }
  if (src == "largest_first") {
    std::stable_sort(cs.order.begin(), cs.order.end(), [&](std::size_t a, std::size_t b) { return room[b] < room[a]; });
    return cs;
  }
  // One named person: only their account, no spillover. After the year of
  // death a deceased person is not living, so nothing is converted.
  cs.spill = false;
  cs.order.clear();
  std::optional<std::size_t> who;
  if (src == "primary") {
    who = 0;
  } else if (src == "spouse") {
    who = 1;
  } else {
    for (std::size_t i = 0; i < plan.people.size(); ++i) {
      if (plan.people[i].name == src) who = i;
    }
  }
  if (who && std::find(living.begin(), living.end(), *who) != living.end()) cs.order.push_back(*who);
  return cs;
}

Money sum(const std::vector<Money>& v) {
  Money s;
  for (Money m : v) s += m;
  return s;
}

template <typename Bucket>
std::vector<std::size_t> priority_order(const std::vector<Bucket>& buckets) {
  std::vector<std::size_t> order(buckets.size());
  for (std::size_t i = 0; i < buckets.size(); ++i) order[i] = i;
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    return buckets[a].withdrawal_priority < buckets[b].withdrawal_priority;
  });
  return order;
}

// True if the person reaches `age` (whole or half years) by December 31.
bool reaches_age_by_dec_31(const Date& birth, const Decimal& age, int year) {
  const std::int64_t half_years = age.units() * 2 / age.denominator();
  const std::int64_t month_index = std::int64_t{birth.year} * 12 + (birth.month - 1) + half_years * 6;
  return month_index / 12 <= year;
}

// A brokerage sale's year in every account, figured on copies of the lots:
// the sale's gains, the year-end loss harvest, and the long-term gains a
// gain harvest could realize.
struct BrokerageTrial {
  Realized sale;
  Realized harvested;
  Money harvestable_gain;
};

struct Evaluation {
  HouseholdYear household;
  Money harvested_gain;  // year-end gain harvest in the 0% bracket
  HouseholdTax federal;
  std::optional<WisconsinTax> state;
  Money tax;  // federal + state
  Money early_withdrawal_penalty;  // IRC 72(t) 10% additional tax
  Money conversion;
  std::string stopped_by;
  std::optional<PremiumTaxCredit> ptc;  // years with Marketplace coverage
  Money health;                         // premiums less the credit
};

// Age for premium rating: age on January 1 of the plan year.
int rating_age(const Date& birth, int year) {
  return year - birth.year - ((birth.month == 1 && birth.day == 1) ? 0 : 1);
}

// Working months (0..12) for a person in `year`, stopping at retirement_date
// and death_date. Retiring on the 1st of a month means retired before that
// month starts (month - 1 working months); any later day works through that
// month.
int working_months(const PlanPerson& person, int year) {
  int months = 12;
  if (person.retirement_date) {
    const Date& rd = *person.retirement_date;
    if (year > rd.year) return 0;
    if (year == rd.year) months = std::min(months, rd.day == 1 ? rd.month - 1 : rd.month);
  }
  if (person.death_date) {
    const Date& dd = *person.death_date;
    if (year > dd.year) return 0;
    if (year == dd.year) months = std::min(months, dd.month);
  }
  return std::max(0, months);
}

// Amount for a working-year field: 0 when not working at all (months == 0).
// Explicit by-year amounts are used as given in any working year; a scalar
// annual amount is prorated by months / 12.
Money working_amount(const YearlyAmount& a, int year, int months) {
  if (months <= 0) return Money{};
  if (a.by_year) {
    const auto it = a.by_year->find(year);
    return it == a.by_year->end() ? Money{} : it->second;
  }
  if (months == 12 || a.start == Money{}) return a.start;
  const detail::i128 n = static_cast<detail::i128>(a.start.cents()) * months;
  return Money::from_cents(detail::to_i64(detail::round_div(n, 12)));
}

YearMonth next_month(YearMonth ym) { return ym.month == 12 ? YearMonth{ym.year + 1, 1} : YearMonth{ym.year, ym.month + 1}; }

bool defers_medicare(const PlanPerson& person) {
  return person.medicare_start_year.has_value() || person.defer_medicare_until_retirement;
}

// First month this person is on Medicare: the usual month at 65, or later
// when the plan defers it (never earlier). With
// defer_medicare_until_retirement, the first retired month: the retirement
// month when retiring on the 1st, otherwise the month after (the working
// months convention of retirement_date). Without a retirement_date (only
// possible before validation), the usual month.
YearMonth person_medicare_start(Rules rules, const PlanPerson& person) {
  const YearMonth usual = medicare_start(rules, person.birth);
  YearMonth start = usual;
  if (person.medicare_start_year) {
    start = YearMonth{*person.medicare_start_year, person.medicare_start_month.value_or(1)};
  } else if (person.defer_medicare_until_retirement && person.retirement_date) {
    const Date& rd = *person.retirement_date;
    start = YearMonth{rd.year, rd.month};
    if (rd.day != 1) start = next_month(start);
  }
  return std::max(start, usual);
}

// Months of a year from "from" through "through" (inclusive), 0 to 12.
int months_between(YearMonth from, YearMonth through, int year) {
  int count = 0;
  for (int m = 1; m <= 12; ++m) {
    const YearMonth ym{year, m};
    if (!(ym < from) && !(through < ym)) ++count;
  }
  return count;
}

// For a person who defers Medicare past 65 and is on Medicare this year by
// the usual start: cut the result's Medicare months to those from the
// deferred start, through the month of death. Returns the deferred month
// count when the deferral shortened this year (0: deferred all year), else
// nothing. Sets *start_out to the deferred start month.
std::optional<int> apply_medicare_deferral(Rules fed, const PlanPerson& person, IrmaaResult& irmaa, int year,
                                          const std::optional<std::size_t>& deceased, std::size_t i, int death_year,
                                          YearMonth* start_out = nullptr) {
  if (!defers_medicare(person) || !irmaa.on_medicare()) return std::nullopt;
  // Only months from the deferred start, through the month of death.
  const YearMonth start = person_medicare_start(fed, person);
  if (start_out) *start_out = start;
  YearMonth through{year, 12};
  if (deceased && i == *deceased && year == death_year) {
    through.month = std::min(through.month, person.death_date->month);
  }
  // Months on Medicare without the deferral, through the month of death.
  const int usual_months = months_between(medicare_start(fed, person.birth), through, year);
  const int months = months_between(start, through, year);
  if (months < usual_months) irmaa.set_months_on_medicare(months);
  if (months < usual_months) return months;
  return std::nullopt;
}

void check_yearly_amount(const std::string& key, const YearlyAmount& a) {
  require_non_negative(key, a.start);
  if (a.by_year) {
    for (const auto& [y, m] : *a.by_year) require_non_negative(key, m);
  }
}

}  // namespace

std::string lot_method_key(LotMethod m) {
  switch (m) {
    case LotMethod::Average: return "average";
    case LotMethod::Fifo: return "fifo";
    case LotMethod::Hifo: return "hifo";
  }
  throw std::invalid_argument("unknown LotMethod");
}

LotMethod parse_lot_method(const std::string& s) {
  if (s == "average") return LotMethod::Average;
  if (s == "fifo") return LotMethod::Fifo;
  if (s == "hifo") return LotMethod::Hifo;
  throw std::invalid_argument("lot_method: \"" + s + "\" (expected average, fifo or hifo)");
}

std::string tax_treatment_key(BucketTaxTreatment t) {
  switch (t) {
    case BucketTaxTreatment::Ordinary:
      return "ordinary";
    case BucketTaxTreatment::Treasury:
      return "treasury";
    case BucketTaxTreatment::Municipal:
      return "municipal";
    case BucketTaxTreatment::IBond:
      return "i_bond";
    case BucketTaxTreatment::TaxableEquity:
      return "taxable_equity";
  }
  throw std::invalid_argument("unknown bucket tax_treatment");
}

BucketTaxTreatment parse_tax_treatment(const std::string& s) {
  if (s == "ordinary") return BucketTaxTreatment::Ordinary;
  if (s == "treasury") return BucketTaxTreatment::Treasury;
  if (s == "municipal") return BucketTaxTreatment::Municipal;
  if (s == "i_bond") return BucketTaxTreatment::IBond;
  if (s == "taxable_equity") return BucketTaxTreatment::TaxableEquity;
  throw std::invalid_argument("tax_treatment: \"" + s +
                              "\" (expected ordinary, treasury, municipal, i_bond, or taxable_equity)");
}

std::string life_event_kind_key(LifeEventKind k) {
  switch (k) {
    case LifeEventKind::HomePurchase: return "home_purchase";
    case LifeEventKind::HomeSale: return "home_sale";
    case LifeEventKind::MortgagePayoff: return "mortgage_payoff";
    case LifeEventKind::OneOffExpense: return "one_off_expense";
    case LifeEventKind::OneOffInflow: return "one_off_inflow";
    case LifeEventKind::CashToBrokerage: return "cash_to_brokerage";
    case LifeEventKind::Gift: return "gift";
  }
  throw std::invalid_argument("unknown LifeEventKind");
}

LifeEventKind parse_life_event_kind(const std::string& s) {
  if (s == "home_purchase") return LifeEventKind::HomePurchase;
  if (s == "home_sale") return LifeEventKind::HomeSale;
  if (s == "mortgage_payoff") return LifeEventKind::MortgagePayoff;
  if (s == "one_off_expense") return LifeEventKind::OneOffExpense;
  if (s == "one_off_inflow") return LifeEventKind::OneOffInflow;
  if (s == "cash_to_brokerage") return LifeEventKind::CashToBrokerage;
  if (s == "gift") return LifeEventKind::Gift;
  throw std::invalid_argument("life_events[].kind: \"" + s +
                              "\" (expected home_purchase, home_sale, mortgage_payoff, one_off_expense, "
                              "one_off_inflow, cash_to_brokerage or gift)");
}

std::string proceeds_destination_key(ProceedsDestination d) {
  switch (d) {
    case ProceedsDestination::Cash: return "cash";
    case ProceedsDestination::Brokerage: return "brokerage";
  }
  throw std::invalid_argument("unknown ProceedsDestination");
}

ProceedsDestination parse_proceeds_destination(const std::string& s) {
  if (s == "cash") return ProceedsDestination::Cash;
  if (s == "brokerage") return ProceedsDestination::Brokerage;
  throw std::invalid_argument("destination: \"" + s + "\" (expected cash or brokerage)");
}

namespace {

struct ActiveMortgage {
  std::string id;
  Money balance;
  Decimal annual_rate;
  Money monthly_payment;
  int remaining_months = 0;
};

ActiveMortgage make_active_mortgage(const MortgageTerms& m) {
  ActiveMortgage am;
  am.id = m.id;
  am.balance = m.principal;
  am.annual_rate = m.annual_rate;
  am.remaining_months = m.term_years * 12;
  if (am.balance <= Money{} || am.remaining_months <= 0) return am;
  if (am.annual_rate.is_zero()) {
    am.monthly_payment = Money::from_cents(
        detail::to_i64(detail::round_div(static_cast<detail::i128>(am.balance.cents()), am.remaining_months)));
  } else {
    // Monthly payment P * i (1 + i)^n / ((1 + i)^n - 1), i = annual_rate / 12,
    // in fixed point (scale 10^18) with integer __int128 math throughout.
    constexpr detail::i128 kScale = static_cast<detail::i128>(1000000000) * 1000000000;  // 10^18
    const detail::i128 den = static_cast<detail::i128>(12) * am.annual_rate.denominator();
    const detail::i128 num = am.annual_rate.units();
    const detail::i128 growth = kScale + detail::round_div(kScale * num, den);  // (1 + i) * scale
    detail::i128 pow = kScale;
    bool overflow = false;
    for (int k = 0; k < am.remaining_months; ++k) {
      if (pow > (static_cast<detail::i128>(1) << 126) / growth) {
        overflow = true;
        break;
      }
      if (pow > (static_cast<detail::i128>(1) << 120) / std::max<detail::i128>(num, 1)) { overflow = true; break; }
      pow = detail::round_div(pow * growth, kScale);
    }
    detail::i128 cents;
    if (overflow || pow <= kScale) {
      // (1 + i)^n too large to track: the payment is essentially the monthly interest.
      cents = detail::round_div(static_cast<detail::i128>(am.balance.cents()) * num, den);
    } else {
      cents = detail::round_div(static_cast<detail::i128>(am.balance.cents()) * num * pow, den * (pow - kScale));
    }
    am.monthly_payment = Money::from_cents(std::max<std::int64_t>(1, detail::to_i64(cents)));
  }
  return am;
}

void validate_mortgage_terms(const std::string& where, const MortgageTerms& m) {
  require_non_negative(where + "principal", m.principal);
  if (m.annual_rate < Decimal{}) throw std::invalid_argument(where + "annual_rate must not be negative");
  if (m.term_years <= 0) throw std::invalid_argument(where + "term_years must be positive");
}

}  // namespace

namespace {

// A brokerage account's lots and harvesting (`where` ends in ".").
void validate_lots(const std::string& where, const std::vector<BrokerageLot>& lots, const Harvesting& harvest,
                   int start_year) {
  for (std::size_t k = 0; k < lots.size(); ++k) {
    const std::string w = where + "lots[" + std::to_string(k) + "].";
    if (lots[k].acquired < 1900 || lots[k].acquired >= start_year) {
      throw std::invalid_argument(w + "acquired: a year from 1900 to the year before start_year");
    }
    require_non_negative(w + "balance", lots[k].balance);
    require_non_negative(w + "basis", lots[k].basis);
  }
  if (harvest.loss_threshold) require_rate(where + "harvest_losses", *harvest.loss_threshold);
}

}  // namespace

void validate_plan(const Plan& p) {
  if (p.start_year <= 0 || p.end_year < p.start_year) throw std::invalid_argument("plan years: end_year before start_year");
  if (p.end_year - p.start_year > 100) throw std::invalid_argument("plan years: more than 100 years");
  const bool joint = p.filing.status == FilingStatus::MarriedJoint;
  if (p.people.size() != (joint ? 2u : 1u)) {
    throw std::invalid_argument(joint ? "a joint plan needs two people" : "a plan not filed jointly has one person");
  }
  int deaths = 0;
  for (const auto& person : p.people) {
    require_non_negative(person.name + ".traditional_balance", person.traditional_balance);
    require_non_negative(person.name + ".roth_balance", person.roth_balance);
    require_non_negative(person.name + ".social_security_annual", person.social_security_annual);
    require_non_negative(person.name + ".qcd_annual", person.qcd_annual);
    for (const auto& [y, m] : person.planned_withdrawals) require_non_negative(person.name + ".planned_withdrawals", m);
    for (const auto& [y, m] : person.qcds) require_non_negative(person.name + ".qcds", m);
    if (person.social_security_annual > Money{} && !person.social_security_start_year) {
      throw std::invalid_argument(person.name + ": social_security_start_year is required with a benefit");
    }
    if (person.social_security_pia) {
      require_non_negative(person.name + ".social_security_pia", *person.social_security_pia);
      if (person.social_security_pia->cents() % 10 != 0) {
        throw std::invalid_argument(person.name + ".social_security_pia: a multiple of 10 cents (as SSA computes it)");
      }
      if (person.social_security_annual != Money{} || person.social_security_start_year) {
        throw std::invalid_argument(person.name +
                                    ": social_security_pia replaces social_security_annual and social_security_start_year");
      }
      if (!person.social_security_claim_age) {
        throw std::invalid_argument(person.name + ": social_security_claim_age is required with social_security_pia");
      }
    } else if (person.social_security_claim_age) {
      throw std::invalid_argument(person.name + ": social_security_claim_age needs social_security_pia");
    }
    if (person.survivor_benefit_age && *person.survivor_benefit_age < AgeYM{60, 0}) {
      throw std::invalid_argument(person.name + ".survivor_benefit_age: at least 60");
    }
    if (person.marketplace_benchmark_premium) {
      require_non_negative(person.name + ".marketplace_benchmark_premium", *person.marketplace_benchmark_premium);
      if (person.marketplace_premium) require_non_negative(person.name + ".marketplace_premium", *person.marketplace_premium);
      if (!p.health_premium_growth) {
        throw std::invalid_argument("health_premium_growth is required with marketplace_benchmark_premium");
      }
    } else if (person.marketplace_premium || person.marketplace_from) {
      throw std::invalid_argument(person.name + ": marketplace_premium and marketplace_from need marketplace_benchmark_premium");
    }
    if (person.survivor_benefit_age && !joint && !person.late_spouse) {
      throw std::invalid_argument(person.name + ".survivor_benefit_age: only in a joint plan, or with late_spouse");
    }
    if (person.late_spouse) {
      const auto& late = *person.late_spouse;
      const std::string where = person.name + ".late_spouse";
      if (joint) throw std::invalid_argument(where + ": only in a plan for one person");
      if (!person.social_security_pia) {
        throw std::invalid_argument(where + ": needs " + person.name + "'s own social_security_pia (0 without a record)");
      }
      require_non_negative(where + ".social_security_pia", late.pia);
      if (late.pia.cents() % 10 != 0) {
        throw std::invalid_argument(where + ".social_security_pia: a multiple of 10 cents (as SSA computes it)");
      }
      if (late.death < late.birth) throw std::invalid_argument(where + ".death_date: before birth_date");
      if (late.death.year >= p.start_year) {
        throw std::invalid_argument(where + ".death_date: before start_year (for a later death, plan for two people "
                                    "with a death_date)");
      }
      if (late.claim_age && YearMonth{late.death.year, late.death.month} < month_reaching(late.birth, *late.claim_age)) {
        throw std::invalid_argument(where + ".social_security_claim_age: after the death (leave it out if they "
                                    "hadn't claimed)");
      }
    }
    if (person.death_date) {
      ++deaths;
      if (!joint) throw std::invalid_argument(person.name + ".death_date: only for a joint plan (end a single plan with end_year)");
      if (person.death_date->year < p.start_year) {
        throw std::invalid_argument(person.name + ".death_date: before start_year (start the plan as the survivor)");
      }
    }
    if (person.retirement_date && *person.retirement_date < person.birth) {
      throw std::invalid_argument(person.name + ".retirement_date: before birth_date");
    }
    if (person.medicare_start_month && !person.medicare_start_year) {
      throw std::invalid_argument(person.name + ".medicare_start_month: needs medicare_start_year");
    }
    if (person.medicare_start_month && (*person.medicare_start_month < 1 || *person.medicare_start_month > 12)) {
      throw std::invalid_argument(person.name + ".medicare_start_month: 1 to 12");
    }
    if (person.medicare_start_year && person.defer_medicare_until_retirement) {
      throw std::invalid_argument(person.name +
                                  ": give medicare_start_year or defer_medicare_until_retirement, not both");
    }
    if (person.defer_medicare_until_retirement && !person.retirement_date) {
      throw std::invalid_argument(person.name + ".defer_medicare_until_retirement: needs retirement_date");
    }
    if (person.medicare_start_year) {
      const YearMonth usual = medicare_start(person.birth);
      const YearMonth given{*person.medicare_start_year, person.medicare_start_month.value_or(1)};
      if (given < usual) {
        throw std::invalid_argument(person.name + ".medicare_start_year: before Medicare eligibility at 65 (" +
                                    usual.to_string() + ")");
      }
    }
    check_yearly_amount(person.name + ".wages", person.wages);
    check_yearly_amount(person.name + ".traditional_contribution", person.traditional_contribution);
    check_yearly_amount(person.name + ".roth_contribution", person.roth_contribution);
    check_yearly_amount(person.name + ".employer_match", person.employer_match);
    for (int year = p.start_year; year <= p.end_year; ++year) {
      const int months = working_months(person, year);
      const Money w = working_amount(person.wages, year, months);
      const Money ct = working_amount(person.traditional_contribution, year, months);
      const Money cr = working_amount(person.roth_contribution, year, months);
      if (ct + cr > w) {
        throw std::invalid_argument(person.name + ": traditional_contribution + roth_contribution exceeds wages in " +
                                    std::to_string(year));
      }
    }
    if (person.pension_lump_sum) {
      const auto& pls = *person.pension_lump_sum;
      require_non_negative(person.name + ".pension_lump_sum.amount", pls.amount);
      if (pls.year < p.start_year || pls.year > p.end_year) {
        throw std::invalid_argument(person.name + ".pension_lump_sum.year: must be within plan years " +
                                    std::to_string(p.start_year) + "-" + std::to_string(p.end_year));
      }
      if (person.death_date && pls.year > person.death_date->year) {
        throw std::invalid_argument(person.name + ".pension_lump_sum.year: after death_date");
      }
      if (pls.crediting_rate < Decimal{}) {
        throw std::invalid_argument(person.name + ".pension_lump_sum.crediting_rate must not be negative");
      }
      if (pls.as_of_year) {
        if (*pls.as_of_year > pls.year) {
          throw std::invalid_argument(person.name + ".pension_lump_sum.as_of_year: after rollover year");
        }
        if (pls.year - *pls.as_of_year > 100) {
          throw std::invalid_argument(person.name + ".pension_lump_sum.as_of_year: more than 100 years before rollover year");
        }
      }
    }
    if (person.traditional_return) {
      require_rate(person.name + ".traditional_return", *person.traditional_return);
    }
    if (person.roth_return) {
      require_rate(person.name + ".roth_return", *person.roth_return);
    }
    require_share(person.name + ".traditional_stock_share", person.traditional_stock_share);
    require_share(person.name + ".roth_stock_share", person.roth_stock_share);
    require_non_negative(person.name + ".rule_of_55_balance", person.rule_of_55_balance);
    if (person.rule_of_55_balance > person.traditional_balance) {
      throw std::invalid_argument(person.name + ".rule_of_55_balance: exceeds traditional_balance");
    }
    if (person.separation_year && *person.separation_year < person.birth.year) {
      throw std::invalid_argument(person.name + ".separation_year: before birth_date");
    }
    if (person.roth_contribution_basis) {
      require_non_negative(person.name + ".roth_contribution_basis", *person.roth_contribution_basis);
      if (*person.roth_contribution_basis > person.roth_balance) {
        throw std::invalid_argument(person.name + ".roth_contribution_basis: exceeds roth_balance");
      }
    }
    if (person.sepp) {
      const auto& sp = *person.sepp;
      if (sp.start_year < person.birth.year) {
        throw std::invalid_argument(person.name + ".sepp.start_year: before birth_date");
      }
      require_non_negative(person.name + ".sepp.annual_amount", sp.annual_amount);
      if (sp.method == SeppMethod::Fixed && sp.annual_amount <= Money{}) {
        throw std::invalid_argument(person.name + ".sepp.annual_amount: required and positive for fixed SEPP");
      }
      if (sp.initial_balance) {
        require_non_negative(person.name + ".sepp.initial_balance", *sp.initial_balance);
      }
      if (sp.interest_rate) {
        if (*sp.interest_rate < Decimal{} || *sp.interest_rate > Decimal::parse("0.20")) {
          throw std::invalid_argument(person.name + ".sepp.interest_rate: must be between 0 and 0.20");
        }
      }
    }
  }
  if (deaths > 1) throw std::invalid_argument("death_date: at most one person (end the plan with end_year)");
  if (joint && p.people[0].social_security_pia.has_value() != p.people[1].social_security_pia.has_value()) {
    throw std::invalid_argument("social_security_pia: give it for both people or neither (spouse's and survivor "
                                "benefits need both)");
  }
  if (p.survivor_filing_status != FilingStatus::Single &&
      p.survivor_filing_status != FilingStatus::QualifyingSurvivingSpouse) {
    throw std::invalid_argument("survivor_filing_status: single or qss");
  }
  const auto& r = p.recurring;
  check_yearly_amount("recurring_income.wages", r.wages);
  check_yearly_amount("recurring_income.taxable_interest", r.taxable_interest);
  check_yearly_amount("recurring_income.us_government_interest", r.us_government_interest);
  check_yearly_amount("recurring_income.tax_exempt_interest", r.tax_exempt_interest);
  check_yearly_amount("recurring_income.tax_exempt_interest_wi_exempt", r.tax_exempt_interest_wi_exempt);
  check_yearly_amount("recurring_income.pensions_annuities", r.pensions_annuities);
  check_yearly_amount("recurring_income.other_ordinary_income", r.other_ordinary_income);
  check_yearly_amount("recurring_income.adjustments", r.adjustments);
  check_yearly_amount("recurring_income.ordinary_dividends", r.ordinary_dividends);
  check_yearly_amount("recurring_income.qualified_dividends", r.qualified_dividends);
  // Recurring gains arrive as cash each year, so they cannot be losses.
  check_yearly_amount("recurring_income.long_term_capital_gains", r.long_term_capital_gains);
  check_yearly_amount("recurring_income.short_term_capital_gains", r.short_term_capital_gains);
  for (int year = p.start_year; year <= p.end_year; ++year) {
    if (r.us_government_interest.for_year(year) > r.taxable_interest.for_year(year)) {
      throw std::invalid_argument("recurring_income.us_government_interest exceeds taxable_interest in " +
                                  std::to_string(year));
    }
    if (r.tax_exempt_interest_wi_exempt.for_year(year) > r.tax_exempt_interest.for_year(year)) {
      throw std::invalid_argument("recurring_income.tax_exempt_interest_wi_exempt exceeds tax_exempt_interest in " +
                                  std::to_string(year));
    }
    if (r.qualified_dividends.for_year(year) > r.ordinary_dividends.for_year(year)) {
      throw std::invalid_argument("recurring_income.qualified_dividends exceeds ordinary_dividends in " +
                                  std::to_string(year));
    }
  }
  const auto& lc = p.capital_loss_carryover;
  require_non_negative("capital_loss_carryover.short_term", lc.short_term);
  require_non_negative("capital_loss_carryover.long_term", lc.long_term);
  require_non_negative("capital_loss_carryover.wi_short_term", lc.wi_short_term);
  require_non_negative("capital_loss_carryover.wi_long_term", lc.wi_long_term);
  if (p.state && !is_supported_state(*p.state)) {
    throw std::invalid_argument("state: unsupported jurisdiction \"" + *p.state +
                                "\" (supported: us-wi, us-az, us-fl, us-tn, us-tx)");
  }
  for (const int y : p.ssa44_override_years) {
    if (y < p.start_year || y > p.end_year) {
      throw std::invalid_argument("ssa44_override_years: " + std::to_string(y) + " is not a plan year (" +
                                  std::to_string(p.start_year) + "-" + std::to_string(p.end_year) + ")");
    }
  }
  const auto& c = p.conversions;
  if (c.kind == ConversionStrategy::Kind::FillBracket && c.fill_rate.is_zero()) {
    throw std::invalid_argument("conversions.fill_rate is required");
  }
  for (const auto& [y, m] : c.fixed_by_year) require_non_negative("conversions.fixed_by_year", m);
  if (c.max_irmaa_tier && *c.max_irmaa_tier < 0) throw std::invalid_argument("conversions.max_irmaa_tier < 0");
  if (c.source) {
    const std::string& src = *c.source;
    const bool strategy = src == "primary_first" || src == "older_first" || src == "younger_first" || src == "largest_first";
    const bool named = src == "primary" || (p.people.size() == 2 && src == "spouse") ||
                       std::any_of(p.people.begin(), p.people.end(), [&](const PlanPerson& x) { return x.name == src; });
    if (!strategy && !named) {
      std::string names;
      for (const auto& x : p.people) names += ", \"" + x.name + "\"";
      throw std::invalid_argument("conversions.source: \"" + src +
                                  "\" (expected primary_first, older_first, younger_first, largest_first, primary" +
                                  (p.people.size() == 2 ? ", spouse" : "") + ", or a person's name" + names + ")");
    }
  }
  if (p.inflation && !(Decimal::parse("-1") < *p.inflation)) throw std::invalid_argument("inflation must be above -1");
  for (const auto& [y, rate] : p.inflation_by_year) {
    if (y < p.start_year || y > p.end_year) {
      throw std::invalid_argument("inflation_by_year " + std::to_string(y) + ": not a plan year");
    }
    if (!(Decimal::parse("-0.5") < rate) || Decimal::from_int(1) < rate) {
      throw std::invalid_argument("inflation_by_year " + std::to_string(y) + ": above -50% and at most 100%");
    }
  }
  const auto& wl = p.withdrawal_limits;
  if (wl.any() && !p.spending) throw std::invalid_argument("withdrawal_limits need spending (use \"0\" for none)");
  if (wl.max_irmaa_tier && *wl.max_irmaa_tier < 0) throw std::invalid_argument("withdrawal_limits.max_irmaa_tier < 0");
  if (wl.max_aca_income_percent && *wl.max_aca_income_percent < 100) {
    throw std::invalid_argument("withdrawal_limits.max_aca_income_percent: at least 100 (no credit below 100%)");
  }
  if (c.max_aca_income_percent && *c.max_aca_income_percent < 100) {
    throw std::invalid_argument("conversions.max_aca_income_percent: at least 100 (no credit below 100%)");
  }
  if (p.deductions) {
    const auto& d = *p.deductions;
    check_yearly_amount("deductions.medical_expenses", d.medical_expenses);
    check_yearly_amount("deductions.medical_insurance_premiums", d.medical_insurance_premiums);
    check_yearly_amount("deductions.property_tax", d.property_tax);
    check_yearly_amount("deductions.mortgage_interest", d.mortgage_interest);
    check_yearly_amount("deductions.charitable_gifts", d.charitable_gifts);
    const auto check_carryover = [&](const std::vector<CharitableCarryover>& carryover, const std::string& what) {
      for (const auto& gift : carryover) {
        require_non_negative(what, gift.amount);
        if (gift.year >= p.start_year || gift.year < p.start_year - 5) {
          throw std::invalid_argument(what + ": " + std::to_string(gift.year) +
                                      " is not one of the 5 years before start_year");
        }
      }
    };
    check_carryover(d.charitable_carryover, "deductions.charitable_carryover");
    if (d.wi_mortgage_interest) {
      if (p.state != std::optional<std::string>("us-wi")) throw std::invalid_argument("deductions.wi_mortgage_interest needs state us-wi");
      check_yearly_amount("deductions.wi_mortgage_interest", *d.wi_mortgage_interest);
    }
    if (d.wi_charitable_carryover) {
      if (p.state != std::optional<std::string>("us-wi") && !d.wi_charitable_carryover->empty()) {
        throw std::invalid_argument("deductions.wi_charitable_carryover needs state us-wi");
      }
      check_carryover(*d.wi_charitable_carryover, "deductions.wi_charitable_carryover");
    }
    if (d.growth && !(Decimal::parse("-1") < *d.growth)) {
      throw std::invalid_argument("deductions.growth must be above -1");
    }
  }
  if (p.wisconsin_credits) {
    if (p.state != std::optional<std::string>("us-wi")) {
      throw std::invalid_argument("wisconsin_credits need state \"us-wi\"");
    }
    const auto& wc = *p.wisconsin_credits;
    check_yearly_amount("wisconsin_credits.rent", wc.rent);
    if (wc.growth && !(Decimal::parse("-1") < *wc.growth)) {
      throw std::invalid_argument("wisconsin_credits.growth must be above -1");
    }
  }
  if (p.spending) {
    require_non_negative("spending", *p.spending);
  } else if (p.cash_balance != Money{} || !p.cash_return.is_zero() || !p.spending_growth.is_zero()) {
    throw std::invalid_argument("cash_balance, cash_return and spending_growth need spending (use \"0\" for none)");
  }
  if (p.spending_guardrails) {
    if (!p.spending) throw std::invalid_argument("spending_guardrails need spending");
    const Decimal one = Decimal::from_int(1);
    const auto& g = *p.spending_guardrails;
    if (!(Decimal{} < g.band && g.band < one)) throw std::invalid_argument("spending_guardrails.band: above 0 and below 1");
    if (!(Decimal{} < g.adjustment && g.adjustment < one)) {
      throw std::invalid_argument("spending_guardrails.adjustment: above 0 and below 1");
    }
  }
  require_non_negative("cash_balance", p.cash_balance);
  if (p.ending_traditional_tax_rate) require_rate("ending_traditional_tax_rate", *p.ending_traditional_tax_rate);
  require_rate("ending_capital_gains_tax_rate", p.ending_capital_gains_tax_rate);
  if (p.heir_marginal_rate) require_rate("heir_marginal_rate", *p.heir_marginal_rate);
  if (!p.cash_buckets.empty()) {
    if (p.cash_balance != Money{} || !p.cash_return.is_zero()) {
      throw std::invalid_argument("specify either cash_balance/cash_return or cash_buckets, not both");
    }
    if (!p.spending) throw std::invalid_argument("cash_buckets need spending (use \"0\" for none)");
    std::set<std::string> names;
    for (const auto& b : p.cash_buckets) {
      if (b.name.empty()) throw std::invalid_argument("cash_buckets: bucket name must not be empty");
      if (!names.insert(b.name).second) {
        throw std::invalid_argument("cash_buckets: duplicate bucket name \"" + b.name + "\"");
      }
      const std::string w = "cash_buckets." + b.name + ".";
      require_non_negative(w + "balance", b.balance);
      if (!(Decimal::parse("-1") < b.interest_rate)) {
        throw std::invalid_argument(w + "interest_rate must be above -1");
      }
      if (b.tax_treatment == BucketTaxTreatment::TaxableEquity) {
        throw std::invalid_argument(w + "tax_treatment: cash buckets support ordinary, treasury, municipal, or i_bond "
                                        "(use brokerage_buckets for taxable_equity)");
      }
      if (b.state_tax_exempt && b.tax_treatment != BucketTaxTreatment::Municipal) {
        throw std::invalid_argument(w + "state_tax_exempt: only applies to municipal buckets "
                                        "(treasury and i_bond buckets are always state tax-exempt)");
      }
      require_non_negative(w + "accrued_interest", b.accrued_interest);
      if (b.accrued_interest > Money{} && b.tax_treatment != BucketTaxTreatment::IBond) {
        throw std::invalid_argument(w + "accrued_interest: only applies to i_bond buckets");
      }
      if (b.accrued_interest > b.balance) {
        throw std::invalid_argument(w + "accrued_interest: cannot exceed balance");
      }
    }
  }
  if (p.brokerage && !p.brokerage_buckets.empty()) {
    throw std::invalid_argument("specify either brokerage or brokerage_buckets, not both");
  }
  if (p.estate) {
    require_non_negative("estate.other_assets", p.estate->other_assets);
    require_non_negative("estate.unused_exclusion_from_spouse", p.estate->unused_exclusion_from_spouse);
    if (!(Decimal::parse("-1") < p.estate->growth)) throw std::invalid_argument("estate.growth must be above -1");
    if (p.estate->unused_exclusion_from_spouse != Money{} && p.people.size() != 1) {
      throw std::invalid_argument(
          "estate.unused_exclusion_from_spouse: only for a one-person plan (a couple's is figured at the death)");
    }
    require_non_negative("estate.debts_and_expenses", p.estate->debts_and_expenses);
    require_non_negative("estate.charitable_bequest", p.estate->charitable_bequest);
    if (p.estate->charitable_share < Decimal{} || Decimal::parse("1") < p.estate->charitable_share) {
      throw std::invalid_argument("estate.charitable_share must be from 0 to 1");
    }
    for (const auto& [who, amount] : p.estate->prior_taxable_gifts) {
      bool known = false;
      for (const auto& person : p.people) known = known || person.name == who;
      if (!known) throw std::invalid_argument("estate.prior_taxable_gifts: \"" + who + "\" is not one of the people");
      require_non_negative("estate.prior_taxable_gifts." + who, amount);
    }
  }
  if (p.brokerage) {
    const Brokerage& b = *p.brokerage;
    if (!p.spending) throw std::invalid_argument("brokerage needs spending (use \"0\" for none)");
    require_non_negative("brokerage.balance", b.balance);
    require_non_negative("brokerage.basis", b.basis);
    if (b.dividend_yield < Decimal{}) throw std::invalid_argument("brokerage.dividend_yield must not be negative");
    require_rate("brokerage.qualified_share", b.qualified_share);
    if (!(Decimal::parse("-1") < b.price_return)) throw std::invalid_argument("brokerage.price_return must be above -1");
    require_share("brokerage.stock_share", b.stock_share);
    for (const auto& [y, m] : b.planned_sales) require_non_negative("brokerage.planned_sales", m);
    if (deaths > 0 && b.balance > Money{} && !b.step_up_at_death) {
      throw std::invalid_argument(
          "brokerage.step_up_at_death is required with a death_date: half (joint tenancy), full (community or "
          "Wisconsin marital property) or none");
    }
    validate_lots("brokerage.", b.lots, b.harvest, p.start_year);
  }
  if (!p.brokerage_buckets.empty()) {
    if (!p.spending) throw std::invalid_argument("brokerage_buckets need spending (use \"0\" for none)");
    std::set<std::string> names;
    for (const auto& b : p.brokerage_buckets) {
      if (b.name.empty()) throw std::invalid_argument("brokerage_buckets: bucket name must not be empty");
      if (!names.insert(b.name).second) {
        throw std::invalid_argument("brokerage_buckets: duplicate bucket name \"" + b.name + "\"");
      }
      const std::string w = "brokerage_buckets." + b.name + ".";
      require_non_negative(w + "balance", b.balance);
      require_non_negative(w + "basis", b.basis);
      if (b.tax_treatment == BucketTaxTreatment::IBond) {
        throw std::invalid_argument(w + "tax_treatment: i_bond is only supported in cash_buckets");
      }
      if (b.dividend_yield < Decimal{}) throw std::invalid_argument(w + "dividend_yield must not be negative");
      if (b.tax_treatment == BucketTaxTreatment::TaxableEquity) {
        require_rate(w + "qualified_share", b.qualified_share);
        validate_lots(w, b.lots, b.harvest, p.start_year);
      } else if (b.lot_method != LotMethod::Average || !b.lots.empty() || b.harvest.any()) {
        throw std::invalid_argument(w + "lot_method, lots and harvesting: only for taxable_equity buckets");
      }
      if (!(Decimal::parse("-1") < b.price_return)) {
        throw std::invalid_argument(w + "price_return must be above -1");
      }
      require_share(w + "stock_share", b.stock_share);
      if (b.stock_share && b.tax_treatment != BucketTaxTreatment::TaxableEquity) {
        throw std::invalid_argument(w + "stock_share: only for taxable_equity buckets (the stress test leaves the "
                                        "others at their own rates)");
      }
      if (b.state_tax_exempt && b.tax_treatment != BucketTaxTreatment::Municipal) {
        throw std::invalid_argument(w + "state_tax_exempt: only applies to municipal buckets "
                                        "(treasury buckets are always state tax-exempt)");
      }
      if (deaths > 0 && b.balance > Money{} && !b.step_up_at_death) {
        throw std::invalid_argument(
            w + "step_up_at_death is required with a death_date: half (joint tenancy), full (community or "
                "Wisconsin marital property) or none");
      }
    }
  }
  if ((!p.mortgages.empty() || !p.life_events.empty()) && !p.spending) {
    throw std::invalid_argument("mortgages and life_events need spending (use \"0\" for none)");
  }
  for (std::size_t i = 0; i < p.mortgages.size(); ++i) {
    validate_mortgage_terms("mortgages[" + std::to_string(i) + "].", p.mortgages[i]);
  }
  for (std::size_t i = 0; i < p.life_events.size(); ++i) {
    const auto& ev = p.life_events[i];
    const std::string w = "life_events[" + std::to_string(i) + "].";
    if (ev.year < 1900 || ev.year > 2200) throw std::invalid_argument(w + "year must be between 1900 and 2200");
    require_non_negative(w + "amount", ev.amount);
    require_non_negative(w + "purchase_price", ev.purchase_price);
    require_non_negative(w + "down_payment", ev.down_payment);
    require_non_negative(w + "closing_costs", ev.closing_costs);
    require_non_negative(w + "sale_price", ev.sale_price);
    require_non_negative(w + "adjusted_basis", ev.adjusted_basis);
    require_non_negative(w + "selling_costs", ev.selling_costs);
    if (ev.mortgage) validate_mortgage_terms(w + "mortgage.", *ev.mortgage);
    if (ev.kind == LifeEventKind::Gift) {
      if (ev.donees < 1) throw std::invalid_argument(w + "donees must be at least 1");
      if (!ev.donor.empty()) {
        const PlanPerson* giver = nullptr;
        for (const auto& person : p.people) {
          if (person.name == ev.donor) giver = &person;
        }
        if (!giver) throw std::invalid_argument(w + "donor: \"" + ev.donor + "\" is not one of the people");
        if (giver->death_date && ev.year > giver->death_date->year) {
          throw std::invalid_argument(w + "donor: " + ev.donor + " has died by " + std::to_string(ev.year));
        }
      }
    } else if (ev.donees != 1 || !ev.donor.empty()) {
      throw std::invalid_argument(w + "donees and donor are only for a gift");
    }
  }
  for (const auto& [y, yr] : p.returns_by_year) {
    const Decimal minus_one = Decimal::parse("-1");
    if (!(minus_one < yr.investment) || !(minus_one < yr.cash) || !(minus_one < yr.brokerage_price)) {
      throw std::invalid_argument("returns_by_year " + std::to_string(y) + ": every return must be above -1");
    }
    const auto check_each = [&minus_one](int in_year, const std::vector<Decimal>& rates, std::size_t count) {
      if (!rates.empty() && rates.size() != count) {
        throw std::invalid_argument("returns_by_year " + std::to_string(in_year) + ": one return for each account");
      }
      for (const Decimal& each : rates) {
        if (!(minus_one < each)) {
          throw std::invalid_argument("returns_by_year " + std::to_string(in_year) + ": every return must be above -1");
        }
      }
    };
    check_each(y, yr.traditional, p.people.size());
    check_each(y, yr.roth, p.people.size());
    check_each(y, yr.brokerage_buckets, p.brokerage_buckets.size());
  }
}

namespace {

// Deductible expenses given as start-year amounts, grown each year.
struct ExpenseAmounts {
  Money medical_expenses, medical_insurance_premiums, property_tax, mortgage_interest, charitable_gifts;
  Money wi_mortgage_interest;
};

// What one year hands the next: the account balances, the carryovers, the
// Social Security earnings test so far, and whether recurring wages have
// been noted. A Form SSA-44 year is figured
// more than once from the same start, so it saves and restores these.
struct Carried {
  std::vector<Money> traditional, roth;
  std::vector<Money> rule_of_55_bal, roth_basis, sepp_bal;
  std::vector<std::optional<Money>> sepp_fixed_amount;
  Money cash, brokerage, basis;
  std::vector<Money> cash_bal, cash_deferred;  // cash buckets: balance, I-bond interest not yet taxed
  std::vector<Money> brok_bal, brok_basis;     // brokerage buckets
  Lots lots;                                   // the brokerage account's tax lots
  std::vector<Lots> brok_lots;                 // each brokerage bucket's
  CapitalLossCarryovers carry;
  std::vector<CharitableCarryover> gift_carry;
  std::vector<CharitableCarryover> wi_gift_carry;  // Wisconsin's own
  // Earnings test, by person: benefits withheld by month (December's
  // reaches the next year's payments), months withheld before full
  // retirement age (404.412), and whether the grace year has come (404.435).
  std::vector<std::map<YearMonth, std::optional<Money>>> withheld;  // nullopt: the whole month
  std::vector<int> withheld_months;  // of the person's own benefit
  // The same for a survivor benefit, whose reduction is adjusted at 62 too.
  std::vector<int> survivor_withheld, survivor_withheld_before_62;
  std::vector<bool> grace_year_seen;
  bool earnings_test_noted = false;  // recurring wages with benefits before full retirement age
  std::vector<ActiveMortgage> active_mortgages;  // real estate: mortgages still owed
};

// The year's rules and returns: the same for every try at a Form SSA-44 year.
struct YearSetup {
  int year = 0;
  YearReturns rates;
  bool has_year_returns = false;  // returns_by_year lists the year
  const RuleSet* fed_set = nullptr;
  const RuleSet* state_set = nullptr;  // null without a state
  bool ssa44 = false;                  // Form SSA-44: IRMAA from this year's own MAGI
  bool cola_published = false;
  // On a later try at an SSA-44 year: this year's MAGI record, as the try
  // before ended with, that IRMAA is figured from.
  std::optional<MagiRecord> ssa44_assumed;
};

// The year's returns for a household (YearPass::returns).
struct Returns {
  HouseholdTaxes taxes;
  std::optional<PremiumTaxCredit> ptc;
  Money health;  // Marketplace premiums less the credit
};

// Pro-rata federal ordinary interest recognized when redeeming `drawn` from
// an I-bond bucket with total value `avail` and accrued deferred interest
// `deferred` (standard TreasuryDirect partial-redemption rule).
Money ibond_redeemed_for(Money drawn, Money avail, Money deferred) {

  if (drawn <= Money{} || avail <= Money{} || deferred <= Money{}) return Money{};
  if (drawn >= avail) return deferred;
  const detail::i128 num = static_cast<detail::i128>(deferred.cents()) * drawn.cents();
  return Money::from_cents(detail::to_i64(detail::round_div(num, avail.cents())));
}

class YearPass;

// A plan's run: what is set up once, what grows each year, and what one
// year carries to the next. Each year is figured by a YearPass (more than
// one, for a Form SSA-44 year).
class PlanRun {
 public:
  PlanRun(const Plan& plan, RulesCache& rules, Trace* trace);
  PlanResult run();

 private:
  friend class YearPass;

  void run_year(int year);
  bool grow_amounts(const RuleSet& fed_set, const Rules& fed);
  Money accounts_total() const;
  void spending_guardrails(int year);
  // A rule set for a year, with inflation_by_year when it changes it.
  const RuleSet& rule_set(const std::string& jurisdiction, int year);
  // A growth rate into `year`, shifted by the inflation of the year before
  // when inflation_by_year gives it.
  Decimal shifted(const Decimal& rate, int year) const;
  PlanYear settle_ssa44_year(YearSetup& setup, const Rules& fed);
  void gifts(int year, const RuleSet& fed_set, const Rules& fed, PlanYear& out);
  void estate_tax(int year, const RuleSet& fed_set, const Rules& fed, PlanYear& out);
  void add_to_totals(PlanYear out);

  const Plan& plan;
  RulesCache& rules;
  Trace* trace;
  const std::size_t n;
  PlanResult result;

  // A death in the plan.
  std::optional<std::size_t> deceased;
  int death_year = 0;

  // Benefits from a PIA (social_security_pia): the PIA with COLAs, when
  // old-age benefits start, and when survivor benefits start. Set up in the
  // first year. A late spouse (PlanPerson::late_spouse) is one more entry
  // of pia and entitlement, after the people.
  bool by_pia = false;
  std::vector<Money> pia;
  std::vector<YearMonth> entitlement;
  std::vector<YearMonth> survivor_start;
  YearMonth death_month{};
  std::vector<Money> ss;  // social_security_annual, with COLAs

  std::map<int, MagiRecord> magi;  // by tax year: on record, then each year's own

  // Cash and brokerage buckets.
  bool multi_cash = false;
  bool multi_brokerage = false;
  std::vector<std::size_t> cash_order;  // withdrawable, in priority order
  std::size_t cash_deposit_idx = 0;     // where a surplus goes
  bool has_withdrawable_ibond = false;
  std::vector<std::size_t> brok_order;

  // rules_growth with inflation_by_year, and the rule sets it changes.
  ProjectionAssumptions growth;
  std::map<std::string, RuleSet> varying_sets;

  // Start-year amounts, grown each year.
  Money spending;
  // Guardrails: a note for the year's adjustment.
  std::string guardrail_note;
 public:
  // Each year's spending, once grown, and the accounts' total at its start;
  // and the same from the plan's run on its own returns, for guardrails.
  std::vector<std::pair<Money, Money>> path;
  const std::vector<std::pair<Money, Money>>* expected = nullptr;

 private:
  int run_year_now = 0;
  ExpenseAmounts expense_amounts;
  Decimal expense_growth;
  // Estate tax: other assets, debts and expenses, and the fixed charitable
  // bequest, grown each year; the spouse's unused exclusion, fixed at the
  // death; each person's adjusted taxable gifts so far.
  Money other_assets;
  Money estate_debts;
  Money estate_bequest;
  Money spouse_unused;
  std::vector<Money> taxable_gifts_made;
  Money rent_amount;  // Wisconsin rent
  Decimal rent_growth;
  // Marketplace premiums (monthly) at each person's start-year rating age,
  // grown each later year by health_premium_growth; age is applied per year.
  std::vector<Money> benchmark_base, premium_base;

  Carried carried;
};

// One try at one year: each step below in turn, from who files to the
// year-end balances, filling in `out`.
class YearPass {
 public:
  YearPass(PlanRun& run, const YearSetup& setup);
  PlanYear figure();

 private:
  void who_files();
  void income_from_accounts();
  void start_benefits();
  YearMonth reduction_entitlement(std::size_t i, YearMonth m) const;
  Money monthly_benefit(std::size_t i, YearMonth m) const;
  Money withheld_in(std::size_t i, YearMonth m, Money benefit) const;
  void earnings_test(std::size_t i, Money wages, int work_months);
  bool is_survivor(std::size_t i) const;
  YearMonth first_benefit_month(std::size_t i) const;
  int survivor_months_restored(std::size_t i, YearMonth m) const;
  Money survivor_monthly(std::size_t i, YearMonth m) const;
  Money annual_survivor_top_up(std::size_t i, Money own);
  void each_person();
  void life_events();
  void payroll_and_earned_income();
  void note_earnings_test();
  void irmaa();
  void medicare_premiums();
  void marketplace();
  void conversion_limits();
  BrokerageTrial brokerage_trial(Money amount) const;
  Decimal year_rate_of_bucket(std::size_t i) const;
  std::size_t deposit_bucket() const;
  std::optional<Brokerage::StepUp> step_up_this_year(const std::optional<Brokerage::StepUp>& step) const;
  Returns returns(HouseholdYear h, bool traced) const;
  HouseholdTax search_federal(const HouseholdYear& h) const;
  Money early_penalty_for(Money x, const std::vector<Money>& roth_w, Money* roth_earnings_out = nullptr) const;
  Money net(Money x, Money s, const Evaluation& e) const;
  Evaluation eval_once(Money x, Money s, Money ibond_int, bool traced) const;
  Evaluation evaluate(Money x, Money s, bool traced) const;
  void fund_spending();
  Evaluation settle_returns();
  void note_returns(const Evaluation& e);
  void carry_over();
  void move_money(const Evaluation& e);
  void brokerage_year_end();
  void account_balances();

  // From the run.
  PlanRun& owner;
  const Plan& plan;
  Trace* trace;
  const std::size_t n;
  const std::optional<std::size_t>& deceased;
  const int death_year;
  const bool by_pia;
  const std::vector<Money>& pia;
  std::vector<YearMonth>& entitlement;
  std::vector<YearMonth>& survivor_start;
  YearMonth& death_month;
  const std::vector<Money>& ss;
  std::map<int, MagiRecord>& magi;
  const bool multi_cash;
  const bool multi_brokerage;
  const std::vector<std::size_t>& cash_order;
  const std::size_t cash_deposit_idx;
  const bool has_withdrawable_ibond;
  const std::vector<std::size_t>& brok_order;
  const Money spending;
  const ExpenseAmounts& expense_amounts;
  const Money rent_amount;
  const std::vector<Money>& benchmark_base;
  const std::vector<Money>& premium_base;
  const RecurringIncomePlan& recurring;
  const ConversionStrategy& c;

  // Carried from year to year: this pass changes them.
  std::vector<Money>& traditional;
  std::vector<Money>& roth;
  std::vector<Money>& rule_of_55_bal;
  std::vector<Money>& roth_basis;
  std::vector<Money>& sepp_bal;
  std::vector<std::optional<Money>>& sepp_fixed_amount;
  Money& cash;
  Money& brokerage;
  Money& basis;
  std::vector<Money>& cash_bal;
  std::vector<Money>& cash_deferred;
  std::vector<Money>& brok_bal;
  std::vector<Money>& brok_basis;
  Lots& lots;
  std::vector<Lots>& brok_lots;
  CapitalLossCarryovers& carry;
  std::vector<CharitableCarryover>& gift_carry;
  std::vector<CharitableCarryover>& wi_gift_carry;
  std::vector<std::map<YearMonth, std::optional<Money>>>& withheld;
  std::vector<int>& withheld_months;
  std::vector<int>& survivor_withheld;
  std::vector<int>& survivor_withheld_before_62;
  std::vector<bool>& grace_year_seen;
  bool& earnings_test_noted;
  std::vector<ActiveMortgage>& active_mortgages;
  Money brokerage_deposits_after_sale;  // life events: money put into brokerage this year

  // The year.
  const int year;
  const YearReturns rates;
  const bool has_year_returns;
  const RuleSet& fed_set;
  const Rules fed;
  const RuleSet* const state_set;
  const bool ssa44;
  const std::optional<MagiRecord> ssa44_assumed;

  // Figured step by step.
  PlanYear out;
  bool widowed = false;
  std::vector<std::size_t> order;  // living people, primary (or survivor) first
  Filing filing;
  HouseholdYear h0;
  Money spendable_cash_interest;
  Money withdrawable_cash;
  std::vector<Money> cash_avail;
  std::vector<Money> def_avail;
  Money cash_in;
  std::vector<Money> room;  // traditional left after this year's base withdrawals
  std::vector<bool> under_59_half;
  std::vector<Money> rule_of_55_cap;
  std::vector<Money> sepp_sched;
  std::vector<Money> roth_withdraw_trial;
  std::array<CoverageMonth, 12> coverage{};
  bool covered = false;
  int family_size = 1;
  bool in_window = false;
  std::optional<Money> top;
  Money room_total;
  Money gross_premiums;
  // Roth withdrawals are not taxed, but they are household income for
  // Wisconsin's homestead credit; set once the year's Roth need is known.
  Money roth_income;
  Money extra;  // spending withdrawal from traditional accounts
  // A planned sale is the least the year sells; spending can raise it.
  Money sale;
  Money harvest_gain_target;  // the settled evaluation's gain harvest
  bool limit_already_passed = false;  // by income and any planned sale, before more is drawn
};

// ---------------------------------------------------------------- PlanRun

PlanRun::PlanRun(const Plan& the_plan, RulesCache& the_rules, Trace* the_trace)
    : plan(the_plan), rules(the_rules), trace(the_trace), n(the_plan.people.size()) {
  growth = plan.rules_growth;
  growth.inflation_by_year = plan.inflation_by_year;
  growth.assumed_inflation = plan.inflation.value_or(plan.rules_growth.cpi_u);
  by_pia = !plan.people.empty() && plan.people[0].social_security_pia.has_value();
  pia.resize(n);
  entitlement.resize(n);
  survivor_start.resize(n);
  for (std::size_t i = 0; i < n; ++i) pia[i] = plan.people[i].social_security_pia.value_or(Money{});
  if (n == 1 && plan.people[0].late_spouse) {
    pia.push_back(plan.people[0].late_spouse->pia);
    entitlement.push_back(YearMonth{});
  }
  carried.withheld.resize(n);
  carried.withheld_months.assign(n, 0);
  carried.survivor_withheld.assign(n, 0);
  carried.survivor_withheld_before_62.assign(n, 0);
  carried.grace_year_seen.assign(n, false);
  auto& traditional = carried.traditional;
  auto& roth = carried.roth;

  for (std::size_t i = 0; i < n; ++i) {
    const auto& p = plan.people[i];
    traditional.push_back(p.traditional_balance);
    roth.push_back(p.roth_balance);
    carried.rule_of_55_bal.push_back(p.rule_of_55_balance);
    carried.roth_basis.push_back(p.roth_contribution_basis.value_or(Money{}));
    carried.sepp_bal.push_back(p.sepp ? p.sepp->initial_balance.value_or(p.traditional_balance) : Money{});
    carried.sepp_fixed_amount.push_back(std::nullopt);
    ss.push_back(p.social_security_annual);
    if (p.death_date) {
      deceased = i;
      death_year = p.death_date->year;
    }
  }
  magi = plan.magi_history;
  multi_cash = !plan.cash_buckets.empty();
  multi_brokerage = !plan.brokerage_buckets.empty();
  auto& cash_bal = carried.cash_bal;
  auto& cash_deferred = carried.cash_deferred;
  for (const auto& b : plan.cash_buckets) {
    cash_bal.push_back(b.balance);
    cash_deferred.push_back(b.tax_treatment == BucketTaxTreatment::IBond ? b.accrued_interest : Money{});
  }
  for (std::size_t i : priority_order(plan.cash_buckets)) {
    if (!plan.cash_buckets[i].exclude_from_withdrawals) cash_order.push_back(i);
  }
  if (multi_cash) {
    bool found_deposit = false;
    for (std::size_t i = 0; i < plan.cash_buckets.size(); ++i) {
      if (!plan.cash_buckets[i].exclude_from_withdrawals &&
          plan.cash_buckets[i].tax_treatment != BucketTaxTreatment::IBond) {
        cash_deposit_idx = i;
        found_deposit = true;
        break;
      }
    }
    if (!found_deposit && !cash_order.empty()) cash_deposit_idx = cash_order[0];
  }
  for (std::size_t i : cash_order) {
    if (plan.cash_buckets[i].tax_treatment == BucketTaxTreatment::IBond) {
      has_withdrawable_ibond = true;
      break;
    }
  }
  auto& brok_bal = carried.brok_bal;
  auto& brok_basis = carried.brok_basis;
  for (const auto& b : plan.brokerage_buckets) {
    brok_bal.push_back(b.balance);
    brok_basis.push_back(b.basis);
    carried.brok_lots.push_back(starting_lots(b.lot_method, b.lots, b.balance, b.basis));
  }
  carried.lots = plan.brokerage ? starting_lots(plan.brokerage->lot_method, plan.brokerage->lots,
                                                plan.brokerage->balance, plan.brokerage->basis)
                                : Lots{Lot{}};
  brok_order = priority_order(plan.brokerage_buckets);
  carried.cash = multi_cash ? sum(cash_bal) : plan.cash_balance;
  spending = plan.spending.value_or(Money{});
  carried.brokerage = multi_brokerage ? sum(brok_bal) : (plan.brokerage ? plan.brokerage->balance : Money{});
  carried.basis = multi_brokerage ? sum(brok_basis) : (plan.brokerage ? plan.brokerage->basis : Money{});
  carried.carry = plan.capital_loss_carryover;
  for (const auto& m : plan.mortgages) {
    if (m.principal > Money{}) carried.active_mortgages.push_back(make_active_mortgage(m));
  }
  if (plan.deductions) {
    carried.gift_carry = plan.deductions->charitable_carryover;
    carried.wi_gift_carry = plan.deductions->wi_charitable_carryover.value_or(carried.gift_carry);
  }
  expense_growth = plan.spending_growth;
  if (plan.deductions) {
    const auto& d = *plan.deductions;
    expense_amounts = {d.medical_expenses.start, d.medical_insurance_premiums.start, d.property_tax.start,
                       d.mortgage_interest.start, d.charitable_gifts.start,
                       d.wi_mortgage_interest ? d.wi_mortgage_interest->start : Money{}};
    if (d.growth) expense_growth = *d.growth;
  }
  other_assets = plan.estate ? plan.estate->other_assets : Money{};
  spouse_unused = plan.estate ? plan.estate->unused_exclusion_from_spouse : Money{};
  estate_debts = plan.estate ? plan.estate->debts_and_expenses : Money{};
  estate_bequest = plan.estate ? plan.estate->charitable_bequest : Money{};
  taxable_gifts_made.assign(n, Money{});
  if (plan.estate) {
    for (std::size_t i = 0; i < n; ++i) {
      if (auto it = plan.estate->prior_taxable_gifts.find(plan.people[i].name);
          it != plan.estate->prior_taxable_gifts.end()) {
        taxable_gifts_made[i] = it->second;
      }
    }
  }
  rent_amount = plan.wisconsin_credits ? plan.wisconsin_credits->rent.start : Money{};
  rent_growth =
      plan.wisconsin_credits && plan.wisconsin_credits->growth ? *plan.wisconsin_credits->growth : plan.spending_growth;
  benchmark_base.resize(n);
  premium_base.resize(n);
  for (std::size_t i = 0; i < n; ++i) {
    benchmark_base[i] = plan.people[i].marketplace_benchmark_premium.value_or(Money{});
    premium_base[i] = plan.people[i].marketplace_premium.value_or(benchmark_base[i]);
  }
}

PlanResult PlanRun::run() {
  for (int year = plan.start_year; year <= plan.end_year; ++year) run_year(year);
  const Carried& end = carried;
  result.ending_traditional = sum(end.traditional);
  result.ending_roth = sum(end.roth);
  result.ending_cash = end.cash;
  result.ending_brokerage = end.brokerage;
  result.ending_brokerage_basis = end.basis;
  result.ending_mortgage_balance = result.years.empty() ? Money{} : result.years.back().mortgage_balance_end;
  if (!result.years.empty()) {
    result.ending_estate = result.years.back().estate;
    result.ending_estate_tax = result.years.back().estate_tax;
    result.ending_estate_tax_on_ird = result.years.back().estate_tax_on_ird;
    result.ending_estate_charity = result.years.back().estate_charity;
  }
  if (plan.ending_traditional_tax_rate) {
    const Money unrealized = max(end.brokerage - end.basis, Money{});
    result.ending_after_tax = result.ending_cash + result.ending_roth + result.ending_traditional -
                              multiply(result.ending_traditional, *plan.ending_traditional_tax_rate) + end.brokerage -
                              multiply(unrealized, plan.ending_capital_gains_tax_rate);
  }
  return std::move(result);
}

void PlanRun::run_year(int year) {
  YearSetup setup;
  setup.year = year;
  setup.rates = YearReturns{plan.investment_return, plan.cash_return,
                            plan.brokerage ? plan.brokerage->price_return : Decimal{}};
  setup.has_year_returns = plan.returns_by_year.count(year) > 0;
  if (auto it = plan.returns_by_year.find(year); it != plan.returns_by_year.end()) setup.rates = it->second;
  const RuleSet& fed_set = rule_set("us-federal", year);
  const Rules fed = view(fed_set, trace);
  setup.fed_set = &fed_set;
  result.any_projected_rules = result.any_projected_rules || fed_set.projected_from().has_value();
  if (plan.state) {
    setup.state_set = &rule_set(*plan.state, year);
    result.any_projected_rules = result.any_projected_rules || setup.state_set->projected_from().has_value();
  }
  run_year_now = year;
  guardrail_note.clear();
  if (year > plan.start_year) setup.cola_published = grow_amounts(fed_set, fed);
  path.emplace_back(spending, accounts_total());
  if (plan.spending_guardrails) spending_guardrails(year);
  setup.ssa44 = plan.ssa44_override_years.count(year) > 0;
  PlanYear out = setup.ssa44 ? settle_ssa44_year(setup, fed) : YearPass(*this, setup).figure();
  if (!guardrail_note.empty()) out.notes.insert(out.notes.begin(), guardrail_note);
  gifts(year, fed_set, fed, out);
  estate_tax(year, fed_set, fed, out);
  add_to_totals(std::move(out));
}

// Every account at the start of the year (the end of the last).
Money PlanRun::accounts_total() const {
  return sum(carried.traditional) + sum(carried.roth) + carried.cash + carried.brokerage;
}

// Spending guardrails (Plan::spending_guardrails): this year's withdrawal
// rate (spending, once grown, over the accounts' total at the start of the
// year) against the rate the plan has that year on its own fixed returns
// (`expected`, from a run without returns_by_year or guardrails).
void PlanRun::spending_guardrails(int year) {
  const auto& g = *plan.spending_guardrails;
  if (!expected || year == plan.start_year) return;
  const auto index = static_cast<std::size_t>(year - plan.start_year);
  if (index >= expected->size()) return;
  const auto [s_exp, t_exp] = (*expected)[index];
  if (!(s_exp > Money{}) || !(t_exp > Money{})) return;
  const Money total = accounts_total();
  using detail::i128;
  // rate / expected rate = spending x t_exp / (s_exp x total), against 1 +- band.
  const i128 now = static_cast<i128>(spending.cents()) * t_exp.cents() * g.band.denominator();
  const i128 base = static_cast<i128>(s_exp.cents()) * max(total, Money{}).cents();
  const auto rate_of = [](Money s, Money t) {
    // A withdrawal rate to 0.1%.
    if (!(t > Money{})) return std::string("(no money left)");
    const i128 tenths = detail::round_div(static_cast<i128>(s.cents()) * 1000, t.cents());
    return std::to_string(static_cast<long long>(tenths / 10)) + "." + std::to_string(static_cast<long long>(tenths % 10)) + "%";
  };
  const std::string why = "withdrawal rate " + rate_of(spending, total) + ", against " + rate_of(s_exp, t_exp) +
                          " on the plan's own returns";
  std::string note;
  if (now > base * (g.band.denominator() + g.band.units())) {
    spending -= multiply(spending, g.adjustment);
    ++result.spending_cuts;
    note = "spending cut " + rate_text(g.adjustment) + " to " + spending.to_string() + " (" + why + ")";
  } else if (now < base * (g.band.denominator() - g.band.units())) {
    spending += multiply(spending, g.adjustment);
    ++result.spending_raises;
    note = "spending raised " + rate_text(g.adjustment) + " to " + spending.to_string() + " (" + why + ")";
  }
  if (!note.empty()) guardrail_note = guardrail_note.empty() ? note : guardrail_note + "; " + note;
}

const RuleSet& PlanRun::rule_set(const std::string& jurisdiction, int year) {
  if (plan.inflation_by_year.empty()) return rules.get(jurisdiction, year, plan.rules_growth);
  const std::string key = jurisdiction + "/" + std::to_string(year);
  if (auto it = varying_sets.find(key); it != varying_sets.end()) return it->second;
  if (auto v = rules.get_varying(jurisdiction, year, growth)) return varying_sets.emplace(key, std::move(*v)).first->second;
  return rules.get(jurisdiction, year, plan.rules_growth);
}

Decimal PlanRun::shifted(const Decimal& rate, int year) const {
  const auto it = plan.inflation_by_year.find(year - 1);
  return it == plan.inflation_by_year.end() ? rate : shifted_rate(rate, it->second, growth.assumed_inflation);
}

// Social Security (every benefit keeps its COLAs, so a survivor can step up
// to the deceased's) and spending, from the second year on. True when the
// rules publish the year's COLA.
bool PlanRun::grow_amounts(const RuleSet& fed_set, const Rules& fed) {
  bool published = false;
  const int year = fed_set.tax_year();
  Decimal cola = shifted(plan.ss_cola, year);
  if (fed_set.has("ss.cola")) {
    cola = fed.decimal("ss.cola");
    published = true;
  }
  for (auto& s : ss) s = grow(s, cola);
  for (auto& p : pia) p = apply_cola(p, cola);
  if (plan.spending_guardrails && plan.spending_guardrails->no_raise_after_loss) {
    auto it = plan.returns_by_year.find(year - 1);
    const Decimal r = it != plan.returns_by_year.end() ? it->second.investment : plan.investment_return;
    if (r < Decimal{}) {
      guardrail_note = "spending not raised after a year with a " + rate_text(r) + " investment return";
    } else {
      spending = grow(spending, shifted(plan.spending_growth, year));
    }
  } else {
    spending = grow(spending, shifted(plan.spending_growth, year));
  }
  const Decimal expenses = shifted(expense_growth, year);
  for (Money* m : {&expense_amounts.medical_expenses, &expense_amounts.medical_insurance_premiums,
                   &expense_amounts.property_tax, &expense_amounts.mortgage_interest,
                   &expense_amounts.charitable_gifts, &expense_amounts.wi_mortgage_interest}) {
    *m = grow(*m, expenses);
  }
  rent_amount = grow(rent_amount, shifted(rent_growth, year));
  if (plan.health_premium_growth) {
    const Decimal premiums = shifted(*plan.health_premium_growth, year);
    for (auto& m : benchmark_base) m = grow(m, premiums);
    for (auto& m : premium_base) m = grow(m, premiums);
  }
  return published;
}

// Form SSA-44: in a listed year IRMAA uses this year's own MAGI, which
// depends on this year's conversions and withdrawals, which (with
// spending) depend on the IRMAA to fund, and IRMAA premiums are medical
// deductions. So the year is figured again, each time with IRMAA from
// the MAGI the previous try ended with, starting from no surcharge,
// until that MAGI gives the same IRMAA. IRMAA only rises with MAGI and
// MAGI does not fall when IRMAA does not, so this settles.
PlanYear PlanRun::settle_ssa44_year(YearSetup& setup, const Rules& fed) {
  const int year = setup.year;
  const Carried year_start = carried;
  std::optional<Money> settled_surcharge;
  PlanYear settled_year;
  Carried settled;
  MagiRecord settled_magi;
  for (int ssa44_pass = 0;; ++ssa44_pass) {
    if (ssa44_pass > 0) carried = year_start;
    PlanYear out = YearPass(*this, setup).figure();
    // IRMAA from the MAGI this try ended with.
    const MagiRecord ended = magi.at(year);
    const std::map<int, MagiRecord> from{{year, ended}};
    Money surcharge;
    bool unknown = false;
    for (std::size_t i = 0; i < n; ++i) {
      const auto& py = out.people[i];
      if (!py.alive) continue;
      IrmaaResult r = irmaa_for_person(fed, Person{py.name, plan.people[i].birth}, year, from, true, year);
      // Same deferred Medicare months as the year's own IRMAA above, so
      // the check compares like with like.
      apply_medicare_deferral(fed, plan.people[i], r, year, deceased, i, death_year);
      if (r.computed()) {
        int months = r.year().months_on_medicare;
        if (deceased && i == *deceased && year == death_year) {
          months = std::min(months, plan.people[i].death_date->month);
        }
        surcharge += r.year().monthly_addon * months;
        if (plan.people[i].medicare_part_d) surcharge += r.year().part_d_monthly_addon * months;
      } else if (r.on_medicare()) {
        unknown = true;
      }
    }
    const bool consistent = surcharge == out.irmaa_surcharge && unknown == out.irmaa_unknown;
    if (consistent && (!settled_surcharge || surcharge < *settled_surcharge)) {
      settled_surcharge = surcharge;
      settled_year = out;
      settled = carried;
      settled_magi = magi.at(year);
    }
    bool again = !consistent;
    if (again && setup.ssa44_assumed && setup.ssa44_assumed->magi == ended.magi) again = false;
    if (again && ssa44_pass >= 12) again = false;
    if (again) {
      setup.ssa44_assumed = ended;
      continue;
    }
    // Use the consistent try with the lowest IRMAA, if there is one.
    if (settled_surcharge) {
      out = std::move(settled_year);
      carried = settled;
      magi[year] = settled_magi;
    }
    out.ssa44_override = true;
    std::string note = "Form SSA-44: IRMAA uses this year's MAGI (" + magi.at(year).magi.to_string() +
                       ") instead of the MAGI from " + std::to_string(year - 2);
    for (const auto& py : out.people) {
      if (py.alive && py.irmaa.computed()) {
        note += ", tier " + std::to_string(py.irmaa.year().tier);
        break;
      }
    }
    out.notes.push_back(note);
    return out;
  }
}

// The year's gifts (life_events of kind gift): what each giver gives over
// the annual exclusions, one for each person it is shared among (IRC
// 2503(b)), is a taxable gift. A couple can split a gift (IRC 2513): half
// from each, each with their own exclusions. Taxable gifts add to the
// giver's adjusted taxable gifts, which the estate tax counts (2001(b)).
// Gift tax due during life, once they pass the exclusion, isn't paid.
void PlanRun::gifts(int year, const RuleSet& fed_set, const Rules& fed, PlanYear& out) {
  for (const auto& ev : plan.life_events) {
    if (ev.kind != LifeEventKind::Gift || ev.year != year) continue;
    if (!fed_set.has("fed.gift.annual_exclusion")) {
      throw std::invalid_argument("life_events: a gift in " + std::to_string(year) +
                                  ", whose rules have no gift annual exclusion (fed.gift.annual_exclusion)");
    }
    const Money per_person = fed.money("fed.gift.annual_exclusion");
    const Money exclusions = per_person * ev.donees;
    // Who gives what: a named giver; else a couple, both living, splits it;
    // else the one person, or the survivor.
    std::vector<std::pair<std::size_t, Money>> parts;
    const bool both_living = n == 2 && !(deceased && year > death_year);
    if (!ev.donor.empty()) {
      for (std::size_t i = 0; i < n; ++i) {
        if (plan.people[i].name == ev.donor) parts.emplace_back(i, ev.amount);
      }
    } else if (both_living) {
      const Money half = Money::from_cents(ev.amount.cents() / 2);
      parts = {{0, half}, {1, ev.amount - half}};
    } else {
      parts.emplace_back(deceased ? 1 - *deceased : 0, ev.amount);
    }
    const std::string tag = ev.label.empty() ? std::string("gift") : ev.label;
    std::string note = "gift (" + tag + "): " + ev.amount.to_string() + " to " + std::to_string(ev.donees) +
                       (ev.donees == 1 ? " person" : " people");
    if (parts.size() == 2) {
      note += ", split between " + plan.people[0].name + " and " + plan.people[1].name + " (IRC 2513)";
    } else {
      note += " from " + plan.people[parts[0].first].name;
    }
    note += "; annual exclusion " + per_person.to_string() + " a person";
    std::string taxable_part;
    for (const auto& [i, given] : parts) {
      const Money taxable = max(Money{}, given - exclusions);
      taxable_gifts_made[i] += taxable;
      out.taxable_gifts += taxable;
      if (taxable > Money{}) {
        taxable_part += (taxable_part.empty() ? "" : ", ") + plan.people[i].name + " " + taxable.to_string() +
                        " (adjusted taxable gifts now " + taxable_gifts_made[i].to_string() + ")";
      }
    }
    note += taxable_part.empty() ? std::string("; no taxable gift") : "; taxable gift: " + taxable_part;
    out.notes.push_back(std::move(note));
  }
}

// The federal estate tax if the estate passed at year-end (IRC 2001(b)):
// the tentative tax (2001(c)) on the taxable estate plus adjusted taxable
// gifts, less the gift tax payable on those gifts and the unified credit
// (2010), both figured at the year's rates (2001(g)). The gift tax payable
// is the tentative tax on the gifts less the credit (not below 0), so the
// tax is the tentative tax on the sum less the larger of the tentative tax
// on the gifts and on the applicable exclusion amount.
//
// The estate is the year-end balances (traditional at full value) plus
// other assets. A couple, both living: the first to die (the one with a
// death_date, else the first listed) leaves everything to the survivor, so
// no tax then (the marital deduction, IRC 2056), and the survivor adds the
// first's unused exclusion: the basic exclusion less the first's adjusted
// taxable gifts (2010(c)(4)), if elected on a timely estate tax return.
// After a death in the plan that amount is fixed in the year of death.
void PlanRun::estate_tax(int year, const RuleSet& fed_set, const Rules& fed, PlanYear& out) {
  const std::vector<Money>& traditional = carried.traditional;
  const std::vector<Money>& roth = carried.roth;
  if (year > plan.start_year && plan.estate) {
    other_assets = grow(other_assets, plan.estate->growth);
    estate_debts = grow(estate_debts, shifted(plan.spending_growth, year));
    estate_bequest = grow(estate_bequest, shifted(plan.spending_growth, year));
  }
  if (!fed_set.has("fed.estate.basic_exclusion") || !fed_set.has("fed.estate.rate_schedule")) return;
  const Money exclusion = fed.money("fed.estate.basic_exclusion");
  const Schedule schedule = schedule_from_rule(fed, "fed.estate.rate_schedule");
  const bool couple = n == 2 && !(deceased && year >= death_year);
  const std::size_t first = deceased ? *deceased : 0;  // a couple's first to die
  const std::size_t holder = n == 2 ? 1 - first : 0;  // whose estate it is
  if (n == 2 && deceased && year == death_year) {
    spouse_unused = max(Money{}, exclusion - taxable_gifts_made[first]);
  }
  const Money unused = couple ? max(Money{}, exclusion - taxable_gifts_made[first]) : min(spouse_unused, exclusion);

  out.estate = sum(traditional) + sum(roth) + out.cash_end + out.brokerage_end + other_assets;
  out.estate_exclusion = exclusion + unused;
  const Money gifts_made = taxable_gifts_made[holder];
  out.estate_adjusted_taxable_gifts = gifts_made;
  const Money on_gifts = tax_from_schedule(gifts_made, schedule);
  const Money credit = tax_from_schedule(out.estate_exclusion, schedule);
  struct Figured {
    Money debts, charity, taxable, tax;
  };
  const auto figure = [&](Money estate) {
    Figured f;
    f.debts = min(estate, estate_debts);
    const Money net = estate - f.debts;
    f.charity = min(net, estate_bequest);
    if (plan.estate) f.charity += multiply(net - f.charity, plan.estate->charitable_share);
    f.taxable = net - f.charity;
    f.tax = max(Money{}, tax_from_schedule(f.taxable + gifts_made, schedule) - max(on_gifts, credit));
    return f;
  };
  const Figured whole = figure(out.estate);
  const Money debts = whole.debts;
  const Money charity = whole.charity;
  out.estate_charity = charity;
  out.estate_deductions = debts + charity;
  out.estate_taxable = whole.taxable;
  out.estate_tax = whole.tax;
  if (out.estate_tax <= Money{}) return;
  // IRC 691(c)(2)(C): the estate tax less the tax figured without the
  // traditional balances, with the deductions figured again on that estate
  // (Reg. 1.691(c)-1(a)(2)).
  const Money ird = max(Money{}, sum(traditional));
  out.estate_tax_on_ird = out.estate_tax - figure(out.estate - ird).tax;

  if (!result.estate_over_exclusion_from) result.estate_over_exclusion_from = year;
  std::string pct = multiply(Money::dollars(100), fed.decimal("fed.estate.top_rate")).to_string();
  if (pct.size() > 3 && pct.compare(pct.size() - 3, 3, ".00") == 0) pct.resize(pct.size() - 3);
  std::string what_covers = exclusion.to_string() + " exclusion";
  if (couple && unused == exclusion) {
    what_covers = "two " + exclusion.to_string() + " exclusions: the first spouse's unused part carries to the "
                  "survivor only if elected on an estate tax return at the first death";
  } else if (couple) {
    what_covers += " and the first spouse's unused " + unused.to_string() +
                   " (after their taxable gifts), carried to the survivor only if elected on an estate tax return "
                   "at the first death";
  } else if (unused > Money{}) {
    what_covers += " and the spouse's unused " + unused.to_string();
  }
  std::string note = "estate tax: " + out.estate_tax.to_string() + " if the estate passed at year-end: estate of " +
                     out.estate.to_string() +
                     (other_assets > Money{} ? " (other assets " + other_assets.to_string() + ")" : "");
  if (out.estate_deductions > Money{}) {
    note += ", less deductions of " + out.estate_deductions.to_string() + " (";
    if (debts > Money{}) note += "debts and expenses " + debts.to_string() + (charity > Money{} ? ", " : "");
    if (charity > Money{}) note += "charity " + charity.to_string();
    note += ")";
  }
  note += ", taxable estate " + out.estate_taxable.to_string();
  if (gifts_made > Money{}) note += ", plus adjusted taxable gifts of " + gifts_made.to_string();
  note += "; the unified credit covers " + out.estate_exclusion.to_string() + " (" + what_covers + "); top rate " +
          pct + "%";
  if (out.estate_tax_on_ird > Money{}) {
    note += "; " + out.estate_tax_on_ird.to_string() +
            " of it is due to the traditional balances, which heirs deduct as they take them out (IRC 691(c))";
  }
  if (gifts_made > out.estate_exclusion) {
    note += "; the taxable gifts are over the exclusion, so gift tax was due on them during life (not modeled)";
  }
  note += "; a planning estimate: see an estate attorney";
  out.notes.push_back(std::move(note));
}

void PlanRun::add_to_totals(PlanYear out) {
  const Money state_tax = out.state ? out.state->tax : Money{};
  out.total_tax =
      out.federal.total_federal_tax() + state_tax + out.irmaa_surcharge + out.payroll_tax + out.early_withdrawal_penalty;
  result.total_federal += out.federal.total_federal_tax();
  result.total_state += state_tax;
  result.total_irmaa += out.irmaa_surcharge;
  result.total_payroll += out.payroll_tax;
  result.total_early_withdrawal_penalty += out.early_withdrawal_penalty;
  result.total_health_premiums += out.health_premiums;
  if (out.premium_tax_credit) result.total_premium_tax_credit += out.premium_tax_credit->credit;
  result.total += out.total_tax;
  result.total_unfunded += out.unfunded;
  result.irmaa_unknown = result.irmaa_unknown || out.irmaa_unknown;
  result.years.push_back(std::move(out));
}

// ---------------------------------------------------------------- YearPass

YearPass::YearPass(PlanRun& run, const YearSetup& setup)
    : owner(run),
      plan(run.plan),
      trace(run.trace),
      n(run.n),
      deceased(run.deceased),
      death_year(run.death_year),
      by_pia(run.by_pia),
      pia(run.pia),
      entitlement(run.entitlement),
      survivor_start(run.survivor_start),
      death_month(run.death_month),
      ss(run.ss),
      magi(run.magi),
      multi_cash(run.multi_cash),
      multi_brokerage(run.multi_brokerage),
      cash_order(run.cash_order),
      cash_deposit_idx(run.cash_deposit_idx),
      has_withdrawable_ibond(run.has_withdrawable_ibond),
      brok_order(run.brok_order),
      spending(run.spending),
      expense_amounts(run.expense_amounts),
      rent_amount(run.rent_amount),
      benchmark_base(run.benchmark_base),
      premium_base(run.premium_base),
      recurring(run.plan.recurring),
      c(run.plan.conversions),
      traditional(run.carried.traditional),
      roth(run.carried.roth),
      rule_of_55_bal(run.carried.rule_of_55_bal),
      roth_basis(run.carried.roth_basis),
      sepp_bal(run.carried.sepp_bal),
      sepp_fixed_amount(run.carried.sepp_fixed_amount),
      cash(run.carried.cash),
      brokerage(run.carried.brokerage),
      basis(run.carried.basis),
      cash_bal(run.carried.cash_bal),
      cash_deferred(run.carried.cash_deferred),
      brok_bal(run.carried.brok_bal),
      brok_basis(run.carried.brok_basis),
      lots(run.carried.lots),
      brok_lots(run.carried.brok_lots),
      carry(run.carried.carry),
      gift_carry(run.carried.gift_carry),
      wi_gift_carry(run.carried.wi_gift_carry),
      withheld(run.carried.withheld),
      withheld_months(run.carried.withheld_months),
      survivor_withheld(run.carried.survivor_withheld),
      survivor_withheld_before_62(run.carried.survivor_withheld_before_62),
      grace_year_seen(run.carried.grace_year_seen),
      earnings_test_noted(run.carried.earnings_test_noted),
      active_mortgages(run.carried.active_mortgages),
      year(setup.year),
      rates(setup.rates),
      has_year_returns(setup.has_year_returns),
      fed_set(*setup.fed_set),
      fed(view(*setup.fed_set, run.trace)),
      state_set(setup.state_set),
      ssa44(setup.ssa44),
      ssa44_assumed(setup.ssa44_assumed),
      cash_avail(run.plan.cash_buckets.size()),
      def_avail(run.plan.cash_buckets.size()),
      room(run.n),
      under_59_half(run.n, false),
      rule_of_55_cap(run.n),
      sepp_sched(run.n),
      roth_withdraw_trial(run.n) {
  out.year = year;
  out.investment_return = rates.investment;
  out.ss_cola_published = setup.cola_published;
  out.federal_rules = rules_label(fed_set);
  if (state_set) out.state_rules = rules_label(*state_set);
}

PlanYear YearPass::figure() {
  who_files();
  income_from_accounts();
  if (by_pia && year == plan.start_year) start_benefits();
  each_person();
  life_events();
  payroll_and_earned_income();
  note_earnings_test();
  irmaa();
  medicare_premiums();
  marketplace();
  conversion_limits();
  fund_spending();
  const Evaluation e = settle_returns();
  note_returns(e);
  carry_over();
  move_money(e);
  brokerage_year_end();
  account_balances();
  return std::move(out);
}

// Who is filing, and how; the household's income and expenses as the plan
// gives them.
void YearPass::who_files() {
  widowed = deceased && year > death_year;
  for (std::size_t i = 0; i < n; ++i) {
    if (!(widowed && i == *deceased)) order.push_back(i);
  }
  filing = plan.filing;
  if (widowed) {
    FilingStatus st = plan.survivor_filing_status;
    if (st == FilingStatus::QualifyingSurvivingSpouse && year > death_year + 2) st = FilingStatus::Single;
    filing = Filing{st, false};
  }
  out.filing = filing;
  if (deceased && year == death_year) {
    out.notes.push_back(plan.people[*deceased].name + " dies " + plan.people[*deceased].death_date->to_string() +
                        "; joint return for this year");
  }
  if (deceased && year == death_year + 1) {
    out.notes.push_back(plan.people[order[0]].name + " files as " + status_key(filing.status) +
                        " and holds both accounts");
  }

  h0.tax_year = year;
  h0.filing = filing;
  h0.primary = Filer{plan.people[order[0]].birth, plan.people[order[0]].blind};
  if (filing.status == FilingStatus::MarriedJoint) {
    h0.spouse = Filer{plan.people[order[1]].birth, plan.people[order[1]].blind};
  }
  h0.income.wages = recurring.wages.for_year(year);
  h0.income.taxable_interest = recurring.taxable_interest.for_year(year);
  h0.income.us_government_interest = recurring.us_government_interest.for_year(year);
  h0.income.tax_exempt_interest = recurring.tax_exempt_interest.for_year(year);
  h0.income.tax_exempt_interest_wi_exempt = recurring.tax_exempt_interest_wi_exempt.for_year(year);
  h0.income.pensions_annuities = recurring.pensions_annuities.for_year(year);
  h0.income.other_ordinary_income = recurring.other_ordinary_income.for_year(year);
  h0.income.adjustments = recurring.adjustments.for_year(year);
  h0.income.ordinary_dividends = recurring.ordinary_dividends.for_year(year);
  h0.income.qualified_dividends = recurring.qualified_dividends.for_year(year);
  h0.income.long_term_capital_gains = recurring.long_term_capital_gains.for_year(year);
  h0.income.short_term_capital_gains = recurring.short_term_capital_gains.for_year(year);
  h0.income.capital_loss_carryover_short = carry.short_term;
  h0.income.capital_loss_carryover_long = carry.long_term;
  h0.income.wi_capital_loss_carryover_short = carry.wi_short_term;
  h0.income.wi_capital_loss_carryover_long = carry.wi_long_term;
  const auto this_year = [&](const YearlyAmount& a, Money grown) {
    if (!a.by_year) return grown;
    const auto it = a.by_year->find(year);
    return it == a.by_year->end() ? Money{} : it->second;
  };
  if (plan.deductions) {
    const auto& d = *plan.deductions;
    DeductibleExpenses& ex = h0.expenses;
    ex.medical_insurance = this_year(d.medical_insurance_premiums, expense_amounts.medical_insurance_premiums);
    ex.medical_expenses = this_year(d.medical_expenses, expense_amounts.medical_expenses) + ex.medical_insurance;
    ex.property_tax = this_year(d.property_tax, expense_amounts.property_tax);
    ex.mortgage_interest = this_year(d.mortgage_interest, expense_amounts.mortgage_interest);
    ex.charitable_gifts = this_year(d.charitable_gifts, expense_amounts.charitable_gifts);
    if (d.wi_mortgage_interest && plan.state) {
      ex.wi_mortgage_interest = this_year(*d.wi_mortgage_interest, expense_amounts.wi_mortgage_interest);
    }
  }
  h0.expenses.charitable_carryover = gift_carry;
  if (plan.state) h0.expenses.wi_charitable_carryover = wi_gift_carry;
  if (plan.wisconsin_credits) {
    const auto& wc = *plan.wisconsin_credits;
    WisconsinCreditInputs& ci = h0.wi_credit_inputs;
    (wc.rent_includes_heat ? ci.rent_heat_included : ci.rent_heat_not_included) = this_year(wc.rent, rent_amount);
  }
}

// Interest on cash and payouts from the brokerage account.
void YearPass::income_from_accounts() {
  if (plan.spending) {
    out.spending = spending;
    if (multi_cash) {
      cash = sum(cash_bal);
      out.cash_start = cash;
      out.cash_buckets.resize(plan.cash_buckets.size());
      for (std::size_t i = 0; i < plan.cash_buckets.size(); ++i) {
        const auto& b = plan.cash_buckets[i];
        const Decimal r = has_year_returns ? rates.cash : b.interest_rate;
        const Money interest = multiply(cash_bal[i], r);
        out.cash_interest += interest;
        const Money pos = max(interest, Money{});
        if (b.tax_treatment == BucketTaxTreatment::Ordinary) {
          h0.income.taxable_interest += pos;
        } else if (b.tax_treatment == BucketTaxTreatment::Treasury) {
          h0.income.taxable_interest += pos;
          h0.income.us_government_interest += pos;
        } else if (b.tax_treatment == BucketTaxTreatment::Municipal) {
          h0.income.tax_exempt_interest += pos;
          if (b.state_tax_exempt) h0.income.tax_exempt_interest_wi_exempt += pos;
        }
        // I-bond interest compounds inside the bond and defers federal tax
        // until redemption (always state tax-exempt). Ring-fenced buckets
        // also retain their interest inside the bucket rather than flowing
        // into spendable cash_in.
        if (b.tax_treatment == BucketTaxTreatment::IBond) {
          cash_avail[i] = max(cash_bal[i] + interest, Money{});
          def_avail[i] = min(cash_deferred[i] + pos, cash_avail[i]);
        } else if (b.exclude_from_withdrawals) {
          cash_avail[i] = max(cash_bal[i] + interest, Money{});
        } else {
          spendable_cash_interest += interest;
          cash_avail[i] = cash_bal[i];
        }
        auto& cby = out.cash_buckets[i];
        cby.name = b.name;
        cby.tax_treatment = b.tax_treatment;
        cby.state_tax_exempt = b.state_tax_exempt;
        cby.exclude_from_withdrawals = b.exclude_from_withdrawals;
        cby.start = cash_bal[i];
        cby.interest = interest;
      }
      for (std::size_t i : cash_order) withdrawable_cash += cash_avail[i];
    } else {
      out.cash_start = cash;
      out.cash_interest = multiply(cash, rates.cash);
      spendable_cash_interest = out.cash_interest;
      withdrawable_cash = cash;
      // A negative return (possible in returns_by_year) is a loss of value, not negative interest.
      h0.income.taxable_interest += max(out.cash_interest, Money{});
    }
  }
  if (multi_brokerage) {
    brokerage = sum(brok_bal);
    basis = sum(brok_basis);
    out.brokerage_start = brokerage;
    out.brokerage_buckets.resize(plan.brokerage_buckets.size());
    for (std::size_t i = 0; i < plan.brokerage_buckets.size(); ++i) {
      const auto& b = plan.brokerage_buckets[i];
      const Money payout = multiply(brok_bal[i], b.dividend_yield);
      auto& bby = out.brokerage_buckets[i];
      bby.name = b.name;
      bby.tax_treatment = b.tax_treatment;
      bby.state_tax_exempt = b.state_tax_exempt;
      bby.start = brok_bal[i];
      if (b.tax_treatment == BucketTaxTreatment::TaxableEquity) {
        out.dividends += payout;
        bby.dividends = payout;
        h0.income.ordinary_dividends += payout;
        h0.income.qualified_dividends += multiply(payout, b.qualified_share);
      } else if (b.tax_treatment == BucketTaxTreatment::Ordinary) {
        out.brokerage_interest += payout;
        bby.interest = payout;
        h0.income.taxable_interest += payout;
      } else if (b.tax_treatment == BucketTaxTreatment::Treasury) {
        out.brokerage_interest += payout;
        bby.interest = payout;
        h0.income.taxable_interest += payout;
        h0.income.us_government_interest += payout;
      } else if (b.tax_treatment == BucketTaxTreatment::Municipal) {
        out.brokerage_interest += payout;
        bby.interest = payout;
        h0.income.tax_exempt_interest += payout;
        if (b.state_tax_exempt) h0.income.tax_exempt_interest_wi_exempt += payout;
      }
    }
  } else if (plan.brokerage) {
    out.brokerage_start = brokerage;
    out.dividends = multiply(brokerage, plan.brokerage->dividend_yield);
    h0.income.ordinary_dividends += out.dividends;
    h0.income.qualified_dividends += multiply(out.dividends, plan.brokerage->qualified_share);
  }
}

// When old-age and survivor benefits start (benefits from a PIA).
void YearPass::start_benefits() {
  for (std::size_t i = 0; i < n; ++i) {
    const PlanPerson& person = plan.people[i];
    try {
      entitlement[i] = retirement_entitlement_month(fed, person.birth, *person.social_security_claim_age);
    } catch (const std::invalid_argument& e) {
      throw std::invalid_argument(person.name + ".social_security_claim_age: " + e.what());
    }
  }
  const auto& late = plan.people[0].late_spouse;
  if (late && late->claim_age) {
    try {
      entitlement[1] = retirement_entitlement_month(fed, late->birth, *late->claim_age);
    } catch (const std::invalid_argument& e) {
      throw std::invalid_argument(plan.people[0].name + ".late_spouse.social_security_claim_age: " + e.what());
    }
  }
  if (deceased || late) {
    const Date& death = deceased ? *plan.people[*deceased].death_date : late->death;
    death_month = YearMonth{death.year, death.month};
    if (late && !late->claim_age) entitlement[1] = death_month;  // hadn't claimed
    for (std::size_t i = 0; i < n; ++i) {
      if (!is_survivor(i)) continue;
      const PlanPerson& person = plan.people[i];
      survivor_start[i] = earliest_survivor_month(fed, person.birth, death_month);
      if (person.survivor_benefit_age) {
        if (*person.survivor_benefit_age < AgeYM{60, 0}) {
          throw std::invalid_argument(person.name + ".survivor_benefit_age: at least 60");
        }
        survivor_start[i] = std::max(survivor_start[i], month_reaching(person.birth, *person.survivor_benefit_age));
      }
    }
  }
}

// One person's Social Security for one month, from the PIAs (benefits for a
// month are paid the next month: a year receives December of the year
// before through November).
// Before any earnings test withholding (withheld_in).
Money YearPass::monthly_benefit(std::size_t i, YearMonth m) const {
  const PlanPerson& person = plan.people[i];
  if (deceased && i == *deceased && !(m < death_month)) return Money{};
  const YearMonth reduced_from = reduction_entitlement(i, m);
  const Money own = round_down_to_dollar(retirement_benefit(fed, person.birth, pia[i], reduced_from, m));
  if (is_survivor(i) && !(m < death_month)) {
    if (m < survivor_start[i]) return own;
    return std::max(own, survivor_monthly(i, m));
  }
  if (n < 2) return own;
  const std::size_t j = 1 - i;
  return own + round_down_to_dollar(
                   spouse_benefit_excess(fed, person.birth, pia[i], reduced_from, pia[j], entitlement[j], m));
}

// Whose spouse dies in the plan, or died before it.
bool YearPass::is_survivor(std::size_t i) const {
  return deceased ? i != *deceased : plan.people[i].late_spouse.has_value();
}

// A survivor's benefit on the deceased's record for `m`, from survivor_start.
Money YearPass::survivor_monthly(std::size_t i, YearMonth m) const {
  const std::size_t j = 1 - i;
  const Date& birth = n > 1 ? plan.people[j].birth : plan.people[i].late_spouse->birth;
  const DeceasedRecord rec{birth, pia[j], entitlement[j] < death_month ? std::optional(entitlement[j]) : std::nullopt,
                           death_month};
  const YearMonth reduced_from = add_months(survivor_start[i], survivor_months_restored(i, m));
  return round_down_to_dollar(survivor_benefit(fed, plan.people[i].birth, reduced_from, rec));
}

// Months withheld under the earnings test that no longer reduce a survivor
// benefit in `m`: adjusted at 62 and again at survivor full retirement age
// (404.412(b)).
int YearPass::survivor_months_restored(std::size_t i, YearMonth m) const {
  const Date& birth = plan.people[i].birth;
  if (!(m < month_reaching(birth, survivor_full_retirement_age(fed, birth)))) return survivor_withheld[i];
  if (!(m < month_reaching(birth, AgeYM{62, 0}))) return survivor_withheld_before_62[i];
  return 0;
}

// The first month person i is entitled to any benefit: their own, or a
// survivor benefit taken before it.
YearMonth YearPass::first_benefit_month(std::size_t i) const {
  if (is_survivor(i)) return std::min(entitlement[i], survivor_start[i]);
  return entitlement[i];
}

// The month benefits are reduced from for `m`: from full retirement age,
// months withheld under the earnings test no longer count as months of
// early entitlement (404.412), as if benefits had started that many months
// later.
YearMonth YearPass::reduction_entitlement(std::size_t i, YearMonth m) const {
  if (withheld_months[i] == 0) return entitlement[i];
  const Date& birth = plan.people[i].birth;
  if (m < month_reaching(birth, full_retirement_age(fed, birth))) return entitlement[i];
  return add_months(entitlement[i], withheld_months[i]);
}

// What the earnings test withholds from `benefit`, person i's benefit for
// `m`. A month withheld whole stays whole when a COLA raises it (December's).
Money YearPass::withheld_in(std::size_t i, YearMonth m, Money benefit) const {
  const auto it = withheld[i].find(m);
  if (it == withheld[i].end()) return Money{};
  return it->second ? min(*it->second, benefit) : benefit;
}

// The earnings test (20 CFR 404.415-404.439), for a person entitled to
// benefits from a PIA. Wages over the year's exempt amount withhold
// benefits of months before full retirement age, $1 for every $2 over it;
// in the year full retirement age is reached, $1 for every $3 over a higher
// amount, counting only the wages of the months before it. Benefits are
// withheld month by month from January (the last month partly, 404.439).
// In the grace year, the first with a month the person is entitled and
// earns no more than 1/12 of the exempt amount (a non-service month), such
// months are paid whatever the year's wages (404.435). Wages are spread
// evenly over the months worked. Only the benefits paid to the person are
// charged: their own, a spouse's, and a survivor benefit, all of them until
// full retirement age for retirement benefits (404.415(a), 404.435(a)(3)). December's benefit, paid in January, is withheld from the next
// year's payments.
// A survivor's benefit with social_security_annual: from the deceased's
// annual benefit, taken as claimed at the age they reach in their
// social_security_start_year (ss_benefits.hpp, survivor_benefit_from_benefit):
// what they were paid if they claimed at full retirement age or later; their
// full benefit (PIA) if they claimed earlier, at most the larger of what
// they were paid and 82.5% of it; their full benefit with the credits earned
// to their death if they hadn't claimed. From the year after the death, or
// later when the survivor reaches 60 or survivor_benefit_age; reduced for
// each month before the survivor's survivor full retirement age. Returns
// what it adds to the survivor's own benefit `own`: the larger of the two
// is paid, for the months from the start in its first year.
Money YearPass::annual_survivor_top_up(std::size_t i, Money own) {
  const PlanPerson& person = plan.people[i];
  const PlanPerson& d = plan.people[*deceased];
  if (!d.social_security_start_year || !(ss[*deceased] > Money{})) return Money{};
  const YearMonth death{d.death_date->year, d.death_date->month};
  YearMonth start = std::max(YearMonth{death_year + 1, 1}, earliest_survivor_month(fed, person.birth, death));
  if (person.survivor_benefit_age) {
    start = std::max(start, month_reaching(person.birth, *person.survivor_benefit_age));
  }
  if (year < start.year) return Money{};
  const Money full = ss[*deceased];
  const int claim_years = *d.social_security_start_year - d.birth.year;
  const YearMonth claimed_at = month_reaching(d.birth, AgeYM{std::clamp(claim_years, 0, 70), 0});
  const bool claimed = *d.social_security_start_year <= death_year;
  const SurvivorFromBenefit sb =
      survivor_benefit_from_benefit(fed, person.birth, start, d.birth, full, claimed_at, claimed, death);
  const Money survivor = sb.paid;
  const YearMonth sfra = month_reaching(person.birth, survivor_full_retirement_age(fed, person.birth));
  if (year == start.year) {
    if (!(survivor > own)) {
      out.notes.push_back(person.name + ": own benefit is larger than the survivor benefit (" + start.to_string() + ")");
    } else if (survivor == full && start == YearMonth{death_year + 1, 1}) {
      out.notes.push_back(person.name + " takes the larger survivor benefit");
    } else {
      std::string note = person.name + " takes the larger survivor benefit from " + start.to_string() + ", " +
                         survivor.to_string() + " a year";
      std::vector<std::string> why;
      if (!claimed) {
        why.push_back("from " + d.name + "'s full benefit of " + sb.pia.to_string() +
                      (sb.original > sb.pia ? " with credits to the death, " + sb.original.to_string() : "") +
                      "; they hadn't claimed");
      } else if (sb.original != full) {
        why.push_back("from " + d.name + "'s full benefit of " + sb.original.to_string() + "; they claimed early");
      }
      if (start < sfra) {
        const int early = months_between(start, sfra);
        why.push_back("reduced for " + std::to_string(early) + (early == 1 ? " month" : " months") +
                      " before survivor full retirement age " +
                      survivor_full_retirement_age(fed, person.birth).to_string());
      }
      if (sb.limited) why.push_back("limited to the larger of " + d.name + "'s benefit and 82.5% of their full benefit");
      if (!why.empty()) {
        note += " (";
        if (claimed && sb.original == full && start < sfra) note += full.to_string() + " ";
        for (std::size_t k = 0; k < why.size(); ++k) note += (k ? "; " : "") + why[k];
        note += ")";
      }
      out.notes.push_back(std::move(note));
    }
  }
  if (!(survivor > own)) return Money{};
  const Money more = survivor - own;
  const int months = year == start.year ? 13 - start.month : 12;
  return Money::from_cents((more.cents() * months * 2 + 12) / 24);  // months / 12 of it, to the cent
}

void YearPass::earnings_test(std::size_t i, Money wages, int work_months) {
  const PlanPerson& person = plan.people[i];
  const YearMonth fra = month_reaching(person.birth, full_retirement_age(fed, person.birth));
  const YearMonth jan{year, 1};
  const YearMonth dec{year, 12};
  const YearMonth entitled = first_benefit_month(i);
  if (!(jan < fra) || dec < entitled) return;
  const bool fra_year = fra.year == year;
  const Money exempt =
      fed.money(fra_year ? "ss.earnings_test.fra_year_annual" : "ss.earnings_test.under_fra_annual");
  const std::int64_t divisor =
      fed.integer(fra_year ? "ss.earnings_test.divisor.fra_year" : "ss.earnings_test.divisor.under_fra");
  const Money monthly_exempt = Money::from_cents(exempt.cents() / 12);
  // Wages of the year's first k months.
  const auto wages_through = [&](int k) {
    k = std::min(k, work_months);
    if (k <= 0) return Money{};
    return Money::from_cents(
        detail::to_i64(detail::round_div(static_cast<detail::i128>(wages.cents()) * k, work_months)));
  };
  const auto service_month = [&](YearMonth m) {
    return wages_through(m.month) - wages_through(m.month - 1) > monthly_exempt;
  };
  const YearMonth first = std::max(entitled, jan);
  const YearMonth survivor_fra = month_reaching(person.birth, survivor_full_retirement_age(fed, person.birth));
  bool grace = false;
  if (!grace_year_seen[i]) {
    for (YearMonth m = first; m <= dec; m = add_months(m, 1)) {
      if (monthly_benefit(i, m) > Money{} && !service_month(m)) {
        grace = true;
        grace_year_seen[i] = true;
        break;
      }
    }
  }
  const Money counted = fra_year ? wages_through(fra.month - 1) : wages;
  if (counted <= exempt) return;
  Money left = Money::from_cents((counted - exempt).cents() / divisor);
  Money charged;
  int months = 0;
  std::optional<YearMonth> from;
  for (YearMonth m = first; m <= dec && m < fra && left > Money{}; m = add_months(m, 1)) {
    if (grace && !service_month(m)) continue;
    const Money b = monthly_benefit(i, m);
    if (b <= Money{}) continue;
    const Money take = min(b, left);
    withheld[i][m] = take == b ? std::nullopt : std::optional(take);
    // Only months of early entitlement to a benefit reduce it.
    if (!(m < entitlement[i])) ++withheld_months[i];
    if (is_survivor(i) && !(m < survivor_start[i]) && m < survivor_fra) {
      ++survivor_withheld[i];
      if (m < month_reaching(person.birth, AgeYM{62, 0})) ++survivor_withheld_before_62[i];
    }
    left -= take;
    charged += take;
    ++months;
    if (!from) from = m;
  }
  if (charged == Money{}) return;
  std::string note = person.name + ": the earnings test withholds " + charged.to_string() + " of Social Security (" +
                     std::to_string(months) + (months == 1 ? " month" : " months") + " from " + from->to_string() +
                     "): wages " + counted.to_string() + (fra_year ? " before full retirement age" : "") + " over the " +
                     exempt.to_string() + " limit, $1 for every $" + std::to_string(divisor);
  if (grace) note += "; grace year: months earning " + monthly_exempt.to_string() + " or less are paid";
  out.notes.push_back(std::move(note));
}

// Per person: wages/contributions, RMD, QCD, withdrawal, Social Security.
void YearPass::each_person() {
  const Money qcd_limit = fed.has("qcd.annual_limit") ? fed.money("qcd.annual_limit") : Money{};
  cash_in = spendable_cash_interest + out.dividends + out.brokerage_interest + h0.income.wages +
            recurring.taxable_interest.for_year(year) +
            recurring.tax_exempt_interest.for_year(year) + recurring.pensions_annuities.for_year(year) +
            recurring.other_ordinary_income.for_year(year) + recurring.ordinary_dividends.for_year(year) +
            recurring.long_term_capital_gains.for_year(year) + recurring.short_term_capital_gains.for_year(year);
  for (std::size_t i = 0; i < n; ++i) {
    const PlanPerson& person = plan.people[i];
    PlanPersonYear py;
    py.name = person.name;
    py.alive = !(widowed && i == *deceased);
    py.age = age_by_dec_31(person.birth, year);
    py.traditional_start = traditional[i];
    py.roth_start = roth[i];
    if (!py.alive) {
      out.people.push_back(py);
      continue;
    }
    if (person.retirement_date && year == person.retirement_date->year) {
      out.notes.push_back(person.name + " retires " + person.retirement_date->to_string());
    }
    const int work_months = working_months(person, year);
    py.wages = working_amount(person.wages, year, work_months);
    py.traditional_contribution = working_amount(person.traditional_contribution, year, work_months);
    py.roth_contribution = working_amount(person.roth_contribution, year, work_months);
    py.employer_match = working_amount(person.employer_match, year, work_months);
    if (person.pension_lump_sum && year == person.pension_lump_sum->year) {
      const auto& pls = *person.pension_lump_sum;
      Money rolled = pls.amount;
      const int base_year = pls.as_of_year.value_or(plan.start_year);
      const int compound_years = pls.year - base_year;
      if (!pls.crediting_rate.is_zero() && compound_years > 0) {
        for (int k = 0; k < compound_years; ++k) rolled = grow(rolled, pls.crediting_rate);
      }
      py.pension_lump_sum = rolled;
      if (py.pension_lump_sum > Money{}) {
        std::string note = person.name + " pension lump-sum rollover " + py.pension_lump_sum.to_string() +
                           " into traditional IRA (tax-free)";
        if (rolled != pls.amount) {
          note += " (grown from " + pls.amount.to_string() + " as of " + std::to_string(base_year) + ")";
        }
        out.notes.push_back(std::move(note));
      }
    }
    // Pre-tax traditional deferrals are excluded from W-2 Box 1 wages; both
    // employee traditional and Roth deferrals leave paychecks before cash.
    h0.income.wages += py.wages - py.traditional_contribution;
    cash_in += py.wages - py.traditional_contribution - py.roth_contribution;
    std::optional<ApplicableAge> applicable = rmd_applicable_age(fed, person.birth);
    if (!applicable) applicable = person.rmd_applicable_age;
    if (!applicable) {
      throw std::invalid_argument(person.name +
                                  ": the rules leave the RMD applicable age unresolved for this birth date; set "
                                  "rmd_applicable_age (73 or 75)");
    }
    if (year >= first_rmd_year(person.birth, *applicable) && traditional[i] > Money{}) {
      py.rmd = min(rmd_amount(traditional[i], uniform_lifetime_divisor(fed, py.age)), traditional[i]);
    }
    Money qcd_wanted = person.qcd_annual;
    if (auto it = person.qcds.find(year); it != person.qcds.end()) qcd_wanted = it->second;
    if (qcd_wanted > Money{}) {
      if (!reaches_age_by_dec_31(person.birth, fed.decimal("qcd.minimum_age"), year)) {
        out.notes.push_back(person.name + ": no QCD, not 70 1/2 by year end");
      } else {
        py.qcd = min(min(qcd_wanted, qcd_limit), traditional[i]);
        if (qcd_wanted > qcd_limit) {
          out.notes.push_back(person.name + ": QCD limited to " + qcd_limit.to_string());
        }
      }
    }
    const Decimal penalty_free_age = fed.has("early_withdrawal.penalty_free_age")
                                         ? fed.decimal("early_withdrawal.penalty_free_age")
                                         : Decimal::parse("59.5");
    under_59_half[i] = is_under_penalty_free_age(person.birth, penalty_free_age, year);
    const int r55_age = fed.has("early_withdrawal.rule_of_55_age")
                            ? static_cast<int>(fed.integer("early_withdrawal.rule_of_55_age"))
                            : 55;
    std::optional<int> sep_yr = person.separation_year;
    if (!sep_yr && person.retirement_date) sep_yr = person.retirement_date->year;
    if (rule_of_55_bal[i] > Money{} && sep_yr && year >= *sep_yr && age_by_dec_31(person.birth, *sep_yr) >= r55_age) {
      rule_of_55_cap[i] = min(rule_of_55_bal[i], traditional[i]);
    }
    const int sepp_min_yrs = fed.has("early_withdrawal.sepp_min_years")
                                 ? static_cast<int>(fed.integer("early_withdrawal.sepp_min_years"))
                                 : 5;
    if (person.sepp && year >= person.sepp->start_year &&
        (year < person.sepp->start_year + sepp_min_yrs || under_59_half[i]) && traditional[i] > Money{}) {
      const auto& sp = *person.sepp;
      Money sched;
      if (sp.method == SeppMethod::Fixed) {
        sched = sp.annual_amount;
      } else if (sp.method == SeppMethod::Rmd) {
        sched = sepp_rmd_amount(min(sepp_bal[i], traditional[i]), py.age);
      } else {
        if (!sepp_fixed_amount[i]) {
          const Decimal default_rate = fed.has("early_withdrawal.sepp_max_rate_floor")
                                           ? fed.decimal("early_withdrawal.sepp_max_rate_floor")
                                           : Decimal::parse("0.05");
          const Money init_bal = sp.initial_balance.value_or(traditional[i]);
          sepp_fixed_amount[i] =
              sepp_fixed_amortization_amount(init_bal, py.age, sp.interest_rate.value_or(default_rate));
        }
        sched = *sepp_fixed_amount[i];
      }
      py.sepp_withdrawal = min(sched, traditional[i]);
      sepp_sched[i] = py.sepp_withdrawal;
    }
    Money planned;
    if (auto it = person.planned_withdrawals.find(year); it != person.planned_withdrawals.end()) planned = it->second;
    py.withdrawal = min(max(max(py.rmd, py.sepp_withdrawal), planned + py.qcd), traditional[i]);
    room[i] = traditional[i] - py.withdrawal;

    if (by_pia) earnings_test(i, py.wages, work_months);
    const bool claimed = person.social_security_start_year && year >= *person.social_security_start_year;
    Money benefit = claimed ? ss[i] : Money{};
    if (by_pia) {
      benefit = Money{};
      Money last;
      const YearMonth fra = month_reaching(person.birth, full_retirement_age(fed, person.birth));
      for (YearMonth m{year - 1, 12}; m <= YearMonth{year, 11}; m = add_months(m, 1)) {
        const Money b = monthly_benefit(i, m);
        // Note the months benefits start or change for a reason other than a COLA.
        const auto note = [&](const std::string& what) {
          out.notes.push_back(person.name + ": " + what + " from " + m.to_string() + ", " + b.to_string() + " a month");
        };
        const bool after_death = is_survivor(i) && !(m < death_month) && survivor_start[i] < m;
        if (m == entitlement[i] && after_death &&
            survivor_monthly(i, m) >= round_down_to_dollar(retirement_benefit(fed, person.birth, pia[i],
                                                                               reduction_entitlement(i, m), m))) {
          out.notes.push_back(person.name + ": own benefit is not larger than the survivor benefit (" + m.to_string() +
                              ")");
        } else if (m == entitlement[i] && year >= plan.start_year) {
          note("Social Security at " + person.social_security_claim_age->to_string());
        } else if (n == 2 && m == entitlement[1 - i] && entitlement[i] < m && b > last && !(deceased && !(m < death_month))) {
          note("spouse's benefit added");
        }
        if (is_survivor(i) && m == survivor_start[i]) {
          const Money own_only =
              round_down_to_dollar(retirement_benefit(fed, person.birth, pia[i], reduction_entitlement(i, m), m));
          if (b > own_only) {
            note("survivor benefit");
          } else {
            out.notes.push_back(person.name + ": own benefit is larger than the survivor benefit (" + m.to_string() + ")");
          }
        }
        const bool on_survivor = is_survivor(i) && !(m < survivor_start[i]) && !(m < death_month) &&
                                 survivor_monthly(i, m) == b;
        if (on_survivor && survivor_start[i] < m) {
          const int restored = survivor_months_restored(i, m);
          if (restored > survivor_months_restored(i, add_months(m, -1))) {
            note("survivor benefit recalculated without the " + std::to_string(restored) +
                 (restored == 1 ? " month" : " months") + " the earnings test withheld");
          }
        }
        if (m == fra && withheld_months[i] > 0 && entitlement[i] < m && !on_survivor) {
          note("benefit recalculated at full retirement age without the " + std::to_string(withheld_months[i]) +
               (withheld_months[i] == 1 ? " month" : " months") + " the earnings test withheld");
        }
        benefit += b - withheld_in(i, m, b);
        last = b;
      }
      py.social_security_monthly = last;
    } else if (widowed) {
      benefit += annual_survivor_top_up(i, benefit);
    }
    py.social_security = benefit;
    h0.income.ira_distributions += py.withdrawal;
    h0.income.qualified_charitable_distributions += py.qcd;
    h0.income.social_security_benefits += py.social_security;
    cash_in += py.withdrawal - py.qcd + py.social_security;
    out.people.push_back(py);
  }
}

// Real estate and big one-off life events scheduled in this year, then the
// scheduled mortgage payments. Runs before payroll and funding, so the
// year's tax and withdrawals see the events.
void YearPass::life_events() {
  // Real estate & major one-off life events scheduled in this year.
  for (const auto& ev : plan.life_events) {
    if (ev.year != year) continue;
    const std::string tag = ev.label.empty() ? life_event_kind_key(ev.kind) : ev.label;
    if (ev.kind == LifeEventKind::HomeSale) {
      Money payoff;
      if (!ev.mortgage_id.empty()) {
        for (auto& am : active_mortgages) {
          if (am.id == ev.mortgage_id && am.balance > Money{}) {
            payoff += am.balance;
            am.balance = Money{};
            am.remaining_months = 0;
          }
        }
      }
      const Money amount_realized = max(Money{}, ev.sale_price - ev.selling_costs);
      const Money raw_gain = max(Money{}, amount_realized - ev.adjusted_basis);
      Money excluded;
      if (ev.primary_residence && ev.section_121_eligible && raw_gain > Money{}) {
        const std::string rule_key = filing.status == FilingStatus::MarriedJoint ? "fed.home_sale.exclusion.joint"
                                                                                 : "fed.home_sale.exclusion.other";
        const Money max_excl = fed.money(rule_key);
        excluded = min(raw_gain, max_excl);
      }
      const Money taxable = raw_gain - excluded;
      out.home_sale_gain_excluded += excluded;
      out.home_sale_gain_taxable += taxable;
      h0.income.long_term_capital_gains += taxable;
      const Money net_proceeds = ev.sale_price - ev.selling_costs - payoff;
      if (net_proceeds >= Money{}) {
        if (ev.destination == ProceedsDestination::Brokerage) {
          brokerage_deposits_after_sale += net_proceeds;
          out.event_brokerage_deposit += net_proceeds;
        } else {
          out.event_cash_in += net_proceeds;
          cash_in += net_proceeds;
        }
      } else {
        out.event_cash_out += -net_proceeds;
      }
      std::string note = "home sale (" + tag + "): " + ev.sale_price.to_string() + " sale";
      if (excluded > Money{}) note += ", " + excluded.to_string() + " IRC 121 excluded";
      if (taxable > Money{}) note += ", " + taxable.to_string() + " taxable LTCG";
      if (payoff > Money{}) note += ", " + payoff.to_string() + " mortgage paid off";
      if (net_proceeds >= Money{}) {
        note += ", " + net_proceeds.to_string() + " net proceeds to " + proceeds_destination_key(ev.destination);
      } else {
        note += ", " + (-net_proceeds).to_string() + " cash needed at closing";
      }
      out.notes.push_back(std::move(note));
    } else if (ev.kind == LifeEventKind::HomePurchase) {
      Money down = ev.down_payment;
      if (ev.mortgage) {
        if (down == Money{} && ev.purchase_price > ev.mortgage->principal) {
          down = ev.purchase_price - ev.mortgage->principal;
        }
      } else if (down == Money{}) {
        down = ev.purchase_price;
      }
      const Money cash_needed = down + ev.closing_costs;
      out.event_cash_out += cash_needed;
      std::string note = "home purchase (" + tag + "): " +
                         (ev.purchase_price > Money{} ? ev.purchase_price.to_string() + " price, " : std::string()) +
                         cash_needed.to_string() + " cash out";
      if (ev.mortgage && ev.mortgage->principal > Money{}) {
        active_mortgages.push_back(make_active_mortgage(*ev.mortgage));
        note += ", " + ev.mortgage->principal.to_string() + " mortgage (" +
                std::to_string(ev.mortgage->term_years) + " yr)";
      }
      out.notes.push_back(std::move(note));
    } else if (ev.kind == LifeEventKind::MortgagePayoff) {
      Money paid;
      if (!ev.mortgage_id.empty()) {
        Money budget = ev.amount;  // 0 means full remaining balance
        for (auto& am : active_mortgages) {
          if (am.id == ev.mortgage_id && am.balance > Money{}) {
            const Money p = (ev.amount > Money{}) ? min(budget, am.balance) : am.balance;
            am.balance -= p;
            if (am.balance == Money{}) am.remaining_months = 0;
            paid += p;
            if (ev.amount > Money{}) {
              budget -= p;
              if (budget <= Money{}) break;
            }
          }
        }
      } else {
        paid = ev.amount;
      }
      out.event_cash_out += paid;
      out.notes.push_back("mortgage payoff (" + tag + "): " + paid.to_string());
    } else if (ev.kind == LifeEventKind::Gift) {
      out.event_cash_out += ev.amount;  // PlanRun::estate_tax notes it, with its taxable part
    } else if (ev.kind == LifeEventKind::OneOffExpense) {
      out.event_cash_out += ev.amount;
      out.notes.push_back("one-off expense (" + tag + "): " + ev.amount.to_string());
    } else if (ev.kind == LifeEventKind::OneOffInflow) {
      if (ev.destination == ProceedsDestination::Brokerage) {
        brokerage_deposits_after_sale += ev.amount;
        out.event_brokerage_deposit += ev.amount;
      } else {
        out.event_cash_in += ev.amount;
        cash_in += ev.amount;
      }
      out.notes.push_back("one-off inflow (" + tag + "): " + ev.amount.to_string() + " to " +
                          proceeds_destination_key(ev.destination));
    } else if (ev.kind == LifeEventKind::CashToBrokerage) {
      const Money avail = max(Money{}, withdrawable_cash + out.event_cash_in - out.event_cash_out);
      const Money transfer = plan.spending ? min(ev.amount, avail) : ev.amount;
      if (transfer > Money{}) {
        out.event_cash_out += transfer;
        brokerage_deposits_after_sale += transfer;
        out.event_brokerage_deposit += transfer;
      }
      std::string note = "cash to brokerage (" + tag + "): " + transfer.to_string();
      if (plan.spending && transfer < ev.amount) {
        note += " (capped at available cash; requested " + ev.amount.to_string() + ")";
      }
      out.notes.push_back(std::move(note));
    }
  }

  // Scheduled annual P&I amortization for all active mortgages (12 monthly
  // integer-cent steps; mortgages paid off above already have balance == 0).
  for (auto& am : active_mortgages) {
    if (am.balance <= Money{} || am.remaining_months <= 0) continue;
    const int months = std::min(12, am.remaining_months);
    for (int m = 0; m < months; ++m) {
      if (am.balance <= Money{}) break;
      const Money month_int = Money::from_cents(detail::to_i64(detail::round_div(
          static_cast<detail::i128>(am.balance.cents()) * am.annual_rate.units(),
          static_cast<detail::i128>(12) * am.annual_rate.denominator())));
      Money month_pay = (am.remaining_months == 1) ? (am.balance + month_int)
                                                   : min(am.monthly_payment, am.balance + month_int);
      const Money month_prin = max(Money{}, month_pay - month_int);
      am.balance -= month_prin;
      --am.remaining_months;
      out.mortgage_payment += month_pay;
      out.mortgage_interest += month_int;
      out.mortgage_principal += month_prin;
    }
    out.mortgage_balance_end += am.balance;
  }
}

// Working-year employee FICA payroll taxes (OASDI per person up to wage
// base, uncapped 1.45% Medicare, and 0.9% Additional Medicare on combined
// household wages over the filing-status threshold). Pre-tax 401(k)
// deferrals do not reduce FICA wages. Then each spouse's qualified earned
// income (taxable wages, W-2 Box 1 after pre-tax 401(k) deferrals) for
// Wisconsin's married-couple credit.
void YearPass::payroll_and_earned_income() {
  {
    std::vector<Money> fica_wages;
    fica_wages.reserve(n + 1);
    for (const auto& py : out.people) {
      if (py.alive && py.wages > Money{}) fica_wages.push_back(py.wages);
    }
    const Money rec_wages = recurring.wages.for_year(year);
    if (rec_wages > Money{}) fica_wages.push_back(rec_wages);
    out.payroll = payroll_tax(fed, filing.status, fica_wages);
    out.payroll_tax = out.payroll.total();
  }
  if (filing.status == FilingStatus::MarriedJoint && n == 2 && out.people[0].alive && out.people[1].alive) {
    h0.wi_credit_inputs.primary_earned_income = out.people[0].wages - out.people[0].traditional_contribution;
    h0.wi_credit_inputs.spouse_earned_income = out.people[1].wages - out.people[1].traditional_contribution;
  }
}

// recurring_income wages belong to no one, so the earnings test
// (earnings_test) cannot count them; noted once, when someone receives
// benefits before full retirement age.
void YearPass::note_earnings_test() {
  if (by_pia && !earnings_test_noted && recurring.wages.for_year(year) > Money{}) {
    for (std::size_t i = 0; i < n; ++i) {
      const PlanPerson& person = plan.people[i];
      if (!out.people[i].alive || out.people[i].social_security == Money{}) continue;
      if (first_benefit_month(i) < month_reaching(person.birth, full_retirement_age(fed, person.birth)) &&
          YearMonth{year, 1} < month_reaching(person.birth, full_retirement_age(fed, person.birth))) {
        out.notes.push_back("recurring_income wages are not counted by the Social Security earnings test, which uses "
                            "each person's own wages");
        earnings_test_noted = true;
        break;
      }
    }
  }
}

// IRMAA for this premium year (depends only on MAGI already on record,
// except in an SSA-44 year, where it depends on this year's own MAGI).
void YearPass::irmaa() {
  std::map<int, MagiRecord> ssa44_from;
  if (ssa44 && ssa44_assumed) ssa44_from[year] = *ssa44_assumed;
  for (std::size_t i = 0; i < n; ++i) {
    auto& py = out.people[i];
    if (!py.alive) continue;
    py.irmaa = ssa44 ? irmaa_for_person(fed, Person{py.name, plan.people[i].birth}, year, ssa44_from, true, year)
                     : irmaa_for_person(fed, Person{py.name, plan.people[i].birth}, year, magi);
    const PlanPerson& person = plan.people[i];
    YearMonth start;
    if (const auto months = apply_medicare_deferral(fed, person, py.irmaa, year, deceased, i, death_year, &start)) {
      if (*months == 0) {
        out.notes.push_back(person.name + ": Medicare deferred past 65 (starts " + start.to_string() + ")");
      } else {
        out.notes.push_back(person.name + ": Medicare starts " + start.to_string() + " (deferred past 65), " +
                            std::to_string(*months) + " months this year");
      }
    }
    if (py.irmaa.computed()) {
      int months = py.irmaa.year().months_on_medicare;
      if (deceased && i == *deceased && year == death_year) {
        months = std::min(months, plan.people[i].death_date->month);
      }
      out.irmaa_surcharge += py.irmaa.year().monthly_addon * months;
      if (plan.people[i].medicare_part_d) {
        const Money part_d = py.irmaa.year().part_d_monthly_addon * months;
        out.irmaa_surcharge += part_d;
        out.irmaa_part_d += part_d;
      }
    } else if (py.irmaa.on_medicare()) {
      out.irmaa_unknown = true;
    }
  }
}

// Medicare premiums are medical expenses on Schedule A (and Wisconsin's
// Schedule 1): the standard Part B premium for each month on Medicare,
// through the month of death, and the IRMAA surcharges. Part D's own
// premium is not known: plans enter it with their medical expenses.
void YearPass::medicare_premiums() {
  for (std::size_t i = 0; i < n; ++i) {
    const auto& py = out.people[i];
    if (!py.alive || !py.irmaa.on_medicare()) continue;
    int months = py.irmaa.months_on_medicare;
    if (deceased && i == *deceased && year == death_year) months = std::min(months, plan.people[i].death_date->month);
    out.medical_premiums += fed.money("medicare.partb.standard_premium") * months;
  }
  out.medical_premiums += out.irmaa_surcharge;
  h0.expenses.medical_expenses += out.medical_premiums;
  h0.expenses.medical_insurance += out.medical_premiums;  // all medical care insurance
}

// Marketplace coverage: each month a person is enrolled, from
// marketplace_from until Medicare starts (through the month of death).
void YearPass::marketplace() {
  family_size = filing.status == FilingStatus::MarriedJoint ? 2 : 1;
  for (std::size_t i = 0; i < n; ++i) {
    const PlanPerson& person = plan.people[i];
    auto& py = out.people[i];
    if (!person.marketplace_benchmark_premium || !py.alive) continue;
    const Decimal f0 = age_rating_factor(fed, rating_age(person.birth, plan.start_year));
    const Decimal f = age_rating_factor(fed, rating_age(person.birth, year));
    const auto by_age = [&](Money m) {
      return Money::from_cents(detail::to_i64(detail::round_div(
          static_cast<detail::i128>(m.cents()) * f.units() * f0.denominator(),
          static_cast<detail::i128>(f0.units()) * f.denominator())));
    };
    const Money benchmark = by_age(benchmark_base[i]);
    const Money premium = by_age(premium_base[i]);
    const YearMonth from = person.marketplace_from.value_or(YearMonth{plan.start_year, 1});
    const YearMonth medicare = medicare_start(fed, person.birth);
    for (int m = 1; m <= 12; ++m) {
      const YearMonth ym{year, m};
      if (ym < from || ym >= medicare) continue;
      if (deceased && i == *deceased && year == death_year && m > person.death_date->month) continue;
      coverage[static_cast<std::size_t>(m - 1)].enrollment_premium += premium;
      coverage[static_cast<std::size_t>(m - 1)].benchmark_premium += benchmark;
      ++py.marketplace_months;
      py.marketplace_premium += premium;
      py.marketplace_benchmark += benchmark;
      covered = true;
    }
  }
  for (const auto& m : coverage) gross_premiums += m.enrollment_premium;
}

// Conversion limits for the year.
void YearPass::conversion_limits() {
  in_window = (!c.first_year || year >= *c.first_year) && (!c.last_year || year <= *c.last_year);
  if (in_window && c.kind == ConversionStrategy::Kind::FillBracket) {
    top = bracket_top(fed, filing.status, c.fill_rate);
    out.conversion_limit_rate = c.fill_rate;
    if (c.max_irmaa_tier) {
      const int lookback = static_cast<int>(fed.integer("irmaa.lookback_years"));
      // This year's MAGI sets IRMAA this year (SSA-44) or two years on,
      // unless that later year is itself an SSA-44 year.
      if (ssa44) {
        out.irmaa_magi_cap = irmaa_tier_ceiling(fed, filing, *c.max_irmaa_tier);
        out.irmaa_cap_premium_year = year;
      } else if (!plan.ssa44_override_years.count(year + lookback)) {
        const RuleSet& premium_set = owner.rule_set("us-federal", year + lookback);
        out.irmaa_magi_cap = irmaa_tier_ceiling(view(premium_set, trace), filing, *c.max_irmaa_tier);
        out.irmaa_cap_premium_year = year + lookback;
      }
    }
    if (c.max_aca_income_percent && covered) {
      out.aca_income_cap = Money::from_cents(poverty_line(fed, family_size).cents() * *c.max_aca_income_percent / 100);
    }
  }
  room_total = sum(room);
}

// The bucket life-event deposits go into: the first taxable equity one.
std::size_t YearPass::deposit_bucket() const {
  for (std::size_t i = 0; i < plan.brokerage_buckets.size(); ++i) {
    if (plan.brokerage_buckets[i].tax_treatment == BucketTaxTreatment::TaxableEquity) return i;
  }
  return 0;
}

// The year's price return of brokerage bucket i.
Decimal YearPass::year_rate_of_bucket(std::size_t i) const {
  const auto& b = plan.brokerage_buckets[i];
  if (!has_year_returns || b.tax_treatment != BucketTaxTreatment::TaxableEquity) return b.price_return;
  return rates.brokerage_buckets.empty() ? rates.brokerage_price : rates.brokerage_buckets[i];
}

// In the year of a death, the account's step-up (none if unset); else
// nullopt, and harvesting may run.
std::optional<Brokerage::StepUp> YearPass::step_up_this_year(const std::optional<Brokerage::StepUp>& step) const {
  if (!(deceased && year == death_year)) return std::nullopt;
  return step.value_or(Brokerage::StepUp::None);
}

// A brokerage sale of `amount` at the start of the year, with the year's
// deposits, growth and loss harvest, on copies of the lots.
BrokerageTrial YearPass::brokerage_trial(Money amount) const {
  BrokerageTrial t;
  const auto add = [&](Lots copy, LotMethod method, const Harvesting& harvest, Money s, Money deposit,
                       const Decimal& rate, const std::optional<Brokerage::StepUp>& step) {
    const LotYear y = lots_through_year(copy, method, harvest, s, deposit, rate, year, step_up_this_year(step));
    t.sale.short_term += y.sale.short_term;
    t.sale.long_term += y.sale.long_term;
    t.harvested.short_term += y.harvested.short_term;
    t.harvested.long_term += y.harvested.long_term;
    if (harvest.gains && !(deceased && year == death_year)) {
      t.harvestable_gain += harvestable_gain(copy, method, 2 * year + 1);
    }
  };
  if (multi_brokerage) {
    const std::vector<Money> sales = take_in_order(amount, brok_bal, brok_order);
    for (std::size_t i = 0; i < brok_bal.size(); ++i) {
      const auto& b = plan.brokerage_buckets[i];
      add(brok_lots[i], b.lot_method, b.harvest, sales[i], i == deposit_bucket() ? brokerage_deposits_after_sale : Money{},
          year_rate_of_bucket(i), b.step_up_at_death);
    }
  } else if (plan.brokerage) {
    const Brokerage& b = *plan.brokerage;
    add(lots, b.lot_method, b.harvest, amount, brokerage_deposits_after_sale, rates.brokerage_price, b.step_up_at_death);
  } else {
    // No account in the plan: only money a life event put in, at average
    // cost, without growth (as before).
    t.sale.long_term += amount - basis_of_sale(amount, brokerage, basis);
  }
  return t;
}

// The year's returns for a household: the premium tax credit (from
// income alone), Marketplace premiums after it as medical expenses, then
// the federal and state returns (household_taxes: the state tax is
// deducted on Schedule A).
Returns YearPass::returns(HouseholdYear h, bool traced) const {
  Returns r;
  const Rules f = traced ? fed : Rules::untraced(fed_set);
  if (covered) {
    const HouseholdTax income = federal_household_tax(Rules::untraced(fed_set), h);
    r.ptc = premium_tax_credit(f, aca_household_income(h, income), family_size, coverage);
    r.health = r.ptc->net_premiums();
    h.expenses.medical_expenses += r.health;
    h.expenses.medical_insurance += r.health;
  }
  if (state_set) {
    const Rules s = traced ? view(*state_set, trace) : Rules::untraced(*state_set);
    r.taxes = household_taxes(f, &s, h, plan.wisconsin);
  } else {
    r.taxes = household_taxes(f, nullptr, h, plan.wisconsin);
  }
  return r;
}

// The federal return the searches below test (bracket fill and
// withdrawal limits), without the full returns when it cannot differ.
// AGI, IRMAA MAGI and ACA household income do not depend on deductions;
// ordinary taxable income does, but only if Schedule A can beat the
// standard deduction once the state tax and Marketplace premiums are on
// it. Schedule A only grows with an expense (the IRC 68 limitation
// takes a share of the growth), so an upper bound on it is Schedule A
// with every Marketplace premium and taxes up to the SALT limit.
HouseholdTax YearPass::search_federal(const HouseholdYear& h) const {
  if (!state_set && !covered) return federal_household_tax(Rules::untraced(fed_set), h);
  HouseholdTax first = federal_household_tax(Rules::untraced(fed_set), h);
  // With AMT owed, itemizing can pay below the standard deduction.
  if (!first.itemized && first.amt.amt == Money{}) {
    HouseholdYear most = h;
    most.expenses.medical_expenses += gross_premiums;
    most.expenses.state_income_tax = Money::dollars(1'000'000'000);  // past any SALT limit
    const Money bound = figure_schedule_a(Rules::untraced(fed_set), most, first.agi, first.senior_deduction).total;
    if (bound <= first.standard_deduction + first.charitable_deduction) return first;
  }
  return returns(h, false).taxes.federal;
}

// Cash left after spending and tax, before the cash account, given an extra
// (spending) traditional withdrawal `x` and brokerage sale `s`.
Money YearPass::early_penalty_for(Money x, const std::vector<Money>& roth_w, Money* roth_earnings_out) const {
  const std::vector<Money> extra_from = take_in_order(x, room, order);
  Money total_penalty;
  Money total_roth_earnings;
  const Rules f = Rules::untraced(fed_set);
  for (std::size_t i = 0; i < n; ++i) {
    if (!out.people[i].alive || !under_59_half[i]) continue;
    const Money taxable_trad = (out.people[i].withdrawal - out.people[i].qcd) + extra_from[i];
    const Money rw = i < roth_w.size() ? roth_w[i] : Money{};
    const auto a =
        assess_early_withdrawal(f, true, taxable_trad, rule_of_55_cap[i], sepp_sched[i], rw, roth_basis[i]);
    total_penalty += a.penalty;
    total_roth_earnings += a.roth_earnings_withdrawn;
  }
  if (roth_earnings_out) *roth_earnings_out = total_roth_earnings;
  return total_penalty;
}

Money YearPass::net(Money x, Money s, const Evaluation& e) const {
  return cash_in + x + s - spending - out.event_cash_out - out.mortgage_payment - e.tax - out.irmaa_surcharge -
         out.payroll_tax - e.early_withdrawal_penalty - e.health;
}

// Taxes, given an extra (spending) traditional withdrawal `x` and brokerage
// sale `s`; the conversion is recomputed for them. `ibond_int`: I-bond
// interest a cash redemption would recognize.
Evaluation YearPass::eval_once(Money x, Money s, Money ibond_int, bool traced) const {
  Evaluation e;
  e.household = h0;
  e.household.income.roth_distributions = roth_income;
  Money roth_earnings_taxable;
  e.early_withdrawal_penalty = early_penalty_for(x, roth_withdraw_trial, &roth_earnings_taxable);
  e.household.income.ira_distributions += x + roth_earnings_taxable;
  const BrokerageTrial bt = brokerage_trial(s);
  e.household.income.long_term_capital_gains += bt.sale.long_term + bt.harvested.long_term;
  e.household.income.short_term_capital_gains += bt.sale.short_term + bt.harvested.short_term;
  if (ibond_int > Money{}) {
    e.household.income.taxable_interest += ibond_int;
    e.household.income.us_government_interest += ibond_int;
  }
  Money available = room_total - x;
  if (c.source) {
    // conversions.source: a named person converts only from their own
    // account, after their share of the spending withdrawal.
    std::vector<Money> left = room;
    const std::vector<Money> from = take_in_order(x, room, order);
    for (std::size_t i = 0; i < n; ++i) left[i] -= from[i];
    const ConversionSources cs = conversion_sources(plan, order, left);
    if (!cs.spill) available = cs.order.empty() ? Money{} : left[cs.order[0]];
  }
  if (in_window && c.kind == ConversionStrategy::Kind::Fixed) {
    if (auto it = c.fixed_by_year.find(year); it != c.fixed_by_year.end()) e.conversion = min(it->second, available);
  } else if (in_window && c.kind == ConversionStrategy::Kind::FillBracket) {
    const auto taxes_with = [&](Money amount) {
      HouseholdYear trial = e.household;
      trial.income.roth_conversions = amount;
      return search_federal(trial);
    };
    const auto fits = [&](Money amount) {
      const HouseholdTax t = taxes_with(amount);
      if (top && t.ordinary_taxable_income > *top) return false;
      if (out.irmaa_magi_cap && t.irmaa_magi > *out.irmaa_magi_cap) return false;
      if (out.aca_income_cap && aca_household_income(e.household, t) > *out.aca_income_cap) return false;
      return true;
    };
    e.conversion = largest_fitting(available, fits);
    if (e.conversion == available) {
      e.stopped_by = "balance";
    } else {
      const HouseholdTax t = taxes_with(e.conversion + Money::dollars(1));
      if (top && t.ordinary_taxable_income > *top) {
        e.stopped_by = "bracket";
      } else if (out.irmaa_magi_cap && t.irmaa_magi > *out.irmaa_magi_cap) {
        e.stopped_by = "irmaa";
      } else {
        e.stopped_by = "aca";
      }
    }
  }
  e.household.income.roth_conversions = e.conversion;
  if (bt.harvestable_gain > Money{}) {
    // Gain harvest: as much long-term gain as keeps taxable income within
    // the 0% bracket (and under any conversion IRMAA or ACA cap).
    const Money zero_top = fed.money("fed.capital_gains.zero_rate_max." + federal_status_key(filing.status));
    const auto fits = [&](Money g) {
      HouseholdYear trial = e.household;
      trial.income.long_term_capital_gains += g;
      const HouseholdTax t = search_federal(trial);
      if (t.taxable_income > zero_top) return false;
      if (out.irmaa_magi_cap && t.irmaa_magi > *out.irmaa_magi_cap) return false;
      if (out.aca_income_cap && aca_household_income(trial, t) > *out.aca_income_cap) return false;
      return true;
    };
    e.harvested_gain = largest_fitting(bt.harvestable_gain, fits);
    e.household.income.long_term_capital_gains += e.harvested_gain;
  }
  Returns r = returns(e.household, traced);
  e.household = std::move(r.taxes.household);
  e.federal = std::move(r.taxes.federal);
  e.state = std::move(r.taxes.state);
  e.tax = e.federal.total_federal_tax() + (e.state ? e.state->tax : Money{});
  e.ptc = std::move(r.ptc);
  e.health = r.health;
  return e;
}

// eval_once; when withdrawable I-bond cash buckets exist, solves the fixed
// point for pro-rata deferred interest recognized on any cash redemption
// needed to cover a shortfall.
Evaluation YearPass::evaluate(Money x, Money s, bool traced) const {
  if (!plan.spending || !has_withdrawable_ibond) return eval_once(x, s, Money{}, traced);
  Money ibond_int;
  Evaluation e;
  for (int pass = 0; pass < 20; ++pass) {
    e = eval_once(x, s, ibond_int, false);
    const Money delta = net(x, s, e);
    Money needed_int;
    if (delta < Money{}) {
      const std::vector<Money> drawn = take_in_order(-delta, cash_avail, cash_order);
      for (std::size_t i : cash_order) {
        if (plan.cash_buckets[i].tax_treatment == BucketTaxTreatment::IBond) {
          needed_int += ibond_redeemed_for(drawn[i], cash_avail[i], def_avail[i]);
        }
      }
    }
    if (needed_int == ibond_int) break;
    if (pass > 0 && needed_int <= ibond_int) {
      ibond_int = needed_int;
      e = eval_once(x, s, ibond_int, false);
      break;
    }
    ibond_int = needed_int;
  }
  return traced ? eval_once(x, s, ibond_int, true) : e;
}

// Funding: each source in order, at its maximum until one suffices,
// then sized to the smallest whole-dollar amount that funds the year.
// With withdrawal limits, sources first go only as far as the limits
// allow; then Roth; then, if Roth is not enough, past the limits.
void YearPass::fund_spending() {
  if (plan.brokerage) {
    if (auto it = plan.brokerage->planned_sales.find(year); it != plan.brokerage->planned_sales.end()) {
      sale = min(it->second, brokerage);
      out.planned_sale = sale;
      if (it->second > brokerage) {
        out.notes.push_back("planned brokerage sale " + it->second.to_string() + " is more than the account (" +
                            brokerage.to_string() + "): all of it sold");
      }
    }
  }
  if (plan.spending) {
    const bool brokerage_first = plan.withdrawal_order == WithdrawalOrder::BrokerageFirst;
    // Funded with `more` on hand beyond the withdrawable cash account (Roth, in the last step).
    const auto funded = [&](Money x, Money s, Money more) {
      return net(x, s, evaluate(x, s, false)) + withdrawable_cash + more >= Money{};
    };
    // Raises each source in order from its current amount toward its
    // upper bound; true once the year is funded.
    const auto raise = [&](Money upper_sale, Money upper_extra, Money more) {
      for (int k = 0; k < 2; ++k) {
        const bool is_sale = (k == 0) == brokerage_first;
        Money& amount = is_sale ? sale : extra;
        const Money upper = is_sale ? upper_sale : upper_extra;
        if (upper <= amount) continue;
        const Money from = amount;
        const auto with = [&](Money a) { return is_sale ? funded(extra, from + a, more) : funded(from + a, sale, more); };
        if (with(upper - from)) {
          amount = from + smallest_funding(upper - from, with);
          return true;
        }
        amount = upper;
      }
      return false;
    };
    if (!funded(extra, sale, Money{})) {
      const auto& wl = plan.withdrawal_limits;
      if (!wl.any()) {
        raise(brokerage, room_total, Money{});
      } else {
        // The limits for the year, and which one a sale or withdrawal breaks.
        std::optional<Money> wl_top, wl_irmaa, wl_aca;
        if (wl.max_bracket_rate) {
          wl_top = bracket_top(fed, filing.status, *wl.max_bracket_rate, "withdrawal_limits.max_bracket_rate");
        }
        if (wl.max_irmaa_tier) {
          const int lookback = static_cast<int>(fed.integer("irmaa.lookback_years"));
          if (ssa44) {
            wl_irmaa = irmaa_tier_ceiling(fed, filing, *wl.max_irmaa_tier);
          } else if (!plan.ssa44_override_years.count(year + lookback)) {
            const RuleSet& premium_set = owner.rule_set("us-federal", year + lookback);
            wl_irmaa = irmaa_tier_ceiling(view(premium_set, trace), filing, *wl.max_irmaa_tier);
          }
        }
        if (wl.max_aca_income_percent && covered) {
          wl_aca = Money::from_cents(poverty_line(fed, family_size).cents() * *wl.max_aca_income_percent / 100);
        }
        const auto broken = [&](Money x, Money s) -> std::string {
          HouseholdYear h = h0;
          h.income.ira_distributions += x;
          const BrokerageTrial bt = brokerage_trial(s);
          h.income.long_term_capital_gains += bt.sale.long_term + bt.harvested.long_term;
          h.income.short_term_capital_gains += bt.sale.short_term + bt.harvested.short_term;
          const HouseholdTax t = search_federal(h);
          if (wl_top && t.ordinary_taxable_income > *wl_top) return "bracket";
          if (wl_irmaa && t.irmaa_magi > *wl_irmaa) return "irmaa";
          if (wl_aca && aca_household_income(h, t) > *wl_aca) return "aca";
          return "";
        };
        // Each source's most within the limits, in order, the earlier at its
        // most. A planned sale stays, whatever the limits.
        const Money planned = sale;
        limit_already_passed = !broken(Money{}, planned).empty();
        Money cap_sale = planned;
        Money cap_extra;
        std::string limited_by;
        for (int k = 0; k < 2; ++k) {
          const bool is_sale = (k == 0) == brokerage_first;
          const Money upper = is_sale ? brokerage : room_total;
          const auto fits = [&](Money a) { return is_sale ? broken(cap_extra, a).empty() : broken(a, cap_sale).empty(); };
          Money& cap = is_sale ? cap_sale : cap_extra;
          cap = largest_fitting(upper, fits);
          if (is_sale) cap = max(cap, planned);
          if (cap < upper) {
            limited_by = is_sale ? broken(cap_extra, cap + Money::dollars(1)) : broken(cap + Money::dollars(1), cap_sale);
          }
        }
        if (!raise(cap_sale, cap_extra, Money{}) && !limited_by.empty()) {
          out.withdrawal_limited_by = limited_by;
          Money roth_available;
          for (std::size_t i = 0; i < n; ++i) {
            if (out.people[i].alive) roth_available += roth[i];
          }
          if (!funded(extra, sale, roth_available)) {
            out.withdrawal_limit_exceeded = true;
            raise(brokerage, room_total, roth_available);
          }
        }
      }
    }
  }
}

// The year's returns for the funding found. Spending the cash and accounts
// do not cover comes from Roth (move_money). With a homestead credit, that
// Roth withdrawal is household income and lowers the credit, which takes
// more Roth: from none, each pass uses the last pass's need. The need only
// grows, and the credit only falls, so it settles.
Evaluation YearPass::settle_returns() {
  Evaluation e = evaluate(extra, sale, true);
  bool any_under_59_half = false;
  for (std::size_t i = 0; i < n; ++i) {
    if (out.people[i].alive && under_59_half[i]) any_under_59_half = true;
  }
  const bool need_homestead_loop = e.state && e.state->homestead_credit > Money{};
  if (plan.spending && (need_homestead_loop || any_under_59_half)) {
    std::vector<Money> room_after_extra = room;
    const std::vector<Money> extra_from = take_in_order(extra, room, order);
    for (std::size_t i = 0; i < n; ++i) room_after_extra[i] -= extra_from[i];
    for (int pass = 0; pass < 100; ++pass) {
      std::vector<Money> conv_from;
      if (c.source) {
        const ConversionSources cs = conversion_sources(plan, order, room_after_extra);
        conv_from = take_in_order(e.conversion, room_after_extra, cs.order);
      } else {
        conv_from = take_in_order(e.conversion, room_after_extra, order);
      }
      std::vector<Money> roth_room(n);
      Money roth_available;
      for (std::size_t i = 0; i < n; ++i) {
        if (out.people[i].alive) {
          roth_room[i] = roth[i] + conv_from[i];
          roth_available += roth_room[i];
        }
      }
      const Money need = min(max(-(net(extra, sale, e) + withdrawable_cash), Money{}), roth_available);
      const std::vector<Money> roth_from = take_in_order(need, roth_room, order);
      if (need <= roth_income && roth_from == roth_withdraw_trial) break;
      roth_income = need;
      roth_withdraw_trial = roth_from;
      e = evaluate(extra, sale, true);
      if (!any_under_59_half && (!e.state || e.state->homestead_credit == Money{})) break;
    }
  }
  return e;
}

// The returns into the year, and notes on them.
void YearPass::note_returns(const Evaluation& e) {
  harvest_gain_target = e.harvested_gain;
  out.conversion_stopped_by = e.stopped_by;
  out.household = e.household;
  out.federal = e.federal;
  out.state = e.state;
  out.premium_tax_credit = e.ptc;
  out.health_premiums = e.health;
  out.medical_premiums += e.health;
  if (out.federal.itemized && out.federal.schedule_a) {
    const ScheduleA& a = *out.federal.schedule_a;
    std::string what = "itemized deductions " + a.total.to_string() + " (standard " +
                       out.federal.standard_deduction.to_string() +
                       (out.federal.itemized_for_amt ? ", smaller, but itemizing lowers AMT more" : "") + "): ";
    std::vector<std::string> parts;
    if (a.medical > Money{}) parts.push_back("medical " + a.medical.to_string());
    if (a.taxes_deducted > Money{}) {
      parts.push_back("taxes " + a.taxes_deducted.to_string() +
                      (a.taxes_deducted < a.taxes ? " (SALT limit " + a.taxes_limit.to_string() + ")" : ""));
    }
    if (a.interest > Money{}) parts.push_back("interest " + a.interest.to_string());
    if (a.gifts_deducted > Money{}) parts.push_back("gifts " + a.gifts_deducted.to_string());
    if (a.overall_limitation > Money{}) parts.push_back("less " + a.overall_limitation.to_string() + " (IRC 68)");
    for (std::size_t i = 0; i < parts.size(); ++i) what += (i ? ", " : "") + parts[i];
    out.notes.push_back(what);
  }
  if (const AlternativeMinimumTax& amt = out.federal.amt; amt.amt > Money{}) {
    out.notes.push_back("AMT " + amt.amt.to_string() + ": AMT income " + amt.amti.to_string() + ", exemption " +
                        amt.exemption.to_string() + " after the phase-out, tentative minimum tax " +
                        amt.tentative_minimum_tax.to_string() + " over regular tax " + amt.regular_tax.to_string() +
                        " (Form 6251)");
  }
  if (out.federal.charitable_deduction > Money{}) {
    out.notes.push_back("charitable deduction without itemizing " + out.federal.charitable_deduction.to_string() +
                        " (Form 1040 line 12f)");
  }
  if (const auto& st = out.state) {
    if (st->subtraction_medical_care_insurance > Money{}) {
      out.notes.push_back("Wisconsin medical care insurance subtraction " +
                          st->subtraction_medical_care_insurance.to_string());
    }
    if (st->credits > Money{}) {
      std::string what = "Wisconsin credits " + st->credits.to_string() + " (";
      std::vector<std::string> parts;
      if (st->itemized_deduction_credit > Money{}) parts.push_back("itemized deduction " + st->itemized_deduction_credit.to_string());
      if (st->school_property_tax_credit > Money{}) parts.push_back("school property tax " + st->school_property_tax_credit.to_string());
      if (st->married_couple_credit > Money{}) parts.push_back("married couple " + st->married_couple_credit.to_string());
      for (std::size_t k = 0; k < parts.size(); ++k) what += (k ? ", " : "") + parts[k];
      what += ")";
      if (st->credits < st->itemized_deduction_credit + st->school_property_tax_credit + st->married_couple_credit) {
        what += ", limited to the tax";
      }
      out.notes.push_back(what);
    }
    if (st->homestead_credit > Money{}) {
      out.notes.push_back("Wisconsin homestead credit " + st->homestead_credit.to_string() + " (refundable; household income " +
                          st->homestead_household_income.to_string() + ", property taxes and rent " +
                          st->homestead_property_taxes.to_string() + ")");
    }
    // IRC 68 as Wisconsin adopts it.
    if (st->itemized_limitation > Money{}) {
      out.notes.push_back("Wisconsin IRC 68 limitation: AGI over the " +
                          st->itemized_limitation_threshold.to_string() +
                          " applicable amount takes " + st->itemized_limitation.to_string() +
                          " off the limited deductions; Schedule 1's interest and gifts keep " +
                          st->itemized_limitation_share->to_string() + " (" +
                          st->itemized_limited_away.to_string() + " less)");
    }
    if (st->itemized_limitation_waived) {
      out.notes.push_back("Wisconsin IRC 68 limitation waived: federal AMT is owed");
    } else if (st->itemized_limitation_waiver_undone) {
      out.notes.push_back("Wisconsin IRC 68 limitation kept although federal AMT is owed: without it the lower "
                          "Wisconsin tax, deducted federally, would leave no AMT");
    }
    if (st->retirement_subtraction_declined > Money{}) {
      out.notes.push_back("Wisconsin 67+ retirement subtraction (" + st->retirement_subtraction_declined.to_string() +
                          ") not claimed: the credits it bars save more (tax " + st->tax.to_string() + " instead of " +
                          st->other_choice_tax->to_string() + ")");
    } else if (st->credits_given_up > Money{}) {
      out.notes.push_back("Wisconsin 67+ retirement subtraction claimed: it saves more than the credits it bars (" +
                          st->credits_given_up.to_string() + ")");
    }
  }
  if (e.ptc) {
    out.notes.push_back("Marketplace: premiums " + e.ptc->enrollment_premiums.to_string() + ", premium tax credit " +
                        e.ptc->credit.to_string() + " (household income " +
                        (e.ptc->income_percent > 400 ? std::string("over 400") : std::to_string(e.ptc->income_percent)) +
                        "% of the poverty line)");
  }
  if (e.ptc && !e.ptc->eligible) {
    out.notes.push_back(e.ptc->income_percent > 400
                            ? "household income over 400% of the poverty line: no premium tax credit"
                            : "household income under 100% of the poverty line: no premium tax credit "
                              "(Medicaid is not modeled)");
  }
  magi[year] = out.federal.irmaa_record();
}

// Capital losses and gifts carried into next year.
void YearPass::carry_over() {
  // Capital loss carryovers into next year; after a death the survivor
  // keeps their half (the account is joint).
  carry = CapitalLossCarryovers{out.federal.capital_loss_carryover_short_next,
                                out.federal.capital_loss_carryover_long_next,
                                out.state ? out.state->capital_loss_carryover_short_next : Money{},
                                out.state ? out.state->capital_loss_carryover_long_next : Money{}};
  if (deceased && year == death_year) {
    const Decimal half = Decimal::parse("0.5");
    const CapitalLossCarryovers before = carry;
    for (Money* m : {&carry.short_term, &carry.long_term, &carry.wi_short_term, &carry.wi_long_term}) {
      *m = multiply(*m, half);
    }
    if (before.short_term + before.long_term + before.wi_short_term + before.wi_long_term > Money{}) {
      out.notes.push_back("the survivor keeps half the capital loss carryover (federal " +
                          (carry.short_term + carry.long_term).to_string() + " of " +
                          (before.short_term + before.long_term).to_string() + ")");
    }
  }
  out.capital_loss_carryover_next = carry;

  // Gifts carried over: figured on Schedule A whether or not the year
  // itemizes (a standard deduction year uses them up too). After a death
  // the deceased's share of what is left lapses (Reg. 1.170A-10(d)(4)(iii));
  // the plan takes it as half, the gifts being the household's.
  gift_carry.clear();
  if (const auto& a = out.federal.schedule_a) {
    gift_carry = a->gifts_carryover_next;
    if (a->gifts_carryover_used > Money{} || a->gifts_carryover_expired > Money{} || !gift_carry.empty()) {
      Money next;
      for (const auto& gift : gift_carry) next += gift.amount;
      std::string what = "gifts carried over: " + a->gifts_carryover_used.to_string() + " of " +
                         a->gifts_carryover_in.to_string() + " used";
      if (!out.federal.itemized && a->gifts_carryover_used > Money{}) what += " (used up without itemizing)";
      if (a->gifts_carryover_expired > Money{}) what += ", " + a->gifts_carryover_expired.to_string() + " expired";
      what += ", " + next.to_string() + " to next year";
      if (a->gifts_over_limit > Money{}) {
        what += " (" + a->gifts_over_limit.to_string() + " over 60% of AGI this year";
        if (a->gifts_floor_carried > Money{}) what += ", and " + a->gifts_floor_carried.to_string() + " the 0.5% floor took";
        what += ")";
      }
      out.notes.push_back(what);
    }
  }
  // Wisconsin's own, figured the same way under its limit.
  wi_gift_carry.clear();
  if (const auto& st = out.state) {
    wi_gift_carry = st->gifts_carryover_next;
    if (st->gifts_carryover_used > Money{} || st->gifts_carryover_expired > Money{} || !wi_gift_carry.empty()) {
      Money next;
      for (const auto& gift : wi_gift_carry) next += gift.amount;
      std::string what = "Wisconsin gifts carried over: " + st->gifts_carryover_used.to_string() + " of " +
                         st->gifts_carryover_in.to_string() + " used";
      if (st->gifts_carryover_expired > Money{}) what += ", " + st->gifts_carryover_expired.to_string() + " expired";
      what += ", " + next.to_string() + " to next year";
      if (st->gifts_over_limit > Money{}) what += " (" + st->gifts_over_limit.to_string() + " over 50% of AGI this year)";
      out.notes.push_back(what);
    }
  }
  if (deceased && year == death_year) {
    const auto halve = [](std::vector<CharitableCarryover>& carryover, Money& before, Money& kept) {
      for (auto& gift : carryover) {
        before += gift.amount;
        gift.amount = multiply(gift.amount, Decimal::parse("0.5"));
        kept += gift.amount;
      }
    };
    Money before, kept, wi_before, wi_kept;
    halve(gift_carry, before, kept);
    halve(wi_gift_carry, wi_before, wi_kept);
    if (before > Money{}) {
      out.notes.push_back("the survivor keeps half the gifts carried over (" + kept.to_string() + " of " +
                          before.to_string() + ")");
    }
    if (wi_before > Money{}) {
      out.notes.push_back("the survivor keeps half the Wisconsin gifts carried over (" + wi_kept.to_string() +
                          " of " + wi_before.to_string() + ")");
    }
  }
  out.charitable_carryover_next = gift_carry;
  out.wi_charitable_carryover_next = wi_gift_carry;
}

// Who the extra withdrawal, the conversion and any Roth withdrawal come
// from; the cash account.
void YearPass::move_money(const Evaluation& e) {
  const std::vector<Money> extra_from = take_in_order(extra, room, order);
  for (std::size_t i = 0; i < n; ++i) {
    out.people[i].spending_withdrawal = extra_from[i];
    out.people[i].withdrawal += extra_from[i];
    room[i] -= extra_from[i];
  }
  std::vector<Money> conversion_from;
  if (c.source) {
    const ConversionSources cs = conversion_sources(plan, order, room);
    conversion_from = take_in_order(e.conversion, room, cs.order);
  } else {
    conversion_from = take_in_order(e.conversion, room, order);
  }
  std::vector<Money> roth_room(n);
  for (std::size_t i = 0; i < n; ++i) {
    out.people[i].conversion = conversion_from[i];
    if (out.people[i].alive) roth_room[i] = roth[i] + conversion_from[i];
  }
  if (plan.spending) {
    const Money delta = net(extra, sale, e);
    Money left = delta + withdrawable_cash;
    if (multi_cash) {
      cash_bal = cash_avail;
      cash_deferred = def_avail;
      if (delta >= Money{}) {
        cash_bal[cash_deposit_idx] += delta;
        out.cash_buckets[cash_deposit_idx].deposit = delta;
      } else {
        const std::vector<Money> drawn = take_in_order(-delta, cash_bal, cash_order);
        for (std::size_t i = 0; i < cash_bal.size(); ++i) {
          if (drawn[i] > Money{} && plan.cash_buckets[i].tax_treatment == BucketTaxTreatment::IBond) {
            const Money ri = ibond_redeemed_for(drawn[i], cash_avail[i], def_avail[i]);
            out.cash_buckets[i].redeemed_interest = ri;
            cash_deferred[i] -= ri;
          }
          cash_bal[i] -= drawn[i];
          out.cash_buckets[i].withdrawal = drawn[i];
        }
      }
    }
    if (left < Money{}) {
      const std::vector<Money> roth_from = take_in_order(-left, roth_room, order);
      for (std::size_t i = 0; i < n; ++i) {
        out.people[i].roth_withdrawal = roth_from[i];
      }
      left += sum(roth_from);
      if (!out.withdrawal_limited_by.empty()) {
        out.roth_for_limit = sum(roth_from);
        const std::string which = out.withdrawal_limited_by == "bracket" ? "the bracket"
                                  : out.withdrawal_limited_by == "irmaa" ? "the IRMAA tier"
                                                                         : "the premium tax credit";
        const std::string from_roth = out.roth_for_limit.to_string() + " from Roth";
        if (out.withdrawal_limit_exceeded) {
          out.notes.push_back("withdrawals went past the limit for " + which + ": Roth ran out (" + from_roth + ")");
        } else if (limit_already_passed) {
          out.notes.push_back(from_roth + ": income was already past the limit for " + which +
                              ", and more sales or withdrawals would only go further past it");
        } else {
          out.notes.push_back(from_roth + " to stay within the limit for " + which);
        }
      }
      if (left < Money{}) {
        out.unfunded = -left;
        out.notes.push_back("unfunded " + out.unfunded.to_string() + ": every account is empty");
        left = Money{};
      }
    }
    if (multi_cash) {
      for (std::size_t i = 0; i < cash_bal.size(); ++i) {
        out.cash_buckets[i].deferred_interest_end = cash_deferred[i];
        out.cash_buckets[i].end = cash_bal[i];
      }
      cash = sum(cash_bal);
    } else {
      cash = left;
    }
    out.cash_end = cash;
  }
  // Assess IRC 72(t) early-withdrawal penalty & exceptions (Rule of 55,
  // 72(t) SEPP, Roth contribution basis ordering) with traced rules.
  for (std::size_t i = 0; i < n; ++i) {
    auto& py = out.people[i];
    if (!py.alive || !under_59_half[i]) continue;
    const Money taxable_trad = py.withdrawal - py.qcd;
    if (taxable_trad <= Money{} && py.roth_withdrawal <= Money{}) continue;
    const auto a = assess_early_withdrawal(fed, true, taxable_trad, rule_of_55_cap[i], sepp_sched[i],
                                           py.roth_withdrawal, roth_basis[i]);
    py.rule_of_55_exempt = a.rule_of_55_exempt;
    py.sepp_exempt = a.sepp_exempt;
    py.roth_basis_withdrawn = a.roth_basis_withdrawn;
    py.roth_earnings_withdrawn = a.roth_earnings_withdrawn;
    py.early_withdrawal_penalty = a.penalty;
    out.early_withdrawal_penalty += a.penalty;
    if (a.rule_of_55_exempt > Money{}) {
      out.notes.push_back(py.name + ": Rule of 55 exempts " + a.rule_of_55_exempt.to_string() +
                          " of employer-plan traditional withdrawal from the 10% penalty (IRC 72(t)(2)(A)(v))");
    }
    if (a.sepp_exempt > Money{}) {
      out.notes.push_back(py.name + ": 72(t) SEPP exempts " + a.sepp_exempt.to_string() +
                          " from the 10% penalty (IRC 72(t)(2)(A)(iv))");
      if (taxable_trad > a.rule_of_55_exempt + a.sepp_exempt) {
        out.notes.push_back(py.name + ": traditional withdrawal exceeded 72(t) SEPP schedule by " +
                            (taxable_trad - a.rule_of_55_exempt - a.sepp_exempt).to_string() +
                            " (excess penalized; modifying an active SEPP account risks IRC 72(t)(4) recapture)");
      }
    }
    if (py.roth_withdrawal > Money{}) {
      if (a.roth_earnings_withdrawn > Money{}) {
        out.notes.push_back(py.name + ": Roth withdrawal before 59 1/2 (" + py.roth_withdrawal.to_string() + "): " +
                            a.roth_basis_withdrawn.to_string() + " contribution basis (tax/penalty-free), " +
                            a.roth_earnings_withdrawn.to_string() + " earnings (taxed as ordinary income + 10% penalty)");
      } else {
        out.notes.push_back(py.name + ": Roth withdrawal before 59 1/2 (" + py.roth_withdrawal.to_string() +
                            "): covered by contribution basis (tax- and penalty-free under IRC 408A(d)(4))");
      }
    }
    if (a.penalty > Money{}) {
      out.notes.push_back(py.name + ": early-withdrawal penalty " + a.penalty.to_string() + " (10% on " +
                          (a.penalized_traditional + a.roth_earnings_withdrawn).to_string() +
                          " before age 59 1/2, IRC 72(t))");
    }
  }
}

// Brokerage: the sale's basis leaves; the rest grows.
void YearPass::brokerage_year_end() {
  // One account's year on its lots, then the share of the gain harvest it
  // takes; the year's figures, and notes for harvests and a step-up.
  Money gain_left = harvest_gain_target;
  struct AccountYear {
    Realized sale;
    Realized harvested;
    Money harvested_gain;
  };
  const auto account_year = [&](Lots& account, LotMethod method, const Harvesting& harvest, Money s, Money deposit,
                                const Decimal& rate, const std::optional<Brokerage::StepUp>& step,
                                const std::string& who) {
    AccountYear a;
    const std::optional<Brokerage::StepUp> death = step_up_this_year(step);
    const LotYear y = lots_through_year(account, method, harvest, s, deposit, rate, year, death);
    a.sale = y.sale;
    a.harvested = y.harvested;
    if (harvest.gains && !death && gain_left > Money{}) {
      a.harvested_gain = harvest_gains(account, method, gain_left, 2 * year + 1);
      gain_left -= a.harvested_gain;
    }
    const std::string prefix = who.empty() ? std::string("brokerage") : who;
    if (a.harvested.total() < Money{}) {
      std::string note = prefix + ": harvested a loss of " + (-a.harvested.total()).to_string();
      if (a.harvested.short_term < Money{}) note += " (short-term " + (-a.harvested.short_term).to_string() + ")";
      note += " at year-end, reinvested in a similar fund (not substantially identical: no wash sale, IRC 1091)";
      out.notes.push_back(std::move(note));
    }
    if (a.harvested_gain > Money{}) {
      out.notes.push_back(prefix + ": harvested " + a.harvested_gain.to_string() +
                          " of long-term gain at year-end in the 0% bracket, bought back at once (basis raised)");
    }
    if (death && *death != Brokerage::StepUp::None && lots_value(account) > Money{}) {
      out.notes.push_back((who.empty() ? std::string() : who + ": ") + "brokerage basis stepped up (" +
                          (*death == Brokerage::StepUp::Full ? "full" : "half") + ") to " +
                          lots_basis(account).to_string() + " at year-end value");
    }
    return a;
  };
  const auto add_up = [&](const AccountYear& a) {
    out.realized_gain += a.sale.long_term;
    out.realized_short_term_gain += a.sale.short_term;
    out.harvested_loss += a.harvested.total();
    out.harvested_loss_short_term += a.harvested.short_term;
    out.harvested_gain += a.harvested_gain;
  };
  out.realized_gain = Money{};
  if (multi_brokerage) {
    const std::vector<Money> sales = take_in_order(sale, brok_bal, brok_order);
    out.brokerage_sale = sale;
    for (std::size_t i = 0; i < brok_bal.size(); ++i) {
      const auto& b = plan.brokerage_buckets[i];
      const Money dep_i = i == deposit_bucket() ? brokerage_deposits_after_sale : Money{};
      const AccountYear a =
          account_year(brok_lots[i], b.lot_method, b.harvest, sales[i], dep_i, year_rate_of_bucket(i),
                       b.step_up_at_death, b.name);
      add_up(a);
      brok_bal[i] = lots_value(brok_lots[i]);
      brok_basis[i] = lots_basis(brok_lots[i]);
      auto& bby = out.brokerage_buckets[i];
      bby.sale = sales[i];
      bby.realized_gain = a.sale.long_term;
      bby.realized_short_term_gain = a.sale.short_term;
      bby.harvested_loss = a.harvested.total();
      bby.harvested_loss_short_term = a.harvested.short_term;
      bby.harvested_gain = a.harvested_gain;
      bby.end = brok_bal[i];
      bby.basis_end = brok_basis[i];
    }
    brokerage = sum(brok_bal);
    basis = sum(brok_basis);
    out.brokerage_end = brokerage;
    out.brokerage_basis_end = basis;
  } else if (plan.brokerage) {
    const Brokerage& b = *plan.brokerage;
    out.brokerage_sale = sale;
    if (out.planned_sale > Money{}) {
      out.notes.push_back("planned brokerage sale " + out.planned_sale.to_string() +
                          (sale > out.planned_sale ? ", and " + (sale - out.planned_sale).to_string() + " more for spending"
                                                   : std::string()));
    }
    add_up(account_year(lots, b.lot_method, b.harvest, sale, brokerage_deposits_after_sale, rates.brokerage_price,
                        b.step_up_at_death, ""));
    brokerage = lots_value(lots);
    basis = lots_basis(lots);
    out.brokerage_end = brokerage;
    out.brokerage_basis_end = basis;
  } else if (brokerage > Money{} || brokerage_deposits_after_sale > Money{}) {
    out.brokerage_start = brokerage;
    basis += brokerage_deposits_after_sale;
    brokerage += brokerage_deposits_after_sale;
    out.brokerage_end = brokerage;
    out.brokerage_basis_end = basis;
  }
}

// Balances; after the year of death the survivor holds both accounts.
// Contributions arrive through the year from paychecks, so they are added
// after growth on the start-of-year balance.
void YearPass::account_balances() {
  for (std::size_t i = 0; i < n; ++i) {
    auto& py = out.people[i];
    const auto year_rate = [&](const std::vector<Decimal>& by_person) {
      return by_person.empty() ? rates.investment : by_person[i];
    };
    const Decimal trad_rate = has_year_returns ? year_rate(rates.traditional)
                                               : plan.people[i].traditional_return.value_or(rates.investment);
    const Decimal roth_rate = has_year_returns ? year_rate(rates.roth)
                                               : plan.people[i].roth_return.value_or(rates.investment);
    traditional[i] = grow(traditional[i] - py.withdrawal - py.conversion, trad_rate) +
                     py.traditional_contribution + py.employer_match + py.pension_lump_sum;
    roth[i] = grow(roth[i] + py.conversion - py.roth_withdrawal, roth_rate) + py.roth_contribution;
    if (rule_of_55_bal[i] > Money{}) {
      const Money drawn = min(rule_of_55_bal[i], py.withdrawal + py.conversion);
      rule_of_55_bal[i] = min(grow(rule_of_55_bal[i] - drawn, trad_rate), traditional[i]);
    }
    if (sepp_bal[i] > Money{}) {
      const Money drawn = min(sepp_bal[i], py.sepp_withdrawal);
      sepp_bal[i] = min(grow(sepp_bal[i] - drawn, trad_rate), traditional[i]);
    }
    const Money basis_drawn = under_59_half[i] ? py.roth_basis_withdrawn : min(roth_basis[i], py.roth_withdrawal);
    roth_basis[i] = min(roth_basis[i] - basis_drawn + py.roth_contribution, roth[i]);
    py.roth_basis_end = roth_basis[i];
  }
  if (deceased && year == death_year) {
    const std::size_t s = *deceased == 0 ? 1 : 0;
    traditional[s] += traditional[*deceased];
    roth[s] += roth[*deceased];
    roth_basis[s] = min(roth_basis[s] + roth_basis[*deceased], roth[s]);
    traditional[*deceased] = Money{};
    roth[*deceased] = Money{};
    rule_of_55_bal[*deceased] = Money{};
    sepp_bal[*deceased] = Money{};
    roth_basis[*deceased] = Money{};
  }
  for (std::size_t i = 0; i < n; ++i) {
    out.people[i].traditional_end = traditional[i];
    out.people[i].roth_end = roth[i];
  }
}

}  // namespace

PlanResult run_plan(const Plan& plan, const std::filesystem::path& rules_dir, Trace* trace) {
  RulesCache rules(rules_dir);
  return run_plan(plan, rules, trace);
}

PlanResult run_plan(const Plan& plan, RulesCache& rules, Trace* trace) {
  validate_plan(plan);
  PlanRun run(plan, rules, trace);
  // Guardrails act on returns that differ from the plan's own: against the
  // plan's path on those.
  Plan on_own_returns;
  std::optional<PlanRun> own;
  if (plan.spending_guardrails && !plan.returns_by_year.empty()) {
    on_own_returns = plan;
    on_own_returns.returns_by_year.clear();
    on_own_returns.spending_guardrails.reset();
    // With inflation by year, the plan's returns at the inflation that
    // happened: shifted like its other rates.
    const Decimal assumed = plan.inflation.value_or(plan.rules_growth.cpi_u);
    for (const auto& [y, i] : plan.inflation_by_year) {
      YearReturns r{shifted_rate(plan.investment_return, i, assumed), shifted_rate(plan.cash_return, i, assumed),
                    shifted_rate(plan.brokerage ? plan.brokerage->price_return : Decimal{}, i, assumed)};
      for (const auto& person : plan.people) {
        r.traditional.push_back(shifted_rate(person.traditional_return.value_or(plan.investment_return), i, assumed));
        r.roth.push_back(shifted_rate(person.roth_return.value_or(plan.investment_return), i, assumed));
      }
      for (const auto& b : plan.brokerage_buckets) r.brokerage_buckets.push_back(shifted_rate(b.price_return, i, assumed));
      on_own_returns.returns_by_year[y] = std::move(r);
    }
    own.emplace(on_own_returns, rules, nullptr);
    (void)own->run();
    run.expected = &own->path;
  }
  return run.run();
}

std::optional<Money> after_tax_value(const Plan& plan, const PlanYear& y) {
  if (!plan.ending_traditional_tax_rate) return std::nullopt;
  Money traditional, roth;
  for (const auto& p : y.people) {
    traditional += p.traditional_end;
    roth += p.roth_end;
  }
  const Money unrealized = max(y.brokerage_end - y.brokerage_basis_end, Money{});
  return y.cash_end + roth + traditional - multiply(traditional, *plan.ending_traditional_tax_rate) + y.brokerage_end -
         multiply(unrealized, plan.ending_capital_gains_tax_rate);
}

// ---- JSON -----------------------------------------------------------------

namespace {

using nlohmann::json;

Money money_field(const json& j, const std::string& key, const std::string& where) {
  if (!j.contains(key)) return Money{};
  const auto& v = j.at(key);
  if (!v.is_string()) throw std::invalid_argument(where + key + ": amounts are strings, e.g. \"1234.56\"");
  try {
    return Money::parse(v.get<std::string>());
  } catch (const std::exception& e) {
    throw std::invalid_argument(where + key + ": " + e.what());
  }
}

Decimal rate_field(const json& j, const std::string& key, const std::string& where) {
  if (!j.contains(key)) return Decimal{};
  const auto& v = j.at(key);
  if (!v.is_string()) throw std::invalid_argument(where + key + ": rates are strings, e.g. \"0.05\"");
  try {
    return Decimal::parse(v.get<std::string>());
  } catch (const std::exception& e) {
    throw std::invalid_argument(where + key + ": " + e.what());
  }
}

// A share from 0 to 1; not given (or null): nullopt.
std::optional<Decimal> share_field(const json& j, const std::string& key, const std::string& where) {
  if (!j.contains(key) || j.at(key).is_null()) return std::nullopt;
  return rate_field(j, key, where);
}

std::map<int, Money> by_year(const json& j, const std::string& key, const std::string& where) {
  std::map<int, Money> out;
  if (!j.contains(key)) return out;
  for (const auto& [y, v] : j.at(key).items()) {
    int year = 0;
    try {
      year = std::stoi(y);
    } catch (const std::exception&) {
      throw std::invalid_argument(where + key + ": \"" + y + "\" is not a year");
    }
    out[year] = money_field(j.at(key), y, where + key + ".");
  }
  return out;
}

void check_keys(const json& j, std::initializer_list<const char*> allowed, const std::string& where) {
  if (!j.is_object()) throw std::invalid_argument(where + ": expected an object");
  for (const auto& [k, v] : j.items()) {
    bool ok = false;
    for (const char* a : allowed) ok = ok || k == a;
    if (!ok) throw std::invalid_argument(where + ": unknown field \"" + k + "\"");
  }
}

// lot_method, lots, harvest_losses and harvest_gains of a brokerage
// account or bucket. With lots, the balance and basis are their sums; a
// balance or basis also given must equal them.
void parse_lots(const json& j, const std::string& w, LotMethod& method, std::vector<BrokerageLot>& lots,
                Harvesting& harvest, Money& balance, Money& basis) {
  if (j.contains("lot_method")) {
    if (!j.at("lot_method").is_string()) throw std::invalid_argument(w + "lot_method: expected a string");
    method = parse_lot_method(j.at("lot_method").get<std::string>());
  }
  if (j.contains("harvest_losses")) harvest.loss_threshold = rate_field(j, "harvest_losses", w);
  if (j.contains("harvest_gains")) {
    if (!j.at("harvest_gains").is_boolean()) throw std::invalid_argument(w + "harvest_gains: true or false");
    harvest.gains = j.at("harvest_gains").get<bool>();
  }
  if (!j.contains("lots")) return;
  const auto& arr = j.at("lots");
  if (!arr.is_array() || arr.empty()) throw std::invalid_argument(w + "lots: expected a non-empty array");
  Money total_balance, total_basis;
  for (std::size_t k = 0; k < arr.size(); ++k) {
    const std::string wl = w + "lots[" + std::to_string(k) + "].";
    check_keys(arr[k], {"acquired", "balance", "basis"}, wl);
    if (!arr[k].contains("acquired") || !arr[k].at("acquired").is_number_integer()) {
      throw std::invalid_argument(wl + "acquired: required year");
    }
    BrokerageLot lot;
    lot.acquired = arr[k].at("acquired").get<int>();
    lot.balance = money_field(arr[k], "balance", wl);
    lot.basis = arr[k].contains("basis") ? money_field(arr[k], "basis", wl) : lot.balance;
    total_balance += lot.balance;
    total_basis += lot.basis;
    lots.push_back(lot);
  }
  if (j.contains("balance") && money_field(j, "balance", w) != total_balance) {
    throw std::invalid_argument(w + "balance: " + money_field(j, "balance", w).to_string() +
                                " is not the lots' total of " + total_balance.to_string() + " (leave it out)");
  }
  if (j.contains("basis") && money_field(j, "basis", w) != total_basis) {
    throw std::invalid_argument(w + "basis: " + money_field(j, "basis", w).to_string() +
                                " is not the lots' total of " + total_basis.to_string() + " (leave it out)");
  }
  balance = total_balance;
  basis = total_basis;
}

}  // namespace

Plan plan_from_json(const json& doc) {
  check_keys(doc,
             {"name", "description", "variants", "start_year", "end_year", "filing_status", "lived_with_spouse", "people",
              "survivor_filing_status", "recurring_income", "state", "wisconsin_exclude_conversions", "conversions",
              "magi_history", "investment_return", "ss_cola", "rules_growth", "spending", "spending_growth", "spending_guardrails",
              "cash_balance", "cash_return", "cash_buckets", "ending_traditional_tax_rate", "brokerage",
              "brokerage_buckets", "withdrawal_order", "ending_capital_gains_tax_rate", "heir_marginal_rate", "estate", "capital_loss_carryover",
              "health_premium_growth", "withdrawal_limits", "inflation", "inflation_by_year", "wisconsin_credits", "deductions",
              "ssa44_override_years", "mortgages", "life_events", "stress_test"},
             "plan");
  // Checked here so a mistake shows; the plan itself doesn't use it.
  if (doc.contains("stress_test")) (void)stress_settings_from_json(doc.at("stress_test"));
  Plan p;
  p.start_year = doc.at("start_year").get<int>();
  p.end_year = doc.at("end_year").get<int>();
  p.filing = Filing{parse_filing_status(doc.at("filing_status").get<std::string>()),
                    doc.value("lived_with_spouse", false)};
  // A constant / start-year amount, or amounts by year.
  const auto yearly = [](const json& c, const char* key, const std::string& w) {
    YearlyAmount a;
    if (!c.contains(key)) return a;
    if (c.at(key).is_object()) {
      a.by_year = by_year(c, key, w);
    } else {
      a.start = money_field(c, key, w);
    }
    return a;
  };
  for (const auto& j : doc.at("people")) {
    check_keys(j,
               {"name", "birth_date", "blind", "traditional_balance", "roth_balance", "social_security_annual",
                "social_security_start_year", "social_security_pia", "social_security_claim_age",
                "survivor_benefit_age", "late_spouse", "planned_withdrawals", "rmd_applicable_age", "qcd_annual", "qcds",
                "death_date", "marketplace_benchmark_premium", "marketplace_premium", "marketplace_from",
                "medicare_part_d", "retirement_date", "medicare_start_year", "medicare_start_month",
                "defer_medicare_until_retirement", "wages", "traditional_contribution", "roth_contribution",
                "employer_match", "pension_lump_sum", "traditional_return", "roth_return",
                "traditional_stock_share", "roth_stock_share",
                "rule_of_55_balance", "separation_year", "roth_contribution_basis", "sepp"},
               "people[]");
    PlanPerson person;
    person.name = j.value("name", p.people.empty() ? std::string("primary") : std::string("spouse"));
    const std::string where = person.name + ".";
    person.birth = Date::parse(j.at("birth_date").get<std::string>());
    person.blind = j.value("blind", false);
    person.traditional_balance = money_field(j, "traditional_balance", where);
    person.roth_balance = money_field(j, "roth_balance", where);
    person.social_security_annual = money_field(j, "social_security_annual", where);
    if (j.contains("social_security_start_year")) person.social_security_start_year = j.at("social_security_start_year").get<int>();
    if (j.contains("social_security_pia")) person.social_security_pia = money_field(j, "social_security_pia", where);
    const auto age_field = [&](const char* key) -> std::optional<AgeYM> {
      if (!j.contains(key)) return std::nullopt;
      try {
        return parse_age_ym(j.at(key).get<std::string>());
      } catch (const std::exception& e) {
        throw std::invalid_argument(where + key + ": " + e.what());
      }
    };
    person.social_security_claim_age = age_field("social_security_claim_age");
    person.survivor_benefit_age = age_field("survivor_benefit_age");
    if (j.contains("late_spouse") && !j.at("late_spouse").is_null() &&
        !(j.at("late_spouse").is_object() && j.at("late_spouse").empty())) {
      const auto& l = j.at("late_spouse");
      const std::string at = where + "late_spouse";
      check_keys(l, {"birth_date", "death_date", "social_security_pia", "social_security_claim_age"}, at);
      for (const char* key : {"birth_date", "death_date", "social_security_pia"}) {
        if (!l.contains(key)) throw std::invalid_argument(at + "." + key + ": required");
      }
      PlanPerson::LateSpouse late;
      late.birth = Date::parse(l.at("birth_date").get<std::string>());
      late.death = Date::parse(l.at("death_date").get<std::string>());
      late.pia = money_field(l, "social_security_pia", at + ".");
      if (l.contains("social_security_claim_age")) {
        try {
          late.claim_age = parse_age_ym(l.at("social_security_claim_age").get<std::string>());
        } catch (const std::exception& e) {
          throw std::invalid_argument(at + ".social_security_claim_age: " + e.what());
        }
      }
      person.late_spouse = late;
    }
    person.planned_withdrawals = by_year(j, "planned_withdrawals", where);
    if (j.contains("rmd_applicable_age")) person.rmd_applicable_age = ApplicableAge{j.at("rmd_applicable_age").get<int>(), 0};
    person.qcd_annual = money_field(j, "qcd_annual", where);
    person.qcds = by_year(j, "qcds", where);
    if (j.contains("death_date")) person.death_date = Date::parse(j.at("death_date").get<std::string>());
    if (j.contains("marketplace_benchmark_premium")) {
      person.marketplace_benchmark_premium = money_field(j, "marketplace_benchmark_premium", where);
    }
    if (j.contains("marketplace_premium")) person.marketplace_premium = money_field(j, "marketplace_premium", where);
    if (j.contains("medicare_part_d")) {
      if (!j.at("medicare_part_d").is_boolean()) throw std::invalid_argument(where + "medicare_part_d: true or false");
      person.medicare_part_d = j.at("medicare_part_d").get<bool>();
    }
    if (j.contains("marketplace_from")) {
      const std::string v = j.at("marketplace_from").get<std::string>();
      const Date d = Date::parse(v + "-01");
      person.marketplace_from = YearMonth{d.year, d.month};
    }
    if (j.contains("retirement_date")) person.retirement_date = Date::parse(j.at("retirement_date").get<std::string>());
    const auto int_field = [&](const char* key) {
      if (!j.at(key).is_number_integer()) throw std::invalid_argument(where + key + ": a whole number");
      return j.at(key).get<int>();
    };
    if (j.contains("medicare_start_year")) person.medicare_start_year = int_field("medicare_start_year");
    if (j.contains("medicare_start_month")) person.medicare_start_month = int_field("medicare_start_month");
    if (j.contains("defer_medicare_until_retirement")) {
      if (!j.at("defer_medicare_until_retirement").is_boolean()) {
        throw std::invalid_argument(where + "defer_medicare_until_retirement: true or false");
      }
      person.defer_medicare_until_retirement = j.at("defer_medicare_until_retirement").get<bool>();
    }
    person.wages = yearly(j, "wages", where);
    person.traditional_contribution = yearly(j, "traditional_contribution", where);
    person.roth_contribution = yearly(j, "roth_contribution", where);
    person.employer_match = yearly(j, "employer_match", where);
    if (j.contains("pension_lump_sum") && !j.at("pension_lump_sum").is_null()) {
      const auto& pls = j.at("pension_lump_sum");
      check_keys(pls, {"year", "amount", "crediting_rate", "as_of_year"}, where + "pension_lump_sum");
      if (!pls.contains("year") || !pls.at("year").is_number_integer()) {
        throw std::invalid_argument(where + "pension_lump_sum.year: a whole number");
      }
      if (!pls.contains("amount")) {
        throw std::invalid_argument(where + "pension_lump_sum.amount: required");
      }
      PlanPerson::PensionLumpSum parsed;
      parsed.year = pls.at("year").get<int>();
      parsed.amount = money_field(pls, "amount", where + "pension_lump_sum.");
      parsed.crediting_rate = rate_field(pls, "crediting_rate", where + "pension_lump_sum.");
      if (pls.contains("as_of_year") && !pls.at("as_of_year").is_null()) {
        if (!pls.at("as_of_year").is_number_integer()) {
          throw std::invalid_argument(where + "pension_lump_sum.as_of_year: a whole number");
        }
        parsed.as_of_year = pls.at("as_of_year").get<int>();
      }
      person.pension_lump_sum = std::move(parsed);
    }
    if (j.contains("traditional_return") && !j.at("traditional_return").is_null()) {
      person.traditional_return = rate_field(j, "traditional_return", where);
    }
    if (j.contains("roth_return") && !j.at("roth_return").is_null()) {
      person.roth_return = rate_field(j, "roth_return", where);
    }
    person.traditional_stock_share = share_field(j, "traditional_stock_share", where);
    person.roth_stock_share = share_field(j, "roth_stock_share", where);
    if (j.contains("rule_of_55_balance") && !j.at("rule_of_55_balance").is_null()) {
      person.rule_of_55_balance = money_field(j, "rule_of_55_balance", where);
    }
    if (j.contains("separation_year") && !j.at("separation_year").is_null()) {
      person.separation_year = int_field("separation_year");
    }
    if (j.contains("roth_contribution_basis") && !j.at("roth_contribution_basis").is_null()) {
      person.roth_contribution_basis = money_field(j, "roth_contribution_basis", where);
    }
    if (j.contains("sepp") && !j.at("sepp").is_null() && !(j.at("sepp").is_object() && j.at("sepp").empty())) {
      const auto& sj = j.at("sepp");
      check_keys(sj, {"start_year", "method", "annual_amount", "initial_balance", "interest_rate"}, where + "sepp");
      if (!sj.contains("start_year") || !sj.at("start_year").is_number_integer()) {
        throw std::invalid_argument(where + "sepp.start_year: a whole number");
      }
      PlanPerson::SeppPlan sp;
      sp.start_year = sj.at("start_year").get<int>();
      if (sj.contains("method") && !sj.at("method").is_null()) {
        sp.method = parse_sepp_method(sj.at("method").get<std::string>());
      } else if (sj.contains("annual_amount") && !sj.at("annual_amount").is_null()) {
        sp.method = SeppMethod::Fixed;
      } else {
        sp.method = SeppMethod::FixedAmortization;
      }
      if (sj.contains("annual_amount") && !sj.at("annual_amount").is_null()) {
        sp.annual_amount = money_field(sj, "annual_amount", where + "sepp.");
      }
      if (sj.contains("initial_balance") && !sj.at("initial_balance").is_null()) {
        sp.initial_balance = money_field(sj, "initial_balance", where + "sepp.");
      }
      if (sj.contains("interest_rate") && !sj.at("interest_rate").is_null()) {
        sp.interest_rate = rate_field(sj, "interest_rate", where + "sepp.");
      }
      person.sepp = std::move(sp);
    }
    p.people.push_back(person);
  }
  if (doc.contains("recurring_income")) {
    const auto& r = doc.at("recurring_income");
    check_keys(r,
               {"wages", "taxable_interest", "us_government_interest", "tax_exempt_interest",
                "tax_exempt_interest_wi_exempt", "pensions_annuities", "other_ordinary_income", "adjustments",
                "ordinary_dividends", "qualified_dividends", "long_term_capital_gains", "short_term_capital_gains"},
               "recurring_income");
    const std::string w = "recurring_income.";
    p.recurring.wages = yearly(r, "wages", w);
    p.recurring.taxable_interest = yearly(r, "taxable_interest", w);
    p.recurring.us_government_interest = yearly(r, "us_government_interest", w);
    p.recurring.tax_exempt_interest = yearly(r, "tax_exempt_interest", w);
    p.recurring.tax_exempt_interest_wi_exempt = yearly(r, "tax_exempt_interest_wi_exempt", w);
    p.recurring.pensions_annuities = yearly(r, "pensions_annuities", w);
    p.recurring.other_ordinary_income = yearly(r, "other_ordinary_income", w);
    p.recurring.adjustments = yearly(r, "adjustments", w);
    p.recurring.ordinary_dividends = yearly(r, "ordinary_dividends", w);
    p.recurring.qualified_dividends = yearly(r, "qualified_dividends", w);
    p.recurring.long_term_capital_gains = yearly(r, "long_term_capital_gains", w);
    p.recurring.short_term_capital_gains = yearly(r, "short_term_capital_gains", w);
  }
  if (doc.contains("state") && !doc.at("state").is_null()) p.state = doc.at("state").get<std::string>();
  p.wisconsin.roth_conversions_qualify_for_retirement_subtraction = !doc.value("wisconsin_exclude_conversions", false);
  // An empty object is none (an editor may leave one behind).
  const auto present = [&](const char* key) {
    return doc.contains(key) && !(doc.at(key).is_object() && doc.at(key).empty());
  };
  static constexpr std::array<const char*, 4> kExpenseKeys = {"medical_expenses", "property_tax", "mortgage_interest",
                                                              "charitable_gifts"};
  if (present("deductions")) {
    const auto& c = doc.at("deductions");
    check_keys(c,
               {"medical_expenses", "medical_insurance_premiums", "property_tax", "mortgage_interest",
                "wi_mortgage_interest", "charitable_gifts", "charitable_carryover", "wi_charitable_carryover",
                "growth"},
               "deductions");
    const std::string w = "deductions.";
    DeductionPlan d;
    d.medical_expenses = yearly(c, "medical_expenses", w);
    d.medical_insurance_premiums = yearly(c, "medical_insurance_premiums", w);
    d.property_tax = yearly(c, "property_tax", w);
    d.mortgage_interest = yearly(c, "mortgage_interest", w);
    d.charitable_gifts = yearly(c, "charitable_gifts", w);
    if (c.contains("wi_mortgage_interest")) d.wi_mortgage_interest = yearly(c, "wi_mortgage_interest", w);
    if (c.contains("charitable_carryover")) {
      if (!c.at("charitable_carryover").is_object()) {
        throw std::invalid_argument("deductions.charitable_carryover: amounts by contribution year");
      }
      // Ordered by year: oldest first.
      for (const auto& [y, m] : by_year(c, "charitable_carryover", w)) d.charitable_carryover.push_back({y, m});
    }
    if (c.contains("wi_charitable_carryover")) {
      if (!c.at("wi_charitable_carryover").is_object()) {
        throw std::invalid_argument("deductions.wi_charitable_carryover: amounts by contribution year");
      }
      d.wi_charitable_carryover.emplace();
      for (const auto& [y, m] : by_year(c, "wi_charitable_carryover", w)) d.wi_charitable_carryover->push_back({y, m});
    }
    if (c.contains("growth")) d.growth = rate_field(c, "growth", w);
    p.deductions = d;
  }
  if (present("wisconsin_credits")) {
    const auto& c = doc.at("wisconsin_credits");
    check_keys(c,
               {"property_tax", "rent", "rent_includes_heat", "medical_expenses", "mortgage_interest",
                "charitable_gifts", "growth"},
               "wisconsin_credits");
    const std::string w = "wisconsin_credits.";
    // Plans written before `deductions` kept these amounts here: they are
    // read as deductions (federal Schedule A uses them too), with this
    // object's growth.
    bool legacy = false;
    for (const char* key : kExpenseKeys) {
      if (!c.contains(key)) continue;
      if (p.deductions) {
        throw std::invalid_argument(w + key + ": now in deductions (federal itemizing uses it too); give it there only");
      }
      legacy = true;
    }
    if (legacy) {
      DeductionPlan d;
      d.medical_expenses = yearly(c, "medical_expenses", w);
      d.property_tax = yearly(c, "property_tax", w);
      d.mortgage_interest = yearly(c, "mortgage_interest", w);
      d.charitable_gifts = yearly(c, "charitable_gifts", w);
      if (c.contains("growth")) d.growth = rate_field(c, "growth", w);
      // Checked here so an error names the key as written.
      for (const auto& [key, a] : {std::pair<const char*, const YearlyAmount*>{"medical_expenses", &d.medical_expenses},
                                   {"property_tax", &d.property_tax},
                                   {"mortgage_interest", &d.mortgage_interest},
                                   {"charitable_gifts", &d.charitable_gifts}}) {
        require_non_negative(w + key, a->start);
        if (a->by_year) {
          for (const auto& [y, m] : *a->by_year) require_non_negative(w + key, m);
        }
      }
      p.deductions = d;
    }
    WisconsinCreditPlan wc;
    wc.rent = yearly(c, "rent", w);
    const bool has_rent = wc.rent.start != Money{} || (wc.rent.by_year && !wc.rent.by_year->empty());
    if (c.contains("rent_includes_heat")) {
      if (!c.at("rent_includes_heat").is_boolean()) throw std::invalid_argument(w + "rent_includes_heat: true or false");
      wc.rent_includes_heat = c.at("rent_includes_heat").get<bool>();
    } else if (has_rent) {
      throw std::invalid_argument(w + "rent_includes_heat: true or false, needed with rent (the credit counts 20% of "
                                      "rent with heat, 25% without)");
    }
    if (c.contains("growth")) wc.growth = rate_field(c, "growth", w);
    p.wisconsin_credits = wc;
  }
  if (doc.contains("conversions")) {
    const auto& c = doc.at("conversions");
    check_keys(c, {"strategy", "amounts", "fill_rate", "max_irmaa_tier", "max_aca_income_percent", "first_year", "last_year",
                   "source"},
               "conversions");
    const std::string kind = c.value("strategy", "none");
    if (kind == "none") {
      p.conversions.kind = ConversionStrategy::Kind::None;
    } else if (kind == "fixed") {
      p.conversions.kind = ConversionStrategy::Kind::Fixed;
    } else if (kind == "fill_bracket") {
      p.conversions.kind = ConversionStrategy::Kind::FillBracket;
    } else {
      throw std::invalid_argument("conversions.strategy: \"" + kind + "\" (expected none, fixed or fill_bracket)");
    }
    p.conversions.fixed_by_year = by_year(c, "amounts", "conversions.");
    p.conversions.fill_rate = rate_field(c, "fill_rate", "conversions.");
    if (c.contains("max_irmaa_tier")) p.conversions.max_irmaa_tier = c.at("max_irmaa_tier").get<int>();
    if (c.contains("max_aca_income_percent")) p.conversions.max_aca_income_percent = c.at("max_aca_income_percent").get<int>();
    if (c.contains("first_year")) p.conversions.first_year = c.at("first_year").get<int>();
    if (c.contains("last_year")) p.conversions.last_year = c.at("last_year").get<int>();
    if (c.contains("source")) {
      if (!c.at("source").is_string()) throw std::invalid_argument("conversions.source: expected a string");
      p.conversions.source = c.at("source").get<std::string>();
    }
  }
  if (doc.contains("magi_history")) {
    for (const auto& [y, v] : doc.at("magi_history").items()) {
      check_keys(v, {"magi", "filing_status", "lived_with_spouse"}, "magi_history." + y);
      p.magi_history[std::stoi(y)] =
          MagiRecord{money_field(v, "magi", "magi_history." + y + "."),
                     Filing{parse_filing_status(v.at("filing_status").get<std::string>()),
                            v.value("lived_with_spouse", false)}};
    }
  }
  if (doc.contains("ssa44_override_years")) {
    const auto& a = doc.at("ssa44_override_years");
    if (!a.is_array()) throw std::invalid_argument("ssa44_override_years: expected an array of years, e.g. [2028, 2029]");
    for (const auto& v : a) {
      if (!v.is_number_integer()) throw std::invalid_argument("ssa44_override_years: years are integers, e.g. 2028");
      const int y = v.get<int>();
      if (!p.ssa44_override_years.insert(y).second) {
        throw std::invalid_argument("ssa44_override_years: " + std::to_string(y) + " is listed twice");
      }
    }
  }
  p.investment_return = rate_field(doc, "investment_return", "");
  p.ss_cola = rate_field(doc, "ss_cola", "");
  if (doc.contains("health_premium_growth")) p.health_premium_growth = rate_field(doc, "health_premium_growth", "");
  if (doc.contains("inflation")) p.inflation = rate_field(doc, "inflation", "");
  if (doc.contains("inflation_by_year")) {
    const auto& ib = doc.at("inflation_by_year");
    if (!ib.is_object()) throw std::invalid_argument("inflation_by_year: an object of years");
    for (const auto& [y, v] : ib.items()) {
      if (y.size() != 4 || !std::all_of(y.begin(), y.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        throw std::invalid_argument("inflation_by_year: \"" + y + "\" is not a year");
      }
      p.inflation_by_year[std::stoi(y)] = rate_field(ib, y, "inflation_by_year.");
    }
  }
  if (doc.contains("rules_growth")) {
    const auto& g = doc.at("rules_growth");
    check_keys(g, {"cpi_u", "chained_cpi_u", "part_b_premium", "awi", "part_d_premium"}, "rules_growth");
    p.rules_growth.cpi_u = rate_field(g, "cpi_u", "rules_growth.");
    p.rules_growth.chained_cpi_u = rate_field(g, "chained_cpi_u", "rules_growth.");
    p.rules_growth.part_b_premium = rate_field(g, "part_b_premium", "rules_growth.");
    p.rules_growth.awi = rate_field(g, "awi", "rules_growth.");
    p.rules_growth.part_d_premium = rate_field(g, "part_d_premium", "rules_growth.");
  }
  if (doc.contains("survivor_filing_status")) {
    p.survivor_filing_status = parse_filing_status(doc.at("survivor_filing_status").get<std::string>());
  }
  if (doc.contains("spending")) p.spending = money_field(doc, "spending", "");
  p.spending_growth = rate_field(doc, "spending_growth", "");
  if (doc.contains("spending_guardrails")) {
    const auto& g = doc.at("spending_guardrails");
    if (!g.is_object()) throw std::invalid_argument("spending_guardrails: an object");
    check_keys(g, {"band", "adjustment", "no_raise_after_loss"}, "spending_guardrails");
    Plan::SpendingGuardrails sg;
    if (g.contains("band")) sg.band = rate_field(g, "band", "spending_guardrails.");
    if (g.contains("adjustment")) sg.adjustment = rate_field(g, "adjustment", "spending_guardrails.");
    if (g.contains("no_raise_after_loss")) {
      if (!g.at("no_raise_after_loss").is_boolean()) {
        throw std::invalid_argument("spending_guardrails.no_raise_after_loss: true or false");
      }
      sg.no_raise_after_loss = g.at("no_raise_after_loss").get<bool>();
    }
    p.spending_guardrails = sg;
  }
  if (doc.contains("cash_buckets") && (doc.contains("cash_balance") || doc.contains("cash_return"))) {
    throw std::invalid_argument("specify either cash_balance/cash_return or cash_buckets, not both");
  }
  p.cash_balance = money_field(doc, "cash_balance", "");
  p.cash_return = rate_field(doc, "cash_return", "");
  if (doc.contains("cash_buckets")) {
    const auto& arr = doc.at("cash_buckets");
    if (!arr.is_array()) throw std::invalid_argument("cash_buckets: expected an array");
    for (const auto& j : arr) {
      check_keys(j,
                 {"name", "balance", "interest_rate", "tax_treatment", "state_tax_exempt", "withdrawal_priority",
                  "exclude_from_withdrawals", "accrued_interest"},
                 "cash_buckets[]");
      if (!j.contains("name") || !j.at("name").is_string()) {
        throw std::invalid_argument("cash_buckets[].name: required string");
      }
      CashBucket b;
      b.name = j.at("name").get<std::string>();
      const std::string w = "cash_buckets." + b.name + ".";
      b.balance = money_field(j, "balance", w);
      b.interest_rate = rate_field(j, "interest_rate", w);
      if (j.contains("tax_treatment")) {
        if (!j.at("tax_treatment").is_string()) throw std::invalid_argument(w + "tax_treatment: expected a string");
        b.tax_treatment = parse_tax_treatment(j.at("tax_treatment").get<std::string>());
      }
      if (j.contains("state_tax_exempt")) {
        if (!j.at("state_tax_exempt").is_boolean()) throw std::invalid_argument(w + "state_tax_exempt: true or false");
        b.state_tax_exempt = j.at("state_tax_exempt").get<bool>();
      }
      if (j.contains("withdrawal_priority")) {
        if (!j.at("withdrawal_priority").is_number_integer()) {
          throw std::invalid_argument(w + "withdrawal_priority: integer");
        }
        b.withdrawal_priority = j.at("withdrawal_priority").get<int>();
      }
      if (j.contains("exclude_from_withdrawals")) {
        if (!j.at("exclude_from_withdrawals").is_boolean()) {
          throw std::invalid_argument(w + "exclude_from_withdrawals: true or false");
        }
        b.exclude_from_withdrawals = j.at("exclude_from_withdrawals").get<bool>();
      }
      b.accrued_interest = money_field(j, "accrued_interest", w);
      p.cash_buckets.push_back(std::move(b));
    }
  }
  if (doc.contains("ending_traditional_tax_rate")) p.ending_traditional_tax_rate = rate_field(doc, "ending_traditional_tax_rate", "");
  p.ending_capital_gains_tax_rate = rate_field(doc, "ending_capital_gains_tax_rate", "");
  if (doc.contains("heir_marginal_rate")) p.heir_marginal_rate = rate_field(doc, "heir_marginal_rate", "");
  if (doc.contains("brokerage") && doc.contains("brokerage_buckets")) {
    throw std::invalid_argument("specify either brokerage or brokerage_buckets, not both");
  }
  if (present("estate")) {
    const auto& e = doc.at("estate");
    check_keys(e,
               {"other_assets", "growth", "unused_exclusion_from_spouse", "prior_taxable_gifts", "debts_and_expenses",
                "charitable_bequest", "charitable_share"},
               "estate");
    const std::string w = "estate.";
    EstatePlan est;
    est.other_assets = money_field(e, "other_assets", w);
    est.growth = rate_field(e, "growth", w);
    est.unused_exclusion_from_spouse = money_field(e, "unused_exclusion_from_spouse", w);
    est.debts_and_expenses = money_field(e, "debts_and_expenses", w);
    est.charitable_bequest = money_field(e, "charitable_bequest", w);
    est.charitable_share = rate_field(e, "charitable_share", w);
    if (e.contains("prior_taxable_gifts")) {
      const auto& g = e.at("prior_taxable_gifts");
      if (!g.is_object()) throw std::invalid_argument(w + "prior_taxable_gifts: expected an object of person: amount");
      for (const auto& [who, amount] : g.items()) {
        est.prior_taxable_gifts[who] = money_field(g, who, w + "prior_taxable_gifts.");
      }
    }
    p.estate = est;
  }
  if (doc.contains("brokerage")) {
    const auto& b = doc.at("brokerage");
    check_keys(b,
               {"balance", "basis", "dividend_yield", "qualified_share", "price_return", "stock_share", "step_up_at_death",
                "planned_sales", "lot_method", "lots", "harvest_losses", "harvest_gains"},
               "brokerage");
    Brokerage br;
    const std::string w = "brokerage.";
    br.balance = money_field(b, "balance", w);
    br.basis = money_field(b, "basis", w);
    br.dividend_yield = rate_field(b, "dividend_yield", w);
    if (b.contains("qualified_share")) br.qualified_share = rate_field(b, "qualified_share", w);
    br.price_return = rate_field(b, "price_return", w);
    br.stock_share = share_field(b, "stock_share", w);
    br.planned_sales = by_year(b, "planned_sales", w);
    if (b.contains("step_up_at_death")) {
      const std::string v = b.at("step_up_at_death").get<std::string>();
      if (v == "half") {
        br.step_up_at_death = Brokerage::StepUp::Half;
      } else if (v == "full") {
        br.step_up_at_death = Brokerage::StepUp::Full;
      } else if (v == "none") {
        br.step_up_at_death = Brokerage::StepUp::None;
      } else {
        throw std::invalid_argument("brokerage.step_up_at_death: \"" + v + "\" (expected half, full or none)");
      }
    }
    parse_lots(b, w, br.lot_method, br.lots, br.harvest, br.balance, br.basis);
    p.brokerage = br;
  }
  if (doc.contains("brokerage_buckets")) {
    const auto& arr = doc.at("brokerage_buckets");
    if (!arr.is_array()) throw std::invalid_argument("brokerage_buckets: expected an array");
    for (const auto& j : arr) {
      check_keys(j,
                 {"name", "balance", "basis", "dividend_yield", "interest_rate", "qualified_share", "price_return", "stock_share",
                  "tax_treatment", "state_tax_exempt", "withdrawal_priority", "step_up_at_death", "lot_method", "lots",
                  "harvest_losses", "harvest_gains"},
                 "brokerage_buckets[]");
      if (!j.contains("name") || !j.at("name").is_string()) {
        throw std::invalid_argument("brokerage_buckets[].name: required string");
      }
      BrokerageBucket b;
      b.name = j.at("name").get<std::string>();
      const std::string w = "brokerage_buckets." + b.name + ".";
      b.balance = money_field(j, "balance", w);
      b.basis = j.contains("basis") ? money_field(j, "basis", w) : b.balance;
      if (j.contains("tax_treatment")) {
        if (!j.at("tax_treatment").is_string()) throw std::invalid_argument(w + "tax_treatment: expected a string");
        b.tax_treatment = parse_tax_treatment(j.at("tax_treatment").get<std::string>());
      }
      if (j.contains("dividend_yield") && j.contains("interest_rate")) {
        throw std::invalid_argument(w + "specify either dividend_yield or interest_rate, not both");
      }
      if (j.contains("dividend_yield")) {
        b.dividend_yield = rate_field(j, "dividend_yield", w);
      } else if (j.contains("interest_rate")) {
        b.dividend_yield = rate_field(j, "interest_rate", w);
      }
      if (j.contains("qualified_share")) {
        if (b.tax_treatment != BucketTaxTreatment::TaxableEquity) {
          throw std::invalid_argument(w + "qualified_share: only applies to taxable_equity buckets");
        }
        b.qualified_share = rate_field(j, "qualified_share", w);
      } else if (b.tax_treatment != BucketTaxTreatment::TaxableEquity) {
        b.qualified_share = Decimal{};
      }
      b.price_return = rate_field(j, "price_return", w);
      b.stock_share = share_field(j, "stock_share", w);
      if (j.contains("state_tax_exempt")) {
        if (!j.at("state_tax_exempt").is_boolean()) throw std::invalid_argument(w + "state_tax_exempt: true or false");
        b.state_tax_exempt = j.at("state_tax_exempt").get<bool>();
      }
      if (j.contains("withdrawal_priority")) {
        if (!j.at("withdrawal_priority").is_number_integer()) {
          throw std::invalid_argument(w + "withdrawal_priority: integer");
        }
        b.withdrawal_priority = j.at("withdrawal_priority").get<int>();
      }
      if (j.contains("step_up_at_death")) {
        const std::string v = j.at("step_up_at_death").get<std::string>();
        if (v == "half") {
          b.step_up_at_death = Brokerage::StepUp::Half;
        } else if (v == "full") {
          b.step_up_at_death = Brokerage::StepUp::Full;
        } else if (v == "none") {
          b.step_up_at_death = Brokerage::StepUp::None;
        } else {
          throw std::invalid_argument(w + "step_up_at_death: \"" + v + "\" (expected half, full or none)");
        }
      }
      parse_lots(j, w, b.lot_method, b.lots, b.harvest, b.balance, b.basis);
      p.brokerage_buckets.push_back(std::move(b));
    }
  }
  if (doc.contains("withdrawal_order")) {
    const std::string v = doc.at("withdrawal_order").get<std::string>();
    if (v == "brokerage_first") {
      p.withdrawal_order = WithdrawalOrder::BrokerageFirst;
    } else if (v == "traditional_first") {
      p.withdrawal_order = WithdrawalOrder::TraditionalFirst;
    } else {
      throw std::invalid_argument("withdrawal_order: \"" + v + "\" (expected brokerage_first or traditional_first)");
    }
  }
  if (doc.contains("withdrawal_limits")) {
    const auto& w = doc.at("withdrawal_limits");
    check_keys(w, {"max_bracket_rate", "max_irmaa_tier", "max_aca_income_percent"}, "withdrawal_limits");
    if (w.contains("max_bracket_rate")) {
      p.withdrawal_limits.max_bracket_rate = rate_field(w, "max_bracket_rate", "withdrawal_limits.");
    }
    if (w.contains("max_irmaa_tier")) p.withdrawal_limits.max_irmaa_tier = w.at("max_irmaa_tier").get<int>();
    if (w.contains("max_aca_income_percent")) {
      p.withdrawal_limits.max_aca_income_percent = w.at("max_aca_income_percent").get<int>();
    }
  }
  if (doc.contains("capital_loss_carryover")) {
    const auto& c = doc.at("capital_loss_carryover");
    check_keys(c, {"short_term", "long_term", "wi_short_term", "wi_long_term"}, "capital_loss_carryover");
    const std::string w = "capital_loss_carryover.";
    p.capital_loss_carryover = CapitalLossCarryovers{money_field(c, "short_term", w), money_field(c, "long_term", w),
                                                     money_field(c, "wi_short_term", w),
                                                     money_field(c, "wi_long_term", w)};
  }
  const auto parse_mortgage = [](const json& m, const std::string& w) {
    check_keys(m, {"id", "principal", "annual_rate", "term_years"}, w);
    MortgageTerms mt;
    if (m.contains("id")) {
      if (!m.at("id").is_string()) throw std::invalid_argument(w + ".id: expected a string");
      mt.id = m.at("id").get<std::string>();
    }
    mt.principal = money_field(m, "principal", w + ".");
    mt.annual_rate = rate_field(m, "annual_rate", w + ".");
    if (m.contains("term_years")) {
      if (!m.at("term_years").is_number_integer()) throw std::invalid_argument(w + ".term_years: integer");
      mt.term_years = m.at("term_years").get<int>();
    }
    return mt;
  };
  if (doc.contains("mortgages")) {
    const auto& arr = doc.at("mortgages");
    if (!arr.is_array()) throw std::invalid_argument("mortgages: expected an array");
    for (std::size_t i = 0; i < arr.size(); ++i) {
      p.mortgages.push_back(parse_mortgage(arr[i], "mortgages[" + std::to_string(i) + "]"));
    }
  }
  if (doc.contains("life_events")) {
    const auto& arr = doc.at("life_events");
    if (!arr.is_array()) throw std::invalid_argument("life_events: expected an array");
    for (std::size_t i = 0; i < arr.size(); ++i) {
      const auto& j = arr[i];
      const std::string w = "life_events[" + std::to_string(i) + "]";
      check_keys(j,
                 {"year", "label", "kind", "amount", "destination", "purchase_price", "down_payment", "closing_costs",
                  "mortgage", "sale_price", "adjusted_basis", "selling_costs", "primary_residence",
                  "section_121_eligible", "mortgage_id", "donees", "donor"},
                 w);
      if (!j.contains("year") || !j.at("year").is_number_integer()) {
        throw std::invalid_argument(w + ".year: required integer");
      }
      if (!j.contains("kind") || !j.at("kind").is_string()) {
        throw std::invalid_argument(w + ".kind: required string");
      }
      LifeEvent ev;
      ev.year = j.at("year").get<int>();
      if (j.contains("label")) {
        if (!j.at("label").is_string()) throw std::invalid_argument(w + ".label: expected a string");
        ev.label = j.at("label").get<std::string>();
      }
      ev.kind = parse_life_event_kind(j.at("kind").get<std::string>());
      const std::string wp = w + ".";
      ev.amount = money_field(j, "amount", wp);
      if (j.contains("destination")) {
        if (!j.at("destination").is_string()) throw std::invalid_argument(wp + "destination: expected a string");
        ev.destination = parse_proceeds_destination(j.at("destination").get<std::string>());
      }
      ev.purchase_price = money_field(j, "purchase_price", wp);
      ev.down_payment = money_field(j, "down_payment", wp);
      ev.closing_costs = money_field(j, "closing_costs", wp);
      if (j.contains("mortgage") && !j.at("mortgage").is_null()) {
        ev.mortgage = parse_mortgage(j.at("mortgage"), w + ".mortgage");
      }
      ev.sale_price = money_field(j, "sale_price", wp);
      ev.adjusted_basis = money_field(j, "adjusted_basis", wp);
      ev.selling_costs = money_field(j, "selling_costs", wp);
      if (j.contains("primary_residence")) {
        if (!j.at("primary_residence").is_boolean()) throw std::invalid_argument(wp + "primary_residence: true or false");
        ev.primary_residence = j.at("primary_residence").get<bool>();
      }
      if (j.contains("section_121_eligible")) {
        if (!j.at("section_121_eligible").is_boolean()) {
          throw std::invalid_argument(wp + "section_121_eligible: true or false");
        }
        ev.section_121_eligible = j.at("section_121_eligible").get<bool>();
      }
      if (j.contains("mortgage_id")) {
        if (!j.at("mortgage_id").is_string()) throw std::invalid_argument(wp + "mortgage_id: expected a string");
        ev.mortgage_id = j.at("mortgage_id").get<std::string>();
      }
      if (j.contains("donees")) {
        if (!j.at("donees").is_number_integer()) throw std::invalid_argument(wp + "donees: expected a whole number");
        ev.donees = j.at("donees").get<int>();
      }
      if (j.contains("donor")) {
        if (!j.at("donor").is_string()) throw std::invalid_argument(wp + "donor: expected a person's name");
        ev.donor = j.at("donor").get<std::string>();
      }
      p.life_events.push_back(std::move(ev));
    }
  }
  validate_plan(p);
  return p;
}

std::vector<NamedPlan> plans_from_json(const json& doc) {
  std::vector<NamedPlan> out;
  json base = doc;
  base.erase("variants");
  // The base's own description has never been checked: ignore other types.
  const auto note = doc.find("description");
  out.push_back({doc.value("name", std::string("base")), plan_from_json(base),
                 note != doc.end() && note->is_string() ? note->get<std::string>() : std::string()});
  if (!doc.contains("variants")) return out;
  for (const auto& v : doc.at("variants")) {
    check_keys(v, {"name", "description", "patch"}, "variants[]");
    const std::string name = v.at("name").get<std::string>();
    if (v.contains("description") && !v.at("description").is_string()) {
      throw std::invalid_argument("variant \"" + name + "\": description: expected text");
    }
    if (v.contains("patch") && v.at("patch").is_object() && v.at("patch").contains("stress_test")) {
      throw std::invalid_argument("variant \"" + name + "\": stress_test is for the whole file, not one variant");
    }
    json variant = base;
    variant.merge_patch(v.value("patch", json::object()));
    try {
      out.push_back({name, plan_from_json(variant), v.value("description", std::string())});
    } catch (const std::invalid_argument& e) {
      throw std::invalid_argument("variant \"" + name + "\": " + e.what());
    }
  }
  return out;
}

json merge_patch_between(const json& from, const json& to) {
  json patch = json::object();
  for (const auto& [key, value] : from.items()) {
    if (!to.contains(key)) patch[key] = nullptr;
  }
  for (const auto& [key, value] : to.items()) {
    const auto old = from.find(key);
    if (old != from.end() && *old == value) continue;
    patch[key] = old != from.end() && old->is_object() && value.is_object() ? merge_patch_between(*old, value) : value;
  }
  return patch;
}

json with_variant_as_base(const json& doc, std::size_t index) {
  if (!doc.contains("variants") || !doc.at("variants").is_array() || index >= doc.at("variants").size()) {
    throw std::invalid_argument("there is no such variant");
  }
  const json& variants = doc.at("variants");
  // What a plan says, without what only names it or belongs to the whole file.
  const auto bare = [](json plan) {
    for (const char* key : {"name", "description", "variants", "stress_test"}) plan.erase(key);
    return plan;
  };
  const json old_base = bare(doc);
  const auto full = [&](const json& variant) {
    json plan = old_base;
    plan.merge_patch(variant.value("patch", json::object()));
    return bare(std::move(plan));
  };
  const auto label = [](json& to, const json& from, const std::string& name) {
    to["name"] = name;
    if (from.contains("description")) to["description"] = from.at("description");
  };

  const json& chosen = variants.at(index);
  const json new_base = full(chosen);
  json out = new_base;
  label(out, chosen, chosen.at("name").get<std::string>());
  if (doc.contains("stress_test")) out["stress_test"] = doc.at("stress_test");
  out["variants"] = json::array();
  for (std::size_t i = 0; i < variants.size(); ++i) {
    const json& from = i == index ? doc : variants.at(i);
    const std::string name = i == index ? doc.value("name", std::string("base")) : from.at("name").get<std::string>();
    const json wanted = i == index ? old_base : full(from);
    json variant = json::object();
    label(variant, from, name);
    variant["patch"] = merge_patch_between(new_base, wanted);
    // A merge patch can't set null: say so rather than change a plan.
    json check = new_base;
    check.merge_patch(variant["patch"]);
    if (check != wanted) {
      throw std::invalid_argument("\"" + name + "\" has a field set to null, which can't be written as a variant");
    }
    out["variants"].push_back(std::move(variant));
  }
  return out;
}

}  // namespace retiretier
