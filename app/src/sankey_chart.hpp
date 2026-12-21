#pragma once

#include <QColor>
#include <QPainterPath>
#include <QRectF>
#include <QString>
#include <QWidget>

#include <vector>

#include "retiretier/sankey.hpp"

namespace retiretier::app {

// Year-by-year household cashflow Sankey diagram (pure QPainter, zero idle
// repaints). Connects left-column inflows through a centered Household
// cashflow hub to right-column outflows with smooth cubic Bezier ribbons.
class SankeyChartWidget : public QWidget {
  Q_OBJECT
 public:
  explicit SankeyChartWidget(QWidget* parent = nullptr);

  void set_data(QString title, std::vector<CashflowSankey> years);
  void set_year_index(int index);
  void clear();
  bool export_png(const QString& path, double scale = 2.0);

  // For tests and accessibility.
  int year_count() const { return static_cast<int>(years_.size()); }
  int year_index() const { return current_index_; }
  const CashflowSankey* current_sankey() const;
  int hovered_ribbon() const { return hovered_ribbon_; }
  QString hovered_node_id() const { return hovered_node_id_; }
  QString hover_text() const;
  QPointF ribbon_midpoint(int ribbon_index) const;

  QSize minimumSizeHint() const override { return {360, 260}; }
  QSize sizeHint() const override { return {860, 460}; }

 protected:
  void paintEvent(QPaintEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void leaveEvent(QEvent* event) override;

 private:
  struct PlacedNode {
    QString id;
    QString label;
    SankeyColumn column = SankeyColumn::Source;
    Money amount;
    double share = 0.0;
    QRectF bar;
    double label_y = 0.0;
    QColor color;
  };

  struct PlacedRibbon {
    QString from_id;
    QString to_id;
    QString from_label;
    QString to_label;
    Money amount;
    double share = 0.0;
    QColor color;
    QPainterPath path;
    QPointF mid;
  };

  struct Layout {
    QRectF card;
    QRectF diagram;
    double label_left_w = 0.0;
    double label_right_w = 0.0;
    std::vector<PlacedNode> nodes;
    std::vector<PlacedRibbon> ribbons;
  };

  bool dark() const;
  QColor node_color(const std::string& id, SankeyColumn col, bool dark_mode) const;
  Layout compute_layout(const CashflowSankey& s, bool dark_mode) const;
  QString format_hover(const Layout& lay) const;

  QString title_;
  std::vector<CashflowSankey> years_;
  int current_index_ = 0;
  int hovered_ribbon_ = -1;
  QString hovered_node_id_;
  QPoint last_mouse_pos_;
};

}  // namespace retiretier::app
