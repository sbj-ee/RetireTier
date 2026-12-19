#include "annotated_charts.hpp"

#include <QEvent>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QToolTip>
#include <algorithm>
#include <cmath>
#include <map>

#include "chart.hpp"
#include "format.hpp"
#include "retiretier/filing.hpp"
#include "retiretier/projection.hpp"
#include "retiretier/real_dollars.hpp"

namespace retiretier::app {

namespace {

constexpr const char* kSeriesLight[] = {"#257de0", "#f47230", "#00b894", "#f2a600",
                                        "#8e44ad", "#e84393", "#0097a7", "#6c5ce7"};
constexpr const char* kSeriesDark[] = {"#338ced", "#e76624", "#00a888", "#d28e05",
                                       "#a86fd1", "#ff6ea9", "#26c6da", "#8c7ae6"};

struct ChartInk {
  QColor surface, primary, secondary, grid, axis, wash, pill_bg;
};

ChartInk chart_ink(bool dark) {
  if (dark) {
    return {QColor("#191919"), QColor("#efefef"), QColor("#9c9c9c"), QColor("#303030"),
            QColor("#474747"), QColor(255, 255, 255, 18), QColor("#252525")};
  }
  return {QColor("#ffffff"), QColor("#191919"), QColor("#666666"), QColor("#e7e7e7"),
          QColor("#c2c2c2"), QColor(11, 11, 11, 12), QColor("#f7f8fa")};
}

QColor tier_band_color(int tier, bool dark) {
  // Subtle translucent tint for IRMAA tiers 1..5.
  if (dark) {
    switch (tier) {
      case 1: return QColor(242, 166, 0, 24);
      case 2: return QColor(244, 114, 48, 30);
      case 3: return QColor(232, 82, 58, 36);
      case 4: return QColor(214, 48, 49, 42);
      default: return QColor(186, 34, 62, 48);
    }
  }
  switch (tier) {
    case 1: return QColor(242, 166, 0, 22);
    case 2: return QColor(244, 114, 48, 28);
    case 3: return QColor(232, 82, 58, 34);
    case 4: return QColor(214, 48, 49, 40);
    default: return QColor(186, 34, 62, 46);
  }
}

QColor tier_line_color(int tier, bool dark) {
  if (dark) {
    switch (tier) {
      case 1: return QColor("#d28e05");
      case 2: return QColor("#e76624");
      case 3: return QColor("#ef5350");
      case 4: return QColor("#e53935");
      default: return QColor("#c62828");
    }
  }
  switch (tier) {
    case 1: return QColor("#c98200");
    case 2: return QColor("#d95b1c");
    case 3: return QColor("#d63a2f");
    case 4: return QColor("#c0292b");
    default: return QColor("#9e1c24");
  }
}

QString filing_short_label(const Filing& filing) {
  switch (filing.status) {
    case FilingStatus::MarriedJoint: return QStringLiteral("MFJ");
    case FilingStatus::Single: return QStringLiteral("Single");
    case FilingStatus::HeadOfHousehold: return QStringLiteral("HoH");
    case FilingStatus::QualifyingSurvivingSpouse: return QStringLiteral("QSS");
    case FilingStatus::MarriedSeparate:
      return filing.lived_with_spouse ? QStringLiteral("MFS (together)") : QStringLiteral("MFS (apart)");
  }
  return QStringLiteral("Single");
}

bool exceeds_cliff(qint64 magi_cents, const IrmaaBandThreshold& c) {
  return c.inclusive ? (magi_cents > c.ceiling_cents) : (magi_cents >= c.ceiling_cents);
}

bool save_widget_png(QWidget* w, const QString& path, double scale) {
  if (!w || path.isEmpty()) return false;
  const QSize sz = w->size().isValid() && !w->size().isEmpty() ? w->size() : w->sizeHint();
  const double s = std::clamp(scale, 1.0, 4.0);
  QPixmap pm(static_cast<int>(std::lround(static_cast<double>(sz.width()) * s)),
             static_cast<int>(std::lround(static_cast<double>(sz.height()) * s)));
  pm.setDevicePixelRatio(s);
  pm.fill(Qt::transparent);
  w->render(&pm);
  return pm.save(path, "PNG");
}

int x_label_step(int count, int plot_width, int label_width) {
  if (count <= 1) return 1;
  const int max_labels = std::max(2, plot_width / std::max(1, label_width + 12));
  return std::max(1, (count + max_labels - 1) / max_labels);
}

}  // namespace

QString describe_irmaa_headroom(qint64 magi_cents, const std::vector<IrmaaBandThreshold>& cliffs) {
  if (cliffs.empty()) return {};
  int crossed = -1;
  for (int i = 0; i < static_cast<int>(cliffs.size()); ++i) {
    if (exceeds_cliff(magi_cents, cliffs[static_cast<std::size_t>(i)])) {
      crossed = i;
    } else {
      break;
    }
  }
  if (crossed < 0) {
    const auto& next = cliffs[0];
    const qint64 room = std::max<qint64>(0, next.ceiling_cents - magi_cents);
    return QStringLiteral("%1 below Tier %2 (%3)")
        .arg(dollars(Money::from_cents(room)), QString::number(next.tier),
             dollars(Money::from_cents(next.ceiling_cents)));
  }
  const auto& cur = cliffs[static_cast<std::size_t>(crossed)];
  const qint64 over = std::max<qint64>(0, magi_cents - cur.ceiling_cents);
  QString out = QStringLiteral("%1 over Tier %2 (%3)")
                    .arg(dollars(Money::from_cents(over)), QString::number(cur.tier),
                         dollars(Money::from_cents(cur.ceiling_cents)));
  if (crossed + 1 < static_cast<int>(cliffs.size())) {
    const auto& next = cliffs[static_cast<std::size_t>(crossed + 1)];
    const qint64 room = std::max<qint64>(0, next.ceiling_cents - magi_cents);
    out += QStringLiteral("; %1 below Tier %2 (%3)")
               .arg(dollars(Money::from_cents(room)), QString::number(next.tier),
                    dollars(Money::from_cents(next.ceiling_cents)));
  } else {
    out += QStringLiteral(" (top IRMAA tier)");
  }
  return out;
}

std::vector<MagiIrmaaYear> build_magi_irmaa_data(const Plan& plan, const PlanResult& nominal,
                                                 const PlanResult& display, const QString& rules_dir,
                                                 const std::optional<Decimal>& real_inflation) {
  std::vector<MagiIrmaaYear> out;
  if (display.years.empty() || nominal.years.size() != display.years.size()) return out;

  std::optional<Deflator> deflator;
  if (real_inflation) {
    deflator.emplace(*real_inflation, plan.start_year, plan.end_year);
  }

  std::map<int, Money> nominal_magi_by_year;
  for (const auto& [yr, rec] : plan.magi_history) {
    nominal_magi_by_year[yr] = rec.magi;
  }
  for (const auto& ny : nominal.years) {
    nominal_magi_by_year[ny.year] = ny.federal.irmaa_magi;
  }

  std::optional<RulesCache> cache;
  if (!rules_dir.isEmpty()) {
    cache.emplace(rules_dir.toStdString());
  }

  int prev_active_tier = 0;
  out.reserve(display.years.size());
  for (std::size_t i = 0; i < display.years.size(); ++i) {
    const PlanYear& dy = display.years[i];
    const PlanYear& ny = nominal.years[i];
    MagiIrmaaYear row;
    row.year = dy.year;
    row.filing_label = filing_short_label(dy.filing);
    row.magi_cents = dy.federal.irmaa_magi.cents();
    row.irmaa_unknown = dy.irmaa_unknown;
    row.ssa44_override = dy.ssa44_override;
    row.surcharge_cents = dy.irmaa_surcharge.cents();

    int max_tier = 0;
    int lookback_year = 0;
    for (const auto& py : ny.people) {
      if (py.irmaa.on_medicare()) row.on_medicare = true;
      if (py.irmaa.computed()) {
        if (py.irmaa.year().tier >= max_tier) {
          max_tier = py.irmaa.year().tier;
          lookback_year = py.irmaa.year().lookback_tax_year;
        }
      }
    }
    row.active_tier = max_tier;
    row.lookback_tax_year = row.ssa44_override ? dy.year : lookback_year;
    if (row.ssa44_override) {
      row.has_lookback_magi = true;
      row.lookback_magi_cents = row.magi_cents;
    } else if (lookback_year != 0) {
      const auto it = nominal_magi_by_year.find(lookback_year);
      if (it != nominal_magi_by_year.end()) {
        row.has_lookback_magi = true;
        const Money m = deflator ? deflator->flow(it->second, dy.year) : it->second;
        row.lookback_magi_cents = m.cents();
      }
    }
    if (row.on_medicare && row.active_tier > 0 && row.active_tier > prev_active_tier) {
      row.cliff_crossing = true;
    }
    prev_active_tier = row.on_medicare ? row.active_tier : 0;

    if (cache) {
      try {
        const RuleSet& fed_set = cache->get("us-federal", dy.year, plan.rules_growth);
        Rules fed = Rules::untraced(fed_set);
        const std::string col = threshold_column(dy.filing);
        const auto& table = fed.table("irmaa.partb.tiers." + col);
        for (const auto& entry : table) {
          const auto& max_val = entry.at("magi_max");
          if (max_val.is_null()) continue;
          const int t = entry.at("tier").get<int>();
          Money limit = Money::parse(max_val.get<std::string>());
          if (deflator) limit = deflator->flow(limit, dy.year);
          row.cliffs.push_back(IrmaaBandThreshold{t + 1, limit.cents(), entry.at("max_inclusive").get<bool>()});
        }
      } catch (...) {
        // If rules cannot be resolved for any reason, leave cliffs empty.
      }
    }

    out.push_back(std::move(row));
  }
  return out;
}

// ---- MagiIrmaaChart ------------------------------------------------------------

MagiIrmaaChart::MagiIrmaaChart(QWidget* parent) : QWidget(parent) {
  setMouseTracking(true);
  setAttribute(Qt::WA_Hover);
}

void MagiIrmaaChart::set_data(const QString& title, std::vector<MagiIrmaaYear> rows) {
  title_ = title;
  rows_ = std::move(rows);
  if (hovered_ >= years()) hovered_ = -1;
  setAccessibleName(title_);
  update();
}

void MagiIrmaaChart::clear() { set_data({}, {}); }

bool MagiIrmaaChart::export_png(const QString& path, double scale) {
  return save_widget_png(this, path, scale);
}

bool MagiIrmaaChart::dark() const { return palette().color(QPalette::Window).lightness() < 128; }

std::pair<qint64, int> MagiIrmaaChart::axis() const {
  qint64 max_magi = 0;
  qint64 min_tier1 = 0;
  qint64 max_needed_cliff = 0;
  for (const auto& r : rows_) {
    max_magi = std::max(max_magi, r.magi_cents);
    if (r.has_lookback_magi) max_magi = std::max(max_magi, r.lookback_magi_cents);
    if (!r.cliffs.empty()) {
      min_tier1 = std::max(min_tier1, r.cliffs[0].ceiling_cents);
    }
  }
  // Show at least up to Tier 2 (or one tier above the plan's max MAGI) so the
  // next cliff above the user's trajectory is clearly visible without
  // squashing modest MAGI plans against Tier 5.
  for (const auto& r : rows_) {
    for (std::size_t k = 0; k < r.cliffs.size(); ++k) {
      const qint64 c = r.cliffs[k].ceiling_cents;
      if (k <= 1) {
        max_needed_cliff = std::max(max_needed_cliff, c);
      } else if (c <= max_magi * 12 / 10) {
        max_needed_cliff = std::max(max_needed_cliff, c);
      } else if (k > 0 && r.cliffs[k - 1].ceiling_cents <= max_magi) {
        max_needed_cliff = std::max(max_needed_cliff, c);
      }
    }
  }
  const qint64 top = std::max({max_magi * 11 / 10, min_tier1 * 11 / 10, max_needed_cliff * 105 / 100, qint64{10000000}});
  return nice_axis(top);
}

double MagiIrmaaChart::x_of(int year_index, const QRect& plot) const {
  const int n = years();
  if (n <= 1) return static_cast<double>(plot.center().x());
  const double pad = std::min(22.0, static_cast<double>(plot.width()) / (2.0 * static_cast<double>(n)));
  const double span = std::max(1.0, static_cast<double>(plot.width()) - 2.0 * pad);
  return static_cast<double>(plot.left()) + pad +
         span * static_cast<double>(year_index) / static_cast<double>(n - 1);
}

double MagiIrmaaChart::y_of(qint64 cents, const QRect& plot, qint64 top_cents) const {
  if (top_cents <= 0) return static_cast<double>(plot.bottom());
  const double frac = std::clamp(static_cast<double>(std::max<qint64>(0, cents)) / static_cast<double>(top_cents), 0.0, 1.0);
  return static_cast<double>(plot.bottom()) - frac * static_cast<double>(plot.height());
}

MagiIrmaaChart::Layout MagiIrmaaChart::layout() const {
  const QFontMetrics fm(font());
  QFont title_font = font();
  title_font.setBold(true);
  const QFontMetrics tfm(title_font);

  QFont pill_font = font();
  pill_font.setPointSizeF(std::max(8.0, pill_font.pointSizeF() - 1.5));
  const QFontMetrics pfm(pill_font);

  const auto [top_cents, ticks] = axis();
  int y_label_w = fm.horizontalAdvance(QStringLiteral("$0"));
  for (int t = 1; t <= ticks; ++t) {
    y_label_w = std::max(y_label_w, fm.horizontalAdvance(compact_dollars(top_cents * t / ticks)));
  }

  const int pad_x = 16;
  const int pad_top = 12;
  const int title_h = title_.isEmpty() ? 0 : tfm.height() + 6;
  const int legend_y = pad_top + title_h;
  const int legend_h = fm.height() + 8;
  const int callout_top = legend_y + legend_h + 2;

  const int left = pad_x + y_label_w + 10;
  const int right_margin = fm.horizontalAdvance(QStringLiteral("Tier 5")) + 20;
  const int right = std::max(left + 80, width() - right_margin);
  const int bottom_margin = fm.height() + 14;

  // Build non-overlapping callout pills for cliff crossings and SSA-44 years.
  Layout out;
  out.legend_y = legend_y;
  out.callout_top = callout_top;
  const QRect prelim_plot(left, callout_top, std::max(40, right - left), 100);

  std::vector<double> lane_right;
  const int pill_h = pfm.height() + 4;
  constexpr int kMaxLanes = 3;
  for (int i = 0; i < years(); ++i) {
    const auto& r = rows_[static_cast<std::size_t>(i)];
    QString text;
    bool is_ssa44 = false;
    if (r.ssa44_override && r.active_tier > 0) {
      text = QStringLiteral("SSA-44 · T%1").arg(r.active_tier);
      is_ssa44 = true;
    } else if (r.ssa44_override) {
      text = QStringLiteral("SSA-44");
      is_ssa44 = true;
    } else if (r.cliff_crossing) {
      text = QStringLiteral("Tier %1").arg(r.active_tier);
    } else {
      continue;
    }

    const double w = static_cast<double>(pfm.horizontalAdvance(text) + 12);
    const double ax = x_of(i, prelim_plot);
    const double px = std::clamp(ax - w / 2.0, static_cast<double>(left), std::max(static_cast<double>(left), static_cast<double>(right) - w));
    int lane = -1;
    for (int l = 0; l < static_cast<int>(lane_right.size()); ++l) {
      if (lane_right[static_cast<std::size_t>(l)] + 6.0 <= px) {
        lane = l;
        break;
      }
    }
    if (lane < 0) {
      if (static_cast<int>(lane_right.size()) >= kMaxLanes) continue;
      lane = static_cast<int>(lane_right.size());
      lane_right.push_back(0.0);
    }
    lane_right[static_cast<std::size_t>(lane)] = px + w;
    const double py = static_cast<double>(callout_top + lane * (pill_h + 4));
    out.callouts.push_back(Callout{i, text, is_ssa44, QRectF(px, py, w, static_cast<double>(pill_h))});
  }

  const int callout_h = lane_right.empty() ? 0 : static_cast<int>(lane_right.size()) * (pill_h + 4) + 6;
  const int plot_top = callout_top + callout_h + 4;
  const int plot_h = std::max(40, height() - plot_top - bottom_margin);
  out.plot = QRect(left, plot_top, std::max(40, right - left), plot_h);
  return out;
}

std::vector<QRectF> MagiIrmaaChart::callout_rects() const {
  const Layout l = layout();
  std::vector<QRectF> rects;
  rects.reserve(l.callouts.size());
  for (const auto& c : l.callouts) rects.push_back(c.rect);
  return rects;
}

int MagiIrmaaChart::year_at(const QPoint& p) const {
  if (rows_.empty()) return -1;
  const Layout l = layout();
  if (!l.plot.adjusted(-12, -8, 12, 8).contains(p)) return -1;
  int best = 0;
  double best_dist = std::abs(static_cast<double>(p.x()) - x_of(0, l.plot));
  for (int i = 1; i < years(); ++i) {
    const double d = std::abs(static_cast<double>(p.x()) - x_of(i, l.plot));
    if (d < best_dist) {
      best_dist = d;
      best = i;
    }
  }
  return best;
}

QPointF MagiIrmaaChart::point_of(int year_index) const {
  if (year_index < 0 || year_index >= years()) return {};
  const Layout l = layout();
  const auto [top_cents, _] = axis();
  return {x_of(year_index, l.plot), y_of(rows_[static_cast<std::size_t>(year_index)].magi_cents, l.plot, top_cents)};
}

QString MagiIrmaaChart::hover_text(int year_index) const {
  if (year_index < 0 || year_index >= years()) return {};
  const auto& r = rows_[static_cast<std::size_t>(year_index)];
  QStringList lines;
  lines << QStringLiteral("%1 (%2)").arg(r.year).arg(r.filing_label);
  lines << QStringLiteral("Annual MAGI: %1").arg(dollars(Money::from_cents(r.magi_cents)));
  if (r.on_medicare) {
    if (r.irmaa_unknown) {
      lines << QStringLiteral("IRMAA: unknown (missing lookback MAGI)");
    } else if (r.ssa44_override) {
      lines << QStringLiteral("Form SSA-44 override (%1 MAGI): %2 -> Tier %3")
                   .arg(r.year)
                   .arg(dollars(Money::from_cents(r.lookback_magi_cents)))
                   .arg(r.active_tier);
    } else if (r.has_lookback_magi) {
      lines << QStringLiteral("Lookback (%1 MAGI): %2 -> Tier %3")
                   .arg(r.lookback_tax_year)
                   .arg(dollars(Money::from_cents(r.lookback_magi_cents)))
                   .arg(r.active_tier);
    } else {
      lines << QStringLiteral("Active IRMAA: Tier %1").arg(r.active_tier);
    }
    const qint64 ref_magi = r.has_lookback_magi ? r.lookback_magi_cents : r.magi_cents;
    const QString headroom = describe_irmaa_headroom(ref_magi, r.cliffs);
    if (!headroom.isEmpty()) lines << QStringLiteral("Bracket headroom: %1").arg(headroom);
    lines << QStringLiteral("Annual IRMAA surcharge: %1").arg(dollars(Money::from_cents(r.surcharge_cents)));
  } else {
    lines << QStringLiteral("Medicare: not enrolled (MAGI sets %1 lookback)").arg(r.year + 2);
    const QString headroom = describe_irmaa_headroom(r.magi_cents, r.cliffs);
    if (!headroom.isEmpty()) lines << QStringLiteral("Current-year brackets: %1").arg(headroom);
  }
  return lines.join(QLatin1Char('\n'));
}

void MagiIrmaaChart::paintEvent(QPaintEvent*) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  p.setRenderHint(QPainter::TextAntialiasing);

