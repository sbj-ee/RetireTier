#include "explain_dialog.hpp"

#include <QAbstractItemView>
#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace retiretier::app {

ExplainDialog::ExplainDialog(const CalculationExplanation& explanation, QWidget* parent)
    : QDialog(parent), explanation_(explanation) {
  setWindowTitle(QString::fromStdString(explanation_.title));
  resize(680, 520);

  auto* layout = new QVBoxLayout(this);
  layout->setSpacing(10);

  // Header: title + calculated value.
  auto* header = new QHBoxLayout;
  title_label_ = new QLabel(QString::fromStdString(explanation_.title), this);
  QFont title_font = title_label_->font();
  title_font.setPointSize(title_font.pointSize() + 2);
  title_font.setBold(true);
  title_label_->setFont(title_font);
  header->addWidget(title_label_, 1);

  value_label_ = new QLabel(QString::fromStdString(explanation_.formatted_value), this);
  QFont val_font = value_label_->font();
  val_font.setPointSize(val_font.pointSize() + 3);
  val_font.setBold(true);
  value_label_->setFont(val_font);
  header->addWidget(value_label_);
  layout->addLayout(header);

  rule_year_label_ = new QLabel(QString::fromStdString(explanation_.rule_year_note), this);
  rule_year_label_->setStyleSheet(QStringLiteral("color: #495057;"));
  layout->addWidget(rule_year_label_);

  if (!explanation_.formula_summary.empty()) {
    auto* formula = new QLabel(QString::fromStdString(explanation_.formula_summary), this);
    formula->setWordWrap(true);
    layout->addWidget(formula);
  }

  auto* steps_heading = new QLabel(tr("Calculation Breakdown"), this);
  QFont bold = steps_heading->font();
  bold.setBold(true);
  steps_heading->setFont(bold);
  layout->addWidget(steps_heading);

  steps_table_ = new QTableWidget(static_cast<int>(explanation_.steps.size()), 3, this);
  steps_table_->setHorizontalHeaderLabels({tr("Component"), tr("Amount"), tr("Notes")});
  steps_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  steps_table_->setSelectionMode(QAbstractItemView::NoSelection);
  steps_table_->setAlternatingRowColors(true);
  steps_table_->verticalHeader()->hide();
  for (int i = 0; i < static_cast<int>(explanation_.steps.size()); ++i) {
    const auto& st = explanation_.steps[static_cast<std::size_t>(i)];
    steps_table_->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(st.label)));
    auto* val_item = new QTableWidgetItem(QString::fromStdString(st.value));
    val_item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    steps_table_->setItem(i, 1, val_item);
    steps_table_->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(st.detail)));
  }
  steps_table_->resizeColumnsToContents();
  steps_table_->horizontalHeader()->setStretchLastSection(true);
  layout->addWidget(steps_table_, 2);

  auto* cit_heading = new QLabel(tr("Official Citations"), this);
  cit_heading->setFont(bold);
  layout->addWidget(cit_heading);

  citations_list_ = new QListWidget(this);
  for (const auto& c : explanation_.citations) {
    QString text = QString::fromStdString(c.document_id.empty() ? c.title : c.document_id);
    if (!c.title.empty() && !c.document_id.empty() && c.title != c.document_id) {
      text += QStringLiteral(" â ") + QString::fromStdString(c.title);
    }
    text += QStringLiteral(" (%1 %2)").arg(QString::fromStdString(c.jurisdiction)).arg(c.tax_year);
    if (!c.locator.empty()) {
      text += QStringLiteral("\n  ") + QString::fromStdString(c.locator);
    }
    auto* item = new QListWidgetItem(text, citations_list_);
    item->setData(Qt::UserRole, QString::fromStdString(c.jurisdiction));
    item->setData(Qt::UserRole + 1, c.tax_year);
    item->setData(Qt::UserRole + 2, QString::fromStdString(c.ref_id));
    item->setData(Qt::UserRole + 3, QString::fromStdString(c.url));
  }
  if (explanation_.citations.empty()) {
    auto* empty_item = new QListWidgetItem(tr("No jurisdiction-specific statutory citation applies to this balance."),
                                           citations_list_);
    empty_item->setFlags(Qt::NoItemFlags);
  } else {
    citations_list_->setCurrentRow(0);
  }
  layout->addWidget(citations_list_, 1);

  auto* buttons = new QHBoxLayout;
  view_in_refs_button_ = new QPushButton(tr("View in References"), this);
  view_in_refs_button_->setEnabled(!explanation_.citations.empty());
  buttons->addWidget(view_in_refs_button_);

  copy_url_button_ = new QPushButton(tr("Copy URL"), this);
  copy_url_button_->setEnabled(!explanation_.citations.empty());
  buttons->addWidget(copy_url_button_);

  buttons->addStretch(1);
  auto* close_btn = new QPushButton(tr("Close"), this);
  close_btn->setDefault(true);
  buttons->addWidget(close_btn);
  layout->addLayout(buttons);

  connect(view_in_refs_button_, &QPushButton::clicked, this, [this] { emit_selected_citation(); });
  connect(citations_list_, &QListWidget::itemDoubleClicked, this, [this] { emit_selected_citation(); });
  connect(copy_url_button_, &QPushButton::clicked, this, [this] {
    if (auto* item = citations_list_->currentItem()) {
      const QString url = item->data(Qt::UserRole + 3).toString();
      if (!url.isEmpty() && QApplication::clipboard()) {
        QApplication::clipboard()->setText(url);
      }
    }
  });
  connect(close_btn, &QPushButton::clicked, this, &QDialog::accept);
}

void ExplainDialog::emit_selected_citation() {
  auto* item = citations_list_->currentItem();
  if (!item) return;
  const QString jur = item->data(Qt::UserRole).toString();
  const int yr = item->data(Qt::UserRole + 1).toInt();
  const QString ref_id = item->data(Qt::UserRole + 2).toString();
  if (jur.isEmpty() || ref_id.isEmpty()) return;
  emit jump_to_citation(jur, yr, ref_id);
  accept();
}

}  // namespace retiretier::app
