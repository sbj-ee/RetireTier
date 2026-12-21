#include "sankey_chart.hpp"

#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QToolTip>

#include <algorithm>
#include <cmath>

#include "format.hpp"
#include "theme.hpp"

namespace retiretier::app {

namespace {

QString format_share(double share) {
  const double pct = std::round(share * 1000.0) / 10.0;
  return QStringLiteral("%1%").arg(pct, 0, 'f', 1);
}

// Resolves vertical overlap among sorted label center Y positions while keeping
// labels inside [min_y, max_y].
void resolve_label_positions(std::vector<double>& ys, double min_gap, double min_y, double max_y) {
  if (ys.empty()) return;
  for (std::size_t i = 1; i < ys.size(); ++i) {
    if (ys[i] < ys[i - 1] + min_gap) ys[i] = ys[i - 1] + min_gap;
  }
  if (ys.back() > max_y) {
    const double overflow = ys.back() - max_y;
    for (double& y : ys) y -= overflow;
  }
  if (ys.front() < min_y) {
    const double shift = min_y - ys.front();
    for (double& y : ys) y += shift;
  }
  for (std::size_t i = 1; i < ys.size(); ++i) {
    if (ys[i] < ys[i - 1] + min_gap) ys[i] = ys[i - 1] + min_gap;
  }
}

QPainterPath make_ribbon_path(double x0, double y0_top, double y0_bot, double x1, double y1_top, double y1_bot) {
  const double cx = (x0 + x1) * 0.5;
  QPainterPath p;
  p.moveTo(x0, y0_top);
  p.cubicTo(cx, y0_top, cx, y1_top, x1, y1_top);
  p.lineTo(x1, y1_bot);
  p.cubicTo(cx, y1_bot, cx, y0_bot, x0, y0_bot);
  p.closeSubpath();
  return p;
}

}  // namespace

SankeyChartWidget::SankeyChartWidget(QWidget* parent) : QWidget(parent) {
  setMouseTracking(true);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setAccessibleName(tr("Cashflow Sankey chart"));
}

void SankeyChartWidget::set_data(QString title, std::vector<CashflowSankey> years) {
  title_ = std::move(title);
  years_ = std::move(years);
  if (years_.empty()) {
    current_index_ = 0;
  } else {
    current_index_ = std::clamp(current_index_, 0, static_cast<int>(years_.size()) - 1);
  }
  hovered_ribbon_ = -1;
  hovered_node_id_.clear();
  update();
}

void SankeyChartWidget::set_year_index(int index) {
  if (years_.empty()) {
    current_index_ = 0;
    return;
  }
  const int clamped = std::clamp(index, 0, static_cast<int>(years_.size()) - 1);
  if (clamped == current_index_) return;
  current_index_ = clamped;
  hovered_ribbon_ = -1;
  hovered_node_id_.clear();
  update();
}

void SankeyChartWidget::clear() {
  title_.clear();
  years_.clear();
  current_index_ = 0;
  hovered_ribbon_ = -1;
  hovered_node_id_.clear();
  update();
}

const CashflowSankey* SankeyChartWidget::current_sankey() const {
  if (years_.empty() || current_index_ < 0 || current_index_ >= static_cast<int>(years_.size())) {
    return nullptr;
  }
  return &years_[static_cast<std::size_t>(current_index_)];
}

bool SankeyChartWidget::export_png(const QString& path, double scale) {
  if (path.isEmpty()) return false;
  const QSize sz = size().isValid() && !size().isEmpty() ? size() : sizeHint();
  const double s = std::clamp(scale, 1.0, 4.0);
  QPixmap pm(static_cast<int>(std::lround(static_cast<double>(sz.width()) * s)),
             static_cast<int>(std::lround(static_cast<double>(sz.height()) * s)));
  pm.setDevicePixelRatio(s);
  pm.fill(Qt::transparent);
  render(&pm);
  return pm.save(path, "PNG");
}

bool SankeyChartWidget::dark() const { return palette().color(QPalette::Window).lightness() < 128; }

QColor SankeyChartWidget::node_color(const std::string& id, SankeyColumn col, bool d) const {
  if (col == SankeyColumn::Hub) return d ? QColor(QStringLiteral("#64748b")) : QColor(QStringLiteral("#475569"));
  if (id == "wages") return d ? QColor(QStringLiteral("#338ced")) : QColor(QStringLiteral("#257de0"));
  if (id == "social_security") return d ? QColor(QStringLiteral("#00a888")) : QColor(QStringLiteral("#00b894"));
  if (id == "pensions_other") return d ? QColor(QStringLiteral("#26c6da")) : QColor(QStringLiteral("#0097a7"));
  if (id == "interest_dividends") return d ? QColor(QStringLiteral("#8c7ae6")) : QColor(QStringLiteral("#6c5ce7"));
  if (id == "traditional_withdrawal") return d ? QColor(QStringLiteral("#d28e05")) : QColor(QStringLiteral("#f2a600"));
  if (id == "roth_conversion_in" || id == "roth_conversion_out")
    return d ? QColor(QStringLiteral("#a86fd1")) : QColor(QStringLiteral("#8e44ad"));
  if (id == "roth_withdrawal") return d ? QColor(QStringLiteral("#34d399")) : QColor(QStringLiteral("#16a34a"));
  if (id == "brokerage_sale") return d ? QColor(QStringLiteral("#60a5fa")) : QColor(QStringLiteral("#3b82f6"));
  if (id == "event_inflows") return d ? QColor(QStringLiteral("#2dd4bf")) : QColor(QStringLiteral("#0d9488"));
  if (id == "cash_drawdown") return d ? QColor(QStringLiteral("#94a3b8")) : QColor(QStringLiteral("#64748b"));
  if (id == "unfunded") return d ? QColor(QStringLiteral("#ef5350")) : QColor(QStringLiteral("#dc3c3d"));

  if (id == "spending") return d ? QColor(QStringLiteral("#338ced")) : QColor(QStringLiteral("#257de0"));
  if (id == "federal_tax") return d ? QColor(QStringLiteral("#e76624")) : QColor(QStringLiteral("#f47230"));
  if (id == "state_tax") return d ? QColor(QStringLiteral("#d28e05")) : QColor(QStringLiteral("#f2a600"));
  if (id == "healthcare") return d ? QColor(QStringLiteral("#ef5350")) : QColor(QStringLiteral("#dc3c3d"));
  if (id == "mortgage_events") return d ? QColor(QStringLiteral("#ff6ea9")) : QColor(QStringLiteral("#e84393"));
  if (id == "qcd") return d ? QColor(QStringLiteral("#26c6da")) : QColor(QStringLiteral("#0097a7"));
  if (id == "surplus") return d ? QColor(QStringLiteral("#00a888")) : QColor(QStringLiteral("#00b894"));

  const ChartTheme t = chart_theme(d);
  return col == SankeyColumn::Source ? t.series[0] : t.series[1];
}

SankeyChartWidget::Layout SankeyChartWidget::compute_layout(const CashflowSankey& s, bool dark_mode) const {
  Layout lay;
  const QRectF bounds = rect().adjusted(2, 2, -2, -2);
  lay.card = bounds;
  if (s.empty() || bounds.width() < 120.0 || bounds.height() < 120.0) return lay;

  const double header_h = 56.0;
  const double bottom_pad = 18.0;
  const double side_pad = 16.0;
  const double bar_w = 16.0;
  const double hub_w = 18.0;
  const double label_gap = 10.0;

  // Allocate left and right label margins proportionally so ribbons always have
  // generous horizontal room even at narrower window widths.
  const double inner_w = bounds.width() - 2.0 * side_pad;
  const double label_w = std::clamp(inner_w * 0.24, 120.0, 230.0);
  lay.label_left_w = label_w;
  lay.label_right_w = label_w;

  const double left_bar_x = bounds.left() + side_pad + label_w + label_gap;
  const double right_bar_x = bounds.right() - side_pad - label_w - label_gap - bar_w;
  const double hub_x = (left_bar_x + bar_w + right_bar_x) * 0.5 - hub_w * 0.5;

  const double top_y = bounds.top() + header_h + 26.0;
  const double avail_h = std::max(40.0, bounds.bottom() - bottom_pad - top_y);
  lay.diagram = QRectF(left_bar_x, top_y, (right_bar_x + bar_w) - left_bar_x, avail_h);

  const double total_d = static_cast<double>(s.total.cents());
  const double node_gap = 8.0;
  const double min_bar_h = 4.0;

  auto place_column = [&](const std::vector<SankeyNode>& cols, double bar_x, SankeyColumn col_kind) {
    const std::size_t n = cols.size();
    if (n == 0) return std::vector<PlacedNode>{};
    const double total_gaps = node_gap * static_cast<double>(n > 1 ? n - 1 : 0);
    const double usable_h = std::max(static_cast<double>(n) * min_bar_h, avail_h - total_gaps);

    std::vector<double> heights(n, 0.0);
    double sum_h = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
      const double share = static_cast<double>(cols[i].amount.cents()) / total_d;
      heights[i] = std::max(min_bar_h, share * usable_h);
      sum_h += heights[i];
    }
    if (sum_h > usable_h && sum_h > 0.0) {
      const double scale = usable_h / sum_h;
      for (double& h : heights) h = std::max(min_bar_h, h * scale);
      sum_h = 0.0;
      for (double h : heights) sum_h += h;
    }

    const double col_total_h = sum_h + total_gaps;
    double y = top_y + std::max(0.0, (avail_h - col_total_h) * 0.5);

    std::vector<PlacedNode> placed;
    placed.reserve(n);
    std::vector<double> label_ys;
    label_ys.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
      const double share = static_cast<double>(cols[i].amount.cents()) / total_d;
      PlacedNode pn;
      pn.id = QString::fromStdString(cols[i].id);
      pn.label = QString::fromStdString(cols[i].label);
      pn.column = col_kind;
      pn.amount = cols[i].amount;
      pn.share = share;
      pn.bar = QRectF(bar_x, y, bar_w, heights[i]);
      pn.label_y = y + heights[i] * 0.5;
      pn.color = node_color(cols[i].id, col_kind, dark_mode);
      label_ys.push_back(pn.label_y);
      placed.push_back(std::move(pn));
      y += heights[i] + node_gap;
    }