  const bool is_dark = dark();
  const ChartInk k = chart_ink(is_dark);
  p.fillRect(rect(), k.surface);

  if (rows_.empty()) {
    p.setPen(k.secondary);
    p.drawText(rect(), Qt::AlignCenter, tr("No MAGI or IRMAA data to display"));
    return;
  }

  const Layout l = layout();
  const auto [top_cents, ticks] = axis();
  const QFontMetrics fm(font());

  // Title.
  if (!title_.isEmpty()) {
    QFont tf = font();
    tf.setBold(true);
    p.setFont(tf);
    p.setPen(k.primary);
    p.drawText(16, 12 + QFontMetrics(tf).ascent(), title_);
    p.setFont(font());
  }

  // Legend.
  {
    int lx = 16;
    const int ly = l.legend_y + fm.ascent();
    const int mid_y = l.legend_y + fm.height() / 2;
    const QColor line_col = QColor(is_dark ? kSeriesDark[0] : kSeriesLight[0]);
    const QColor cliff_col = tier_line_color(2, is_dark);
    const QColor ssa_col = QColor(is_dark ? "#00a888" : "#00b894");

    p.setPen(QPen(line_col, 2.5));
    p.drawLine(lx, mid_y, lx + 16, mid_y);
    lx += 21;
    p.setPen(k.secondary);
    const QString s_magi = tr("Annual MAGI");
    p.drawText(lx, ly, s_magi);
    lx += fm.horizontalAdvance(s_magi) + 16;

    p.setBrush(cliff_col);
    p.setPen(Qt::NoPen);
    p.drawEllipse(QPointF(lx + 4.5, static_cast<double>(mid_y)), 4.5, 4.5);
    lx += 14;
    p.setPen(k.secondary);
    const QString s_surcharge = tr("IRMAA surcharge");
    p.drawText(lx, ly, s_surcharge);
    lx += fm.horizontalAdvance(s_surcharge) + 16;

    QPainterPath diamond;
    const double dx = static_cast<double>(lx) + 5.0;
    const double dy = static_cast<double>(mid_y);
    diamond.moveTo(dx, dy - 5.0);
    diamond.lineTo(dx + 5.0, dy);
    diamond.lineTo(dx, dy + 5.0);
    diamond.lineTo(dx - 5.0, dy);
    diamond.closeSubpath();
    p.setBrush(ssa_col);
    p.drawPath(diamond);
    lx += 15;
    p.setPen(k.secondary);
    const QString s_ssa = tr("Form SSA-44 override");
    p.drawText(lx, ly, s_ssa);
  }

