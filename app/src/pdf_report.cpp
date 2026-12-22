#include "pdf_report.hpp"

#include <QAbstractTextDocumentLayout>
#include <QCoreApplication>
#include <QDate>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextTable>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

#include "chart.hpp"
#include "format.hpp"
#include "models.hpp"
#include "retiretier/version.hpp"
#include "theme.hpp"

namespace retiretier::app {
namespace {

QString tr(const char* text) { return QCoreApplication::translate("PdfReport", text); }

// Layout, in 1/96 inch (the writer's resolution, so the app's fonts and
// widgets keep their on-screen proportions).
constexpr int kDpi = 96;
constexpr double kFooterHeight = 22;  // reserved under each page's body
constexpr double kChartGap = 14;
constexpr double kTableMaxPt = 8.5;   // the year tables start here...
constexpr double kTableMinPt = 6.5;   // ...and shrink to fit, no smaller
constexpr double kTextPt = 9.5;
constexpr double kEdgeSlack = 4;

QString esc(const QString& s) { return s.toHtmlEscaped(); }
QString esc(const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); }

QString filing_label(FilingStatus s) {
  switch (s) {
    case FilingStatus::Single:
      return tr("Single");
    case FilingStatus::MarriedJoint:
      return tr("Married filing jointly");
    case FilingStatus::MarriedSeparate:
      return tr("Married filing separately");
    case FilingStatus::HeadOfHousehold:
      return tr("Head of household");
    case FilingStatus::QualifyingSurvivingSpouse:
      return tr("Qualifying surviving spouse");
  }
  return QString::fromStdString(status_key(s));
}

// Short, for a table column.
QString filing_short(FilingStatus s) {
  switch (s) {
    case FilingStatus::Single:
      return QStringLiteral("Single");
    case FilingStatus::MarriedJoint:
      return QStringLiteral("MFJ");
    case FilingStatus::MarriedSeparate:
      return QStringLiteral("MFS");
    case FilingStatus::HeadOfHousehold:
      return QStringLiteral("HOH");
    case FilingStatus::QualifyingSurvivingSpouse:
      return QStringLiteral("QSS");
  }
  return QString::fromStdString(status_key(s));
}

QString state_label(const std::string& key) {
  if (key == "us-wi") return tr("Wisconsin");
  if (key == "us-az") return tr("Arizona");
  if (key == "us-fl") return tr("Florida");
  if (key == "us-tn") return tr("Tennessee");
  if (key == "us-tx") return tr("Texas");
  return QString::fromStdString(key);
}

const NamedPlan& plan_of(const PdfReportRequest& q) { return q.result->plans.at(static_cast<std::size_t>(q.selected)); }

const std::vector<PlanResult>& results_of(const PdfReportRequest& q) {
  return q.real && !q.result->real.empty() ? q.result->real : q.result->nominal;
}

bool showing_real(const PdfReportRequest& q) { return q.real && !q.result->real.empty(); }

QString units_line(const PdfReportRequest& q) {
  const Plan& p = plan_of(q).plan;
  if (showing_real(q)) {
    return tr("In %1 dollars: each year divided by %2 inflation a year since %1.")
        .arg(p.start_year)
        .arg(percent(*q.result->inflation));
  }
  return tr("In nominal dollars: each year's own.");
}

QString describe(const Plan& p) {
  QStringList bits{QStringLiteral("%1–%2").arg(p.start_year).arg(p.end_year), filing_label(p.filing.status)};
  if (p.state) bits << state_label(*p.state);
  QStringList people;
  for (const auto& person : p.people) {
    people << tr("%1 (born %2)").arg(QString::fromStdString(person.name)).arg(person.birth.year);
  }
  bits << people.join(QStringLiteral(", "));
  return bits.join(QStringLiteral(" · "));
}

const char* kCss =
    "body { color: #1a1a1a; }"
    "h1 { font-size: 17pt; font-weight: 600; margin: 0 0 2px 0; }"
    "h2 { font-size: 12.5pt; font-weight: 600; margin: 16px 0 4px 0; }"
    "p.sub { color: #555555; margin: 0 0 2px 0; }"
    "table.kv td { padding: 3px 10px 3px 0; }"
    "td.k { color: #555555; }"
    "td.big { font-size: 15pt; font-weight: 600; }"
    "table.grid { border-collapse: collapse; }"
    "table.grid th { background-color: #eef1f5; font-weight: 600; padding: 2px 5px;"
    "  border-bottom: 1px solid #9aa3ad; }"
    "table.grid td { padding: 1px 5px; border-bottom: 1px solid #e3e6ea; white-space: nowrap; }"
    "tr.sel td { font-weight: 600; background-color: #f4f7fb; }"
    "ul { margin: 2px 0 0 0; }"
    "li { margin: 0 0 2px 0; }";

struct Column {
  QString label;  // may hold <br> to wrap the heading
  bool text = false;
  std::function<QString(const PlanYear&)> get;
};

Money traditional_end(const PlanYear& y) {
  Money m;
  for (const auto& p : y.people) m += p.traditional_end;
  return m;
}
Money roth_end(const PlanYear& y) {
  Money m;
  for (const auto& p : y.people) m += p.roth_end;
  return m;
}

QString ages(const PlanYear& y) {
  QStringList a;
  for (const auto& p : y.people) {
    if (p.alive) a << QString::number(p.age);
  }
  return a.join(QStringLiteral(", "));
}

template <typename F>
Column money_col(const QString& label, F f) {
  return {label, false, [f](const PlanYear& y) { return dollars(f(y)); }};
}

// The year-by-year figures in two groups, so each fits the page: what came in
// and the tax on it, then spending and the balances.
std::vector<std::vector<Column>> year_columns(const Plan& p, const PlanResult& r) {
  bool marketplace = false;
  for (const auto& person : p.people) marketplace = marketplace || person.marketplace_benchmark_premium.has_value();
  const bool spending = p.spending.has_value();
  const bool brokerage = p.has_brokerage();

  std::vector<Column> income{
      {tr("Year"), false, [](const PlanYear& y) { return QString::number(y.year); }},
      {tr("Filing"), true, [](const PlanYear& y) { return filing_short(y.filing.status); }},
      {tr("Ages"), true, ages},
      money_col(tr("RMDs"), [](const PlanYear& y) {
        Money m;
        for (const auto& q : y.people) m += q.rmd;
        return m;
      }),
      money_col(tr("QCDs"), [](const PlanYear& y) {
        Money m;
        for (const auto& q : y.people) m += q.qcd;
        return m;
      }),
      money_col(tr("Withdrawn"), [](const PlanYear& y) {
        Money m;
        for (const auto& q : y.people) m += q.withdrawal;
        return m;
      }),
      money_col(tr("Converted"), [](const PlanYear& y) {
        Money m;
        for (const auto& q : y.people) m += q.conversion;
        return m;
      }),
      money_col(tr("Social<br>Security"), [](const PlanYear& y) {
        Money m;
        for (const auto& q : y.people) m += q.social_security;
        return m;
      }),
      money_col(tr("AGI"), [](const PlanYear& y) { return y.federal.agi; }),
      money_col(tr("Federal"), [](const PlanYear& y) { return y.federal.total_federal_tax(); }),
  };
  if (p.state) income.push_back(money_col(tr("State"), [](const PlanYear& y) { return y.state ? y.state->tax : Money{}; }));
  income.push_back({tr("IRMAA"), false, [](const PlanYear& y) {
                      return y.irmaa_unknown ? tr("unknown") : dollars(y.irmaa_surcharge);
                    }});
  income.push_back(money_col(tr("Total<br>tax"), [](const PlanYear& y) { return y.total_tax; }));
  if (marketplace) {
    income.push_back(money_col(tr("Premium<br>tax credit"), [](const PlanYear& y) {
      return y.premium_tax_credit ? y.premium_tax_credit->credit : Money{};
    }));
    income.push_back(money_col(tr("Health<br>premiums"), [](const PlanYear& y) { return y.health_premiums; }));
  }

  std::vector<Column> balances{
      {tr("Year"), false, [](const PlanYear& y) { return QString::number(y.year); }},
      {tr("Ages"), true, ages},
  };
  if (spending) {
    balances.push_back(money_col(tr("Spending"), [](const PlanYear& y) { return y.spending; }));
    balances.push_back(money_col(tr("Unfunded"), [](const PlanYear& y) { return y.unfunded; }));
  }
  if (brokerage) {
    balances.push_back(money_col(tr("Dividends"), [](const PlanYear& y) { return y.dividends; }));
    balances.push_back(money_col(tr("Sold"), [](const PlanYear& y) { return y.brokerage_sale; }));
    balances.push_back(money_col(tr("Gain/loss"), [](const PlanYear& y) { return y.realized_gain; }));
    balances.push_back(money_col(tr("Loss<br>carryover"), [](const PlanYear& y) {
      return y.capital_loss_carryover_next.short_term + y.capital_loss_carryover_next.long_term;
    }));
  }
  balances.push_back(money_col(tr("Traditional<br>end"), traditional_end));
  balances.push_back(money_col(tr("Roth<br>end"), roth_end));
  if (brokerage) balances.push_back(money_col(tr("Brokerage<br>end"), [](const PlanYear& y) { return y.brokerage_end; }));
  if (spending) balances.push_back(money_col(tr("Cash<br>end"), [](const PlanYear& y) { return y.cash_end; }));
  balances.push_back({tr("Federal rules"), true, [](const PlanYear& y) { return QString::fromStdString(y.federal_rules); }});
  (void)r;
  return {income, balances};
}

// A run of like items that may be cut between pages: table rows under a
// header row, or list items. Each piece repeats the heading (marked
// "continued") and the header row.
struct Chunked {
  QString heading;  // an <h2>, or empty
  QString intro;    // HTML under the heading on the first piece only
  QString open;     // "<table ...><thead>...</thead><tbody>" or "<ul>"
  QString close;    // "</tbody></table>" or "</ul>"
  QStringList items;

