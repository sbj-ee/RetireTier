#pragma once

#include <QByteArray>
#include <QFutureWatcher>
#include <QString>
#include <QWidget>
#include <functional>
#include <memory>
#include <optional>

#include "retiretier/claiming.hpp"

class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;

namespace retiretier::app {

// "Claiming ages": what each choice of Social Security ages leaves, for the
// base plan. One grid for a survivor (their own claiming age against the age
// they start the survivor benefit), one for everyone's claiming ages. Runs on
// a worker thread, only when asked.
class ClaimingPage : public QWidget {
  Q_OBJECT

 public:
  struct Found {
    Plan plan;
    std::optional<Decimal> inflation;
    QByteArray fingerprint;
    ClaimingSpec spec;
    std::optional<SurvivorAges> survivor;  // when there is a survivor benefit to time
    std::optional<ClaimingResult> own;     // not for one survivor: the grid above has it all
  };

  struct Hooks {
    std::function<QString()> rules_dir;
    // Saves the ages as a variant of the open plan, the survivor's only when
    // it changes: the variant's name, or empty.
    std::function<QString(const QString& name, const std::vector<AgeYM>& claim_ages, const std::optional<AgeYM>& survivor_age)>
        save_variant;
  };
  explicit ClaimingPage(Hooks hooks, QWidget* parent = nullptr);
  ~ClaimingPage() override;

  // The base plan of the file on show. A comparison of another base plan
  // (`fingerprint`) is marked out of date, and one of another file dropped.
  void set_plan(const QString& path, const Plan& base, std::optional<Decimal> inflation, const QByteArray& fingerprint);
  void clear();  // forgets the plan and its results
  void start();

  bool running() const { return watcher_.isRunning(); }
  bool out_of_date() const { return found_ && found_->fingerprint != fingerprint_; }
  const Found* result() const { return found_.get(); }

 signals:
  void finished();

 protected:
  void changeEvent(QEvent* event) override;

 private:
  struct Outcome {
    std::shared_ptr<const Found> found;
    QString error;
  };
  // A grid with its heading, how to read it, and what it says.
  struct Grid {
    QWidget* box = nullptr;
    QLabel *title = nullptr, *axes = nullptr, *summary = nullptr, *detail = nullptr;
    QTableWidget* table = nullptr;
    QPushButton* save = nullptr;
    QString label;               // of the chosen box
  };
  void make_grid(Grid& grid, const QString& name, QWidget* parent);
  void choose(Grid& grid);  // shows what is behind the chosen box
  void save(Grid& grid);
  void done();
  void refresh();
  void show_result();
  void show_grid(Grid& grid, const ClaimingResult& result, const std::vector<AgeYM>& rows, const std::vector<AgeYM>& columns,
                 const std::vector<AgeYM>& plan_ages, const std::function<QString(const ClaimingRun&)>& label);
  int horizon() const;

  Hooks hooks_;
  QString path_;
  std::optional<Plan> base_;
  std::optional<Decimal> inflation_;
  QByteArray fingerprint_;

  QFutureWatcher<void> watcher_;
  std::shared_ptr<Outcome> outcome_;  // the job's, read once it is over
  bool drop_ = false;  // the plan was cleared or replaced while it ran
  std::shared_ptr<const Found> found_;
  QString error_;
  QString message_;  // what happened to the last save

  QLabel *status_ = nullptr, *key_ = nullptr, *year_label_ = nullptr;
  QPushButton* run_ = nullptr;
  QComboBox* year_ = nullptr;
  QWidget* results_ = nullptr;
  Grid survivor_, own_;
};

}  // namespace retiretier::app
