#pragma once

#include <QDialog>
#include <QFutureWatcher>
#include <QPointer>
#include <QTimer>
#include <QWidget>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

#include "plan_session.hpp"
#include "retiretier/best_plan.hpp"

class QLabel;
class QProgressBar;
class QPushButton;
class QTextBrowser;

namespace retiretier::app {

// The summary for an accountant, to read, print or save as a PDF.
class AccountantSummaryDialog : public QDialog {
  Q_OBJECT

 public:
  // print_refused: why printing isn't allowed; empty when it is.
  AccountantSummaryDialog(const QString& html, const QString& print_refused, QWidget* parent = nullptr);
  QTextBrowser* text() const { return text_; }

 private:
  void print();
  QString html_;
  QTextBrowser* text_ = nullptr;
};

// "Find my best plan": searches Social Security ages, conversions and
// withdrawals together for the base plan, on a worker thread and only when
// asked, and says in plain words what the best found does and is worth.
class BestPlanPage : public QWidget {
  Q_OBJECT

 public:
  struct Hooks {
    std::function<QString()> rules_dir;
    std::function<StressOptions()> stress;  // for the check in bad markets
    // Saves the choice as a variant of the open plan: its name, or empty.
    std::function<QString(const PlanChoice&)> save_variant;
    std::function<QString()> print_refused;  // why printing isn't allowed, or empty
  };
  explicit BestPlanPage(Hooks hooks, QWidget* parent = nullptr);
  ~BestPlanPage() override;

  // The base plan of the file on show. `fingerprint` changes when the base
  // plan does: results for another one are marked out of date, and results
  // for another file (`path`) are dropped.
  void set_plan(const QString& path, const NamedPlan& base, std::optional<Decimal> inflation, const QByteArray& fingerprint);
  void clear();  // stops a search and forgets the plan and its results
  void start();
  void stop();

  bool running() const { return watcher_.isRunning(); }
  bool out_of_date() const { return found_ && found_->fingerprint != fingerprint_; }
  const BestPlanResult* result() const { return found_ ? &found_->result : nullptr; }
  QString summary_html() const;  // for the accountant; empty without a result
  QTextBrowser* text() const { return text_; }

 signals:
  void finished();  // a search ended: with a result, an error, or stopped

 private:
  struct Found {
    NamedPlan base;
    std::optional<Decimal> inflation;
    QByteArray fingerprint;
    BestPlanResult result;
    std::vector<std::string> market_check;
    QString rules_dir;
  };
  struct Outcome {
    std::shared_ptr<const Found> found;
    QString error;
    bool stopped = false;
  };
  void done();
  void refresh();
  QString result_html() const;
  void show_summary();
  void save();

  Hooks hooks_;
  QString path_;
  std::optional<NamedPlan> base_;
  std::optional<Decimal> inflation_;
  QByteArray fingerprint_;

  QFutureWatcher<void> watcher_;
  // The job's, read once it is over. Not in the future, which would keep the
  // plan in memory after clear().
  std::shared_ptr<Outcome> outcome_;
  std::shared_ptr<std::atomic<bool>> cancel_;
  std::shared_ptr<std::atomic<std::size_t>> count_;
  bool drop_ = false;  // the plan was cleared or replaced while a search ran
  std::shared_ptr<const Found> found_;
  QString message_;  // an error, or what happened to the last action

  QTimer tick_;
  QLabel* status_ = nullptr;
  QProgressBar* busy_ = nullptr;
  QPushButton *run_ = nullptr, *stop_ = nullptr, *save_ = nullptr, *summary_ = nullptr;
  QTextBrowser* text_ = nullptr;
  QPointer<AccountantSummaryDialog> dialog_;
};

}  // namespace retiretier::app