  QString html(int from, int to, bool first) const {
    QString h;
    if (!heading.isEmpty()) {
      h += QStringLiteral("<h2>%1</h2>").arg(first ? heading : tr("%1 (continued)").arg(heading));
    }
    if (first) h += intro;
    h += open;
    for (int i = from; i < to; ++i) h += items[i];
    h += close;
    return h;
  }
  QString all() const { return html(0, static_cast<int>(items.size()), true); }
};

QString cell(const QString& text, bool left, const QString& width = {}) {
  return QStringLiteral("<td align=\"%1\"%2>%3</td>")
      .arg(left ? "left" : "right", width.isEmpty() ? QString() : QStringLiteral(" width=\"%1\"").arg(width), text);
}

// A year table. With widths (one percentage per column) every piece gets the
// same columns and spans the page; without, it takes its natural width.
Chunked year_table(const QString& heading, const std::vector<Column>& cols, const PlanResult& r,
                   const std::vector<double>& widths = {}) {
  Chunked c;
  c.heading = heading;
  c.open = widths.empty() ? QStringLiteral("<table class=\"grid\" cellspacing=\"0\"><thead><tr>")
                          : QStringLiteral("<table class=\"grid\" cellspacing=\"0\" width=\"100%\"><thead><tr>");
  for (std::size_t i = 0; i < cols.size(); ++i) {
    const QString w = widths.empty() ? QString() : QStringLiteral(" width=\"%1%\"").arg(widths[i], 0, 'f', 2);
    c.open += QStringLiteral("<th align=\"%1\" valign=\"bottom\"%2>%3</th>")
                  .arg(cols[i].text ? "left" : "right", w, cols[i].label);
  }
  c.open += QStringLiteral("</tr></thead><tbody>");
  c.close = QStringLiteral("</tbody></table>");
  for (const auto& y : r.years) {
    QString row = QStringLiteral("<tr>");
    for (const auto& col : cols) row += cell(esc(col.get(y)), col.text);
    c.items << row + QStringLiteral("</tr>");
  }
  return c;
}

Chunked year_notes(const PlanResult& r) {
  Chunked c;
  c.heading = tr("Notes by year");
  c.open = QStringLiteral("<ul>");
  c.close = QStringLiteral("</ul>");
  for (const auto& y : r.years) {
    for (const auto& n : y.notes) c.items << QStringLiteral("<li>%1: %2</li>").arg(y.year).arg(esc(n));
  }
  return c;
}

std::unique_ptr<QTextDocument> make_doc(QPaintDevice* device, const QString& html, double point_size) {
  auto doc = std::make_unique<QTextDocument>();
  if (device) doc->documentLayout()->setPaintDevice(device);
  QFont f = doc->defaultFont();
  f.setPointSizeF(point_size);
  doc->setDefaultFont(f);
  doc->setDocumentMargin(0);
  doc->setDefaultStyleSheet(QString::fromLatin1(kCss));
  doc->setHtml(QStringLiteral("<html><body>%1</body></html>").arg(html));
  return doc;
}

// The natural width of a table with no wrapping cells: wider than the page
// means it does not fit.
double natural_width(QPaintDevice* device, const QString& html, double point_size) {
  auto doc = make_doc(device, html, point_size);
  doc->setTextWidth(100000);
  return doc->idealWidth();
}

// Each column's share of a table's natural width, in percent, so every piece
// of it lines up.
std::vector<double> column_shares(QPaintDevice* device, const QString& html, double point_size, std::size_t columns) {
  auto doc = make_doc(device, html, point_size);
  doc->setTextWidth(100000);
  QTextTable* table = nullptr;
  for (QTextFrame* frame : doc->rootFrame()->childFrames()) {
    if ((table = qobject_cast<QTextTable*>(frame))) break;
  }
  if (!table || static_cast<std::size_t>(table->columns()) != columns || table->rows() < 1) return {};
  // A column's left edge is its first cell's frame position; the table's
  // right edge closes the last.
  std::vector<double> lefts;
  auto* layout = doc->documentLayout();
  for (int c = 0; c < table->columns(); ++c) {
    const QTextBlock b = table->cellAt(0, c).firstCursorPosition().block();
    lefts.push_back(layout->blockBoundingRect(b).left());
  }
  const double right = layout->frameBoundingRect(table).right();
  std::vector<double> shares;
  const double total = right - lefts.front();
  if (total <= 0) return {};
  for (std::size_t c = 0; c < lefts.size(); ++c) {
    const double next = c + 1 < lefts.size() ? lefts[c + 1] : right;
    shares.push_back(100.0 * (next - lefts[c]) / total);
  }
  return shares;
}

void paint_footer(QPainter& p, const QRectF& page, const QString& left, int number, int total) {
  p.save();
  QFont f = p.font();
  f.setPointSizeF(7.5);
  p.setFont(f);
  p.setPen(QColor(0x6b, 0x72, 0x80));
  const QRectF band(0, page.height() - kFooterHeight + 8, page.width(), kFooterHeight - 8);
  p.drawLine(QPointF(0, band.top() - 3), QPointF(page.width(), band.top() - 3));
  p.drawText(band, Qt::AlignLeft | Qt::AlignVCenter, left);
  p.drawText(band, Qt::AlignRight | Qt::AlignVCenter, tr("Page %1 of %2").arg(number).arg(total));
  p.restore();
}

// Places blocks of HTML on pages, top to bottom, never cutting one: a block
// that does not fit in what is left of a page starts the next, and a
// Chunked run is cut between its items, a few at least to a piece.
class Pager {
 public:
  Pager(QPaintDevice* device, const QSizeF& body) : device_(device), body_(body) { pages_.emplace_back(); }

