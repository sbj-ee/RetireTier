#include "plan_session.hpp"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QtConcurrent/QtConcurrentRun>
#include <exception>
#include <fstream>
#include <nlohmann/json.hpp>

#include "retiretier/real_dollars.hpp"

namespace retiretier::app {

std::shared_ptr<const SessionResult> run_plan_file(const QString& path, const QString& rules_dir, bool search,
                                                   const StressOptions* stress, const SecureBuffer* passphrase) {
  QElapsedTimer clock;
  clock.start();
  bool was_encrypted = false;
  SecureBuffer plaintext = read_plan_file(QFile::encodeName(path).toStdString(), passphrase, &was_encrypted);
  nlohmann::json doc = parse_plan_json(plaintext, was_encrypted);
  plaintext.clear();
  auto out = std::make_shared<SessionResult>();
  out->path = path;
  out->encrypted = was_encrypted;
  out->plans = plans_from_json(doc);
  RulesCache cache(QFile::encodeName(rules_dir).toStdString());
  for (const auto& np : out->plans) out->nominal.push_back(run_plan(np.plan, cache));
  const Decimal inflation = plan_inflation(out->plans.front().plan);
  if (!inflation.is_zero()) {
    out->inflation = inflation;
    for (std::size_t i = 0; i < out->plans.size(); ++i) {
      out->real.push_back(to_start_year_dollars(out->plans[i].plan, out->nominal[i], inflation));
    }
  }
  if (search) {
    // The base plan: variants are set by hand, and the search replaces their settings.
    SearchSpec spec;
    out->search = search_strategies(out->plans.front().plan, spec, cache);
    if (out->inflation) {
      spec.inflation = out->inflation;
      out->search_real = search_strategies(out->plans.front().plan, spec, cache);
    }
  }
  if (stress) {
    // The plans ran; a stress test that cannot run says why on its own tab.
    try {
      SessionStress s;
      s.spec = stress->spec;
      s.plan_inflation = !inflation.is_zero();
      s.spec.inflation = s.plan_inflation ? inflation : stress->default_inflation;
      if (s.spec.method == StressSpec::Method::Parametric) {
        s.result = run_parametric_monte_carlo(out->plans, s.spec, QFile::encodeName(rules_dir).toStdString());
      } else {
        if (stress->returns_file.isEmpty()) {
          throw std::runtime_error("no market history file (data/returns/us-annual.json) found");
        }
        const ReturnHistory history = load_return_history(QFile::encodeName(stress->returns_file).toStdString());
        s.history_first = history.years.front().year;
        s.history_last = history.years.back().year;
        s.result = run_stress(out->plans, history, s.spec, QFile::encodeName(rules_dir).toStdString());
      }
      s.summary = summarize_stress(s.result);
      out->stress = std::move(s);
    } catch (const std::exception& e) {
      out->stress_error = QString::fromStdString(e.what());
    }
  }
  out->milliseconds = clock.elapsed();
  return out;
}

QString default_rules_dir(const QString& application_dir) {
  const auto usable = [](const QString& d) {
    return !d.isEmpty() && QFileInfo(QDir(d).filePath(QStringLiteral("us-federal"))).isDir();
  };
  const QString env = qEnvironmentVariable("RETIRETIER_RULES");
  if (usable(env)) return QDir(env).absolutePath();
  for (const QString& rel : {QStringLiteral("rules"), QStringLiteral("../share/retiretier/rules"),
                             QStringLiteral("../Resources/rules")}) {
    const QString d = QDir(application_dir).filePath(rel);
    if (usable(d)) return QDir(d).absolutePath();
  }
#ifdef RETIRETIER_DATA_DIR
  const QString installed = QStringLiteral(RETIRETIER_DATA_DIR "/rules");
  if (usable(installed)) return installed;
#endif
#ifdef RETIRETIER_SOURCE_DIR
  const QString source = QStringLiteral(RETIRETIER_SOURCE_DIR "/rules");
  if (usable(source)) return source;
#endif
  return {};
}

QString default_returns_file(const QString& application_dir) {
  const auto usable = [](const QString& f) { return !f.isEmpty() && QFileInfo(f).isFile(); };
  const QString env = qEnvironmentVariable("RETIRETIER_RETURNS");
  if (usable(env)) return QFileInfo(env).absoluteFilePath();
  for (const QString& rel : {QStringLiteral("data/returns/us-annual.json"),
                             QStringLiteral("../share/retiretier/data/returns/us-annual.json"),
                             QStringLiteral("../Resources/data/returns/us-annual.json")}) {
    const QString f = QDir(application_dir).filePath(rel);
    if (usable(f)) return QFileInfo(f).absoluteFilePath();
  }
#ifdef RETIRETIER_DATA_DIR
  const QString installed = QStringLiteral(RETIRETIER_DATA_DIR "/data/returns/us-annual.json");
  if (usable(installed)) return installed;
#endif
#ifdef RETIRETIER_SOURCE_DIR
  const QString source = QStringLiteral(RETIRETIER_SOURCE_DIR "/data/returns/us-annual.json");
  if (usable(source)) return source;
#endif
  return {};
}

PlanSession::PlanSession(QString rules_dir, QObject* parent) : QObject(parent), rules_dir_(std::move(rules_dir)) {
  // Editors save in bursts (write, rename, touch): wait for quiet.
  debounce_.setSingleShot(true);
  debounce_.setInterval(150);
  connect(&debounce_, &QTimer::timeout, this, [this] {
    watch();
    rerun();
  });
  connect(&files_, &QFileSystemWatcher::fileChanged, this, [this] { file_changed(); });
  // A save by rename replaces the file: watch the folder too, to see it come back.
  connect(&files_, &QFileSystemWatcher::directoryChanged, this, [this] {
    if (!path_.isEmpty() && !files_.files().contains(path_) && QFileInfo::exists(path_)) file_changed();
  });
  connect(&watcher_, &QFutureWatcher<Outcome>::finished, this, [this] { done(); });
}

PlanSession::~PlanSession() {
  watcher_.waitForFinished();
  clear_passphrase();
}

void PlanSession::open(const QString& path, std::optional<SecureBuffer> passphrase) {
  path_ = QFileInfo(path).absoluteFilePath();
  paused_ = false;
  if (passphrase) {
    passphrase_ = std::move(*passphrase);
  } else {
    clear_passphrase();
  }
  if (!files_.files().isEmpty()) files_.removePaths(files_.files());
  if (!files_.directories().isEmpty()) files_.removePaths(files_.directories());
  watch();
  rerun();
}

void PlanSession::set_passphrase(SecureBuffer passphrase) { passphrase_ = std::move(passphrase); }

void PlanSession::clear_passphrase() {
  if (passphrase_) {
    passphrase_->clear();
    passphrase_.reset();
  }
}

void PlanSession::pause_watching() {
  paused_ = true;
  debounce_.stop();
  ++generation_;
  if (!files_.files().isEmpty()) files_.removePaths(files_.files());
  if (!files_.directories().isEmpty()) files_.removePaths(files_.directories());
}

void PlanSession::resume_watching() {
  paused_ = false;
  watch();
}

void PlanSession::set_rules_dir(const QString& dir) {
  rules_dir_ = dir;
  if (!path_.isEmpty()) rerun();
}

void PlanSession::set_search(bool on) {
  if (search_ == on) return;
  search_ = on;
  if (!path_.isEmpty()) rerun();
}

void PlanSession::set_stress(std::optional<StressOptions> options) {
  stress_ = std::move(options);
  if (!path_.isEmpty()) rerun();
}

void PlanSession::watch() {
  if (path_.isEmpty()) return;
  if (QFileInfo::exists(path_) && !files_.files().contains(path_)) files_.addPath(path_);
  const QString dir = QFileInfo(path_).absolutePath();
  if (!files_.directories().contains(dir)) files_.addPath(dir);
}

void PlanSession::file_changed() {
  if (paused_) return;
  debounce_.start();
}

void PlanSession::rerun() {
  if (path_.isEmpty() || paused_) return;
  if (watcher_.isRunning()) {
    again_ = true;  // run once more when this one ends
    return;
  }
  const int generation = ++generation_;
  const QString path = path_;
  const QString rules = rules_dir_;
  const bool search = search_;
  const std::optional<StressOptions> stress = stress_;
  std::shared_ptr<SecureBuffer> pass_copy;
  if (passphrase_) {
    pass_copy = std::make_shared<SecureBuffer>(passphrase_->clone());
  }
  emit started();
  watcher_.setFuture(QtConcurrent::run([path, rules, search, stress, pass_copy, generation]() -> Outcome {
    try {
      auto res = run_plan_file(path, rules, search, stress ? &*stress : nullptr, pass_copy.get());
      if (pass_copy) pass_copy->clear();
      return Outcome{std::move(res), QString(), generation};
    } catch (const std::exception& e) {
      if (pass_copy) pass_copy->clear();
      return Outcome{nullptr, QString::fromStdString(e.what()), generation};
    }
  }));
}

void PlanSession::done() {
  const Outcome o = watcher_.result();
  if (again_) {
    again_ = false;
    rerun();
    return;  // this result is already out of date
  }
  if (o.generation != generation_) return;
  if (o.result) {
    emit finished(o.result);
  } else {
    emit failed(o.error);
  }
}

}  // namespace retiretier::app
