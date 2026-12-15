#pragma once

#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QTimer>
#include <memory>
#include <optional>
#include <vector>

#include "retiretier/plan.hpp"
#include "retiretier/strategy_search.hpp"

namespace retiretier::app {

// One run of a plan file: every plan (the base, then its variants) with its
// results, nominal and, when the base plan has inflation, in start-year
// dollars.
struct SessionResult {
  QString path;
  std::vector<NamedPlan> plans;
  std::vector<PlanResult> nominal;
  std::vector<PlanResult> real;  // empty without inflation
  std::optional<Decimal> inflation;  // set when real is filled
  // The base plan's strategy search, when asked for; real alongside real.
  std::optional<SearchResult> search;
  std::optional<SearchResult> search_real;
  qint64 milliseconds = 0;
};

// Runs the plans in a file and runs them again whenever the file is saved.
// Runs happen on a worker thread; a result from a run that a later one has
// replaced is dropped. Signals arrive on the thread that owns the session.
class PlanSession : public QObject {
  Q_OBJECT

 public:
  explicit PlanSession(QString rules_dir, QObject* parent = nullptr);
  ~PlanSession() override;

  void open(const QString& path);
  void set_rules_dir(const QString& dir);
  // Run the strategy search too, now and on every save.
  void set_search(bool on);
  bool search() const { return search_; }
  void rerun();

  const QString& path() const { return path_; }
  const QString& rules_dir() const { return rules_dir_; }
  bool running() const { return watcher_.isRunning(); }

 signals:
  void started();
  void finished(std::shared_ptr<const SessionResult> result);
  void failed(const QString& message);

 private:
  struct Outcome {
    std::shared_ptr<const SessionResult> result;
    QString error;
    int generation = 0;
  };
  void file_changed();
  void watch();
  void done();

  QString rules_dir_;
  QString path_;
  QFileSystemWatcher files_;
  QTimer debounce_;
  QFutureWatcher<Outcome> watcher_;
  int generation_ = 0;
  bool search_ = false;
  bool again_ = false;  // a change arrived while a run was going
};

// Runs a plan file now, on this thread (the worker's job; also for tests).
std::shared_ptr<const SessionResult> run_plan_file(const QString& path, const QString& rules_dir,
                                                   bool search = false);

// Where the rules are, when not given: $RETIRETIER_RULES, then rules/ or
// ../share/retiretier/rules next to the program, then the source tree's
// rules/ (a development build). Empty if none exists.
QString default_rules_dir(const QString& application_dir);

}  // namespace retiretier::app