  struct Placed {
    std::unique_ptr<QTextDocument> doc;
    double y = 0;
  };
  struct Page {
    std::vector<Placed> blocks;
    std::function<void(QPainter&)> custom;  // a page drawn whole, such as the charts
  };

  void add(const QString& html, double point_size) {
    auto doc = layout(html, point_size);
    const double h = doc->size().height();
    if (y_ > 0 && y_ + h > body_.height()) new_page();
    place(std::move(doc), h);
  }

  void add(const Chunked& c, double point_size, int min_items = 3) {
    const int n = static_cast<int>(c.items.size());
    if (n == 0) return;
    for (int i = 0; i < n;) {
      const bool first = i == 0;
      const int want = std::min(min_items, n - i);
      // The most items that fit in what is left of this page.
      int lo = 0, hi = n - i;
      while (lo < hi) {
        const int mid = (lo + hi + 1) / 2;
        if (y_ + height(c.html(i, i + mid, first), point_size) <= body_.height()) {
          lo = mid;
        } else {
          hi = mid - 1;
        }
      }
      if (lo < want && y_ > 0) {
        new_page();
        continue;
      }
      const int take = std::max(lo, 1);  // an item taller than a page is drawn cut
      auto doc = layout(c.html(i, i + take, first), point_size);
      const double h = doc->size().height();
      place(std::move(doc), h);
      i += take;
      if (i < n) new_page();
    }
  }

