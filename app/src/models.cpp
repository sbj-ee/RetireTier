#include "models.hpp"

#include "retiretier/heir_estate.hpp"

#include <algorithm>
#include <QBrush>
#include <QColor>
#include <QFont>
#include <QStringList>

#include "format.hpp"

#include <limits>

namespace retiretier::app {

namespace {

template <typename F>
Money sum_people(const PlanYear& y, F f) {
  Money m;
  for (const auto& p : y.people) m += f(p);
  return m;
}

QString filing_text(const PlanYear& y) { return QString::fromStdString(status_key(y.filing.status)); }

}  // namespace

Money ending_value(const PlanResult& r) {
  if (r.ending_after_tax) return *r.ending_after_tax;
  return r.ending_traditional + r.ending_roth + r.ending_cash + r.ending_brokerage;
}

// ---- YearTableModel ----------------------------------------------------------

void YearTableModel::set_plan(const Plan& plan, const PlanResult& result) {
  beginResetModel();
  columns_.clear();
  const auto money = [&](const char* header, const char* tip, std::function<Money(const PlanYear&)> f) {
    columns_.push_back(Column{QString::fromUtf8(header), QString::fromUtf8(tip), std::move(f), {}});
  };
  const auto text = [&](const char* header, const char* tip, std::function<QString(const PlanYear&)> f) {
    columns_.push_back(Column{QString::fromUtf8(header), QString::fromUtf8(tip), {}, std::move(f)});
  };
  text("Year", "", [](const PlanYear& y) { return QString::number(y.year); });
  text("Filing", "Filing status that year", filing_text);
  money("RMDs", "Required minimum distributions", [](const PlanYear& y) {
    return sum_people(y, [](const PlanPersonYear& p) { return p.rmd; });
  });
  money("QCDs", "Qualified charitable distributions", [](const PlanYear& y) {
    return sum_people(y, [](const PlanPersonYear& p) { return p.qcd; });
  });
  money("Withdrawn", "All traditional withdrawals, RMDs and QCDs included", [](const PlanYear& y) {
    return sum_people(y, [](const PlanPersonYear& p) { return p.withdrawal; });
  });
  money("Converted", "Roth conversions", [](const PlanYear& y) {
    return sum_people(y, [](const PlanPersonYear& p) { return p.conversion; });
  });
  money("Social Security", "", [](const PlanYear& y) {
    return sum_people(y, [](const PlanPersonYear& p) { return p.social_security; });
  });
  money("AGI", "Federal adjusted gross income", [](const PlanYear& y) { return y.federal.agi; });
  money("Federal", "Federal income tax and the net investment income tax",
        [](const PlanYear& y) { return y.federal.total_federal_tax(); });
  money("State", "", [](const PlanYear& y) { return y.state ? y.state->tax : Money{}; });
  money("IRMAA", "Medicare Part B and D surcharges", [](const PlanYear& y) { return y.irmaa_surcharge; });
  bool has_payroll = false;
  for (const auto& y : result.years) {
    if (y.payroll_tax > Money{}) {
      has_payroll = true;
      break;
    }
  }
  if (has_payroll) {
    money("Payroll", "Employee FICA payroll tax (OASDI + Medicare)", [](const PlanYear& y) { return y.payroll_tax; });
  }
  bool has_early_penalty = false;
  for (const auto& y : result.years) {
    if (y.early_withdrawal_penalty > Money{}) {
      has_early_penalty = true;
      break;
    }
  }
  if (has_early_penalty) {
    money("Early Penalty", "IRC 72(t) 10% early-withdrawal penalty before age 59½",
          [](const PlanYear& y) { return y.early_withdrawal_penalty; });
  }
  money("Total tax", "Federal, state, IRMAA, payroll (FICA), and early-withdrawal penalty",
        [](const PlanYear& y) { return y.total_tax; });
  bool marketplace = false;
  for (const auto& p : plan.people) marketplace = marketplace || p.marketplace_benchmark_premium.has_value();
  if (marketplace) {
    money("Premium credit", "Premium tax credit", [](const PlanYear& y) {
      return y.premium_tax_credit ? y.premium_tax_credit->credit : Money{};
    });
    money("Health", "Marketplace premiums less the credit", [](const PlanYear& y) { return y.health_premiums; });
  }
  if (plan.spending) {
    money("Spending", "", [](const PlanYear& y) { return y.spending; });
    money("Cash end", "", [](const PlanYear& y) { return y.cash_end; });
    money("Unfunded", "Spending and tax the accounts could not pay", [](const PlanYear& y) { return y.unfunded; });
  }
  if (plan.has_brokerage()) {
    money("Dividends", "", [](const PlanYear& y) { return y.dividends; });
    money("Sold", "Brokerage sale", [](const PlanYear& y) { return y.brokerage_sale; });
    money("Gain/loss", "Realized gain or loss", [](const PlanYear& y) { return y.realized_gain; });
    money("Brokerage end", "", [](const PlanYear& y) { return y.brokerage_end; });
  }
  if (!plan.life_events.empty() || !plan.mortgages.empty()) {
    money("Events net", "Net cash flow from real estate and one-off life events",
          [](const PlanYear& y) { return y.event_cash_in - y.event_cash_out; });
    money("Mortgage P&I", "Scheduled mortgage principal and interest payments",
          [](const PlanYear& y) { return y.mortgage_payment; });
    money("Mortgage end", "Remaining mortgage principal at year-end",
          [](const PlanYear& y) { return y.mortgage_balance_end; });
  }
    money("Traditional end", "", [](const PlanYear& y) {
    return sum_people(y, [](const PlanPersonYear& p) { return p.traditional_end; });
  });
  money("Roth end", "", [](const PlanYear& y) {
    return sum_people(y, [](const PlanPersonYear& p) { return p.roth_end; });
  });
  text("Notes", "", [](const PlanYear& y) {
    QStringList n;
    for (const auto& s : y.notes) n << QString::fromStdString(s);
    return n.join(QStringLiteral("; "));
  });
  years_ = result.years;
  endResetModel();
}

void YearTableModel::clear() {
  beginResetModel();
  columns_.clear();
  years_.clear();
  endResetModel();
}

int YearTableModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(years_.size());
}

