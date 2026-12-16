#pragma once

#include <QString>
#include <QWidget>
#include <utility>
#include <vector>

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

// Short dollars for axes: "$0", "$250K", "$1.5M".
QString compact_dollars(qint64 cents);

}  // namespace retiretier::app