  // Stepped IRMAA threshold bands & lines (drawn behind grid & data).
  const int n = years();
  std::size_t max_cliffs = 0;
  for (const auto& r : rows_) max_cliffs = std::max(max_cliffs, r.cliffs.size());

  const auto band_left = [&](int i) -> double {
    if (n <= 1) return static_cast<double>(l.plot.left());
    if (i == 0) return static_cast<double>(l.plot.left());
    return 0.5 * (x_of(i - 1, l.plot) + x_of(i, l.plot));
  };
  const auto band_right = [&](int i) -> double {
    if (n <= 1) return static_cast<double>(l.plot.right());
    if (i == n - 1) return static_cast<double>(l.plot.right());
    return 0.5 * (x_of(i, l.plot) + x_of(i + 1, l.plot));
  };

  for (std::size_t ci = 0; ci < max_cliffs; ++ci) {
    const int tier = static_cast<int>(ci) + 1;
    // Fill band from cliff[ci] up to cliff[ci+1] (or plot top).
    for (int i = 0; i < n; ++i) {
      const auto& cliffs = rows_[static_cast<std::size_t>(i)].cliffs;
      if (ci >= cliffs.size()) continue;
      const qint64 low_c = cliffs[ci].ceiling_cents;
      if (low_c >= top_cents) continue;
      const qint64 high_c = (ci + 1 < cliffs.size()) ? std::min(top_cents, cliffs[ci + 1].ceiling_cents) : top_cents;
      const double y_bot = y_of(low_c, l.plot, top_cents);
      const double y_top = y_of(high_c, l.plot, top_cents);
      if (y_bot <= y_top) continue;
      const double xl = band_left(i);
      const double xr = band_right(i);
      p.fillRect(QRectF(xl, y_top, xr - xl, y_bot - y_top), tier_band_color(tier, is_dark));
    }

    // Stepped dashed threshold line for cliff[ci].
    QPainterPath step_line;
    bool started = false;
    double last_y = 0.0;
    bool has_visible_right = false;
    double right_y = 0.0;
    for (int i = 0; i < n; ++i) {
      const auto& cliffs = rows_[static_cast<std::size_t>(i)].cliffs;
      if (ci >= cliffs.size()) {
        started = false;
        continue;
      }
      const qint64 c = cliffs[ci].ceiling_cents;
      if (c > top_cents) {
        started = false;
        continue;
      }
      const double y = y_of(c, l.plot, top_cents);
      const double xl = band_left(i);
      const double xr = band_right(i);
      if (!started) {
        step_line.moveTo(xl, y);
        started = true;
      } else if (std::abs(y - last_y) > 0.25) {
        step_line.lineTo(xl, last_y);
        step_line.lineTo(xl, y);
      }
      step_line.lineTo(xr, y);
      last_y = y;
      if (i == n - 1) {
        has_visible_right = true;
        right_y = y;
      }
    }
    if (!step_line.isEmpty()) {
      QPen pen(tier_line_color(tier, is_dark), 1.2, Qt::DashLine);
      p.setPen(pen);
      p.setBrush(Qt::NoBrush);
      p.drawPath(step_line);
    }
    if (has_visible_right) {
      QFont tf = font();
      tf.setPointSizeF(std::max(8.0, tf.pointSizeF() - 1.5));
      p.setFont(tf);
      p.setPen(tier_line_color(tier, is_dark));
      const QFontMetrics tfm(tf);
      const double label_y = std::clamp(right_y + static_cast<double>(tfm.ascent()) / 2.0 - 1.0,
                                        static_cast<double>(l.plot.top() + tfm.ascent()),
                                        static_cast<double>(l.plot.bottom()));
      p.drawText(QPointF(static_cast<double>(l.plot.right()) + 6.0, label_y), QStringLiteral("Tier %1").arg(tier));
      p.setFont(font());
    }
  }

