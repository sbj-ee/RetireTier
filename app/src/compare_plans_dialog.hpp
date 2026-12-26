#pragma once

#include <QDialog>
#include <QFutureWatcher>
#include <QHash>
#include <QStringList>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "plan_library.hpp"
#include "retiretier/crypto.hpp"
#include "retiretier/plan_comparison.hpp"

class QCheckBox;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QTableWidget;

namespace retiretier::app {

// Plans from different files side by side: tick them on the left, and the
// table shows what each leaves and where they differ. Files are only read.
// Plans run on a worker thread, once each while the window is open.
class ComparePlansDialog : public QDialog {
  Q_OBJECT

 public:
  struct Hooks {
    QString rules_dir;
    // The passphrase that opens an encrypted plan, asking for it if need be;
    // nothing when the user gives up.
    std::function<std::optional<SecureBuffer>(const QString& path, QWidget* parent)> unlock;
    std::function<void()> shows_encrypted;  // an encrypted plan's figures are on show
  };
  // ticked: the plans to start with.
  ComparePlansDialog(const PlanLibrary& library, const QStringList& ticked, Hooks hooks, QWidget* parent = nullptr);
  ~ComparePlansDialog() override;

  bool tick(const QString& path, bool on = true);  // false if it isn't listed
  bool running() const { return watcher_.isRunning(); }
  const std::optional<PlanComparison>& comparison() const { return comparison_; }
  QTableWidget* table() const { return table_; }
  QListWidget* list() const { return list_; }
  QCheckBox* variants() const { return variants_; }
  QLabel* message() const { return message_; }
  QLabel* summary() const { return summary_; }

  void done(int result) override;

 signals:
  void updated();  // the table follows the ticks again

 private:
  struct Loaded {
    std::vector<ComparedPlan> plans;  // the base plan, then its variants
    QString error;
  };
  void changed(QListWidgetItem* item);
  void next();  // runs the next ticked plan that hasn't, or shows the table
  void finished();
  void show_table();

  Hooks hooks_;
  std::vector<PlanEntry> entries_;
  QHash<QString, std::shared_ptr<const Loaded>> loaded_;
  QHash<QString, std::shared_ptr<SecureBuffer>> passphrases_;  // until the plan has run
  QFutureWatcher<void> watcher_;
  std::shared_ptr<Loaded> job_;
  QString job_path_;
  bool closed_ = false;
  std::optional<PlanComparison> comparison_;

  QListWidget* list_ = nullptr;
  QCheckBox *variants_ = nullptr, *differences_ = nullptr;
  QLabel *message_ = nullptr, *summary_ = nullptr, *cautions_ = nullptr;
  QTableWidget* table_ = nullptr;
};

}  // namespace retiretier::app
