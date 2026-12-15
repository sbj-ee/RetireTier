#include "tierline/irmaa.hpp"

#include <stdexcept>

#include "tierline/medicare.hpp"

namespace tierline {

std::string irmaa_key(IrmaaFiling f) {
  switch (f) {
    case IrmaaFiling::Individual: return "individual";
    case IrmaaFiling::Joint: return "joint";
    case IrmaaFiling::SeparateLivedWithSpouse: return "mfs_lived_with_spouse";
  }
  throw std::logic_error("unknown IRMAA filing");
}

IrmaaTier irmaa_tier(const RuleSet& rules, IrmaaFiling filing, Money magi) {
  const auto& table = rules.table("irmaa.partb.tiers." + irmaa_key(filing));
  for (const auto& row : table) {
    const auto& max = row.at("magi_max");
    bool fits = max.is_null();
    if (!fits) {
      const Money limit = Money::parse(max.get<std::string>());
      fits = row.at("max_inclusive").get<bool>() ? magi <= limit : magi < limit;
    }
    if (fits) {
      return IrmaaTier{row.at("tier").get<int>(), Money::parse(row.at("monthly_addon").get<std::string>())};
    }
  }
  throw RulesError("IRMAA table for " + irmaa_key(filing) + " has no open-ended top tier");
}

const IrmaaYear& IrmaaResult::year() const {
  if (status != IrmaaStatus::Computed) {
    throw std::logic_error(status == IrmaaStatus::MissingMagi
                               ? "IRMAA is unknown: no MAGI record for the lookback year"
                               : "IRMAA does not apply: not on Medicare that year");
  }
  return year_;
}

IrmaaResult irmaa_for_person(const RuleSet& rules, const Person& person, int premium_year,
                             const std::map<int, MagiRecord>& magi_by_tax_year, bool allow_fallback) {
  IrmaaResult result;
  result.premium_year = premium_year;
  const YearMonth start = medicare_start(rules, person.birth);
  const int months = months_covered_in_year(start, premium_year);
  if (months == 0) return result;  // NotOnMedicare
  result.months_on_medicare = months;

  IrmaaYear out;
  out.premium_year = premium_year;
  out.months_on_medicare = months;
  const int lookback = static_cast<int>(rules.integer("irmaa.lookback_years"));
  result.missing_tax_years.push_back(premium_year - lookback);
  auto it = magi_by_tax_year.find(premium_year - lookback);
  if (it == magi_by_tax_year.end() && allow_fallback) {
    const int fallback = static_cast<int>(rules.integer("irmaa.fallback_lookback_years"));
    result.missing_tax_years.push_back(premium_year - fallback);
    it = magi_by_tax_year.find(premium_year - fallback);
    out.used_fallback = it != magi_by_tax_year.end();
  }
  if (it == magi_by_tax_year.end()) {
    result.status = IrmaaStatus::MissingMagi;
    return result;
  }
  result.missing_tax_years.clear();
  out.lookback_tax_year = it->first;

  const IrmaaTier tier = irmaa_tier(rules, it->second.filing, it->second.magi);
  const Money standard = rules.money("medicare.partb.standard_premium");
  out.tier = tier.tier;
  out.monthly_addon = tier.part_b_monthly_addon;
  out.annual_addon = tier.part_b_monthly_addon * months;
  out.annual_part_b_premium = (standard + tier.part_b_monthly_addon) * months;
  result.year_ = out;
  result.status = IrmaaStatus::Computed;
  return result;
}

}  // namespace tierline