int YearTableModel::columnCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(columns_.size());
}

std::optional<MetricKey> YearTableModel::metric_for_column(int column) const {
  if (column < 0 || static_cast<std::size_t>(column) >= columns_.size()) return std::nullopt;
  return metric_key_from_column_header(columns_[static_cast<std::size_t>(column)].header.toStdString());
}

int YearTableModel::column_for_metric(MetricKey metric) const {
  for (std::size_t i = 0; i < columns_.size(); ++i) {
    if (metric_key_from_column_header(columns_[i].header.toStdString()) == metric) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

QVariant YearTableModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid()) return {};
  const auto& y = years_.at(static_cast<std::size_t>(index.row()));
  const auto& c = columns_.at(static_cast<std::size_t>(index.column()));
  const bool irmaa_unknown = c.header == QLatin1String("IRMAA") && y.irmaa_unknown;
  if (c.money) {
    const Money m = c.money(y);
    switch (role) {
      case Qt::DisplayRole:
        return irmaa_unknown ? QStringLiteral("unknown") : dollars(m);
      case kRawRole:
        return QVariant::fromValue<qlonglong>(m.cents());
      case Qt::TextAlignmentRole:
        return QVariant(Qt::AlignRight | Qt::AlignVCenter);
      case Qt::ToolTipRole:
        return irmaa_unknown ? QStringLiteral("Someone on Medicare had no MAGI on record for the lookback year — click to explain")
                             : QStringLiteral("%1 — click to explain & view citations").arg(QString::fromStdString(m.to_string()));
      default:
        return {};
    }
  }
  const QString t = c.text(y);
  switch (role) {
    case Qt::DisplayRole:
    case Qt::ToolTipRole:
      return t;
    case kRawRole:
      return c.header == QLatin1String("Year") ? QVariant(y.year) : QVariant(t);
    default:
      return {};
  }
}