  void add_page(std::function<void(QPainter&)> draw) {
    if (y_ > 0 || !pages_.back().blocks.empty()) new_page();
    pages_.back().custom = std::move(draw);
    y_ = body_.height();  // full
  }

  void new_page() {
    pages_.emplace_back();
    y_ = 0;
  }

  std::vector<Page>& pages() { return pages_; }
  double widest() const { return widest_; }

 private:
  std::unique_ptr<QTextDocument> layout(const QString& html, double point_size) {
    auto doc = make_doc(device_, html, point_size);
    // A full-width table's borders reach a pixel or two past its width: lay
    // out a little narrower so they stay on the page.
    doc->setTextWidth(body_.width() - kEdgeSlack);
    return doc;
  }
  double height(const QString& html, double point_size) { return layout(html, point_size)->size().height(); }
  void place(std::unique_ptr<QTextDocument> doc, double h) {
    widest_ = std::max(widest_, doc->size().width());
    pages_.back().blocks.push_back({std::move(doc), y_});
    y_ += h + kBlockGap;
  }

  static constexpr double kBlockGap = 14;
  QPaintDevice* device_;
  QSizeF body_;
  std::vector<Page> pages_;
  double y_ = 0;
  double widest_ = 0;
};

}  // namespace

QStringList plan_summary_notes(const PlanResult& r, bool real) {
  QStringList notes;
  if (r.irmaa_unknown) notes << tr("IRMAA is unknown for years with no MAGI on record; add magi_history.");
  if (r.any_projected_rules) notes << tr("Some years use projected rules (see the year-by-year notes and rules_growth).");
  if (r.estate_over_exclusion_from) {
    notes << tr("From %1 the estate would owe federal estate tax: %2 at the end. A planning estimate: see the "
                "year-by-year notes, and an estate attorney.")
                 .arg(*r.estate_over_exclusion_from)
                 .arg(QString::fromStdString(r.ending_estate_tax.to_string()));
  }
  if (std::any_of(r.years.begin(), r.years.end(),
                  [](const PlanYear& y) { return y.state && y.state->itemized_limitation > Money{}; })) {
    notes << tr("Wisconsin's IRC 68 limitation reduces the itemized deduction credit in some years; its applicable "
                "amounts are RetireTier's estimate until DOR publishes them (see the year-by-year notes).");
  }
  if (r.total_premium_tax_credit > Money{}) {
    notes << tr("Marketplace: premiums less the credit %1, premium tax credit %2.")
                 .arg(dollars(r.total_health_premiums), dollars(r.total_premium_tax_credit));
  }
  if (real) notes << tr("The year-by-year notes quote nominal amounts.");
  return notes;
}

