#pragma once

#include <QString>
#include <QStringList>

#include "plan_session.hpp"

namespace retiretier::app {

// What a PDF report shows: one plan of a run (its summary, charts and
// year-by-year figures) and the strategies compared, in nominal or
// start-year dollars, as the window shows them.
struct PdfReportRequest {
  const SessionResult* result = nullptr;
  int selected = 0;   // index into result->plans
  bool real = false;  // start-year dollars (needs result->real)
};

// How the report was laid out, for tests: every text section fits the page
// width when max_text_width <= body_width.
struct PdfReportLayout {
  int pages = 0;
  double body_width = 0;      // the printable width, in 1/96 inch
  double max_text_width = 0;  // the widest text section's natural width
  double table_point_size = 0;  // the year-by-year tables' font size
  QStringList sections;       // the headings, in order
};

// The summary page and the year-by-year tables as HTML (QTextDocument's
// subset), for tests.
QString pdf_summary_html(const PdfReportRequest& request);
QStringList pdf_year_tables_html(const PdfReportRequest& request);

// Writes the report as a landscape US Letter PDF: the summary and the
// strategies compared, the balances and tax charts, then every year's
// figures in two tables, each sized to the page width, with its header
// repeated on every page, and the year's notes. Returns false with a reason
// in *error_out when it cannot.
bool write_pdf_report(const QString& path, const PdfReportRequest& request, QString* error_out = nullptr,
                      PdfReportLayout* layout_out = nullptr);

// The Summary tab's notes for a plan's results (IRMAA unknown, projected
// rules, the estate tax warning and so on).
QStringList plan_summary_notes(const PlanResult& r, bool real);

}  // namespace retiretier::app