bool YearTableModel::empty_column(int column) const {
  if (column < 0 || column >= columnCount() || years_.empty()) return false;
  const Column& c = columns_[static_cast<std::size_t>(column)];
  if (c.header == QLatin1String("Total tax")) return false;
  const bool irmaa = c.header == QLatin1String("IRMAA");
  return std::all_of(years_.begin(), years_.end(), [&](const PlanYear& y) {
    return c.money ? c.money(y) == Money{} && !(irmaa && y.irmaa_unknown) : c.text(y).isEmpty();
  });
}

QVariant YearTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
  // Each row is headed by its year, which stays put when the table scrolls.
  if (orientation == Qt::Vertical && role == Qt::DisplayRole && section >= 0 && section < rowCount()) {
    return years_[static_cast<std::size_t>(section)].year;
  }
  if (orientation != Qt::Horizontal || section < 0 || section >= columnCount()) return {};
  const auto& c = columns_.at(static_cast<std::size_t>(section));
  if (role == Qt::DisplayRole) return c.header;
  if (role == Qt::ToolTipRole && !c.tip.isEmpty()) return c.tip;
  if (role == Qt::TextAlignmentRole) {
    return QVariant((c.money ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
  }
  return {};
}

int YearTableModel::column(const QString& header) const {
  for (std::size_t i = 0; i < columns_.size(); ++i) {
    if (columns_[i].header == header) return static_cast<int>(i);
  }
  return -1;
}

// ---- CompareModel --------------------------------------------------------------

QStringList CompareModel::headers() {
  return {QStringLiteral("Plan"),         QStringLiteral("Federal"),   QStringLiteral("State"),
          QStringLiteral("IRMAA"),        QStringLiteral("Total tax"), QStringLiteral("Unfunded"),
          QStringLiteral("Traditional"),  QStringLiteral("Roth"),      QStringLiteral("Cash"),
          QStringLiteral("Brokerage"),    QStringLiteral("Ending value"), QStringLiteral("Gross ending"),
          QStringLiteral("Heir tax"),     QStringLiteral("Estate tax"), QStringLiteral("After-tax heirs")};
}

void CompareModel::set_plans(const std::vector<NamedPlan>& plans, const std::vector<PlanResult>& results) {
  beginResetModel();
  rows_.clear();
  best_value_.reset();
  for (std::size_t i = 0; i < plans.size() && i < results.size(); ++i) {
    const auto& r = results[i];
    const Money ev = ending_value(r);
    rows_.push_back(Row{QString::fromStdString(plans[i].name),
                        {r.total_federal, r.total_state, r.total_irmaa, r.total, r.total_unfunded,
                         r.ending_traditional, r.ending_roth, r.ending_cash, r.ending_brokerage, ev},
                        r.ending_after_tax.has_value()});
    const HeirEstateSummary h = heir_estate(plans[i].plan, r);
    rows_.back().values.insert(rows_.back().values.end(),
                               {h.gross_ending, h.traditional_heir_tax, h.estate_tax, h.net_after_tax_estate});
    if (!best_value_ || ev > *best_value_) best_value_ = ev;
  }
  if (rows_.size() < 2) best_value_.reset();
  endResetModel();
}

void CompareModel::clear() {
  beginResetModel();
  rows_.clear();
  best_value_.reset();
  endResetModel();
}

bool CompareModel::is_best_row(int row) const {
  if (!best_value_ || row < 0 || row >= static_cast<int>(rows_.size())) return false;
  return rows_.at(static_cast<std::size_t>(row)).values.at(kValueColumn - 1) == *best_value_;
}

int CompareModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

int CompareModel::columnCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(headers().size());
}