namespace {

// The summary page: the top (title, summary, notes), then the strategies
// compared when the file has more than one plan.
std::pair<QString, Chunked> summary_parts(const PdfReportRequest& q) {
  const auto& results = results_of(q);
  const NamedPlan& np = plan_of(q);
  const Plan& p = np.plan;
  const PlanResult& r = results.at(static_cast<std::size_t>(q.selected));
  const bool many = q.result->plans.size() > 1;
  QString h;
  h += QStringLiteral("<h1>%1</h1>").arg(tr("Retirement plan report"));
  h += QStringLiteral("<p class=\"sub\">%1</p>").arg(esc(describe(p)));
  h += QStringLiteral("<p class=\"sub\">%1</p>").arg(esc(units_line(q)));

  h += QStringLiteral("<h2>%1</h2>").arg(many ? tr("Summary: %1").arg(esc(np.name)) : tr("Summary"));
  h += QStringLiteral("<table class=\"kv\" cellspacing=\"0\">");
  auto row = [&h](const QString& k, const QString& v, bool big = false) {
    h += QStringLiteral("<tr><td class=\"k\">%1</td><td%2>%3</td></tr>")
             .arg(esc(k), big ? QStringLiteral(" class=\"big\"") : QString(), v);
  };
  const Money value = ending_value(r);
  row(r.ending_after_tax ? tr("Ending value after tax") : tr("Ending balances"), esc(dollars(value)), true);
  if (q.selected != 0) {
    const Money diff = value - ending_value(results.front());
    row(tr("Compared with %1").arg(QString::fromStdString(q.result->plans.front().name)),
        esc((diff >= Money{} ? QStringLiteral("+") : QString()) + dollars(diff)));
  }
  row(tr("Measured"),
      esc(r.ending_after_tax ? tr("At the end of %1, traditional money counted after %2 tax.")
                                   .arg(p.end_year)
                                   .arg(percent(*p.ending_traditional_tax_rate))
                             : tr("The total of the balances at the end of %1.").arg(p.end_year)));
  row(tr("Lifetime tax"), esc(tr("%1 (federal %2, state %3, IRMAA %4)")
                                  .arg(dollars(r.total), dollars(r.total_federal), dollars(r.total_state),
                                       dollars(r.total_irmaa))));
  QString funded;
  if (!p.spending) {
    funded = tr("No spending in the plan: taxes are reported, not paid from the accounts.");
  } else if (r.total_unfunded == Money{}) {
    funded = tr("Fully funded: every year's spending and tax is paid.");
  } else {
    int first = 0;
    for (const auto& y : r.years) {
      if (y.unfunded > Money{}) {
        first = y.year;
        break;
      }
    }
    funded = tr("Short by %1 in all, from %2.").arg(dollars(r.total_unfunded)).arg(first);
  }
  row(tr("Spending"), esc(funded));
  QString balances = tr("Traditional %1, Roth %2").arg(dollars(r.ending_traditional), dollars(r.ending_roth));
  if (p.spending || r.ending_cash.cents() != 0) balances += tr(", cash %1").arg(dollars(r.ending_cash));
  if (p.has_brokerage() || r.ending_brokerage.cents() != 0) balances += tr(", brokerage %1").arg(dollars(r.ending_brokerage));
  row(tr("Ending balances"), esc(balances));
  h += QStringLiteral("</table>");

  const QStringList notes = plan_summary_notes(r, showing_real(q));
  if (!notes.isEmpty()) {
    h += QStringLiteral("<h2>%1</h2><ul>").arg(tr("Notes"));
    for (const auto& n : notes) h += QStringLiteral("<li>%1</li>").arg(esc(n));
    h += QStringLiteral("</ul>");
  }

  Chunked compare;
  if (many) {
    const bool after_tax = results.front().ending_after_tax.has_value();
    compare.heading = tr("Strategies compared");
    compare.intro =
        QStringLiteral("<p class=\"sub\">%1</p>").arg(tr("Same household and returns; only the strategy differs."));
    compare.open = QStringLiteral("<table class=\"grid\" cellspacing=\"0\" width=\"100%\"><thead><tr>");
    const QStringList heads{tr("Plan"), after_tax ? tr("Ending after tax") : tr("Ending balances"), tr("Federal"),
                            tr("State"), tr("IRMAA"), tr("Lifetime tax"), tr("Unfunded")};
    for (int i = 0; i < heads.size(); ++i) {
      compare.open += QStringLiteral("<th align=\"%1\" width=\"%2%\">%3</th>")
                          .arg(i == 0 ? "left" : "right", i == 0 ? QStringLiteral("22") : i == 1 ? QStringLiteral("18") : QStringLiteral("12"),
                               heads[i]);
    }
    compare.open += QStringLiteral("</tr></thead><tbody>");
    compare.close = QStringLiteral("</tbody></table>");
    for (std::size_t i = 0; i < results.size() && i < q.result->plans.size(); ++i) {
      const auto& ri = results[i];
      QString line = static_cast<int>(i) == q.selected ? QStringLiteral("<tr class=\"sel\">") : QStringLiteral("<tr>");
      line += cell(esc(q.result->plans[i].name), true);
      for (const Money m : {ending_value(ri), ri.total_federal, ri.total_state, ri.total_irmaa, ri.total, ri.total_unfunded}) {
        line += cell(esc(dollars(m)), false);
      }
      compare.items << line + QStringLiteral("</tr>");
    }
  }
  return {h, compare};
}

std::vector<Chunked> year_parts(const PdfReportRequest& q, QPaintDevice* device, double point_size) {
  const NamedPlan& np = plan_of(q);
  const PlanResult& r = results_of(q).at(static_cast<std::size_t>(q.selected));
  const auto groups = year_columns(np.plan, r);
  const QString who = q.result->plans.size() > 1 ? QStringLiteral(": ") + esc(np.name) : QString();
  const QString headings[] = {tr("Year by year%1: income and tax").arg(who),
                              tr("Year by year%1: spending and balances").arg(who)};
  std::vector<Chunked> out;
  for (std::size_t g = 0; g < groups.size(); ++g) {
    std::vector<double> widths;
    if (device) widths = column_shares(device, year_table(headings[g], groups[g], r).all(), point_size, groups[g].size());
    out.push_back(year_table(headings[g], groups[g], r, widths));
  }
  return out;
}

}  // namespace

