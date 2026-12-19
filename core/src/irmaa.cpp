#include "retiretier/irmaa.hpp"

#include <optional>
#include <stdexcept>

#include "retiretier/medicare.hpp"

namespace retiretier {

namespace {

// The row of an IRMAA tier table that MAGI falls in: its tier and add-on.
std::pair<int, Money> tier_row(const nlohmann::json& table, const std::string& id, Money magi) {
  for (const auto& row : table) {
    const auto& max = row.at("magi_max");
    bool fits = max.is_null();
    if (!fits) {
      const Money limit = Money::parse(max.get<std::string>());
      fits = row.at("max_inclusive").get<bool>() ? magi <= limit : magi < limit;
    }
    if (fits) return {row.at("tier").get<int>(), Money::parse(row.at("monthly_addon").get<std::string>())};
  }
  throw RulesError(id + " has no open-ended top tier");
}

}  // namespace

IrmaaTier irmaa_tier(Rules rules, const Filing& filing, Money magi) {
  const std::string column = threshold_column(filing);
  const auto [tier_b, addon_b] = tier_row(rules.table("irmaa.partb.tiers." + column), "irmaa.partb.tiers." + column, magi);
  const auto [tier_d, addon_d] = tier_row(rules.table("irmaa.partd.tiers." + column), "irmaa.partd.tiers." + column, magi);
  if (tier_b != tier_d) {
    throw RulesError("IRMAA: Part B puts MAGI " + magi.to_string() + " in tier " + std::to_string(tier_b) +
                     " but Part D in tier " + std::to_string(tier_d) + " (" + column + "); the thresholds must match");
  }
  return IrmaaTier{tier_b, addon_b, addon_d};
}

const IrmaaYear& IrmaaResult::year() const {
  if (status != IrmaaStatus::Computed) {
    throw std::logic_error(status == IrmaaStatus::MissingMagi
                               ? "IRMAA is unknown: no MAGI record for the lookback year"
                               : "IRMAA does not apply: not on Medicare that year");
  }
  return year_;
}

void IrmaaResult::set_months_on_medicare(int months) {
  if (months < 0 || months > 12) throw std::invalid_argument("months on Medicare: 0 to 12");
  if (status == IrmaaStatus::Computed && year_.months_on_medicare > 0) {
    // Both annual amounts are a monthly amount times the old month count.
    const auto scale = [&](Money annual) {
      return Money::from_cents(annual.cents() / year_.months_on_medicare * months);
    };
    year_.annual_part_b_premium = scale(year_.annual_part_b_premium);
    year_.months_on_medicare = months;
    year_.annual_addon = year_.monthly_addon * months;
  }
  months_on_medicare = status == IrmaaStatus::NotOnMedicare ? 0 : months;
  if (months == 0) {
    status = IrmaaStatus::NotOnMedicare;
    months_on_medicare = 0;
    missing_tax_years.clear();
  }
}

IrmaaResult irmaa_for_person(Rules rules, const Person& person, int premium_year,
                             const std::map<int, MagiRecord>& magi_by_tax_year, bool allow_fallback,
                             std::optional<int> magi_tax_year) {
  IrmaaResult result;
  result.premium_year = premium_year;
  const YearMonth start = medicare_start(rules, person.birth);
  const int months = months_covered_in_year(start, premium_year);
  if (months == 0) return result;  // NotOnMedicare
  result.months_on_medicare = months;

  IrmaaYear out;
  out.premium_year = premium_year;
  out.months_on_medicare = months;
  std::map<int, MagiRecord>::const_iterator it;
  if (magi_tax_year) {
    result.missing_tax_years.push_back(*magi_tax_year);
    it = magi_by_tax_year.find(*magi_tax_year);
  } else {
    const int lookback = static_cast<int>(rules.integer("irmaa.lookback_years"));
    result.missing_tax_years.push_back(premium_year - lookback);
    it = magi_by_tax_year.find(premium_year - lookback);
    if (it == magi_by_tax_year.end() && allow_fallback) {
      const int fallback = static_cast<int>(rules.integer("irmaa.fallback_lookback_years"));
      result.missing_tax_years.push_back(premium_year - fallback);
      it = magi_by_tax_year.find(premium_year - fallback);
      out.used_fallback = it != magi_by_tax_year.end();
    }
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
  out.part_d_monthly_addon = tier.part_d_monthly_addon;
  result.year_ = out;
  result.status = IrmaaStatus::Computed;
  return result;
}


}  // namespace retiretier
