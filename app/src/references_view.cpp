#include "references_view.hpp"

#include <QAbstractItemView>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTableWidget>
#include <QTextBrowser>
#include <QVBoxLayout>

namespace retiretier::app {

namespace {

QString join_years(const std::vector<int>& years) {
  QStringList list;
  for (int y : years) list.append(QString::number(y));
  return list.isEmpty() ? QStringLiteral("—") : list.join(QStringLiteral(", "));
}

QString html_escape(const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); }

}  // namespace

ReferencesView::ReferencesView(QWidget* parent) : QWidget(parent) {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(8, 8, 8, 8);
  layout->setSpacing(8);

  auto* packs_heading = new QLabel(tr("Loaded Rule Packs"), this);
  QFont heading_font = packs_heading->font();
  heading_font.setBold(true);
  packs_heading->setFont(heading_font);
  layout->addWidget(packs_heading);

  packs_table_ = new QTableWidget(0, 5, this);
  packs_table_->setObjectName(QStringLiteral("rule_packs_table"));
  packs_table_->setHorizontalHeaderLabels(
      {tr("Jurisdiction"), tr("Published years"), tr("Pending / partial"), tr("Last verified"), tr("Status")});
  packs_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  packs_table_->setSelectionBehavior(QAbstractItemView::SelectRows);
  packs_table_->setSelectionMode(QAbstractItemView::SingleSelection);
  packs_table_->verticalHeader()->hide();
  packs_table_->horizontalHeader()->setStretchLastSection(true);
  packs_table_->setMaximumHeight(110);
  layout->addWidget(packs_table_);

  warnings_label_ = new QLabel(this);
  warnings_label_->setObjectName(QStringLiteral("references_warnings_label"));
  warnings_label_->setWordWrap(true);
  warnings_label_->setMargin(6);
  warnings_label_->setStyleSheet(
      QStringLiteral("QLabel { background: #fff3cd; color: #5c3c00; border: 1px solid #e6c25b; border-radius: 4px; }"));
  warnings_label_->hide();
  layout->addWidget(warnings_label_);

  auto* filter_row = new QHBoxLayout;
  filter_row->setSpacing(8);
  search_edit_ = new QLineEdit(this);
  search_edit_->setObjectName(QStringLiteral("citations_search"));
  search_edit_->setPlaceholderText(tr("Search official citations (IRS Rev. Proc., IRC, CMS, SSA, WI DOR, rule ID)…"));
  search_edit_->setClearButtonEnabled(true);
  filter_row->addWidget(search_edit_, 2);

  jurisdiction_filter_ = new QComboBox(this);
  jurisdiction_filter_->setObjectName(QStringLiteral("citations_jurisdiction_filter"));
  jurisdiction_filter_->addItem(tr("All jurisdictions"), QString{});
  filter_row->addWidget(jurisdiction_filter_);
  // Let the filter row shrink with the window instead of setting its minimum width.
  jurisdiction_filter_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  jurisdiction_filter_->setMinimumContentsLength(10);

  topic_filter_ = new QComboBox(this);
  topic_filter_->setObjectName(QStringLiteral("citations_topic_filter"));
  topic_filter_->addItem(tr("All topics"), QString{});
  filter_row->addWidget(topic_filter_);
  topic_filter_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  topic_filter_->setMinimumContentsLength(10);

  count_label_ = new QLabel(this);
  filter_row->addWidget(count_label_);
  layout->addLayout(filter_row);

  auto* splitter = new QSplitter(Qt::Vertical, this);
  citations_table_ = new QTableWidget(0, 6, splitter);
  citations_table_->setObjectName(QStringLiteral("citations_table"));
  citations_table_->setHorizontalHeaderLabels(
      {tr("Topic"), tr("Jurisdiction"), tr("Rule year"), tr("Document / Title"), tr("Publisher"), tr("Verified")});
  citations_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  citations_table_->setSelectionBehavior(QAbstractItemView::SelectRows);
  citations_table_->setSelectionMode(QAbstractItemView::SingleSelection);
  citations_table_->setAlternatingRowColors(true);
  citations_table_->verticalHeader()->hide();
  citations_table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);

  auto* detail_box = new QWidget(splitter);
  auto* detail_layout = new QVBoxLayout(detail_box);
  detail_layout->setContentsMargins(0, 0, 0, 0);
  detail_layout->setSpacing(4);

  auto* detail_bar = new QHBoxLayout;
  auto* detail_heading = new QLabel(tr("Citation Details (offline — links are never fetched automatically)"), detail_box);
  detail_heading->setWordWrap(true);
  detail_heading->setFont(heading_font);
  detail_bar->addWidget(detail_heading, 1);
  copy_url_button_ = new QPushButton(tr("Copy reference URL"), detail_box);
  copy_url_button_->setObjectName(QStringLiteral("copy_citation_url_button"));
  copy_url_button_->setEnabled(false);
  detail_bar->addWidget(copy_url_button_);
  detail_layout->addLayout(detail_bar);

  detail_view_ = new QTextBrowser(detail_box);
  detail_view_->setObjectName(QStringLiteral("citation_detail_view"));
  detail_view_->setOpenExternalLinks(false);
  detail_view_->setOpenLinks(false);
  detail_layout->addWidget(detail_view_, 1);

  splitter->addWidget(citations_table_);
  splitter->addWidget(detail_box);
  splitter->setStretchFactor(0, 3);
  splitter->setStretchFactor(1, 2);
  layout->addWidget(splitter, 1);

  connect(search_edit_, &QLineEdit::textChanged, this, [this] { apply_filter(); });
  connect(jurisdiction_filter_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { apply_filter(); });
  connect(topic_filter_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { apply_filter(); });
  connect(citations_table_, &QTableWidget::itemSelectionChanged, this, [this] { show_selected_detail(); });
  connect(copy_url_button_, &QPushButton::clicked, this, [this] {
    if (!current_url_.isEmpty() && QApplication::clipboard()) {
      QApplication::clipboard()->setText(current_url_);
    }
  });
}