QVariant CompareModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid()) return {};
  const auto& row = rows_.at(static_cast<std::size_t>(index.row()));
  const bool best = is_best_row(index.row());
  if (role == Qt::BackgroundRole && best) {
    return QBrush(QColor(16, 185, 129, 30));
  }
  if (role == Qt::FontRole && best && (index.column() == 0 || index.column() == kValueColumn)) {
    QFont f;
    f.setBold(true);
    return f;
  }
  if (index.column() == 0) {
    if (role == Qt::DisplayRole || role == kRawRole) return row.name;
    if (role == Qt::TextAlignmentRole) return QVariant(Qt::AlignLeft | Qt::AlignVCenter);
    if (role == Qt::ToolTipRole && best) return QStringLiteral("Highest ending value among compared plans");
    return {};
  }
  const Money m = row.values.at(static_cast<std::size_t>(index.column() - 1));
  switch (role) {
    case Qt::DisplayRole:
      return dollars(m);
    case kRawRole:
      return QVariant::fromValue<qlonglong>(m.cents());
    case Qt::TextAlignmentRole:
      return QVariant(Qt::AlignRight | Qt::AlignVCenter);
    case Qt::ToolTipRole:
      if (index.column() == kValueColumn) {
        return row.has_after_tax ? QStringLiteral("After tax: traditional money at ending_traditional_tax_rate")
                                 : QStringLiteral("The total of the balances; set ending_traditional_tax_rate to compare after tax");
      }
      if (index.column() == kHeirGrossColumn) {
        return QStringLiteral("Traditional + Roth + cash + brokerage at the end, before the heirs' tax");
      }
      if (index.column() == kHeirTaxColumn) {
        return QStringLiteral("Ending traditional balance times the heir's marginal tax rate (SECURE 2.0 10-year rule)");
      }
      if (index.column() == kEstateTaxColumn) {
        return QStringLiteral("The accounts' share of the federal estate tax at the end (IRC 2001, 2010), in proportion to their part of the estate");
      }
      if (index.column() == kHeirEstateColumn) {
        return QStringLiteral("Gross ending balances less the heirs' tax on traditional money, the estate tax and charitable bequests; Roth, cash and brokerage (step-up in basis) pass at full value");
      }
      return QString::fromStdString(m.to_string());
    default:
      return {};
  }
}

QVariant CompareModel::headerData(int section, Qt::Orientation orientation, int role) const {
  if (orientation != Qt::Horizontal) return {};
  const auto h = headers();
  if (section < 0 || section >= h.size()) return {};
  if (role == Qt::DisplayRole) return h.at(section);
  if (role == Qt::TextAlignmentRole) {
    return QVariant((section == 0 ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignVCenter);
  }
  return {};
}

// ---- SearchModel ---------------------------------------------------------------

QStringList SearchModel::headers() {
  return {QStringLiteral("Rank"),          QStringLiteral("Strategy"),        QStringLiteral("Ending value"),
          QStringLiteral("Behind the best"), QStringLiteral("Lifetime tax"),  QStringLiteral("Unfunded"),
          QStringLiteral("Traditional end"), QStringLiteral("Roth end"),      QStringLiteral("Same results")};
}

void SearchModel::set_result(const SearchResult* result) {
  beginResetModel();
  result_ = result;
  endResetModel();
}

int SearchModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() || !result_ ? 0 : static_cast<int>(result_->runs.size());
}

int SearchModel::columnCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(headers().size());
}

int SearchModel::as_written_row() const {
  return result_ && result_->as_written_rank > 0 ? static_cast<int>(result_->as_written_rank) - 1 : -1;
}