QString pdf_summary_html(const PdfReportRequest& q) {
  const auto [top, compare] = summary_parts(q);
  return compare.items.isEmpty() ? top : top + compare.all();
}

QStringList pdf_year_tables_html(const PdfReportRequest& q) {
  QStringList out;
  for (const auto& c : year_parts(q, nullptr, kTableMaxPt)) out << c.all();
  return out;
}

bool write_pdf_report(const QString& path, const PdfReportRequest& q, QString* error_out, PdfReportLayout* layout_out) {
  auto fail = [error_out](const QString& why) {
    if (error_out) *error_out = why;
    return false;
  };
  if (!q.result || q.selected < 0 || static_cast<std::size_t>(q.selected) >= q.result->plans.size() ||
      static_cast<std::size_t>(q.selected) >= results_of(q).size()) {
    return fail(tr("No plan results to export."));
  }
  const NamedPlan& np = plan_of(q);
  const Plan& plan = np.plan;
  const PlanResult& r = results_of(q).at(static_cast<std::size_t>(q.selected));

  QPdfWriter writer(path);
  writer.setResolution(kDpi);
  writer.setPageLayout(QPageLayout(QPageSize(QPageSize::Letter), QPageLayout::Landscape,
                                   QMarginsF(0.5, 0.5, 0.5, 0.5), QPageLayout::Inch));
  writer.setTitle(tr("Retirement plan report: %1").arg(QString::fromStdString(np.name)));
  writer.setCreator(QStringLiteral("RetireTier %1").arg(QString::fromLatin1(kVersion)));
  const QRectF page = writer.pageLayout().paintRectPixels(kDpi);
  const QSizeF body(page.width(), page.height() - kFooterHeight);

  PdfReportLayout info;
  info.body_width = body.width();

  // The year tables start at kTableMaxPt and shrink until both fit the width.
  double pt = kTableMaxPt;
  auto widest_table = [&](double size) {
    double w = 0;
    for (const auto& t : year_parts(q, nullptr, size)) w = std::max(w, natural_width(&writer, t.all(), size));
    return w;
  };
  while (widest_table(pt) > body.width() - kEdgeSlack && pt > kTableMinPt) pt = std::max(kTableMinPt, pt - 0.25);
  info.table_point_size = pt;

  Pager pager(&writer, body);
  const auto [top, compare] = summary_parts(q);
  pager.add(top, kTextPt);
  info.sections << tr("Summary");
  if (!compare.items.isEmpty()) {
    pager.add(compare, kTextPt);
    info.sections << tr("Strategies compared");
  }

  // The charts: the app's own, drawn light, each half the page.
  const QString heading = q.result->plans.size() > 1 ? tr("Year by year: %1").arg(QString::fromStdString(np.name))
                                                     : tr("Year by year");
  const QString units_text = units_line(q);
  const ChartPair data = chart_series(plan, r);
  const QString units = showing_real(q) ? tr(" (%1 dollars)").arg(plan.start_year) : QString();
  pager.add_page([&](QPainter& painter) {
    QFont title = painter.font();
    title.setPointSizeF(12.5);
    title.setBold(true);
    painter.setFont(title);
    painter.setPen(QColor(0x1a, 0x1a, 0x1a));
    const double title_h = QFontMetricsF(title, &writer).height() + 6;
    painter.drawText(QRectF(0, 0, body.width(), title_h), Qt::AlignLeft | Qt::AlignTop, heading);
    QFont sub = title;
    sub.setPointSizeF(kTextPt);
    sub.setBold(false);
    painter.setFont(sub);
    painter.setPen(QColor(0x55, 0x55, 0x55));
    const double sub_h = QFontMetricsF(sub, &writer).height() + 8;
    painter.drawText(QRectF(0, title_h, body.width(), sub_h), Qt::AlignLeft | Qt::AlignTop, units_text);

    const double chart_top = title_h + sub_h;
    const double chart_h = (body.height() - chart_top - kChartGap) / 2;
    const QSize size(static_cast<int>(body.width()), static_cast<int>(chart_h));
    const QPalette light = build_theme_palette(false);
    StackedBarChart balances;
    StackedBarChart taxes;
    for (auto* c : {&balances, &taxes}) {
      c->setAttribute(Qt::WA_DontShowOnScreen);
      c->setPalette(light);
      c->resize(size);
    }
    balances.set_data(tr("Balances at the end of each year") + units, data.years, data.balances);
    taxes.set_data(tr("Tax each year") + units, data.years, data.taxes);
    balances.render(&painter, QPoint(0, static_cast<int>(chart_top)), QRegion(), QWidget::DrawWindowBackground);
    taxes.render(&painter, QPoint(0, static_cast<int>(chart_top + chart_h + kChartGap)), QRegion(),
                 QWidget::DrawWindowBackground);
  });
  info.sections << tr("Charts");

  // Every year's figures, then the year's notes.
  pager.new_page();
  for (const auto& t : year_parts(q, &writer, pt)) pager.add(t, pt);
  info.sections << tr("Income and tax") << tr("Spending and balances");
  const Chunked notes = year_notes(r);
  if (!notes.items.isEmpty()) {
    pager.add(notes, pt);
    info.sections << tr("Notes by year");
  }

  auto& pages = pager.pages();
  while (pages.size() > 1 && pages.back().blocks.empty() && !pages.back().custom) pages.pop_back();
  info.pages = static_cast<int>(pages.size());
  info.max_text_width = pager.widest();

  const QString footer = tr("RetireTier %1 · %2 · %3 · A planning estimate, not tax advice.")
                             .arg(QString::fromLatin1(kVersion), QString::fromStdString(np.name),
                                  QDate::currentDate().toString(Qt::ISODate));
  QPainter painter;
  if (!painter.begin(&writer)) return fail(tr("Cannot write the PDF file: %1").arg(path));
  painter.setRenderHint(QPainter::Antialiasing);
  for (std::size_t n = 0; n < pages.size(); ++n) {
    if (n > 0) writer.newPage();
    if (pages[n].custom) pages[n].custom(painter);
    for (const auto& b : pages[n].blocks) {
      painter.save();
      painter.translate(0, b.y);
      QAbstractTextDocumentLayout::PaintContext ctx;
      ctx.palette.setColor(QPalette::Text, QColor(0x1a, 0x1a, 0x1a));
      b.doc->documentLayout()->draw(&painter, ctx);
      painter.restore();
    }
    paint_footer(painter, page, footer, static_cast<int>(n) + 1, static_cast<int>(pages.size()));
  }
  if (!painter.end()) return fail(tr("Cannot write the PDF file: %1").arg(path));
  if (!QFileInfo(path).isFile() || QFileInfo(path).size() == 0) {
    return fail(tr("Cannot write the PDF file: %1").arg(path));
  }
  if (layout_out) *layout_out = std::move(info);
  return true;
}

}  // namespace retiretier::app