void ReferencesView::set_data(const CitationCatalog& catalog, const RuleFreshnessSummary& freshness) {
  catalog_ = catalog;

  // Populate rule packs table.
  packs_table_->setRowCount(static_cast<int>(freshness.packs.size()));
  for (int row = 0; row < static_cast<int>(freshness.packs.size()); ++row) {
    const auto& p = freshness.packs[static_cast<std::size_t>(row)];
    std::vector<int> non_pub = p.pending_years;
    non_pub.insert(non_pub.end(), p.partial_years.begin(), p.partial_years.end());
    QString status_text = QString::fromStdString(p.latest_status.empty() ? "unknown" : p.latest_status);
    if (!p.pending_years.empty()) status_text += tr(" (%1 pending)").arg(join_years(p.pending_years));
    if (!p.status_note.empty()) status_text += QStringLiteral(" — ") + QString::fromStdString(p.status_note);

    packs_table_->setItem(row, 0, new QTableWidgetItem(QString::fromStdString(p.jurisdiction)));
    packs_table_->setItem(row, 1, new QTableWidgetItem(join_years(p.published_years)));
    packs_table_->setItem(row, 2, new QTableWidgetItem(join_years(non_pub)));
    packs_table_->setItem(
        row, 3,
        new QTableWidgetItem(p.latest_retrieved_date.empty() ? QStringLiteral("—")
                                                             : QString::fromStdString(p.latest_retrieved_date)));
    packs_table_->setItem(row, 4, new QTableWidgetItem(status_text));
  }
  packs_table_->resizeColumnsToContents();
  packs_table_->horizontalHeader()->setStretchLastSection(true);

  if (freshness.has_warnings()) {
    QStringList lines;
    for (const auto& w : freshness.warnings) {
      lines.append(QStringLiteral("• ") + QString::fromStdString(w.message));
    }
    warnings_label_->setText(tr("Stale-rule warnings:\n%1").arg(lines.join(QLatin1Char('\n'))));
    warnings_label_->show();
  } else {
    warnings_label_->clear();
    warnings_label_->hide();
  }

  // Rebuild jurisdiction and topic filter dropdowns cleanly.
  const QString prev_jur = jurisdiction_filter_->currentData().toString();
  const QString prev_topic = topic_filter_->currentData().toString();
  jurisdiction_filter_->blockSignals(true);
  topic_filter_->blockSignals(true);
  jurisdiction_filter_->clear();
  jurisdiction_filter_->addItem(tr("All jurisdictions"), QString{});
  for (const auto& j : catalog_.jurisdictions()) {
    const QString qj = QString::fromStdString(j);
    jurisdiction_filter_->addItem(qj, qj);
  }
  const int ji = jurisdiction_filter_->findData(prev_jur);
  jurisdiction_filter_->setCurrentIndex(ji >= 0 ? ji : 0);

  topic_filter_->clear();
  topic_filter_->addItem(tr("All topics"), QString{});
  for (const auto& t : catalog_.topics()) {
    const QString qt = QString::fromStdString(t);
    topic_filter_->addItem(qt, qt);
  }
  const int ti = topic_filter_->findData(prev_topic);
  topic_filter_->setCurrentIndex(ti >= 0 ? ti : 0);

  jurisdiction_filter_->blockSignals(false);
  topic_filter_->blockSignals(false);

  apply_filter();
}

void ReferencesView::clear_data() {
  catalog_ = {};
  visible_.clear();
  packs_table_->setRowCount(0);
  citations_table_->setRowCount(0);
  warnings_label_->clear();
  warnings_label_->hide();
  detail_view_->clear();
  count_label_->clear();
  current_url_.clear();
  copy_url_button_->setEnabled(false);
}

int ReferencesView::visible_citation_count() const { return citations_table_->rowCount(); }