  // Horizontal grid lines and Y-axis labels.
  for (int t = 0; t <= ticks; ++t) {
    const qint64 val = top_cents * t / ticks;
    const double y = y_of(val, l.plot, top_cents);
    p.setPen(QPen(t == 0 ? k.axis : k.grid, 1.0));
    p.drawLine(QPointF(static_cast<double>(l.plot.left()), y), QPointF(static_cast<double>(l.plot.right()), y));
    p.setPen(k.secondary);
    const QString lbl = compact_dollars(val);
    p.drawText(QRectF(0.0, y - static_cast<double>(fm.height()) / 2.0,
                      static_cast<double>(l.plot.left() - 8), static_cast<double>(fm.height())),
               Qt::AlignRight | Qt::AlignVCenter, lbl);
  }

  // Hover vertical guide line.
  if (hovered_ >= 0 && hovered_ < n) {
    const double hx = x_of(hovered_, l.plot);
    p.setPen(QPen(k.axis, 1.0, Qt::DotLine));
    p.drawLine(QPointF(hx, static_cast<double>(l.plot.top())), QPointF(hx, static_cast<double>(l.plot.bottom())));
  }

  // Annual MAGI polyline + soft fill.
  const QColor line_col = QColor(is_dark ? kSeriesDark[0] : kSeriesLight[0]);
  QPainterPath line_path;
  QPainterPath area_path;
  for (int i = 0; i < n; ++i) {
    const double px = x_of(i, l.plot);
    const double py = y_of(rows_[static_cast<std::size_t>(i)].magi_cents, l.plot, top_cents);
    if (i == 0) {
      line_path.moveTo(px, py);
      area_path.moveTo(px, static_cast<double>(l.plot.bottom()));
      area_path.lineTo(px, py);
    } else {
      line_path.lineTo(px, py);
      area_path.lineTo(px, py);
    }
  }
  if (n > 1) {
    area_path.lineTo(x_of(n - 1, l.plot), static_cast<double>(l.plot.bottom()));
    area_path.closeSubpath();
    QColor fill = line_col;
    fill.setAlpha(is_dark ? 28 : 22);
    p.fillPath(area_path, fill);
    p.setPen(QPen(line_col, 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(line_path);
  }

  // Data point markers.
  const QColor ssa_col = QColor(is_dark ? "#00a888" : "#00b894");
  for (int i = 0; i < n; ++i) {
    const auto& r = rows_[static_cast<std::size_t>(i)];
    const double px = x_of(i, l.plot);
    const double py = y_of(r.magi_cents, l.plot, top_cents);
    const bool is_hov = (i == hovered_);

    if (r.ssa44_override) {
      const double rad = is_hov ? 7.0 : 5.5;
      QPainterPath dm;
      dm.moveTo(px, py - rad);
      dm.lineTo(px + rad, py);
      dm.lineTo(px, py + rad);
      dm.lineTo(px - rad, py);
      dm.closeSubpath();
      p.setBrush(ssa_col);
      p.setPen(QPen(k.surface, 1.5));
      p.drawPath(dm);
    } else if (r.on_medicare && r.irmaa_unknown) {
      const double rad = is_hov ? 6.0 : 4.5;
      p.setBrush(k.surface);
      p.setPen(QPen(k.secondary, 1.6, Qt::DashLine));
      p.drawEllipse(QPointF(px, py), rad, rad);
    } else if (r.on_medicare && r.active_tier > 0) {
      const double rad = is_hov ? 6.5 : 4.8;
      p.setBrush(tier_line_color(r.active_tier, is_dark));
      p.setPen(QPen(k.surface, 1.5));
      p.drawEllipse(QPointF(px, py), rad, rad);
    } else {
      const double rad = is_hov ? 5.5 : 3.2;
      p.setBrush(line_col);
      p.setPen(QPen(k.surface, 1.2));
      p.drawEllipse(QPointF(px, py), rad, rad);
    }
  }

  // Callout pills (cliff crossings & SSA-44) with stems.
  {
    QFont pf = font();
    pf.setPointSizeF(std::max(8.0, pf.pointSizeF() - 1.5));
    pf.setBold(true);
    p.setFont(pf);
    for (const auto& c : l.callouts) {
      const double ax = x_of(c.year_index, l.plot);
      const double py = y_of(rows_[static_cast<std::size_t>(c.year_index)].magi_cents, l.plot, top_cents);
      const QColor col = c.ssa44 ? ssa_col : tier_line_color(rows_[static_cast<std::size_t>(c.year_index)].active_tier, is_dark);

      QColor stem = col;
      stem.setAlpha(130);
      p.setPen(QPen(stem, 1.0, Qt::DashLine));
      p.drawLine(QPointF(ax, c.rect.bottom()), QPointF(ax, py - 5.0));

      p.setBrush(k.pill_bg);
      p.setPen(QPen(col, 1.2));
      p.drawRoundedRect(c.rect, 4.0, 4.0);
      p.setPen(col);
      p.drawText(c.rect, Qt::AlignCenter, c.text);
    }
    p.setFont(font());
  }

  // X-axis year labels.
  const int step = x_label_step(n, l.plot.width(), fm.horizontalAdvance(QStringLiteral("2099")));
  p.setPen(k.secondary);
  for (int i = 0; i < n; ++i) {
    if (i % step != 0 && i != n - 1) continue;
    const double px = x_of(i, l.plot);
    const QString yr = QString::number(rows_[static_cast<std::size_t>(i)].year);
    const int w = fm.horizontalAdvance(yr);
    p.drawText(QPointF(px - static_cast<double>(w) / 2.0, static_cast<double>(l.plot.bottom() + fm.ascent() + 5)), yr);
  }
}

void MagiIrmaaChart::mouseMoveEvent(QMouseEvent* event) {
  const int idx = year_at(event->pos());
  if (idx != hovered_) {
    hovered_ = idx;
    update();
  }
  if (idx >= 0) {
    QToolTip::showText(event->globalPosition().toPoint(), hover_text(idx), this);
  } else {
    QToolTip::hideText();
  }
}

void MagiIrmaaChart::leaveEvent(QEvent*) {
  if (hovered_ != -1) {
    hovered_ = -1;
    update();
  }
}

// ---- ScenarioCompareChart helpers ----------------------------------------------

QString comparison_metric_label(ComparisonMetric metric) {
  switch (metric) {
    case ComparisonMetric::EndingWealth: return QStringLiteral("Portfolio / Ending Wealth");
    case ComparisonMetric::CumulativeTax: return QStringLiteral("Cumulative Taxes");
    case ComparisonMetric::AnnualMagi: return QStringLiteral("Annual MAGI");
    case ComparisonMetric::SpendingCashFlow: return QStringLiteral("Funded Spending / Cash Flow");
  }
  return QStringLiteral("Portfolio / Ending Wealth");
}

std::vector<ChartAnnotation> extract_plan_milestones(const Plan& plan, const PlanResult& result) {
  std::vector<ChartAnnotation> out;
  if (result.years.empty()) return out;

  const auto in_horizon = [&](int yr) { return yr >= plan.start_year && yr <= plan.end_year; };

  // 1. Per-person retirement & death dates.
  for (const auto& person : plan.people) {
    const QString name = QString::fromStdString(person.name);
    if (person.retirement_date && in_horizon(person.retirement_date->year)) {
      out.push_back(ChartAnnotation{
          person.retirement_date->year,
          MilestoneKind::Retirement,
          QStringLiteral("%1 retires").arg(name),
          QStringLiteral("%1 retires (%2)").arg(name, QString::fromStdString(person.retirement_date->to_string())),
      });
    }
    if (person.death_date && in_horizon(person.death_date->year)) {
      out.push_back(ChartAnnotation{
          person.death_date->year,
          MilestoneKind::SurvivorDeath,
          QStringLiteral("%1 death").arg(name),
          QStringLiteral("%1 death (%2); survivor filing begins next year")
              .arg(name, QString::fromStdString(person.death_date->to_string())),
      });
    }
  }

  // 2. Per-person Medicare start, Social Security start, RMD start.
  const std::size_t n_people = plan.people.size();
  std::vector<bool> seen_medicare(n_people, false);
  std::vector<bool> seen_medicare_deferred(n_people, false);
  std::vector<bool> seen_ss(n_people, false);
  std::vector<bool> seen_rmd(n_people, false);

  for (std::size_t k = 0; k < n_people; ++k) {
    const auto& person = plan.people[k];
    if (person.defer_medicare_until_retirement || person.medicare_start_year.has_value()) {
      seen_medicare_deferred[k] = true;
    }
  }

  int prev_irmaa_tier = 0;
  for (std::size_t yi = 0; yi < result.years.size(); ++yi) {
    const PlanYear& y = result.years[yi];
    const bool first_year = (yi == 0);

    for (std::size_t k = 0; k < n_people && k < y.people.size(); ++k) {
      const auto& py = y.people[k];
      const auto& person = plan.people[k];
      const QString name = QString::fromStdString(py.name);

      // Medicare start (only annotate if it starts during the plan horizon, not already full-year at start).
      if (!seen_medicare[k] && py.irmaa.on_medicare()) {
        seen_medicare[k] = true;
        const bool started_in_plan = !first_year || py.irmaa.months_on_medicare < 12 || seen_medicare_deferred[k];
        if (started_in_plan) {
          const QString detail = seen_medicare_deferred[k]
                                     ? QStringLiteral("%1 Medicare starts after deferral (%2 mo)")
                                           .arg(name)
                                           .arg(py.irmaa.months_on_medicare)
                                     : QStringLiteral("%1 Medicare starts (%2 mo)")
                                           .arg(name)
                                           .arg(py.irmaa.months_on_medicare);
          out.push_back(ChartAnnotation{
              y.year,
              MilestoneKind::MedicareStart,
              QStringLiteral("%1 Medicare").arg(name),
              detail,
          });
        }
      }

      // Social Security claim start.
      if (!seen_ss[k] && py.social_security > Money{}) {
        seen_ss[k] = true;
        bool started_in_plan = !first_year;
        if (first_year) {
          if (person.social_security_start_year && *person.social_security_start_year >= plan.start_year) {
            started_in_plan = true;
          } else if (person.social_security_claim_age &&
                     person.birth.year + person.social_security_claim_age->years >= plan.start_year) {
            started_in_plan = true;
          }
        }
        if (started_in_plan) {
          out.push_back(ChartAnnotation{
              y.year,
              MilestoneKind::SocialSecurity,
              QStringLiteral("%1 SS").arg(name),
              QStringLiteral("%1 starts Social Security (%2/yr)")
                  .arg(name, dollars(py.social_security)),
          });
        }
      }

      // RMD start.
      if (!seen_rmd[k] && py.rmd > Money{}) {
        seen_rmd[k] = true;
        const bool started_in_plan = !first_year || py.age <= 75;
        if (started_in_plan) {
          out.push_back(ChartAnnotation{
              y.year,
              MilestoneKind::RmdStart,
              QStringLiteral("%1 RMD").arg(name),
              QStringLiteral("%1 RMDs begin (%2)").arg(name, dollars(py.rmd)),
          });
        }
      }
    }

    // Form SSA-44 override year.
    if (y.ssa44_override) {
      out.push_back(ChartAnnotation{
          y.year,
          MilestoneKind::Ssa44Override,
          QStringLiteral("SSA-44"),
          QStringLiteral("Form SSA-44 IRMAA override (uses %1 MAGI)").arg(y.year),
      });
    }

    // IRMAA cliff crossing (step-up into Tier >= 1).
    int max_tier = 0;
    bool any_medicare = false;
    for (const auto& py : y.people) {
      if (py.irmaa.on_medicare()) any_medicare = true;
      if (py.irmaa.computed()) max_tier = std::max(max_tier, py.irmaa.year().tier);
    }
    if (any_medicare && max_tier > 0 && max_tier > prev_irmaa_tier) {
      out.push_back(ChartAnnotation{
          y.year,
          MilestoneKind::IrmaaCliff,
          QStringLiteral("IRMAA T%1").arg(max_tier),
          QStringLiteral("IRMAA Tier %1 surcharge (%2/yr)").arg(max_tier).arg(dollars(y.irmaa_surcharge)),
      });
    }
    prev_irmaa_tier = any_medicare ? max_tier : 0;
  }

  std::stable_sort(out.begin(), out.end(), [](const ChartAnnotation& a, const ChartAnnotation& b) {
    if (a.year != b.year) return a.year < b.year;
    return static_cast<int>(a.kind) < static_cast<int>(b.kind);
  });
  return out;
}

std::vector<ScenarioSeries> build_scenario_series(const std::vector<NamedPlan>& plans,
                                                  const std::vector<PlanResult>& results,
                                                  ComparisonMetric metric) {
  std::vector<ScenarioSeries> out;
  const std::size_t n = std::min(plans.size(), results.size());
  out.reserve(n);
  for (std::size_t i = 0; i < n; ++i) {
    ScenarioSeries s;
    s.name = QString::fromStdString(plans[i].name);
    s.slot = static_cast<int>(i);
    s.is_base = (i == 0);
    s.visible = true;
    const auto& yrs = results[i].years;
    s.cents.reserve(yrs.size());
    qint64 cum_tax = 0;
    for (const auto& y : yrs) {
      switch (metric) {
        case ComparisonMetric::EndingWealth: {
          if (const auto atv = after_tax_value(plans[i].plan, y)) {
            s.cents.push_back(atv->cents());
          } else {
            Money total = y.cash_end + y.brokerage_end;
            for (const auto& p : y.people) total += p.traditional_end + p.roth_end;
            s.cents.push_back(total.cents());
          }
          break;
        }
        case ComparisonMetric::CumulativeTax:
          cum_tax += y.total_tax.cents();
          s.cents.push_back(cum_tax);
          break;
        case ComparisonMetric::AnnualMagi:
          s.cents.push_back(y.federal.irmaa_magi.cents());
          break;
        case ComparisonMetric::SpendingCashFlow:
          if (y.spending > Money{}) {
            s.cents.push_back(std::max<qint64>(0, (y.spending - y.unfunded).cents()));
          } else {
            s.cents.push_back(std::max<qint64>(0, (y.federal.agi - y.total_tax).cents()));
          }
          break;
      }
    }
    out.push_back(std::move(s));
  }
  return out;
}

// ---- ScenarioCompareChart ------------------------------------------------------

ScenarioCompareChart::ScenarioCompareChart(QWidget* parent) : QWidget(parent) {
  setMouseTracking(true);
  setAttribute(Qt::WA_Hover);
}

void ScenarioCompareChart::set_data(const QString& title, std::vector<int> years, std::vector<ScenarioSeries> series,
                                    std::vector<ChartAnnotation> annotations) {
  title_ = title;
  years_ = std::move(years);
  series_ = std::move(series);
  annotations_ = std::move(annotations);
  if (hovered_ >= this->years()) hovered_ = -1;
  setAccessibleName(title_);
  update();
}

void ScenarioCompareChart::set_show_annotations(bool on) {
  if (show_annotations_ == on) return;
  show_annotations_ = on;
  update();
}

void ScenarioCompareChart::set_series_visible(int index, bool visible) {
  if (index < 0 || index >= static_cast<int>(series_.size())) return;
  auto& s = series_[static_cast<std::size_t>(index)];
  if (s.visible == visible) return;
  s.visible = visible;
  update();
}

bool ScenarioCompareChart::series_visible(int index) const {
  if (index < 0 || index >= static_cast<int>(series_.size())) return false;
  return series_[static_cast<std::size_t>(index)].visible;
}

void ScenarioCompareChart::clear() { set_data({}, {}, {}, {}); }

bool ScenarioCompareChart::export_png(const QString& path, double scale) {
  return save_widget_png(this, path, scale);
}

bool ScenarioCompareChart::dark() const { return palette().color(QPalette::Window).lightness() < 128; }

QColor ScenarioCompareChart::series_color(int slot) const {
  const auto& pal = dark() ? kSeriesDark : kSeriesLight;
  return QColor(pal[static_cast<std::size_t>(std::max(0, slot)) % 8]);
}

QColor ScenarioCompareChart::milestone_color(MilestoneKind kind) const {
  const bool d = dark();
  switch (kind) {
    case MilestoneKind::Retirement: return QColor(d ? "#338ced" : "#257de0");
    case MilestoneKind::MedicareStart: return QColor(d ? "#00a888" : "#00997a");
    case MilestoneKind::SocialSecurity: return QColor(d ? "#34c77b" : "#1f9d55");
    case MilestoneKind::RmdStart: return QColor(d ? "#9b7aff" : "#7c4dff");
    case MilestoneKind::IrmaaCliff: return QColor(d ? "#e76624" : "#d95b1c");
    case MilestoneKind::Ssa44Override: return QColor(d ? "#26c6da" : "#0097a7");
    case MilestoneKind::SurvivorDeath: return QColor(d ? "#ff5e57" : "#d63031");
  }
  return QColor(d ? "#338ced" : "#257de0");
}

std::pair<qint64, int> ScenarioCompareChart::axis() const {
  qint64 top = 0;
  for (const auto& s : series_) {
    if (!s.visible) continue;
    for (const qint64 c : s.cents) top = std::max(top, c);
  }
  return nice_axis(std::max<qint64>(top * 105 / 100, 100000));
}

double ScenarioCompareChart::x_of(int year_index, const QRect& plot) const {
  const int n = years();
  if (n <= 1) return static_cast<double>(plot.center().x());
  const double pad = std::min(22.0, static_cast<double>(plot.width()) / (2.0 * static_cast<double>(n)));
  const double span = std::max(1.0, static_cast<double>(plot.width()) - 2.0 * pad);
  return static_cast<double>(plot.left()) + pad +
         span * static_cast<double>(year_index) / static_cast<double>(n - 1);
}

double ScenarioCompareChart::y_of(qint64 cents, const QRect& plot, qint64 top_cents) const {
  if (top_cents <= 0) return static_cast<double>(plot.bottom());
  const double frac = std::clamp(static_cast<double>(std::max<qint64>(0, cents)) / static_cast<double>(top_cents), 0.0, 1.0);
  return static_cast<double>(plot.bottom()) - frac * static_cast<double>(plot.height());
}

ScenarioCompareChart::Layout ScenarioCompareChart::layout() const {
  const QFontMetrics fm(font());
  QFont title_font = font();
  title_font.setBold(true);
  const QFontMetrics tfm(title_font);

  QFont pill_font = font();
  pill_font.setPointSizeF(std::max(8.0, pill_font.pointSizeF() - 1.5));
  const QFontMetrics pfm(pill_font);

  const auto [top_cents, ticks] = axis();
  int y_label_w = fm.horizontalAdvance(QStringLiteral("$0"));
  for (int t = 1; t <= ticks; ++t) {
    y_label_w = std::max(y_label_w, fm.horizontalAdvance(compact_dollars(top_cents * t / ticks)));
  }

  const int pad_x = 16;
  const int pad_top = 12;
  const int title_h = title_.isEmpty() ? 0 : tfm.height() + 6;
  const int legend_y = pad_top + title_h;

  // Estimate legend rows (wrap cleanly if many variants).
  int legend_rows = 1;
  int lx = pad_x;
  for (const auto& s : series_) {
    if (!s.visible) continue;
    const int item_w = 24 + fm.horizontalAdvance(s.name) + 14;
    if (lx > pad_x && lx + item_w > width() - pad_x) {
      ++legend_rows;
      lx = pad_x;
    }
    lx += item_w;
  }
  const int legend_h = legend_rows * (fm.height() + 4) + 6;
  const int annotation_top = legend_y + legend_h;

  const int left = pad_x + y_label_w + 10;
  const int right = std::max(left + 80, width() - pad_x);
  const int bottom_margin = fm.height() + 14;

  Layout out;
  out.legend_y = legend_y;
  out.annotation_top = annotation_top;

  const int pill_h = pfm.height() + 4;
  std::vector<double> lane_right;
  if (show_annotations_ && !annotations_.empty() && !years_.empty()) {
    const QRect prelim_plot(left, annotation_top, std::max(40, right - left), 100);
    std::map<int, int> year_to_index;
    for (int i = 0; i < years(); ++i) year_to_index[years_[static_cast<std::size_t>(i)]] = i;

    constexpr int kMaxLanes = 4;
    for (const auto& ann : annotations_) {
      const auto it = year_to_index.find(ann.year);
      if (it == year_to_index.end()) continue;
      const int yi = it->second;
      const double w = static_cast<double>(pfm.horizontalAdvance(ann.short_label) + 12);
      const double ax = x_of(yi, prelim_plot);
      const double px = std::clamp(ax - w / 2.0, static_cast<double>(left),
                                   std::max(static_cast<double>(left), static_cast<double>(right) - w));
      int lane = -1;
      for (int l = 0; l < static_cast<int>(lane_right.size()); ++l) {
        if (lane_right[static_cast<std::size_t>(l)] + 6.0 <= px) {
          lane = l;
          break;
        }
      }
      if (lane < 0) {
        if (static_cast<int>(lane_right.size()) >= kMaxLanes) continue;
        lane = static_cast<int>(lane_right.size());
        lane_right.push_back(0.0);
      }
      lane_right[static_cast<std::size_t>(lane)] = px + w;
      const double py = static_cast<double>(annotation_top + lane * (pill_h + 4));
      out.placed.push_back(PlacedAnnotation{yi, ann.kind, ann.short_label, QRectF(px, py, w, static_cast<double>(pill_h))});
    }
  }

  const int ann_h = lane_right.empty() ? 0 : static_cast<int>(lane_right.size()) * (pill_h + 4) + 6;
  const int plot_top = annotation_top + ann_h + 4;
  const int plot_h = std::max(40, height() - plot_top - bottom_margin);
  out.plot = QRect(left, plot_top, std::max(40, right - left), plot_h);
  return out;
}

std::vector<QRectF> ScenarioCompareChart::annotation_rects() const {
  const Layout l = layout();
  std::vector<QRectF> rects;
  rects.reserve(l.placed.size());
  for (const auto& a : l.placed) rects.push_back(a.rect);
  return rects;
}

int ScenarioCompareChart::year_at(const QPoint& p) const {
  if (years_.empty()) return -1;
  const Layout l = layout();
  if (!l.plot.adjusted(-12, -8, 12, 8).contains(p)) return -1;
  int best = 0;
  double best_dist = std::abs(static_cast<double>(p.x()) - x_of(0, l.plot));
  for (int i = 1; i < years(); ++i) {
    const double d = std::abs(static_cast<double>(p.x()) - x_of(i, l.plot));
    if (d < best_dist) {
      best_dist = d;
      best = i;
    }
  }
  return best;
}

QPointF ScenarioCompareChart::point_of(int series_index, int year_index) const {
  if (series_index < 0 || series_index >= static_cast<int>(series_.size())) return {};
  if (year_index < 0 || year_index >= years()) return {};
  const auto& s = series_[static_cast<std::size_t>(series_index)];
  if (year_index >= static_cast<int>(s.cents.size())) return {};
  const Layout l = layout();
  const auto [top_cents, _] = axis();
  return {x_of(year_index, l.plot), y_of(s.cents[static_cast<std::size_t>(year_index)], l.plot, top_cents)};
}

QString ScenarioCompareChart::hover_text(int year_index) const {
  if (year_index < 0 || year_index >= years()) return {};
  const int yr = years_[static_cast<std::size_t>(year_index)];
  QStringList lines;
  lines << QString::number(yr);

  std::optional<qint64> base_cents;
  if (!series_.empty() && year_index < static_cast<int>(series_[0].cents.size())) {
    base_cents = series_[0].cents[static_cast<std::size_t>(year_index)];
  }
  int visible_count = 0;
  for (const auto& s : series_) {
    if (s.visible) ++visible_count;
  }

  for (const auto& s : series_) {
    if (!s.visible || year_index >= static_cast<int>(s.cents.size())) continue;
    const qint64 c = s.cents[static_cast<std::size_t>(year_index)];
    QString line = QStringLiteral("%1: %2").arg(s.name, dollars(Money::from_cents(c)));
    if (visible_count > 1 && !s.is_base && base_cents) {
      const qint64 diff = c - *base_cents;
      if (diff != 0) {
        line += QStringLiteral(" (%1%2 vs base)")
                    .arg(diff > 0 ? QStringLiteral("+") : QString(), dollars(Money::from_cents(diff)));
      }
    }
    lines << line;
  }

  for (const auto& ann : annotations_) {
    if (ann.year == yr) {
      lines << QStringLiteral("• %1").arg(ann.detail);
    }
  }
  return lines.join(QLatin1Char('\n'));
}

void ScenarioCompareChart::paintEvent(QPaintEvent*) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  p.setRenderHint(QPainter::TextAntialiasing);

  const bool is_dark = dark();
  const ChartInk k = chart_ink(is_dark);
  p.fillRect(rect(), k.surface);

  if (years_.empty() || series_.empty()) {
    p.setPen(k.secondary);
    p.drawText(rect(), Qt::AlignCenter, tr("No scenario data to display"));
    return;
  }

  const Layout l = layout();
  const auto [top_cents, ticks] = axis();
  const QFontMetrics fm(font());

  // Title.
  if (!title_.isEmpty()) {
    QFont tf = font();
    tf.setBold(true);
    p.setFont(tf);
    p.setPen(k.primary);
    p.drawText(16, 12 + QFontMetrics(tf).ascent(), title_);
    p.setFont(font());
  }

  // Legend (wrapping across rows if needed).
  {
    const int pad_x = 16;
    int lx = pad_x;
    int ly = l.legend_y;
    for (const auto& s : series_) {
      if (!s.visible) continue;
      const int item_w = 24 + fm.horizontalAdvance(s.name) + 14;
      if (lx > pad_x && lx + item_w > width() - pad_x) {
        lx = pad_x;
        ly += fm.height() + 4;
      }
      const int mid_y = ly + fm.height() / 2;
      const QColor col = series_color(s.slot);
      p.setPen(QPen(col, s.is_base ? 2.8 : 2.0));
      p.drawLine(lx, mid_y, lx + 16, mid_y);
      p.setPen(s.is_base ? k.primary : k.secondary);
      p.drawText(lx + 21, ly + fm.ascent(), s.name);
      lx += item_w;
    }
  }

  // Horizontal grid lines and Y-axis labels.
  for (int t = 0; t <= ticks; ++t) {
    const qint64 val = top_cents * t / ticks;
    const double y = y_of(val, l.plot, top_cents);
    p.setPen(QPen(t == 0 ? k.axis : k.grid, 1.0));
    p.drawLine(QPointF(static_cast<double>(l.plot.left()), y), QPointF(static_cast<double>(l.plot.right()), y));
    p.setPen(k.secondary);
    const QString lbl = compact_dollars(val);
    p.drawText(QRectF(0.0, y - static_cast<double>(fm.height()) / 2.0,
                      static_cast<double>(l.plot.left() - 8), static_cast<double>(fm.height())),
               Qt::AlignRight | Qt::AlignVCenter, lbl);
  }

  // Milestone vertical guide lines & collision-free callout pills.
  if (show_annotations_ && !l.placed.empty()) {
    QFont pf = font();
    pf.setPointSizeF(std::max(8.0, pf.pointSizeF() - 1.5));
    pf.setBold(true);
    p.setFont(pf);
    for (const auto& a : l.placed) {
      const double ax = x_of(a.year_index, l.plot);
      const QColor col = milestone_color(a.kind);
      QColor guide = col;
      guide.setAlpha(is_dark ? 115 : 95);
      p.setPen(QPen(guide, 1.0, Qt::DashLine));
      p.drawLine(QPointF(ax, a.rect.bottom()), QPointF(ax, static_cast<double>(l.plot.bottom())));

      p.setBrush(k.pill_bg);
      p.setPen(QPen(col, 1.2));
      p.drawRoundedRect(a.rect, 4.0, 4.0);
      p.setPen(col);
      p.drawText(a.rect, Qt::AlignCenter, a.text);
    }
    p.setFont(font());
  }

  // Hover vertical guide.
  const int n = years();
  if (hovered_ >= 0 && hovered_ < n) {
    const double hx = x_of(hovered_, l.plot);
    p.setPen(QPen(k.axis, 1.1, Qt::DotLine));
    p.drawLine(QPointF(hx, static_cast<double>(l.plot.top())), QPointF(hx, static_cast<double>(l.plot.bottom())));
  }

  // Draw variant lines first, then base plan on top so it's always crisp.
  const auto draw_series = [&](const ScenarioSeries& s) {
    if (!s.visible || s.cents.empty()) return;
    const QColor col = series_color(s.slot);
    QPainterPath path;
    const int count = std::min(n, static_cast<int>(s.cents.size()));
    for (int i = 0; i < count; ++i) {
      const double px = x_of(i, l.plot);
      const double py = y_of(s.cents[static_cast<std::size_t>(i)], l.plot, top_cents);
      if (i == 0) path.moveTo(px, py);
      else path.lineTo(px, py);
    }
    const Qt::PenStyle style = (!s.is_base && s.slot >= 6) ? Qt::DashLine : Qt::SolidLine;
    p.setPen(QPen(col, s.is_base ? 2.8 : 2.0, style, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    if (count > 1) p.drawPath(path);

    // Draw markers at hovered year (or endpoints / single point).
    if (hovered_ >= 0 && hovered_ < count) {
      const double px = x_of(hovered_, l.plot);
      const double py = y_of(s.cents[static_cast<std::size_t>(hovered_)], l.plot, top_cents);
      p.setBrush(col);
      p.setPen(QPen(k.surface, 1.5));
      p.drawEllipse(QPointF(px, py), s.is_base ? 5.5 : 4.5, s.is_base ? 5.5 : 4.5);
    } else if (count == 1) {
      const double px = x_of(0, l.plot);
      const double py = y_of(s.cents[0], l.plot, top_cents);
      p.setBrush(col);
      p.setPen(QPen(k.surface, 1.5));
      p.drawEllipse(QPointF(px, py), 4.5, 4.5);
    }
  };

  for (std::size_t i = series_.size(); i > 0; --i) {
    if (!series_[i - 1].is_base) draw_series(series_[i - 1]);
  }
  for (const auto& s : series_) {
    if (s.is_base) draw_series(s);
  }

  // X-axis year labels.
  const int step = x_label_step(n, l.plot.width(), fm.horizontalAdvance(QStringLiteral("2099")));
  p.setPen(k.secondary);
  for (int i = 0; i < n; ++i) {
    if (i % step != 0 && i != n - 1) continue;
    const double px = x_of(i, l.plot);
    const QString yr = QString::number(years_[static_cast<std::size_t>(i)]);
    const int w = fm.horizontalAdvance(yr);
    p.drawText(QPointF(px - static_cast<double>(w) / 2.0, static_cast<double>(l.plot.bottom() + fm.ascent() + 5)), yr);
  }
}

void ScenarioCompareChart::mouseMoveEvent(QMouseEvent* event) {
  const int idx = year_at(event->pos());
  if (idx != hovered_) {
    hovered_ = idx;
    update();
  }
  if (idx >= 0) {
    QToolTip::showText(event->globalPosition().toPoint(), hover_text(idx), this);
  } else {
    QToolTip::hideText();
  }
}

void ScenarioCompareChart::leaveEvent(QEvent*) {
  if (hovered_ != -1) {
    hovered_ = -1;
    update();
  }
}

}  // namespace retiretier::app
