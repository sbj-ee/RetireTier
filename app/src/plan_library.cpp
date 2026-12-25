#include "plan_library.hpp"

#include "plan_snapshots.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <algorithm>
#include <exception>
#include <nlohmann/json.hpp>
#include <optional>

#include "retiretier/crypto.hpp"

namespace retiretier::app {

namespace {

using nlohmann::json;

const QString kFolder = QStringLiteral("library/folder");
const QString kFavorites = QStringLiteral("library/favorites");
const QString kElsewhere = QStringLiteral("library/elsewhere");
constexpr int kMostElsewhere = 30;
constexpr qint64 kLargestPlan = 8 * 1024 * 1024;  // far over any real plan

QString tr(const char* text) { return QCoreApplication::translate("PlanLibrary", text); }

QString absolute(const QString& path) { return QDir::cleanPath(QFileInfo(path).absoluteFilePath()); }

bool same_dir(const QString& a, const QString& b) { return absolute(a) == absolute(b); }

QString join_people(const QStringList& names) {
  return names.size() == 2 ? tr("%1 and %2").arg(names[0], names[1]) : names.join(QStringLiteral(", "));
}

// What a file is, or nullopt if it isn't a plan (a JSON report, say).
std::optional<PlanEntry> read_entry(const QString& path) {
  const QFileInfo info(path);
  PlanEntry e;
  e.path = absolute(path);
  e.title = info.completeBaseName();
  e.changed = info.lastModified();
  if (info.size() > kLargestPlan) return std::nullopt;
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) {
    e.readable = false;
    return e;
  }
  const std::string text = f.readAll().toStdString();
  if (is_encrypted_plan_text(text)) {
    e.encrypted = true;
    return e;
  }
  const json doc = json::parse(text, nullptr, false);
  if (doc.is_discarded()) {
    e.readable = false;
    return e;
  }
  if (!doc.is_object() || !doc.contains("start_year") || !doc.contains("people")) return std::nullopt;
  if (doc["people"].is_array()) {
    QStringList names;
    for (const auto& p : doc["people"]) {
      if (p.is_object() && p.contains("name") && p["name"].is_string()) {
        names << QString::fromStdString(p["name"].get<std::string>());
      }
    }
    e.people = join_people(names);
  }
  if (doc["start_year"].is_number_integer() && doc.contains("end_year") && doc["end_year"].is_number_integer()) {
    e.years = QStringLiteral("%1–%2").arg(doc["start_year"].get<int>()).arg(doc["end_year"].get<int>());
  }
  return e;
}

void sort_entries(std::vector<PlanEntry>& entries) {
  std::stable_sort(entries.begin(), entries.end(), [](const PlanEntry& a, const PlanEntry& b) {
    if (a.favorite != b.favorite) return a.favorite;
    return a.changed > b.changed;
  });
}

bool fail(QString* error, const QString& message) {
  if (error) *error = message;
  return false;
}

// "plan", then "plan 2", "plan 3"... : the first name no plan in dir has,
// encrypted or not.
QString free_path(const QString& dir, const QString& base, const QString& suffix) {
  const auto taken = [&](const QString& name) {
    return QFileInfo::exists(QDir(dir).filePath(name + QStringLiteral(".json"))) ||
           QFileInfo::exists(QDir(dir).filePath(name + QStringLiteral(".rtplan"))) ||
           QFileInfo::exists(QDir(dir).filePath(name + suffix));
  };
  QString name = base;
  for (int n = 2; taken(name); ++n) name = QStringLiteral("%1 %2").arg(base).arg(n);
  return QDir(dir).filePath(name + suffix);
}

QString suffix_of(const QString& path) {
  const QString s = QFileInfo(path).suffix();
  return s.isEmpty() ? QString() : QLatin1Char('.') + s;
}

}  // namespace

PlanLibrary::PlanLibrary() = default;

QString PlanLibrary::folder() const {
  const QString chosen = QSettings().value(kFolder).toString();
  if (!chosen.isEmpty()) return chosen;
  return QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath(QStringLiteral("RetireTier"));
}

void PlanLibrary::set_folder(const QString& dir) { QSettings().setValue(kFolder, absolute(dir)); }

