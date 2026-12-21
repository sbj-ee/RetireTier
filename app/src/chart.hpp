#pragma once

#include <QString>
#include <QWidget>
#include <optional>
#include <utility>
#include <vector>

#include "retiretier/plan.hpp"

namespace retiretier::app {

struct ChartSeries {
  QString name;
  int slot = 0;                // categorical color slot, 0-based (the report's order)
  std::vector<qint64> cents;   // one per year; negatives draw as zero
};

// Stacked bars, one per year, drawn with the report's palette (light or
// dark, from the window's palette). Hovering a year shows its figures.
class StackedBarChart : public QWidget {
  Q_OBJECT

 public:
  explicit StackedBarChart(QWidget* parent = nullptr);

  void set_data(const QString& title, std::vector<int> years, std::vector<ChartSeries> series);
  void clear();

  // For tests and accessibility.
  int years() const { return static_cast<int>(years_.size()); }
  const std::vector<ChartSeries>& series() const { return series_; }
  qint64 total(int year_index) const;
  int bar_at(const QPoint& p) const;  // year index under p, or -1
  QRect bar_rect(int year_index) const;  // the full stack (empty for a zero year)
  int hovered() const { return hovered_; }
  QString hover_text(int year_index) const;  // what the tooltip says, one line each
  qint64 axis_max() const { return axis().first; }  // top of the y axis, cents
  int axis_ticks() const { return axis().second; }   // steps from zero to the top

  QSize minimumSizeHint() const override { return {320, 200}; }
  QSize sizeHint() const override { return {720, 300}; }

 protected:
  void paintEvent(QPaintEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void leaveEvent(QEvent* event) override;

 private:
  struct Layout {
    QRect plot;
    int legend_y = 0;
    double band = 0;
    double bar = 0;
  };
  Layout layout() const;
  std::pair<qint64, int> axis() const;
  QColor color(int slot) const;
  bool dark() const;

  QString title_;
  std::vector<int> years_;
  std::vector<ChartSeries> series_;
  int hovered_ = -1;
};

// The spread of one plan's results across many runs, in cents.
struct RangeRow {
  QString name;
  qint64 p10 = 0, p25 = 0, p50 = 0, p75 = 0, p90 = 0;
  QString note;  // a last tooltip line, such as how often it was funded
};

// One row per plan: a thin line from the 10th to the 90th percentile, a bar
// from the 25th to the 75th, a mark at the median, on one dollar axis from
// zero. Hovering a row shows its figures.
class RangeChart : public QWidget {
  Q_OBJECT

 public:
  explicit RangeChart(QWidget* parent = nullptr);

  void set_data(const QString& title, std::vector<RangeRow> rows);
  void clear();

  // For tests and accessibility.
  const std::vector<RangeRow>& rows() const { return rows_; }
  int row_at(const QPoint& p) const;     // row under p, or -1
  QRect box_rect(int row) const;         // the 25th-75th bar
  double x_of(qint64 cents) const;       // where a value sits on the axis
  int hovered() const { return hovered_; }
  QString hover_text(int row) const;
  qint64 axis_max() const { return axis().first; }
  int axis_ticks() const { return axis().second; }

  QSize minimumSizeHint() const override;
  QSize sizeHint() const override;

 protected:
  void paintEvent(QPaintEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void leaveEvent(QEvent* event) override;

 private:
  struct Layout {
    QRect plot;      // the value area, all rows
    int key_y = 0;   // the line explaining the marks
    int row_h = 0;
    int name_w = 0;
  };
  Layout layout() const;
  std::pair<qint64, int> axis() const;
  bool dark() const;

  QString title_;
  std::vector<RangeRow> rows_;
  int hovered_ = -1;
};


// One year of a Monte Carlo / stress-test fan chart (values in integer cents).
struct FanBandPoint {
  int year = 0;
  qint64 p10 = 0, p25 = 0, p50 = 0, p75 = 0, p90 = 0;
  std::optional<qint64> baseline;  // optional deterministic plan balance
};

// Year-by-year Monte Carlo percentile fan chart (pure QPainter, zero idle
// repaints): shaded 10th-90th outer band, shaded 25th-75th inner band, solid
// 50th percentile (median) line, optional dashed deterministic baseline,
// funding-success KPI badge, hover crosshair & tooltip, and PNG export.
class FanChart : public QWidget {
  Q_OBJECT

 public:
  explicit FanChart(QWidget* parent = nullptr);

  void set_data(const QString& title, const QString& badge_text, double success_rate, const QString& subtitle,
                std::vector<FanBandPoint> points);
  void clear();
  bool export_png(const QString& path) const;

  // For tests and accessibility.
  const std::vector<FanBandPoint>& points() const { return points_; }
  const QString& badge_text() const { return badge_text_; }
  int index_at(const QPoint& p) const;
  int hovered() const { return hovered_; }
  QString hover_text(int index) const;
  qint64 axis_max() const { return axis().first; }
  int axis_ticks() const { return axis().second; }

  QSize minimumSizeHint() const override;
  QSize sizeHint() const override;

 protected:
  void paintEvent(QPaintEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void leaveEvent(QEvent* event) override;

 private:
  struct Layout {
    QRect plot;
    int subtitle_y = 0;
    int key_y = 0;
  };
  Layout layout() const;
  std::pair<qint64, int> axis() const;
  double x_of(int index, const QRect& plot) const;
  double y_of(qint64 cents, const QRect& plot, qint64 max_cents) const;
  bool dark() const;

  QString title_;
  QString badge_text_;
  double success_rate_ = 1.0;
  QString subtitle_;
  std::vector<FanBandPoint> points_;
  int hovered_ = -1;
};

// A plan's two yearly charts: balances by account (brokerage and cash only
// when the plan has them) and tax (federal, state, IRMAA).
struct ChartPair {
  std::vector<int> years;
  std::vector<ChartSeries> balances;
  std::vector<ChartSeries> taxes;
};
ChartPair chart_series(const Plan& plan, const PlanResult& r);

// Short dollars for axes: "$0", "$250K", "$1.5M".
QString compact_dollars(qint64 cents);

// A y or x axis from zero to at least top_cents: 3 to 5 ticks at a round
// step in whole dollars, the lowest top (then the most ticks). Returns the
// top in cents and the number of steps.
std::pair<qint64, int> nice_axis(qint64 top_cents);

}  // namespace retiretier::app
