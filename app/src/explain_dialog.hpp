#pragma once

#include <QDialog>

#include "retiretier/citations.hpp"

class QLabel;
class QListWidget;
class QPushButton;
class QTableWidget;

namespace retiretier::app {

// Click-to-explain inspector dialog showing the calculated value, step-by-step
// breakdown with that year's numbers, active rule year, and official citations
// with a direct jump to the References tab.
class ExplainDialog : public QDialog {
  Q_OBJECT

 public:
  explicit ExplainDialog(const CalculationExplanation& explanation, QWidget* parent = nullptr);

  const CalculationExplanation& explanation() const { return explanation_; }
  QLabel* title_label() const { return title_label_; }
  QLabel* value_label() const { return value_label_; }
  QLabel* rule_year_label() const { return rule_year_label_; }
  QTableWidget* steps_table() const { return steps_table_; }
  QListWidget* citations_list() const { return citations_list_; }
  QPushButton* view_in_references_button() const { return view_in_refs_button_; }

 signals:
  void jump_to_citation(const QString& jurisdiction, int tax_year, const QString& ref_id);

 private:
  void emit_selected_citation();

  CalculationExplanation explanation_;
  QLabel* title_label_ = nullptr;
  QLabel* value_label_ = nullptr;
  QLabel* rule_year_label_ = nullptr;
  QTableWidget* steps_table_ = nullptr;
  QListWidget* citations_list_ = nullptr;
  QPushButton* view_in_refs_button_ = nullptr;
  QPushButton* copy_url_button_ = nullptr;
};

}  // namespace retiretier::app