QString PlanLibrary::archive_folder() const { return QDir(folder()).filePath(QStringLiteral("Archive")); }

std::vector<PlanEntry> PlanLibrary::list(const QString& dir) const {
  const QStringList favorites = QSettings().value(kFavorites).toStringList();
  std::vector<PlanEntry> out;
  const auto files = QDir(dir).entryInfoList({QStringLiteral("*.json"), QStringLiteral("*.rtplan")}, QDir::Files);
  for (const QFileInfo& info : files) {
    if (auto e = read_entry(info.filePath())) {
      e->in_library = true;
      e->favorite = favorites.contains(e->path);
      out.push_back(std::move(*e));
    }
  }
  return out;
}

std::vector<PlanEntry> PlanLibrary::plans() const {
  std::vector<PlanEntry> out = list(folder());
  const QSettings settings;
  const QStringList favorites = settings.value(kFavorites).toStringList();
  for (const QString& path : settings.value(kElsewhere).toStringList()) {
    // Moved, deleted or on a drive that isn't there: not shown, still remembered.
    const QString dir = QFileInfo(path).absolutePath();
    if (!QFileInfo(path).isFile() || same_dir(dir, folder()) || same_dir(dir, archive_folder())) continue;
    if (auto e = read_entry(path)) {
      e->favorite = favorites.contains(e->path);
      out.push_back(std::move(*e));
    }
  }
  sort_entries(out);
  return out;
}

std::vector<PlanEntry> PlanLibrary::archived() const {
  std::vector<PlanEntry> out = list(archive_folder());
  sort_entries(out);
  return out;
}

void PlanLibrary::opened(const QString& path) {
  const QString p = absolute(path);
  if (same_dir(QFileInfo(p).absolutePath(), folder())) return;
  QSettings settings;
  QStringList paths = settings.value(kElsewhere).toStringList();
  paths.removeAll(p);
  paths.prepend(p);
  while (paths.size() > kMostElsewhere) paths.removeLast();
  settings.setValue(kElsewhere, paths);
}

void PlanLibrary::forget(const QString& path) {
  QSettings settings;
  for (const QString& key : {kElsewhere, kFavorites}) {
    QStringList paths = settings.value(key).toStringList();
    if (paths.removeAll(absolute(path)) > 0) settings.setValue(key, paths);
  }
}

void PlanLibrary::set_favorite(const QString& path, bool on) {
  QSettings settings;
  QStringList paths = settings.value(kFavorites).toStringList();
  paths.removeAll(absolute(path));
  if (on) paths << absolute(path);
  settings.setValue(kFavorites, paths);
}

void PlanLibrary::path_changed(const QString& from, const QString& to) {
  QSettings settings;
  for (const QString& key : {kElsewhere, kFavorites}) {
    QStringList paths = settings.value(key).toStringList();
    const auto i = paths.indexOf(absolute(from));
    if (i < 0) continue;
    paths[i] = absolute(to);
    settings.setValue(key, paths);
  }
}

QString PlanLibrary::name_problem(const QString& name) {
  const QString n = name.trimmed();
  if (n.isEmpty()) return tr("Give the plan a name.");
  if (n.size() > 80) return tr("Use a name of 80 characters or fewer.");
  static const QRegularExpression bad(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1f]"));
  if (n.contains(bad)) return tr("A plan's name can't contain any of \\ / : * ? \" < > |");
  if (n.startsWith(QLatin1Char('.')) || n.endsWith(QLatin1Char('.'))) {
    return tr("A plan's name can't start or end with a period.");
  }
  return {};
}

QString PlanLibrary::path_for_new(const QString& name, bool encrypted, QString* error) const {
  const QString problem = name_problem(name);
  if (!problem.isEmpty()) {
    fail(error, problem);
    return {};
  }
  if (!QDir().mkpath(folder())) {
    fail(error, tr("The plans folder %1 could not be made.").arg(QDir::toNativeSeparators(folder())));
    return {};
  }
  const QString suffix = encrypted ? QStringLiteral(".rtplan") : QStringLiteral(".json");
  const QString path = QDir(folder()).filePath(name.trimmed() + suffix);
  if (free_path(folder(), name.trimmed(), suffix) != path) {
    fail(error, tr("You already have a plan named \"%1\".").arg(name.trimmed()));
    return {};
  }
  return path;
}