QVariant SearchModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || !result_) return {};
  const auto row = static_cast<std::size_t>(index.row());
  const SearchRun& r = result_->runs.at(row);
  const SearchRun& best = result_->runs.front();
  const bool as_written = index.row() == as_written_row();
  if (role == Qt::FontRole && as_written) {
    QFont f;
    f.setBold(true);
    return f;
  }
  const auto money = [&](Money m) -> QVariant {
    switch (role) {
      case Qt::DisplayRole:
        return dollars(m);
      case kRawRole:
        return QVariant::fromValue<qlonglong>(m.cents());
      case Qt::TextAlignmentRole:
        return QVariant(Qt::AlignRight | Qt::AlignVCenter);
      case Qt::ToolTipRole:
        return QString::fromStdString(m.to_string());
      default:
        return {};
    }
  };
  switch (index.column()) {
    case Rank:
      if (role == Qt::DisplayRole || role == kRawRole) return index.row() + 1;
      if (role == Qt::TextAlignmentRole) return QVariant(Qt::AlignRight | Qt::AlignVCenter);
      return {};
    case Strategy: {
      const QString label = QString::fromStdString(r.strategy.label());
      if (role == Qt::DisplayRole) return as_written ? tr("%1 (the plan as written)").arg(label) : label;
      if (role == kRawRole) return label;
      if (role == Qt::ToolTipRole && as_written) return tr("The plan as written has the same results as this run");
      return {};
    }
    case Value:
      return money(r.value);
    case Behind:
      if (r.unfunded > Money{} || best.unfunded > Money{}) {
        if (role == Qt::DisplayRole) return QStringLiteral("—");
        if (role == kRawRole) return QVariant::fromValue<qlonglong>(std::numeric_limits<qlonglong>::max());
        if (role == Qt::ToolTipRole) return tr("Not fully funded; ranked by the shortfall");
        return {};
      }
      if (index.row() == 0 && role == Qt::DisplayRole) return tr("best");
      return money(best.value - r.value);
    case Tax:
      return money(r.tax);
    case Unfunded:
      return money(r.unfunded);
    case Traditional:
      return money(r.ending_traditional);
    case Roth:
      return money(r.ending_roth);
    case Alike:
      if (role == Qt::DisplayRole || role == kRawRole) return static_cast<int>(r.alike.size());
      if (role == Qt::TextAlignmentRole) return QVariant(Qt::AlignRight | Qt::AlignVCenter);
      if (role == Qt::ToolTipRole && !r.alike.empty()) {
        QStringList names;
        for (const auto& a : r.alike) names << QString::fromStdString(a.label());
        return tr("Same results as:\n%1").arg(names.join(QLatin1Char('\n')));
      }
      return {};
    default:
      return {};
  }
}

QVariant SearchModel::headerData(int section, Qt::Orientation orientation, int role) const {
  if (orientation != Qt::Horizontal) return {};
  const auto h = headers();
  if (section < 0 || section >= h.size()) return {};
  if (role == Qt::DisplayRole) return h.at(section);
  if (role == Qt::TextAlignmentRole) {
    return QVariant((section == Strategy ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignVCenter);
  }
  if (role == Qt::ToolTipRole && section == Alike) return tr("Other combinations with exactly these results");
  if (role == Qt::ToolTipRole && section == Behind) return tr("The best ending value less this one");
  return {};
}

QString share(std::size_t part, std::size_t whole) {
  if (whole == 0) return QStringLiteral("—");
  // Tenths of a percent, rounded half away from zero, in integers.
  const auto tenths = (static_cast<unsigned long long>(part) * 2000 + whole) / (2 * whole);
  return QStringLiteral("%1.%2%").arg(tenths / 10).arg(tenths % 10);
}

void StressModel::set_result(const StressResult* result, const std::vector<StressPlanSummary>* summary) {
  beginResetModel();
  result_ = result && summary ? result : nullptr;
  summary_ = result && summary ? summary : nullptr;
  endResetModel();
}

int StressModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() || !summary_ ? 0 : static_cast<int>(summary_->size());
}

int StressModel::columnCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(headers().size());
}

QStringList StressModel::headers() {
  return {tr("Plan"), tr("Funded"), tr("10th"), tr("25th"), tr("Median"), tr("75th"), tr("90th"),
          tr("Median tax"), tr("Worst run"), tr("Worst value"), tr("Beats base")};
}

