#pragma once

#include <QAbstractTableModel>
#include <QString>
#include <functional>
#include <optional>
#include <vector>

#include "retiretier/plan.hpp"
#include "retiretier/citations.hpp"
#include "retiretier/strategy_search.hpp"
#include "retiretier/stress.hpp"

namespace retiretier::app {

// The role holding a cell's raw value for sorting and tests: cents
// (qlonglong) for money, the year (int), or the text.
inline constexpr int kRawRole = Qt::UserRole + 1;

// One plan's years, one row each. Columns follow the plan: Marketplace,
// cash-flow and brokerage columns only when the plan has them.
class YearTableModel : public QAbstractTableModel {
  Q_OBJECT

 public:
  using QAbstractTableModel::QAbstractTableModel;

  void set_plan(const Plan& plan, const PlanResult& result);
  void clear();

  int rowCount(const QModelIndex& parent = {}) const override;
  int columnCount(const QModelIndex& parent = {}) const override;
  QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
  QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
  std::optional<MetricKey> metric_for_column(int column) const;
  int column_for_metric(MetricKey metric) const;

  // Nothing to see in any year: $0 throughout, or no text. Never the total
  // tax, nor IRMAA while a year's is unknown.
  bool empty_column(int column) const;

  // Column of a header, or -1 (for tests and callers).
  int column(const QString& header) const;

 private:
  struct Column {
    QString header;
    QString tip;
    std::function<Money(const PlanYear&)> money;  // or, unset:
    std::function<QString(const PlanYear&)> text;
  };
  std::vector<Column> columns_;
  std::vector<PlanYear> years_;
};

// Every plan in a file, one row each: totals and ending balances.
class CompareModel : public QAbstractTableModel {
  Q_OBJECT

 public:
  using QAbstractTableModel::QAbstractTableModel;

  void set_plans(const std::vector<NamedPlan>& plans, const std::vector<PlanResult>& results);
  void clear();

  int rowCount(const QModelIndex& parent = {}) const override;
  int columnCount(const QModelIndex& parent = {}) const override;
  QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
  QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

  static QStringList headers();
  // The value column ("After tax" or "Balances").
  static constexpr int kValueColumn = 10;
  // Heir columns: gross ending balances, the heirs' tax on traditional
  // money, the accounts' share of the federal estate tax, and the after-tax
  // estate to heirs (heir_estate.hpp).
  static constexpr int kHeirGrossColumn = 11;
  static constexpr int kHeirTaxColumn = 12;
  static constexpr int kEstateTaxColumn = 13;
  static constexpr int kHeirEstateColumn = 14;

 private:
  struct Row {
    QString name;
    std::vector<Money> values;  // in headers() order, after the name
    bool has_after_tax = false;
  };
  bool is_best_row(int row) const;
  std::vector<Row> rows_;
  std::optional<Money> best_value_;
};

// A strategy search's results, best first, one row per distinct result.
class SearchModel : public QAbstractTableModel {
  Q_OBJECT

 public:
  using QAbstractTableModel::QAbstractTableModel;

  void set_result(const SearchResult* result);  // null clears

  int rowCount(const QModelIndex& parent = {}) const override;
  int columnCount(const QModelIndex& parent = {}) const override;
  QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
  QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

  static QStringList headers();
  enum Column { Rank, Strategy, Value, Behind, Tax, Unfunded, Traditional, Roth, Alike };
  int as_written_row() const;  // -1 without a result

 private:
  const SearchResult* result_ = nullptr;
};

// A stress test, one row per plan: how often it was funded and the spread
// of its ending values (after tax, start-year dollars).
class StressModel : public QAbstractTableModel {
  Q_OBJECT

 public:
  using QAbstractTableModel::QAbstractTableModel;

  // Null clears. The result must outlive the model's use of it.
  void set_result(const StressResult* result, const std::vector<StressPlanSummary>* summary);

  int rowCount(const QModelIndex& parent = {}) const override;
  int columnCount(const QModelIndex& parent = {}) const override;
  QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
  QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

  static QStringList headers();
  enum Column { Plan, Funded, P10, P25, Median, P75, P90, MedianTax, WorstRun, WorstValue, BeatsBase };

 private:
  const StressResult* result_ = nullptr;
  const std::vector<StressPlanSummary>* summary_ = nullptr;
};

// "98.6%": a share of runs, one decimal place, half away from zero.
QString share(std::size_t part, std::size_t whole);

// The ending value used to compare plans: after tax when the plan has an
// ending_traditional_tax_rate, otherwise the total of the balances.
Money ending_value(const PlanResult& r);

}  // namespace retiretier::app