    // Prevent adjacent two-line labels from colliding when several small flows
    // sit next to each other.
    resolve_label_positions(label_ys, 24.0, top_y + 10.0, top_y + avail_h - 10.0);
    for (std::size_t i = 0; i < n; ++i) placed[i].label_y = label_ys[i];
    return placed;
  };

  auto left_nodes = place_column(s.sources, left_bar_x, SankeyColumn::Source);
  auto right_nodes = place_column(s.uses, right_bar_x, SankeyColumn::Use);

  // Center hub bar spans a clean proportional height centered vertically.
  const double hub_h = std::max(36.0, avail_h * 0.82);
  const double hub_top = top_y + (avail_h - hub_h) * 0.5;
  PlacedNode hub_node;
  hub_node.id = QString::fromStdString(s.hub.id);
  hub_node.label = QString::fromStdString(s.hub.label);
  hub_node.column = SankeyColumn::Hub;
  hub_node.amount = s.total;
  hub_node.share = 1.0;
  hub_node.bar = QRectF(hub_x, hub_top, hub_w, hub_h);
  hub_node.label_y = hub_top - 10.0;
  hub_node.color = node_color(s.hub.id, SankeyColumn::Hub, dark_mode);

  // Left -> Hub ribbons.
  double hub_left_y = hub_top;
  for (const auto& src : left_nodes) {
    const double slice_h = std::max(1.5, src.share * hub_h);
    const double y1_bot = std::min(hub_top + hub_h, hub_left_y + slice_h);
    PlacedRibbon r;
    r.from_id = src.id;
    r.to_id = hub_node.id;
    r.from_label = src.label;
    r.to_label = hub_node.label;
    r.amount = src.amount;
    r.share = src.share;
    r.color = src.color;
    r.path = make_ribbon_path(src.bar.right(), src.bar.top(), src.bar.bottom(), hub_node.bar.left(), hub_left_y, y1_bot);
    r.mid = QPointF((src.bar.right() + hub_node.bar.left()) * 0.5,
                    ((src.bar.top() + src.bar.bottom()) * 0.5 + (hub_left_y + y1_bot) * 0.5) * 0.5);
    lay.ribbons.push_back(std::move(r));
    hub_left_y = y1_bot;
  }

  // Hub -> Right ribbons.
  double hub_right_y = hub_top;
  for (const auto& use : right_nodes) {
    const double slice_h = std::max(1.5, use.share * hub_h);
    const double y0_bot = std::min(hub_top + hub_h, hub_right_y + slice_h);
    PlacedRibbon r;
    r.from_id = hub_node.id;
    r.to_id = use.id;
    r.from_label = hub_node.label;
    r.to_label = use.label;
    r.amount = use.amount;
    r.share = use.share;
    r.color = use.color;
    r.path = make_ribbon_path(hub_node.bar.right(), hub_right_y, y0_bot, use.bar.left(), use.bar.top(), use.bar.bottom());
    r.mid = QPointF((hub_node.bar.right() + use.bar.left()) * 0.5,
                    ((hub_right_y + y0_bot) * 0.5 + (use.bar.top() + use.bar.bottom()) * 0.5) * 0.5);
    lay.ribbons.push_back(std::move(r));
    hub_right_y = y0_bot;
  }

  lay.nodes.reserve(left_nodes.size() + 1 + right_nodes.size());
  for (auto& n : left_nodes) lay.nodes.push_back(std::move(n));
  lay.nodes.push_back(std::move(hub_node));
  for (auto& n : right_nodes) lay.nodes.push_back(std::move(n));

  return lay;
}

