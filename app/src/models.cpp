#include "models.hpp"

#include <QStringList>

#include "format.hpp"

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
  money("Total tax", "Federal, state and IRMAA", [](const PlanYear& y) { return y.total_tax; });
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
  if (plan.brokerage) {
    money("Dividends", "", [](const PlanYear& y) { return y.dividends; });
    money("Sold", "Brokerage sale", [](const PlanYear& y) { return y.brokerage_sale; });
    money("Gain/loss", "Realized gain or loss", [](const PlanYear& y) { return y.realized_gain; });
    money("Brokerage end", "", [](const PlanYear& y) { return y.brokerage_end; });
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
        return irmaa_unknown ? QStringLiteral("Someone on Medicare had no MAGI on record for the lookback year")
                             : QString::fromStdString(m.to_string());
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

QVariant YearTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
  if (orientation != Qt::Horizontal || section < 0 || section >= columnCount()) return {};
  const auto& c = columns_.at(static_cast<std::size_t>(section));
  if (role == Qt::DisplayRole) return c.header;
  if (role == Qt::ToolTipRole && !c.tip.isEmpty()) return c.tip;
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
          QStringLiteral("Brokerage"),    QStringLiteral("Ending value")};
}

void CompareModel::set_plans(const std::vector<NamedPlan>& plans, const std::vector<PlanResult>& results) {
  beginResetModel();
  rows_.clear();
  for (std::size_t i = 0; i < plans.size() && i < results.size(); ++i) {
    const auto& r = results[i];
    rows_.push_back(Row{QString::fromStdString(plans[i].name),
                        {r.total_federal, r.total_state, r.total_irmaa, r.total, r.total_unfunded,
                         r.ending_traditional, r.ending_roth, r.ending_cash, r.ending_brokerage, ending_value(r)},
                        r.ending_after_tax.has_value()});
  }
  endResetModel();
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
  if (index.column() == 0) {
    if (role == Qt::DisplayRole || role == kRawRole) return row.name;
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
      return QString::fromStdString(m.to_string());
    default:
      return {};
  }
}

QVariant CompareModel::headerData(int section, Qt::Orientation orientation, int role) const {
  if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
  const auto h = headers();
  return section >= 0 && section < h.size() ? QVariant(h.at(section)) : QVariant();
}

}  // namespace retiretier::app