QString PlanLibrary::rename(const QString& path, const QString& name, QString* error) {
  const QString problem = name_problem(name);
  if (!problem.isEmpty()) {
    fail(error, problem);
    return {};
  }
  const QString from = absolute(path);
  const QString to = QDir(QFileInfo(from).absolutePath()).filePath(name.trimmed() + suffix_of(from));
  if (to == from) return from;
  // On a file system that ignores case, a change of case only finds the file
  // itself: let that through. QFile::rename never replaces another file.
  const bool case_only = to.compare(from, Qt::CaseInsensitive) == 0;
  if (!case_only && free_path(QFileInfo(from).absolutePath(), name.trimmed(), suffix_of(from)) != to) {
    fail(error, tr("There is already a plan named \"%1\" there.").arg(name.trimmed()));
    return {};
  }
  QFile file(from);
  if (!file.rename(to)) {
    fail(error, tr("The plan could not be renamed: %1").arg(file.errorString()));
    return {};
  }
  if (!move_snapshots(from, to)) {
    QFile::rename(to, from);
    fail(error, tr("The plan was not renamed, because its snapshots could not be moved."));
    return {};
  }
  path_changed(from, to);
  return to;
}

QString PlanLibrary::duplicate(const QString& path, QString* error) {
  const QFileInfo info(path);
  const bool archived_plan = same_dir(info.absolutePath(), archive_folder());
  // Copies always go to the plans folder, also of a plan kept elsewhere.
  const bool elsewhere = !archived_plan && !same_dir(info.absolutePath(), folder());
  return copy_in(path, elsewhere ? info.completeBaseName() : tr("%1 copy").arg(info.completeBaseName()), error);
}

QString PlanLibrary::copy_in(const QString& path, const QString& name, QString* error) {
  if (!QDir().mkpath(folder())) {
    fail(error, tr("The plans folder %1 could not be made.").arg(QDir::toNativeSeparators(folder())));
    return {};
  }
  const QString to = free_path(folder(), name, suffix_of(path));
  QFile file(path);
  if (!file.copy(to)) {
    fail(error, tr("The plan could not be copied: %1").arg(file.errorString()));
    return {};
  }
  QFile::setPermissions(to, QFile::ReadOwner | QFile::WriteOwner);
  return to;
}

QString PlanLibrary::move_into(const QString& path, const QString& dir, QString* error) {
  if (!QDir().mkpath(dir)) {
    fail(error, tr("The folder %1 could not be made.").arg(QDir::toNativeSeparators(dir)));
    return {};
  }
  const QString to = free_path(dir, QFileInfo(path).completeBaseName(), suffix_of(path));
  QFile file(path);
  if (!file.rename(to)) {
    fail(error, tr("The plan could not be moved: %1").arg(file.errorString()));
    return {};
  }
  if (!move_snapshots(path, to)) {
    QFile::rename(to, path);
    fail(error, tr("The plan was not moved, because its snapshots could not be."));
    return {};
  }
  path_changed(path, to);
  return to;
}

QString PlanLibrary::archive(const QString& path, QString* error) {
  if (!same_dir(QFileInfo(path).absolutePath(), folder())) {
    fail(error, tr("Only plans in your plans folder can be archived."));
    return {};
  }
  return move_into(path, archive_folder(), error);
}

QString PlanLibrary::restore(const QString& path, QString* error) {
  if (!same_dir(QFileInfo(path).absolutePath(), archive_folder())) {
    fail(error, tr("That plan isn't archived."));
    return {};
  }
  return move_into(path, folder(), error);
}

bool PlanLibrary::trash(const QString& path, QString* error) {
  QFile file(path);
  if (!file.moveToTrash()) {
    // Never fall back to erasing it.
    return fail(error, tr("The plan could not be moved to the trash, so it was left where it is. %1")
                           .arg(file.errorString()));
  }
  forget(path);
  if (!trash_snapshots(path)) {
    fail(error, tr("The plan is in the trash, but its snapshots could not be moved there. They are in %1.")
                    .arg(QDir::toNativeSeparators(snapshot_folder(path))));
  }
  return true;
}

}  // namespace retiretier::app