QString SankeyChartWidget::format_hover(const Layout& lay) const {
  if (hovered_ribbon_ >= 0 && hovered_ribbon_ < static_cast<int>(lay.ribbons.size())) {
    const auto& r = lay.ribbons[static_cast<std::size_t>(hovered_ribbon_)];
    return QStringLiteral("%1 -> %2\n%3 (%4)")
        .arg(r.from_label, r.to_label, dollars(r.amount), format_share(r.share));
  }
  if (!hovered_node_id_.isEmpty()) {
    for (const auto& n : lay.nodes) {
      if (n.id == hovered_node_id_) {
        return QStringLiteral("%1\n%2 (%3)").arg(n.label, dollars(n.amount), format_share(n.share));
      }
    }
  }
  return {};
}

QString SankeyChartWidget::hover_text() const {
  const CashflowSankey* s = current_sankey();
  if (!s || s->empty()) return {};
  return format_hover(compute_layout(*s, dark()));
}

QPointF SankeyChartWidget::ribbon_midpoint(int ribbon_index) const {
  const CashflowSankey* s = current_sankey();
  if (!s || s->empty()) return {};
  const Layout lay = compute_layout(*s, dark());
  if (ribbon_index < 0 || ribbon_index >= static_cast<int>(lay.ribbons.size())) return {};
  return lay.ribbons[static_cast<std::size_t>(ribbon_index)].mid;
}

