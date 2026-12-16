#include "chart.hpp"

#include <QEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

#include "format.hpp"

namespace retiretier::app {

namespace {

// The report's categorical slots (the dataviz reference palette, validated
// for adjacent pairs in both modes), light and dark.
constexpr const char* kLight[] = {"#257de0", "#f47230", "#00b894", "#f2a600"};
constexpr const char* kDark[] = {"#338ced", "#e76624", "#00a888", "#d28e05"};

struct Ink {
  QColor surface, primary, secondary, grid, axis, wash;
};

Ink ink(bool dark) {
  if (dark) return {QColor("#191919"), QColor("#efefef"), QColor("#9c9c9c"), QColor("#303030"), QColor("#474747"),
                    QColor(255, 255, 255, 18)};
  return {QColor("#ffffff"), QColor("#191919"), QColor("#666666"), QColor("#e7e7e7"), QColor("#c2c2c2"),
          QColor(11, 11, 11, 12)};
}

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

constexpr double kGap = 2.0;    // surface gap between stacked segments
constexpr double kRadius = 4.0;  // rounded data end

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
  const int s = std::clamp(slot, 0, 3);
  return QColor(dark() ? kDark[s] : kLight[s]);
}

StackedBarChart::Layout StackedBarChart::layout() const {
  Layout l;
  const QFontMetrics fm(font());
  QFont bold = font();
  bold.setBold(true);
  const QFontMetrics bm(bold);
  const int top = 8 + bm.height() + 6;  // title
  l.legend_y = top;
  const int legend_h = series_.empty() ? 0 : fm.height() + 10;
  int label_w = 0;
  const auto [max, ticks] = axis();
  for (int t = 0; t <= ticks; ++t) label_w = std::max(label_w, fm.horizontalAdvance(compact_dollars(max / ticks * t)));
  const int left = 8 + label_w + 8;
  const int bottom = fm.height() + 10;
  l.plot = QRect(left, top + legend_h, std::max(10, width() - left - 12), std::max(10, height() - top - legend_h - bottom));
  if (!years_.empty()) {
    l.band = static_cast<double>(l.plot.width()) / static_cast<double>(years_.size());
    l.bar = std::clamp(l.band * 0.7, 2.0, 36.0);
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
  const Ink k = ink(dark());
  g.fillRect(rect(), k.surface);
  const Layout l = layout();
  const QFontMetrics fm(font());

  QFont bold = font();
  bold.setBold(true);
  g.setFont(bold);
  g.setPen(k.primary);
  g.drawText(QPoint(8, 8 + QFontMetrics(bold).ascent()), title_);
  g.setFont(font());
  if (years_.empty()) return;

  // Legend, in stack order from the bottom.
  int x = l.plot.left();
  for (const auto& s : series_) {
    const int sw = fm.height() - 4;
    g.setPen(Qt::NoPen);
    g.setBrush(color(s.slot));
    g.drawRoundedRect(QRectF(x, l.legend_y + 2, sw, sw), 2, 2);
    g.setPen(k.secondary);
    g.drawText(QPoint(x + sw + 6, l.legend_y + fm.ascent()), s.name);
    x += sw + 6 + fm.horizontalAdvance(s.name) + 16;
  }

  // Grid and y axis.
  const auto [max, ticks] = axis();
  for (int t = 0; t <= ticks; ++t) {
    const double y = l.plot.bottom() + 1 - static_cast<double>(l.plot.height()) * t / ticks;
    g.setPen(QPen(t == 0 ? k.axis : k.grid, 1));
    g.drawLine(QPointF(l.plot.left(), y), QPointF(l.plot.right(), y));
    g.setPen(k.secondary);
    const QString label = compact_dollars(max / ticks * t);
    g.drawText(QPointF(l.plot.left() - 8 - fm.horizontalAdvance(label), y + fm.ascent() / 2.0 - 1), label);
  }

  // Hovered band.
  if (hovered_ >= 0) {
    g.fillRect(QRectF(l.plot.left() + l.band * hovered_, l.plot.top(), l.band, l.plot.height() + 1), k.wash);
  }

  // Bars: segments from the baseline up, a surface gap between them, the top end rounded.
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
  const int label_w = fm.horizontalAdvance(QStringLiteral("0000")) + 10;
  const int every = std::max(1, static_cast<int>(std::ceil(label_w / std::max(1.0, l.band))));
  for (int i = 0; i < years(); i += every) {
    const QString t = QString::number(years_.at(static_cast<std::size_t>(i)));
    const double cx = l.plot.left() + l.band * (i + 0.5);
    g.drawText(QPointF(cx - fm.horizontalAdvance(t) / 2.0, l.plot.bottom() + 6 + fm.ascent()), t);
  }

  // Tooltip for the hovered year.
  if (hovered_ >= 0) {
    const QStringList lines = hover_text(hovered_).split(QLatin1Char('\n'));
    int w = 0;
    for (const auto& line : lines) w = std::max(w, fm.horizontalAdvance(line));
    const int sw = fm.height() - 4;
    w += sw + 6 + 20;
    const int h = fm.height() * static_cast<int>(lines.size()) + 12;
    // Above the hovered bar when it fits, otherwise beside it.
    const QRect bar = bar_rect(hovered_);
    const int band_mid = static_cast<int>(l.plot.left() + l.band * (hovered_ + 0.5));
    int tx = std::clamp(band_mid - w / 2, 4, std::max(4, width() - w - 4));
    int ty = (bar.isEmpty() ? l.plot.bottom() : bar.top()) - 8 - h;
    if (ty < 4) {
      tx = band_mid + static_cast<int>(l.band / 2) + 6;
      if (tx + w > width() - 4) tx = band_mid - static_cast<int>(l.band / 2) - 6 - w;
      ty = std::clamp(bar.top(), 4, std::max(4, height() - h - 4));
    }
    const QRect box(tx, ty, w, h);
    g.setPen(QPen(k.axis, 1));
    g.setBrush(k.surface);
    g.drawRoundedRect(box, 6, 6);
    int ly = ty + 6;
    for (int n = 0; n < lines.size(); ++n) {
      const bool header = n == 0;
      QFont f = font();
      f.setBold(header || (series_.size() > 1 && n == lines.size() - 1));
      g.setFont(f);
      int lx = tx + 10;
      const int s = static_cast<int>(series_.size()) - n;  // the series this line names, top first
      if (!header && s >= 0 && s < static_cast<int>(series_.size())) {
        g.setPen(Qt::NoPen);
        g.setBrush(color(series_[static_cast<std::size_t>(s)].slot));
        g.drawRoundedRect(QRectF(lx, ly + 2, sw, sw), 2, 2);
      }
      if (!header) lx += sw + 6;
      g.setPen(header ? k.primary : k.primary);
      g.drawText(QPoint(lx, ly + fm.ascent()), lines.at(n));
      ly += fm.height();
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
  bold.setBold(true);
  const int top = 8 + QFontMetrics(bold).height() + 6;
  l.key_y = top;
  const int key_h = fm.height() + 10;
  int name_w = 0;
  for (const auto& r : rows_) name_w = std::max(name_w, fm.horizontalAdvance(r.name));
  // A few pixels of slack: eliding measures text a little differently.
  l.name_w = std::min(name_w + 4, std::max(80, width() / 3));
  const int left = 8 + l.name_w + 16;
  // Room on the right for the median label of a bar that reaches the top.
  const int right = fm.horizontalAdvance(QStringLiteral("$0,000,000")) / 2 + 12;
  const int bottom = fm.height() + 10;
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
  // The whole row, names included, is the hit target.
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
  const Ink k = ink(dark());
  const QColor mark(dark() ? kDark[0] : kLight[0]);
  g.fillRect(rect(), k.surface);
  const QFontMetrics fm(font());
  QFont bold = font();
  bold.setBold(true);
  g.setFont(bold);
  g.setPen(k.primary);
  g.drawText(QPoint(8, 8 + QFontMetrics(bold).ascent()), title_);
  g.setFont(font());
  if (rows_.empty()) return;
  const Layout l = layout();

  // The key: what the line, the bar and the mark mean.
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
  for (int t = 0; t <= ticks; ++t) {
    const double x = l.plot.left() + static_cast<double>(l.plot.width()) * t / ticks;
    g.setPen(QPen(t == 0 ? k.axis : k.grid, 1));
    g.drawLine(QPointF(x, l.plot.top()), QPointF(x, l.plot.bottom() + 1));
    g.setPen(k.secondary);
    const QString label = compact_dollars(max / ticks * t);
    g.drawText(QPointF(x - fm.horizontalAdvance(label) / 2.0, l.plot.bottom() + 6 + fm.ascent()), label);
  }

  for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
    const auto& r = rows_.at(static_cast<std::size_t>(i));
    const double top = l.plot.top() + static_cast<double>(l.row_h) * i;
    const double cy = top + l.row_h / 2.0;
    if (i == hovered_) g.fillRect(QRectF(0, top, width(), l.row_h), k.wash);
    g.setPen(k.primary);
    g.drawText(QRectF(8, top, l.name_w, l.row_h), Qt::AlignVCenter | Qt::AlignRight,
               fm.elidedText(r.name, Qt::ElideMiddle, l.name_w));
    // The whisker, then the bar over it, then the median through the bar.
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
    // The median's value, past the end of the whisker.
    g.setPen(k.secondary);
    const QString label = compact_dollars(r.p50);
    double lx = x_of(r.p90) + 8;
    if (lx + fm.horizontalAdvance(label) > width() - 4) lx = x_of(r.p10) - 8 - fm.horizontalAdvance(label);
    g.drawText(QPointF(lx, cy + fm.ascent() / 2.0 - 1), label);
  }

  // Tooltip for the hovered row: beside its marks (past the median label,
  // or before the whisker), so the other rows stay in view; below or above
  // the row only when neither side has room.
  if (hovered_ >= 0) {
    const QStringList lines = hover_text(hovered_).split(QLatin1Char('\n'));
    int w = 0;
    for (const auto& line : lines) w = std::max(w, fm.horizontalAdvance(line));
    w += 20;
    const int h = fm.height() * static_cast<int>(lines.size()) + 12;
    const auto& r = rows_.at(static_cast<std::size_t>(hovered_));
    const int cy = l.plot.top() + l.row_h * hovered_ + l.row_h / 2;
    const int after = static_cast<int>(x_of(r.p90)) + 8 + fm.horizontalAdvance(compact_dollars(r.p50)) + 12;
    const int before = static_cast<int>(x_of(r.p10)) - 12 - w;
    int tx = 0;
    int ty = std::clamp(cy - h / 2, 4, std::max(4, height() - h - 4));
    if (after + w <= width() - 4) {
      tx = after;
    } else if (before >= l.plot.left()) {
      tx = before;
    } else {
      const QRect box = box_rect(hovered_);
      ty = l.plot.top() + l.row_h * (hovered_ + 1) + 4;
      if (ty + h > height() - 4) ty = l.plot.top() + l.row_h * hovered_ - 4 - h;
      ty = std::clamp(ty, 4, std::max(4, height() - h - 4));
      tx = std::clamp(box.center().x() - w / 2, 4, std::max(4, width() - w - 4));
    }
    g.setPen(QPen(k.axis, 1));
    g.setBrush(k.surface);
    g.drawRoundedRect(QRect(tx, ty, w, h), 6, 6);
    int ly = ty + 6;
    for (int n = 0; n < lines.size(); ++n) {
      QFont f = font();
      f.setBold(n == 0 || n == 3);  // the name and the median
      g.setFont(f);
      g.setPen(k.primary);
      g.drawText(QPoint(tx + 10, ly + fm.ascent()), lines.at(n));
      ly += fm.height();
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

}  // namespace retiretier::app