QVariant StressModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || !summary_) return {};
  const auto& s = summary_->at(static_cast<std::size_t>(index.row()));
  const auto money = [&](Money m) -> QVariant {
    switch (role) {
      case Qt::DisplayRole:
        return dollars(m);
      case kRawRole:
        return QVariant::fromValue<qlonglong>(m.cents());
      case Qt::TextAlignmentRole:
        return QVariant(Qt::AlignRight | Qt::AlignVCenter);
      case Qt::ToolTipRole:
        return QString::fromStdString(m.to_string());
      default:
        return {};
    }
  };
  const auto ratio = [&](std::size_t part, std::size_t whole, const QString& tip) -> QVariant {
    switch (role) {
      case Qt::DisplayRole:
        return share(part, whole);
      case kRawRole:
        return whole ? static_cast<double>(part) / static_cast<double>(whole) : 0.0;
      case Qt::TextAlignmentRole:
        return QVariant(Qt::AlignRight | Qt::AlignVCenter);
      case Qt::ToolTipRole:
        return tip;
      default:
        return {};
    }
  };
  const auto label = [&](std::size_t run) { return QString::fromStdString(result_->sequences.at(run).label); };
  switch (index.column()) {
    case Plan:
      if (role == Qt::DisplayRole || role == kRawRole) return QString::fromStdString(s.name);
      return {};
    case Funded: {
      QString tip = tr("%1 of %2 runs paid every year's spending and tax").arg(s.funded).arg(s.runs);
      if (!s.short_runs.empty()) {
        QStringList shorts;
        const auto& runs = result_->plans.at(static_cast<std::size_t>(index.row())).runs;
        for (const auto r : s.short_runs) {
          const auto& first = runs.at(r).first_unfunded_year;
          shorts << (first ? tr("%1 (first short in %2)").arg(label(r)).arg(*first) : label(r));
        }
        tip += tr("\nShort of money:\n%1").arg(shorts.join(QLatin1Char('\n')));
      }
      return ratio(s.funded, s.runs, tip);
    }
    case P10:
      return money(s.p10);
    case P25:
      return money(s.p25);
    case Median:
      return money(s.p50);
    case P75:
      return money(s.p75);
    case P90:
      return money(s.p90);
    case MedianTax:
      return money(s.median_tax);
    case WorstRun:
      if (role == Qt::DisplayRole || role == kRawRole) return label(s.worst);
      if (role == Qt::ToolTipRole) return tr("The history years of the run that ended lowest");
      return {};
    case WorstValue:
      return money(result_->plans.at(static_cast<std::size_t>(index.row())).runs.at(s.worst).ending_after_tax_real);
    case BeatsBase:
      if (!s.beats_base) {
        if (role == Qt::DisplayRole) return QStringLiteral("—");
        if (role == kRawRole) return -1.0;
        if (role == Qt::ToolTipRole) return tr("The base plan, which the others are measured against");
        return {};
      }
      return ratio(*s.beats_base, s.runs, tr("Runs in which this plan ends above the base plan on the same returns"));
    default:
      return {};
  }
}

QVariant StressModel::headerData(int section, Qt::Orientation orientation, int role) const {
  if (orientation != Qt::Horizontal) return {};
  const auto h = headers();
  if (section < 0 || section >= h.size()) return {};
  if (role == Qt::DisplayRole) return h.at(section);
  if (role == Qt::ToolTipRole) {
    switch (section) {
      case Funded:
        return tr("Share of runs in which no year left spending or tax unfunded");
      case P10:
      case P25:
      case Median:
      case P75:
      case P90:
        return tr("Percentile of the ending value after tax, in start-year dollars (nearest rank)");
      case MedianTax:
        return tr("Median lifetime federal, state and IRMAA, nominal");
      case BeatsBase:
        return tr("Share of runs in which the plan ends above the base plan on the same returns");
      default:
        return {};
    }
  }
  return {};
}

}  // namespace retiretier::app