void SankeyChartWidget::paintEvent(QPaintEvent* /*event*/) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing, true);

  const bool d = dark();
  const ChartTheme theme = chart_theme(d);
  const QRectF card = rect().adjusted(2, 2, -2, -2);

  // Card background and subtle border.
  p.setPen(QPen(theme.card_border, 1.0));
  p.setBrush(theme.surface);
  p.drawRoundedRect(card, 8.0, 8.0);

  const CashflowSankey* s = current_sankey();

  // Header title.
  QFont title_font = font();
  title_font.setPointSizeF(std::max(10.0, font().pointSizeF() + 2.0));
  title_font.setWeight(QFont::DemiBold);
  p.setFont(title_font);
  p.setPen(theme.primary);
  const QString heading = title_.isEmpty() ? tr("Cashflow Sankey") : title_;
  p.drawText(QRectF(card.left() + 16.0, card.top() + 12.0, card.width() * 0.65, 24.0),
             Qt::AlignLeft | Qt::AlignVCenter, heading);

  if (!s || s->empty()) {
    QFont empty_font = font();
    p.setFont(empty_font);
    p.setPen(theme.secondary);
    p.drawText(card.adjusted(16.0, 44.0, -16.0, -16.0), Qt::AlignCenter,
               tr("No cashflow data for this year."));
    return;
  }

  // Year & total summary at top right.
  QFont sub_font = font();
  sub_font.setWeight(QFont::Medium);
  p.setFont(sub_font);
  p.setPen(theme.secondary);
  const QString summary = tr("Year %1  |  Total cashflow %2").arg(s->year).arg(dollars(s->total));
  p.drawText(QRectF(card.left() + 16.0, card.top() + 12.0, card.width() - 32.0, 24.0),
             Qt::AlignRight | Qt::AlignVCenter, summary);

  // Column headers.
  QFont col_font = font();
  col_font.setPointSizeF(std::max(8.5, font().pointSizeF() - 0.5));
  col_font.setWeight(QFont::DemiBold);
  p.setFont(col_font);
  p.setPen(theme.secondary);

  const Layout lay = compute_layout(*s, d);
  p.drawText(QRectF(card.left() + 16.0, card.top() + 40.0, lay.label_left_w + 26.0, 18.0),
             Qt::AlignRight | Qt::AlignVCenter, tr("SOURCES (INFLOWS)"));
  p.drawText(QRectF(lay.diagram.right() - 16.0, card.top() + 40.0, lay.label_right_w + 26.0, 18.0),
             Qt::AlignLeft | Qt::AlignVCenter, tr("USES (OUTFLOWS)"));

  const bool any_hover = (hovered_ribbon_ >= 0) || !hovered_node_id_.isEmpty();

  // Draw smooth Bezier ribbons first.
  for (std::size_t i = 0; i < lay.ribbons.size(); ++i) {
    const auto& r = lay.ribbons[i];
    const bool active = (static_cast<int>(i) == hovered_ribbon_) ||
                        (!hovered_node_id_.isEmpty() &&
                         (r.from_id == hovered_node_id_ || r.to_id == hovered_node_id_));
    QColor fill = r.color;
    if (active) {
      fill.setAlphaF(0.76f);
    } else if (any_hover) {
      fill.setAlphaF(0.14f);
    } else {
      fill.setAlphaF(d ? 0.44f : 0.36f);
    }
    p.setPen(Qt::NoPen);
    p.setBrush(fill);
    p.drawPath(r.path);
  }

  // Draw node bars and labels.
  QFont name_font = font();
  name_font.setPointSizeF(std::max(8.5, font().pointSizeF() - 0.5));
  name_font.setWeight(QFont::DemiBold);
  QFont val_font = font();
  val_font.setPointSizeF(std::max(8.0, font().pointSizeF() - 1.0));

  const QFontMetrics name_fm(name_font);
  const QFontMetrics val_fm(val_font);

  for (const auto& n : lay.nodes) {
    const bool active = (n.id == hovered_node_id_) ||
                        (hovered_ribbon_ >= 0 &&
                         hovered_ribbon_ < static_cast<int>(lay.ribbons.size()) &&
                         (lay.ribbons[static_cast<std::size_t>(hovered_ribbon_)].from_id == n.id ||
                          lay.ribbons[static_cast<std::size_t>(hovered_ribbon_)].to_id == n.id));
    QColor bar_color = n.color;
    if (any_hover && !active) bar_color.setAlphaF(0.45f);
    p.setPen(Qt::NoPen);
    p.setBrush(bar_color);
    p.drawRoundedRect(n.bar, 3.0, 3.0);

    const QString val_text = QStringLiteral("%1 (%2)").arg(dollars(n.amount), format_share(n.share));

    if (n.column == SankeyColumn::Hub) {
      p.setFont(name_font);
      p.setPen(theme.primary);
      const QRectF hub_lbl(n.bar.center().x() - 110.0, n.bar.top() - 34.0, 220.0, 16.0);
      p.drawText(hub_lbl, Qt::AlignHCenter | Qt::AlignBottom, n.label);
      p.setFont(val_font);
      p.setPen(theme.secondary);
      const QRectF hub_val(n.bar.center().x() - 110.0, n.bar.top() - 18.0, 220.0, 15.0);
      p.drawText(hub_val, Qt::AlignHCenter | Qt::AlignTop, dollars(n.amount));
    } else if (n.column == SankeyColumn::Source) {
      const double x0 = card.left() + 14.0;
      const double w = std::max(40.0, n.bar.left() - 10.0 - x0);
      const QString elided_name = name_fm.elidedText(n.label, Qt::ElideRight, static_cast<int>(w));
      const QString elided_val = val_fm.elidedText(val_text, Qt::ElideRight, static_cast<int>(w));
      p.setFont(name_font);
      p.setPen(active || !any_hover ? theme.primary : theme.secondary);
      p.drawText(QRectF(x0, n.label_y - 12.0, w, 13.0), Qt::AlignRight | Qt::AlignVCenter, elided_name);
      p.setFont(val_font);
      p.setPen(theme.secondary);
      p.drawText(QRectF(x0, n.label_y + 1.0, w, 12.0), Qt::AlignRight | Qt::AlignVCenter, elided_val);
    } else {
      const double x0 = n.bar.right() + 10.0;
      const double w = std::max(40.0, card.right() - 14.0 - x0);
      const QString elided_name = name_fm.elidedText(n.label, Qt::ElideRight, static_cast<int>(w));
      const QString elided_val = val_fm.elidedText(val_text, Qt::ElideRight, static_cast<int>(w));
      p.setFont(name_font);
      p.setPen(active || !any_hover ? theme.primary : theme.secondary);
      p.drawText(QRectF(x0, n.label_y - 12.0, w, 13.0), Qt::AlignLeft | Qt::AlignVCenter, elided_name);
      p.setFont(val_font);
      p.setPen(theme.secondary);
      p.drawText(QRectF(x0, n.label_y + 1.0, w, 12.0), Qt::AlignLeft | Qt::AlignVCenter, elided_val);
    }
  }
}

