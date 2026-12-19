#pragma once

#include <QRect>
#include <QString>
#include <QWidget>
#include <optional>
#include <utility>
#include <vector>

#include "retiretier/decimal.hpp"
#include "retiretier/plan.hpp"

namespace retiretier::app {

// One IRMAA cliff boundary for a single year and filing status: MAGI above
// ceiling_cents (or >= when !inclusive) enters tier (1..5).
struct IrmaaBandThreshold {
  int tier = 0;
  qint64 ceiling_cents = 0;
  bool inclusive = true;
};

// One year's MAGI and IRMAA state for MagiIrmaaChart (all money in display
// units: nominal or start-year dollars).
struct MagiIrmaaYear {
  int year = 0;
  QString filing_label;
  qint64 magi_cents = 0;
  bool on_medicare = false;
  bool irmaa_unknown = false;
  bool ssa44_override = false;
  int lookback_tax_year = 0;
  bool has_lookback_magi = false;
  qint64 lookback_magi_cents = 0;
  int active_tier = 0;
  bool cliff_crossing = false;
  qint64 surcharge_cents = 0;
  std::vector<IrmaaBandThreshold> cliffs;
};

// Human-readable headroom to the next IRMAA cliff (or amount over the current
// cliff and distance to the next one).
QString describe_irmaa_headroom(qint64 magi_cents, const std::vector<IrmaaBandThreshold>& cliffs);

// Builds per-year MAGI and IRMAA threshold data for a plan. When
// real_inflation is set, display is expected to be the start-year-dollar
// result and IRMAA thresholds / lookback MAGI are deflated to the same units.
std::vector<MagiIrmaaYear> build_magi_irmaa_data(const Plan& plan, const PlanResult& nominal,
                                                 const PlanResult& display, const QString& rules_dir,
                                                 const std::optional<Decimal>& real_inflation);

// Plots annual MAGI across the plan horizon against stepped IRMAA bracket
// threshold bands, highlighting IRMAA cliff crossings and Form SSA-44
// override years.
class MagiIrmaaChart : public QWidget {
  Q_OBJECT

 public:
  explicit MagiIrmaaChart(QWidget* parent = nullptr);

  void set_data(const QString& title, std::vector<MagiIrmaaYear> rows);
  void clear();
  bool export_png(const QString& path, double scale = 2.0);

  // For tests and accessibility.
  const std::vector<MagiIrmaaYear>& rows() const { return rows_; }
  int years() const { return static_cast<int>(rows_.size()); }
  int year_at(const QPoint& p) const;
  QPointF point_of(int year_index) const;
  int hovered() const { return hovered_; }
  QString hover_text(int year_index) const;
  qint64 axis_max() const { return axis().first; }
  int axis_ticks() const { return axis().second; }
  std::vector<QRectF> callout_rects() const;

  QSize minimumSizeHint() const override { return {400, 260}; }
  QSize sizeHint() const override { return {820, 420}; }

 protected:
  void paintEvent(QPaintEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void leaveEvent(QEvent* event) override;

 private:
  struct Callout {
    int year_index = 0;
    QString text;
    bool ssa44 = false;
    QRectF rect;
  };
  struct Layout {
    QRect plot;
    int legend_y = 0;
    int callout_top = 0;
    std::vector<Callout> callouts;
  };

  Layout layout() const;
  std::pair<qint64, int> axis() const;
  bool dark() const;
  double x_of(int year_index, const QRect& plot) const;
  double y_of(qint64 cents, const QRect& plot, qint64 top_cents) const;

  QString title_;
  std::vector<MagiIrmaaYear> rows_;
  int hovered_ = -1;
};

// Metrics available on ScenarioCompareChart.
enum class ComparisonMetric {
  EndingWealth,
  CumulativeTax,
  AnnualMagi,
  SpendingCashFlow,
};

QString comparison_metric_label(ComparisonMetric metric);

// Key life and tax milestones annotated on ScenarioCompareChart.
enum class MilestoneKind {
  Retirement,
  MedicareStart,
  SocialSecurity,
  RmdStart,
  IrmaaCliff,
  Ssa44Override,
  SurvivorDeath,
};

struct ChartAnnotation {
  int year = 0;
  MilestoneKind kind = MilestoneKind::Retirement;
  QString short_label;
  QString detail;
};

struct ScenarioSeries {
  QString name;
  int slot = 0;
  bool is_base = false;
  bool visible = true;
  std::vector<qint64> cents;
};

// Extracts life and tax milestones from a plan and its result.
std::vector<ChartAnnotation> extract_plan_milestones(const Plan& plan, const PlanResult& result);

// Extracts one series per plan for the chosen metric (in results's units).
std::vector<ScenarioSeries> build_scenario_series(const std::vector<NamedPlan>& plans,
                                                  const std::vector<PlanResult>& results,
                                                  ComparisonMetric metric);

// Overlays the base plan and its scenario variants on one line chart, with
// non-overlapping milestone callout pills, variant visibility toggles, and
// hover readouts.
class ScenarioCompareChart : public QWidget {
  Q_OBJECT

 public:
  explicit ScenarioCompareChart(QWidget* parent = nullptr);

  void set_data(const QString& title, std::vector<int> years, std::vector<ScenarioSeries> series,
                std::vector<ChartAnnotation> annotations);
  void set_show_annotations(bool on);
  bool show_annotations() const { return show_annotations_; }
  void set_series_visible(int index, bool visible);
  bool series_visible(int index) const;
  void clear();
  bool export_png(const QString& path, double scale = 2.0);

  // For tests and accessibility.
  int years() const { return static_cast<int>(years_.size()); }
  const std::vector<ScenarioSeries>& series() const { return series_; }
  const std::vector<ChartAnnotation>& annotations() const { return annotations_; }
  std::vector<QRectF> annotation_rects() const;
  int year_at(const QPoint& p) const;
  QPointF point_of(int series_index, int year_index) const;
  int hovered() const { return hovered_; }
  QString hover_text(int year_index) const;
  qint64 axis_max() const { return axis().first; }
  int axis_ticks() const { return axis().second; }

  QSize minimumSizeHint() const override { return {400, 280}; }
  QSize sizeHint() const override { return {820, 440}; }

 protected:
  void paintEvent(QPaintEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void leaveEvent(QEvent* event) override;

 private:
  struct PlacedAnnotation {
    int year_index = 0;
    MilestoneKind kind = MilestoneKind::Retirement;
    QString text;
    QRectF rect;
  };
  struct Layout {
    QRect plot;
    int legend_y = 0;
    int annotation_top = 0;
    std::vector<PlacedAnnotation> placed;
  };

  Layout layout() const;
  std::pair<qint64, int> axis() const;
  QColor series_color(int slot) const;
  QColor milestone_color(MilestoneKind kind) const;
  bool dark() const;
  double x_of(int year_index, const QRect& plot) const;
  double y_of(qint64 cents, const QRect& plot, qint64 top_cents) const;

  QString title_;
  std::vector<int> years_;
  std::vector<ScenarioSeries> series_;
  std::vector<ChartAnnotation> annotations_;
  bool show_annotations_ = true;
  int hovered_ = -1;
};

}  // namespace retiretier::app
