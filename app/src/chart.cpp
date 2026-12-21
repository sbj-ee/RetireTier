#include "chart.hpp"

#include <QCoreApplication>

#include <QEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

#include "format.hpp"
#include "theme.hpp"

namespace retiretier::app {

namespace {

// A round step at or above x: 1, 2, 2.5 or 5 times a power of ten.
qint64 nice_step(qint64 x) {
  if (x <= 0) return 1;
  qint64 p = 1;
  while (p * 10 <= x) p *= 10;
  for (const qint64 m : {10, 20, 25, 50, 100}) {
    const qint64 s = p * m / 10;
    if (s >= x) return s;
  }
  return p * 10;
}

constexpr double kGap = 1.5;      // subtle surface gap between stacked segments
constexpr double kRadius = 3.5;   // crisp rounded top cap

constexpr int kPadX = 14;
constexpr int kPadY = 12;

void draw_chart_card(QPainter& g, const QRect& r, const ChartTheme& k) {
  g.fillRect(r, k.surface);
  g.save();
  g.setRenderHint(QPainter::Antialiasing, false);
  g.setPen(QPen(k.card_border, 1.0));
  g.setBrush(Qt::NoBrush);
  g.drawRect(r.adjusted(0, 0, -1, -1));
  g.restore();
}

}  // namespace

QString compact_dollars(qint64 cents) {
  const double d = static_cast<double>(cents) / 100.0;
  const double a = std::abs(d);
  const QString sign = d < 0 ? QStringLiteral("−") : QString();
  const auto trim = [](double v) {
    QString s = QString::number(v, 'f', 1);
    if (s.endsWith(QLatin1String(".0"))) s.chop(2);
    return s;
  };
  if (a >= 1e6) return sign + QStringLiteral("$") + trim(a / 1e6) + QStringLiteral("M");
  if (a >= 1e3) return sign + QStringLiteral("$") + trim(a / 1e3) + QStringLiteral("K");
  return sign + QStringLiteral("$") + QString::number(static_cast<qint64>(std::llround(a)));
}

StackedBarChart::StackedBarChart(QWidget* parent) : QWidget(parent) {
  setMouseTracking(true);
  setAttribute(Qt::WA_Hover);
}

void StackedBarChart::set_data(const QString& title, std::vector<int> years, std::vector<ChartSeries> series) {
  title_ = title;
  years_ = std::move(years);
  series_ = std::move(series);
  if (hovered_ >= this->years()) hovered_ = -1;
  setAccessibleName(title_);
  update();
}

void StackedBarChart::clear() { set_data({}, {}, {}); }

qint64 StackedBarChart::total(int i) const {
  qint64 t = 0;
  for (const auto& s : series_) t += std::max<qint64>(0, s.cents.at(static_cast<std::size_t>(i)));
  return t;
}

std::pair<qint64, int> nice_axis(qint64 top_cents) {
  const qint64 dollars_top = (std::max<qint64>(0, top_cents) + 99) / 100;
  std::pair<qint64, int> best{0, 0};
  for (int n = 5; n >= 3; --n) {
    const qint64 axis = nice_step((dollars_top + n - 1) / n) * n * 100;
    if (best.second == 0 || axis < best.first) best = {axis, n};
  }
  return best;
}

std::pair<qint64, int> StackedBarChart::axis() const {
  qint64 top = 0;
  for (int i = 0; i < years(); ++i) top = std::max(top, total(i));
  return nice_axis(top);
}

bool StackedBarChart::dark() const { return palette().color(QPalette::Window).lightness() < 128; }

QColor StackedBarChart::color(int slot) const {
  const auto k = chart_theme(dark());
  const auto s = static_cast<std::size_t>(std::clamp(slot, 0, static_cast<int>(k.series.size()) - 1));
  return k.series[s];
}

StackedBarChart::Layout StackedBarChart::layout() const {
  Layout l;
  const QFontMetrics fm(font());
  QFont bold = font();
  bold.setPointSizeF(bold.pointSizeF() + 0.5);
  bold.setBold(true);
  const QFontMetrics bm(bold);
  const int top = kPadY + bm.height() + 6;  // title
  l.legend_y = top;
  const int legend_h = series_.empty() ? 0 : fm.height() + 12;
  int label_w = 0;
  const auto [max, ticks] = axis();
  for (int t = 0; t <= ticks; ++t) label_w = std::max(label_w, fm.horizontalAdvance(compact_dollars(max / ticks * t)));
  const int left = kPadX + label_w + 10;
  const int bottom = fm.height() + kPadY + 4;
  l.plot = QRect(left, top + legend_h, std::max(10, width() - left - kPadX - 4),
                 std::max(10, height() - top - legend_h - bottom));
  if (!years_.empty()) {
    l.band = static_cast<double>(l.plot.width()) / static_cast<double>(years_.size());
    l.bar = std::clamp(l.band * 0.72, 2.0, 38.0);
  }
  return l;
}

QRect StackedBarChart::bar_rect(int i) const {
  if (i < 0 || i >= years()) return {};
  const Layout l = layout();
  const qint64 max = axis_max();
  const double h = max > 0 ? static_cast<double>(total(i)) / static_cast<double>(max) * l.plot.height() : 0;
  const double x = l.plot.left() + l.band * i + (l.band - l.bar) / 2;
  return QRectF(x, l.plot.bottom() + 1 - h, l.bar, h).toAlignedRect();
}

int StackedBarChart::bar_at(const QPoint& p) const {
  if (years_.empty()) return -1;
  const Layout l = layout();
  if (p.y() < l.plot.top() || p.y() > l.plot.bottom() + 1 || p.x() < l.plot.left() || p.x() >= l.plot.right()) return -1;
  // The whole band is the hit target, not just the bar.
  const int i = static_cast<int>((p.x() - l.plot.left()) / l.band);
  return i >= 0 && i < years() ? i : -1;
}

QString StackedBarChart::hover_text(int i) const {
  if (i < 0 || i >= years()) return {};
  QStringList lines{QString::number(years_.at(static_cast<std::size_t>(i)))};
  // Top of the stack first, as drawn.
  for (auto s = series_.rbegin(); s != series_.rend(); ++s) {
    lines << QStringLiteral("%1  %2").arg(s->name, dollars(Money::from_cents(s->cents.at(static_cast<std::size_t>(i)))));
  }
  if (series_.size() > 1) lines << tr("Total  %1").arg(dollars(Money::from_cents(total(i))));
  return lines.join(QLatin1Char('\n'));
}

void StackedBarChart::paintEvent(QPaintEvent*) {
  QPainter g(this);
  g.setRenderHint(QPainter::Antialiasing);
  const ChartTheme k = chart_theme(dark());
  draw_chart_card(g, rect(), k);
  const Layout l = layout();
  const QFontMetrics fm(font());

  QFont bold = font();
  bold.setPointSizeF(bold.pointSizeF() + 0.5);
  bold.setBold(true);
  g.setFont(bold);
  g.setPen(k.primary);
  g.drawText(QPoint(kPadX, kPadY + QFontMetrics(bold).ascent()), title_);
  g.setFont(font());
  if (years_.empty()) return;

  // Legend, in stack order from the bottom, aligned cleanly with the plot left edge.
  int x = l.plot.left();
  const int sw = std::max(9, fm.height() - 5);
  const double sw_y = l.legend_y + (fm.height() - sw) / 2.0;
  for (const auto& s : series_) {
    g.setPen(Qt::NoPen);
    g.setBrush(color(s.slot));
    g.drawRoundedRect(QRectF(x, sw_y, sw, sw), 2.5, 2.5);
    g.setPen(k.secondary);
    g.drawText(QPoint(x + sw + 6, l.legend_y + fm.ascent()), s.name);
    x += sw + 6 + fm.horizontalAdvance(s.name) + 18;
  }

  // Subtle horizontal gridlines and crisp baseline axis.
  const auto [max, ticks] = axis();
  QPen grid_pen(k.grid, 1.0, Qt::DashLine);
  grid_pen.setDashPattern({3.0, 3.0});
  for (int t = 0; t <= ticks; ++t) {
    const double y = l.plot.bottom() + 1 - static_cast<double>(l.plot.height()) * t / ticks;
    g.setPen(t == 0 ? QPen(k.axis, 1.0) : grid_pen);
    g.drawLine(QPointF(l.plot.left(), y), QPointF(l.plot.right(), y));
    g.setPen(k.secondary);
    const QString label = compact_dollars(max / ticks * t);
    g.drawText(QPointF(l.plot.left() - 10 - fm.horizontalAdvance(label), y + fm.ascent() / 2.0 - 1), label);
  }

  // Hovered band highlight.
  if (hovered_ >= 0) {
    g.fillRect(QRectF(l.plot.left() + l.band * hovered_, l.plot.top(), l.band, l.plot.height() + 1), k.wash);
  }

  // Bars: segments from the baseline up, subtle gap between them, top end rounded.
  for (int i = 0; i < years(); ++i) {
    const double bx = l.plot.left() + l.band * i + (l.band - l.bar) / 2;
    double y = l.plot.bottom() + 1;
    int top_segment = -1;
    for (std::size_t s = 0; s < series_.size(); ++s) {
      if (series_[s].cents.at(static_cast<std::size_t>(i)) > 0) top_segment = static_cast<int>(s);
    }
    for (std::size_t s = 0; s < series_.size(); ++s) {
      const qint64 v = std::max<qint64>(0, series_[s].cents.at(static_cast<std::size_t>(i)));
      if (v == 0) continue;
      const double h = static_cast<double>(v) / static_cast<double>(max) * l.plot.height();
      const double gap = static_cast<int>(s) == top_segment ? 0.0 : kGap;
      const QRectF seg(bx, y - h, l.bar, std::max(0.0, h - gap));
      y -= h;
      if (seg.height() <= 0.5) continue;
      g.setPen(Qt::NoPen);
      g.setBrush(color(series_[s].slot));
      if (static_cast<int>(s) == top_segment) {
        QPainterPath rounded;
        rounded.addRoundedRect(seg.adjusted(0, 0, 0, kRadius), std::min(kRadius, l.bar / 2), kRadius);
        QPainterPath clip;
        clip.addRect(seg);
        g.drawPath(rounded.intersected(clip));
      } else {
        g.drawRect(seg);
      }
    }
  }

  // Year labels, thinned so they never touch.
  g.setPen(k.secondary);
  const int label_w = fm.horizontalAdvance(QStringLiteral("0000")) + 12;
  const int every = std::max(1, static_cast<int>(std::ceil(label_w / std::max(1.0, l.band))));
  for (int i = 0; i < years(); i += every) {
    const QString t = QString::number(years_.at(static_cast<std::size_t>(i)));
    const double cx = l.plot.left() + l.band * (i + 0.5);
    g.drawText(QPointF(cx - fm.horizontalAdvance(t) / 2.0, l.plot.bottom() + 6 + fm.ascent()), t);
  }

  // Polished hover tooltip with aligned values and subtle shadow.
  if (hovered_ >= 0) {
    struct TipRow {
      QString label;
      QString value;
      int slot = -1;
      bool bold = false;
    };
    std::vector<TipRow> rows;
    rows.push_back({QString::number(years_.at(static_cast<std::size_t>(hovered_))), {}, -1, true});
    for (auto s = series_.rbegin(); s != series_.rend(); ++s) {
      rows.push_back({s->name, dollars(Money::from_cents(s->cents.at(static_cast<std::size_t>(hovered_)))), s->slot, false});
    }
    if (series_.size() > 1) {
      rows.push_back({tr("Total"), dollars(Money::from_cents(total(hovered_))), -1, true});
    }

    QFont bf = font();
    bf.setBold(true);
    const QFontMetrics bfm(bf);
    int max_label = 0;
    int max_val = 0;
    for (const auto& r : rows) {
      const QFontMetrics& m = r.bold ? bfm : fm;
      max_label = std::max(max_label, m.horizontalAdvance(r.label));
      max_val = std::max(max_val, m.horizontalAdvance(r.value));
    }
    const int row_h = fm.height() + 2;
    const int w = 12 + sw + 6 + max_label + 16 + max_val + 12;
    const int h = row_h * static_cast<int>(rows.size()) + 14;

    const QRect bar = bar_rect(hovered_);
    const int band_mid = static_cast<int>(l.plot.left() + l.band * (hovered_ + 0.5));
    int tx = std::clamp(band_mid - w / 2, 6, std::max(6, width() - w - 6));
    int ty = (bar.isEmpty() ? l.plot.bottom() : bar.top()) - 10 - h;
    if (ty < 6) {
      tx = band_mid + static_cast<int>(l.band / 2) + 8;
      if (tx + w > width() - 6) tx = band_mid - static_cast<int>(l.band / 2) - 8 - w;
      ty = std::clamp(bar.top(), 6, std::max(6, height() - h - 6));
    }
    const QRect box(tx, ty, w, h);
    g.setPen(Qt::NoPen);
    g.setBrush(k.tooltip_shadow);
    g.drawRoundedRect(box.translated(0, 2), 7, 7);
    g.setPen(QPen(k.tooltip_border, 1.0));
    g.setBrush(k.tooltip_bg);
    g.drawRoundedRect(box, 7, 7);

    int ly = ty + 7;
    for (std::size_t n = 0; n < rows.size(); ++n) {
      const auto& r = rows[n];
      g.setFont(r.bold ? bf : font());
      const int lx = tx + 12;
      if (r.slot >= 0) {
        g.setPen(Qt::NoPen);
        g.setBrush(color(r.slot));
        g.drawRoundedRect(QRectF(lx, ly + (row_h - sw) / 2.0, sw, sw), 2.5, 2.5);
      }
      g.setPen(k.primary);
      const int text_x = n == 0 ? lx : lx + sw + 6;
      g.drawText(QPoint(text_x, ly + fm.ascent() + 1), r.label);
      if (!r.value.isEmpty()) {
        const QFontMetrics& m = r.bold ? bfm : fm;
        g.drawText(QPoint(tx + w - 12 - m.horizontalAdvance(r.value), ly + fm.ascent() + 1), r.value);
      }
      ly += row_h;
    }
    g.setFont(font());
  }
}

void StackedBarChart::mouseMoveEvent(QMouseEvent* event) {
  const int i = bar_at(event->position().toPoint());
  if (i != hovered_) {
    hovered_ = i;
    update();
  }
}

void StackedBarChart::leaveEvent(QEvent*) {
  if (hovered_ != -1) {
    hovered_ = -1;
    update();
  }
}

// ---- RangeChart ----------------------------------------------------------

RangeChart::RangeChart(QWidget* parent) : QWidget(parent) {
  setMouseTracking(true);
  setAttribute(Qt::WA_Hover);
}

void RangeChart::set_data(const QString& title, std::vector<RangeRow> rows) {
  title_ = title;
  rows_ = std::move(rows);
  if (hovered_ >= static_cast<int>(rows_.size())) hovered_ = -1;
  setAccessibleName(title_);
  updateGeometry();
  update();
}

void RangeChart::clear() { set_data({}, {}); }

bool RangeChart::dark() const { return palette().color(QPalette::Window).lightness() < 128; }

std::pair<qint64, int> RangeChart::axis() const {
  qint64 top = 0;
  for (const auto& r : rows_) top = std::max(top, r.p90);
  return nice_axis(top);
}

QSize RangeChart::minimumSizeHint() const {
  const QFontMetrics fm(font());
  return {360, fm.height() * 4 + static_cast<int>(rows_.size()) * fm.height() * 2};
}

QSize RangeChart::sizeHint() const {
  const QFontMetrics fm(font());
  return {720, fm.height() * 5 + static_cast<int>(std::max<std::size_t>(rows_.size(), 1)) * (fm.height() * 2 + 8)};
}

RangeChart::Layout RangeChart::layout() const {
  Layout l;
  const QFontMetrics fm(font());
  QFont bold = font();
  bold.setPointSizeF(bold.pointSizeF() + 0.5);
  bold.setBold(true);
  const int top = kPadY + QFontMetrics(bold).height() + 6;
  l.key_y = top;
  const int key_h = fm.height() + 12;
  int name_w = 0;
  for (const auto& r : rows_) name_w = std::max(name_w, fm.horizontalAdvance(r.name));
  l.name_w = std::min(name_w + 4, std::max(80, width() / 3));
  const int left = kPadX + l.name_w + 16;
  const int right = fm.horizontalAdvance(QStringLiteral("$0,000,000")) / 2 + kPadX + 4;
  const int bottom = fm.height() + kPadY + 4;
  const int n = std::max<int>(1, static_cast<int>(rows_.size()));
  const int avail = std::max(10, height() - top - key_h - bottom);
  l.row_h = std::clamp(avail / n, fm.height() + 6, fm.height() * 3);
  l.plot = QRect(left, top + key_h, std::max(10, width() - left - right), l.row_h * n);
  return l;
}

double RangeChart::x_of(qint64 cents) const {
  const Layout l = layout();
  const qint64 max = axis_max();
  if (max <= 0) return l.plot.left();
  const double f = std::clamp(static_cast<double>(cents) / static_cast<double>(max), 0.0, 1.0);
  return l.plot.left() + f * l.plot.width();
}

QRect RangeChart::box_rect(int i) const {
  if (i < 0 || i >= static_cast<int>(rows_.size())) return {};
  const Layout l = layout();
  const auto& r = rows_.at(static_cast<std::size_t>(i));
  const double h = std::min(16.0, l.row_h * 0.5);
  const double cy = l.plot.top() + l.row_h * (i + 0.5);
  const double x0 = x_of(r.p25), x1 = x_of(r.p75);
  return QRectF(x0, cy - h / 2, std::max(2.0, x1 - x0), h).toAlignedRect();
}

int RangeChart::row_at(const QPoint& p) const {
  if (rows_.empty()) return -1;
  const Layout l = layout();
  if (p.y() < l.plot.top() || p.y() >= l.plot.bottom() + 1 || p.x() < 0 || p.x() >= width()) return -1;
  const int i = (p.y() - l.plot.top()) / std::max(1, l.row_h);
  return i >= 0 && i < static_cast<int>(rows_.size()) ? i : -1;
}

QString RangeChart::hover_text(int i) const {
  if (i < 0 || i >= static_cast<int>(rows_.size())) return {};
  const auto& r = rows_.at(static_cast<std::size_t>(i));
  const auto d = [](qint64 c) { return dollars(Money::from_cents(c)); };
  QStringList lines{r.name,
                    tr("90th percentile  %1").arg(d(r.p90)),
                    tr("75th  %1").arg(d(r.p75)),
                    tr("Median  %1").arg(d(r.p50)),
                    tr("25th  %1").arg(d(r.p25)),
                    tr("10th  %1").arg(d(r.p10))};
  if (!r.note.isEmpty()) lines << r.note;
  return lines.join(QLatin1Char('\n'));
}

void RangeChart::paintEvent(QPaintEvent*) {
  QPainter g(this);
  g.setRenderHint(QPainter::Antialiasing);
  const ChartTheme k = chart_theme(dark());
  const QColor mark = k.series[0];
  draw_chart_card(g, rect(), k);
  const QFontMetrics fm(font());
  QFont bold = font();
  bold.setPointSizeF(bold.pointSizeF() + 0.5);
  bold.setBold(true);
  g.setFont(bold);
  g.setPen(k.primary);
  g.drawText(QPoint(kPadX, kPadY + QFontMetrics(bold).ascent()), title_);
  g.setFont(font());
  if (rows_.empty()) return;
  const Layout l = layout();

  // Key.
  {
    int x = l.plot.left();
    const int cy = l.key_y + fm.height() / 2;
    g.setPen(QPen(mark, 2));
    g.drawLine(QPointF(x, cy), QPointF(x + 18, cy));
    x += 24;
    const QString a = tr("10th to 90th percentile");
    g.setPen(k.secondary);
    g.drawText(QPoint(x, l.key_y + fm.ascent()), a);
    x += fm.horizontalAdvance(a) + 18;
    g.setPen(Qt::NoPen);
    g.setBrush(mark);
    g.drawRoundedRect(QRectF(x, cy - 6, 18, 12), 3, 3);
    x += 24;
    const QString b = tr("25th to 75th");
    g.setPen(k.secondary);
    g.drawText(QPoint(x, l.key_y + fm.ascent()), b);
    x += fm.horizontalAdvance(b) + 18;
    g.setPen(QPen(k.primary, 2));
    g.drawLine(QPointF(x + 4, cy - 7), QPointF(x + 4, cy + 7));
    x += 14;
    g.setPen(k.secondary);
    g.drawText(QPoint(x, l.key_y + fm.ascent()), tr("median"));
  }

  // Grid and x axis.
  const auto [max, ticks] = axis();
  QPen grid_pen(k.grid, 1.0, Qt::DashLine);
  grid_pen.setDashPattern({3.0, 3.0});
  for (int t = 0; t <= ticks; ++t) {
    const double x = l.plot.left() + static_cast<double>(l.plot.width()) * t / ticks;
    g.setPen(t == 0 ? QPen(k.axis, 1.0) : grid_pen);
    g.drawLine(QPointF(x, l.plot.top()), QPointF(x, l.plot.bottom() + 1));
    g.setPen(k.secondary);
    const QString label = compact_dollars(max / ticks * t);
    g.drawText(QPointF(x - fm.horizontalAdvance(label) / 2.0, l.plot.bottom() + 6 + fm.ascent()), label);
  }

  for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
    const auto& r = rows_.at(static_cast<std::size_t>(i));
    const double top = l.plot.top() + static_cast<double>(l.row_h) * i;
    const double cy = top + l.row_h / 2.0;
    if (i == hovered_) g.fillRect(QRectF(2, top, width() - 4, l.row_h), k.wash);
    g.setPen(k.primary);
    g.drawText(QRectF(kPadX, top, l.name_w, l.row_h), Qt::AlignVCenter | Qt::AlignRight,
               fm.elidedText(r.name, Qt::ElideMiddle, l.name_w));
    g.setPen(QPen(mark, 2, Qt::SolidLine, Qt::RoundCap));
    g.drawLine(QPointF(x_of(r.p10), cy), QPointF(x_of(r.p90), cy));
    const QRect box = box_rect(i);
    g.setPen(Qt::NoPen);
    g.setBrush(mark);
    g.drawRoundedRect(box, std::min(4.0, box.width() / 2.0), 4);
    const double mx = x_of(r.p50);
    g.setPen(QPen(k.surface, 4));
    g.drawLine(QPointF(mx, box.top() - 3), QPointF(mx, box.bottom() + 4));
    g.setPen(QPen(k.primary, 2));
    g.drawLine(QPointF(mx, box.top() - 3), QPointF(mx, box.bottom() + 4));
    g.setPen(k.secondary);
    const QString label = compact_dollars(r.p50);
    double lx = x_of(r.p90) + 8;
    if (lx + fm.horizontalAdvance(label) > width() - 8) lx = x_of(r.p10) - 8 - fm.horizontalAdvance(label);
    g.drawText(QPointF(lx, cy + fm.ascent() / 2.0 - 1), label);
  }