void SankeyChartWidget::mouseMoveEvent(QMouseEvent* event) {
  const CashflowSankey* s = current_sankey();
  if (!s || s->empty()) {
    if (hovered_ribbon_ != -1 || !hovered_node_id_.isEmpty()) {
      hovered_ribbon_ = -1;
      hovered_node_id_.clear();
      QToolTip::hideText();
      update();
    }
    return;
  }

  const QPointF pos = event->position();
  last_mouse_pos_ = event->pos();
  const Layout lay = compute_layout(*s, dark());

  int next_ribbon = -1;
  QString next_node;

  for (const auto& n : lay.nodes) {
    if (n.bar.adjusted(-3.0, -2.0, 3.0, 2.0).contains(pos)) {
      next_node = n.id;
      break;
    }
  }
  if (next_node.isEmpty()) {
    for (std::size_t i = 0; i < lay.ribbons.size(); ++i) {
      if (lay.ribbons[i].path.contains(pos)) {
        next_ribbon = static_cast<int>(i);
        break;
      }
    }
  }

  if (next_ribbon != hovered_ribbon_ || next_node != hovered_node_id_) {
    hovered_ribbon_ = next_ribbon;
    hovered_node_id_ = next_node;
    const QString tip = format_hover(lay);
    if (tip.isEmpty()) {
      QToolTip::hideText();
    } else {
      QToolTip::showText(event->globalPosition().toPoint(), tip, this);
    }
    update();
  }
}

void SankeyChartWidget::leaveEvent(QEvent* /*event*/) {
  if (hovered_ribbon_ != -1 || !hovered_node_id_.isEmpty()) {
    hovered_ribbon_ = -1;
    hovered_node_id_.clear();
    QToolTip::hideText();
    update();
  }
}

}  // namespace retiretier::app