void ReferencesView::apply_filter() {
  const std::string q = search_edit_->text().trimmed().toStdString();
  const std::string jur = jurisdiction_filter_->currentData().toString().toStdString();
  const std::string topic = topic_filter_->currentData().toString().toStdString();

  visible_ = catalog_.filter(q, jur, topic);
  citations_table_->setRowCount(static_cast<int>(visible_.size()));
  for (int row = 0; row < static_cast<int>(visible_.size()); ++row) {
    const CitationEntry* e = visible_[static_cast<std::size_t>(row)];
    QString doc_title = QString::fromStdString(e->document_id);
    if (!e->title.empty()) {
      if (!doc_title.isEmpty()) doc_title += QStringLiteral(" — ");
      doc_title += QString::fromStdString(e->title);
    }
    auto* topic_item = new QTableWidgetItem(QString::fromStdString(e->topic));
    topic_item->setData(Qt::UserRole, QString::fromStdString(e->ref_id));
    citations_table_->setItem(row, 0, topic_item);
    citations_table_->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(e->jurisdiction)));
    citations_table_->setItem(row, 2, new QTableWidgetItem(QString::number(e->tax_year)));
    citations_table_->setItem(row, 3, new QTableWidgetItem(doc_title));
    citations_table_->setItem(row, 4, new QTableWidgetItem(QString::fromStdString(e->publisher)));
    citations_table_->setItem(row, 5, new QTableWidgetItem(QString::fromStdString(e->retrieved)));
  }
  count_label_->setText(tr("%1 of %2 citations").arg(visible_.size()).arg(catalog_.entries.size()));

  if (!visible_.empty()) {
    citations_table_->selectRow(0);
    show_selected_detail();
  } else {
    detail_view_->setPlainText(tr("No citations match the current filter."));
    current_url_.clear();
    copy_url_button_->setEnabled(false);
  }
}

void ReferencesView::show_selected_detail() {
  const int row = citations_table_->currentRow();
  if (row < 0 || static_cast<std::size_t>(row) >= visible_.size()) {
    detail_view_->clear();
    current_url_.clear();
    copy_url_button_->setEnabled(false);
    return;
  }
  const CitationEntry& e = *visible_[static_cast<std::size_t>(row)];
  current_url_ = QString::fromStdString(e.url);
  copy_url_button_->setEnabled(!current_url_.isEmpty());

  QStringList rules;
  for (const auto& r : e.rule_ids) rules.append(QString::fromStdString(r));

  QString html;
  html += QStringLiteral("<b>%1</b> (%2 %3)<br/>")
              .arg(html_escape(e.title.empty() ? e.document_id : e.title), html_escape(e.jurisdiction),
                   QString::number(e.tax_year));
  if (!e.document_id.empty()) {
    html += QStringLiteral("<b>Document:</b> %1<br/>").arg(html_escape(e.document_id));
  }
  if (!e.publisher.empty()) {
    html += QStringLiteral("<b>Publisher:</b> %1<br/>").arg(html_escape(e.publisher));
  }
  if (!e.locator.empty()) {
    html += QStringLiteral("<b>Section / Locator:</b> %1<br/>").arg(html_escape(e.locator));
  }
  if (!e.published.empty() || !e.retrieved.empty()) {
    html += QStringLiteral("<b>Published:</b> %1 &nbsp;&nbsp; <b>Verified:</b> %2<br/>")
                .arg(e.published.empty() ? QStringLiteral("—") : html_escape(e.published),
                     e.retrieved.empty() ? QStringLiteral("—") : html_escape(e.retrieved));
  }
  if (!e.url.empty()) {
    html += QStringLiteral("<b>Official URL:</b> <code>%1</code><br/>").arg(html_escape(e.url));
  }
  if (!rules.isEmpty()) {
    html += QStringLiteral("<b>Used by rules (%1):</b> <code>%2</code>")
                .arg(rules.size())
                .arg(rules.join(QStringLiteral(", ")).toHtmlEscaped());
  }
  detail_view_->setHtml(html);
}

bool ReferencesView::focus_citation(const QString& jurisdiction, int tax_year, const QString& ref_id) {
  // Clear filters so the target citation is guaranteed to be visible.
  search_edit_->clear();
  jurisdiction_filter_->setCurrentIndex(0);
  topic_filter_->setCurrentIndex(0);

  const std::string jur = jurisdiction.toStdString();
  const std::string rid = ref_id.toStdString();
  for (int row = 0; row < static_cast<int>(visible_.size()); ++row) {
    const CitationEntry* e = visible_[static_cast<std::size_t>(row)];
    if (e->jurisdiction == jur && e->tax_year == tax_year && e->ref_id == rid) {
      citations_table_->selectRow(row);
      citations_table_->scrollToItem(citations_table_->item(row, 0));
      show_selected_detail();
      return true;
    }
  }
  return false;
}

}  // namespace retiretier::app