  // Tooltip.
  if (hovered_ >= 0) {
    const QStringList lines = hover_text(hovered_).split(QLatin1Char('\n'));
    int w = 0;
    for (const auto& line : lines) w = std::max(w, fm.horizontalAdvance(line));
    w += 24;
    const int h = (fm.height() + 2) * static_cast<int>(lines.size()) + 14;
    const auto& r = rows_.at(static_cast<std::size_t>(hovered_));
    const int cy = l.plot.top() + l.row_h * hovered_ + l.row_h / 2;
    const int after = static_cast<int>(x_of(r.p90)) + 8 + fm.horizontalAdvance(compact_dollars(r.p50)) + 12;
    const int before = static_cast<int>(x_of(r.p10)) - 12 - w;
    int tx = 0;
    int ty = std::clamp(cy - h / 2, 6, std::max(6, height() - h - 6));
    if (after + w <= width() - 6) {
      tx = after;
    } else if (before >= l.plot.left()) {
      tx = before;
    } else {
      const QRect box = box_rect(hovered_);
      ty = l.plot.top() + l.row_h * (hovered_ + 1) + 4;
      if (ty + h > height() - 6) ty = l.plot.top() + l.row_h * hovered_ - 4 - h;
      ty = std::clamp(ty, 6, std::max(6, height() - h - 6));
      tx = std::clamp(box.center().x() - w / 2, 6, std::max(6, width() - w - 6));
    }
    const QRect box(tx, ty, w, h);
    g.setPen(Qt::NoPen);
    g.setBrush(k.tooltip_shadow);
    g.drawRoundedRect(box.translated(0, 2), 7, 7);
    g.setPen(QPen(k.tooltip_border, 1.0));
    g.setBrush(k.tooltip_bg);
    g.drawRoundedRect(box, 7, 7);
    int ly = ty + 7;
    for (int n = 0; n < lines.size(); ++n) {
      QFont f = font();
      f.setBold(n == 0 || n == 3);
      g.setFont(f);
      g.setPen(k.primary);
      g.drawText(QPoint(tx + 12, ly + fm.ascent() + 1), lines.at(n));
      ly += fm.height() + 2;
    }
    g.setFont(font());
  }
}

