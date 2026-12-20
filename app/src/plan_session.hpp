#pragma once

#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QTimer>
#include <memory>
#include <optional>
#include <vector>

#include "retiretier/crypto.hpp"
#include "retiretier/plan.hpp"
#include "retiretier/strategy_search.hpp"
#include "retiretier/stress.hpp"

namespace retiretier::app {

// One run of a plan file: every plan (the base, then its variants) with its
// results, nominal and, when the base plan has inflation, in start-year
// dollars.
// What to stress the plans with, when asked for: everything in a StressSpec
// but the inflation, which is the base plan's (or default_inflation when the
// plan has none).
struct StressOptions {
  QString returns_file;  // data/returns/us-annual.json or one like it
  StressSpec spec;       // stock_share, method, runs, seed, threads
  Decimal default_inflation = Decimal::parse("0.025");
};

// A stress test of every plan in the file, or why it could not run.
struct SessionStress {
  StressSpec spec;  // inflation filled in
  bool plan_inflation = false;  // spec.inflation is the plan's own
  int history_first = 0, history_last = 0;
  StressResult result;
  std::vector<StressPlanSummary> summary;
};

struct SessionResult {
  QString path;
  bool encrypted = false;
  std::vector<NamedPlan> plans;
  std::vector<PlanResult> nominal;
  std::vector<PlanResult> real;  // empty without inflation
  std::optional<Decimal> inflation;  // set when real is filled
  // The base plan's strategy search, when asked for; real alongside real.
  std::optional<SearchResult> search;
  std::optional<SearchResult> search_real;
  // The stress test, when asked for: its result or why it could not run
  // (the plans themselves ran).
  std::optional<SessionStress> stress;
  QString stress_error;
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

  void open(const QString& path, std::optional<SecureBuffer> passphrase = std::nullopt);
  void set_passphrase(SecureBuffer passphrase);
  void clear_passphrase();
  void pause_watching();
  void resume_watching();
  void set_rules_dir(const QString& dir);
  // Run the strategy search too, now and on every save.
  void set_search(bool on);
  bool search() const { return search_; }
  // Stress the plans too, now and on every save; nullopt turns it off.
  void set_stress(std::optional<StressOptions> options);
  bool stress() const { return stress_.has_value(); }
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
  std::optional<StressOptions> stress_;
  bool again_ = false;  // a change arrived while a run was going
  bool paused_ = false;
  std::optional<SecureBuffer> passphrase_;
};

// Runs a plan file now, on this thread (the worker's job; also for tests).
std::shared_ptr<const SessionResult> run_plan_file(const QString& path, const QString& rules_dir,
                                                   bool search = false, const StressOptions* stress = nullptr,
                                                   const SecureBuffer* passphrase = nullptr);

// Where the rules are, when not given: $RETIRETIER_RULES, then rules/ or
// ../share/retiretier/rules next to the program, then the install
// prefix's share/retiretier/rules, then the source tree's rules/ (a
// development build). Empty if none exists.
QString default_rules_dir(const QString& application_dir);

// The market history for stress tests, found the same way:
// $RETIRETIER_RETURNS, then data/returns/us-annual.json or
// ../share/retiretier/data/returns/us-annual.json next to the program, then
// the install prefix's, then the source tree's. Empty if none exists.
QString default_returns_file(const QString& application_dir);

}  // namespace retiretier::app
