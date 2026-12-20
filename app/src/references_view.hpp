#pragma once

#include <QWidget>
#include <vector>

#include "retiretier/citations.hpp"

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QTextBrowser;

namespace retiretier::app {

// Dedicated References tab: shows loaded rule packs, active stale-rule
// warnings, and a searchable/filterable offline catalog of official tax,
// Medicare/IRMAA, Social Security, and state citations from rules/.
class ReferencesView : public QWidget {
  Q_OBJECT

 public:
  explicit ReferencesView(QWidget* parent = nullptr);

  void set_data(const CitationCatalog& catalog, const RuleFreshnessSummary& freshness);
  void clear_data();

  // Resets filters if needed and selects the matching citation row.
  // Returns true if found and selected.
  bool focus_citation(const QString& jurisdiction, int tax_year, const QString& ref_id);

  // Accessors for headless tests.
  QTableWidget* packs_table() const { return packs_table_; }
  QTableWidget* citations_table() const { return citations_table_; }
  QLineEdit* search_edit() const { return search_edit_; }
  QComboBox* jurisdiction_filter() const { return jurisdiction_filter_; }
  QComboBox* topic_filter() const { return topic_filter_; }
  QLabel* warnings_label() const { return warnings_label_; }
  QTextBrowser* detail_view() const { return detail_view_; }
  int visible_citation_count() const;

 private:
  void apply_filter();
  void show_selected_detail();

  CitationCatalog catalog_;
  std::vector<const CitationEntry*> visible_;

  QTableWidget* packs_table_ = nullptr;
  QLabel* warnings_label_ = nullptr;
  QLineEdit* search_edit_ = nullptr;
  QComboBox* jurisdiction_filter_ = nullptr;
  QComboBox* topic_filter_ = nullptr;
  QLabel* count_label_ = nullptr;
  QTableWidget* citations_table_ = nullptr;
  QTextBrowser* detail_view_ = nullptr;
  QPushButton* copy_url_button_ = nullptr;
  QString current_url_;
};

}  // namespace retiretier::app