void RangeChart::mouseMoveEvent(QMouseEvent* event) {
  const int i = row_at(event->position().toPoint());
  if (i != hovered_) {
    hovered_ = i;
    update();
  }
}

void RangeChart::leaveEvent(QEvent*) {
  if (hovered_ != -1) {
    hovered_ = -1;
    update();
  }
}

ChartPair chart_series(const Plan& plan, const PlanResult& r) {
  const auto tr = [](const char* t) { return QCoreApplication::translate("MainWindow", t); };
  ChartPair out;
  ChartSeries trad{tr("Traditional"), 0, {}}, roth{tr("Roth"), 1, {}}, brokerage{tr("Brokerage"), 2, {}},
      cash{tr("Cash"), 3, {}};
  ChartSeries federal{tr("Federal"), 0, {}}, state{tr("State"), 1, {}}, irmaa{tr("IRMAA"), 2, {}};
  for (const auto& y : r.years) {
    out.years.push_back(y.year);
    Money t, ro;
    for (const auto& p : y.people) {
      t += p.traditional_end;
      ro += p.roth_end;
    }
    trad.cents.push_back(t.cents());
    roth.cents.push_back(ro.cents());
    brokerage.cents.push_back(y.brokerage_end.cents());
    cash.cents.push_back(y.cash_end.cents());
    federal.cents.push_back(y.federal.total_federal_tax().cents());
    state.cents.push_back(y.state ? y.state->tax.cents() : 0);
    irmaa.cents.push_back(y.irmaa_surcharge.cents());
  }
  const bool any_brokerage = plan.has_brokerage() ||
                             std::any_of(brokerage.cents.begin(), brokerage.cents.end(), [](qint64 c) { return c > 0; });
  const bool any_cash = plan.spending.has_value() ||
                        std::any_of(cash.cents.begin(), cash.cents.end(), [](qint64 c) { return c > 0; });
  out.balances = {trad, roth};
  if (any_brokerage) out.balances.push_back(brokerage);
  if (any_cash) out.balances.push_back(cash);
  out.taxes = {federal, state, irmaa};
  return out;
}

}  // namespace retiretier::app
