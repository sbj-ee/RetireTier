#include "plan_snapshots.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <algorithm>
#include <exception>
#include <optional>

#include "retiretier/crypto.hpp"

namespace retiretier::app {

namespace {

const QString kStamp = QStringLiteral("yyyy-MM-dd HHmmss");

QString tr(const char* text) { return QCoreApplication::translate("PlanSnapshots", text); }

std::optional<QByteArray> read_all(const QString& path, QString* error) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) {
    if (error) *error = tr("%1 could not be read: %2").arg(QFileInfo(path).fileName(), f.errorString());
    return std::nullopt;
  }
  QByteArray bytes = f.readAll();
  if (f.error() != QFileDevice::NoError) {
    if (error) *error = tr("%1 could not be read: %2").arg(QFileInfo(path).fileName(), f.errorString());
    return std::nullopt;
  }
  return bytes;
}

bool write_all(const QString& path, const QByteArray& bytes, QString* error) {
  try {
    write_file_atomic_private(QFile::encodeName(path).toStdString(), bytes.toStdString());
    return true;
  } catch (const std::exception& e) {
    if (error) *error = QString::fromUtf8(e.what());
    return false;
  }
}

}  // namespace

QString snapshot_folder(const QString& plan) {
  const QFileInfo info(plan);
  return QDir(info.absolutePath()).filePath(QStringLiteral("Snapshots/") + info.fileName());
}

std::vector<Snapshot> list_snapshots(const QString& plan) {
  static const QRegularExpression name(QStringLiteral("^(\\d{4}-\\d{2}-\\d{2} \\d{6})(?: (.*))?$"));
  std::vector<Snapshot> out;
  for (const QFileInfo& info : QDir(snapshot_folder(plan)).entryInfoList(QDir::Files)) {
    if (info.suffix() != QFileInfo(plan).suffix()) continue;
    const auto m = name.match(info.completeBaseName());
    if (!m.hasMatch()) continue;  // not one of ours
    const QDateTime when = QDateTime::fromString(m.captured(1), kStamp);
    if (when.isValid()) out.push_back({info.absoluteFilePath(), when, m.captured(2)});
  }
  std::sort(out.begin(), out.end(), [](const Snapshot& a, const Snapshot& b) { return a.when > b.when; });
  return out;
}

QString note_problem(const QString& note) {
  static const QRegularExpression bad(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1f]"));
  if (note.trimmed().size() > 80) return tr("Use a note of 80 characters or fewer.");
  if (note.contains(bad)) return tr("A note can't contain any of \\ / : * ? \" < > |");
  return {};
}

QString take_snapshot(const QString& plan, const QString& note, QString* error, const QDateTime& when) {
  if (const QString problem = note_problem(note); !problem.isEmpty()) {
    if (error) *error = problem;
    return {};
  }
  const auto bytes = read_all(plan, error);
  if (!bytes) return {};
  const QDir dir(snapshot_folder(plan));
  if (!QDir().mkpath(dir.path())) {
    if (error) *error = tr("The folder %1 could not be made.").arg(QDir::toNativeSeparators(dir.path()));
    return {};
  }
  // One a second at most, so each has its own time and none is replaced.
  QDateTime at = when;
  while (!dir.entryList({at.toString(kStamp) + QLatin1Char('*')}, QDir::Files).isEmpty()) at = at.addSecs(1);
  QString name = at.toString(kStamp);
  if (!note.trimmed().isEmpty()) name += QLatin1Char(' ') + note.trimmed();
  const QString path = dir.filePath(name + QLatin1Char('.') + QFileInfo(plan).suffix());
  return write_all(path, *bytes, error) ? path : QString();
}

bool restore_snapshot(const QString& plan, const QString& snapshot, QString* error) {
  const auto old = read_all(snapshot, error);
  if (!old) return false;
  const auto now = read_all(plan, error);
  if (!now) return false;
  if (*old == *now) return true;
  const auto all = list_snapshots(plan);
  const bool kept =
      std::any_of(all.begin(), all.end(), [&](const Snapshot& s) { return read_all(s.path, nullptr) == now; });
  if (!kept && take_snapshot(plan, tr("Before restoring"), error).isEmpty()) return false;
  return write_all(plan, *old, error);
}

bool move_snapshots(const QString& from_plan, const QString& to_plan) {
  const QString from = snapshot_folder(from_plan), to = snapshot_folder(to_plan);
  if (from == to || !QFileInfo(from).isDir()) return true;
  if (!QDir().mkpath(QFileInfo(to).absolutePath())) return false;
  if (!QFileInfo::exists(to)) return QDir().rename(from, to);
  // Left by a plan that had this name before: keep both sets.
  for (const QFileInfo& info : QDir(from).entryInfoList(QDir::Files)) {
    QString target = QDir(to).filePath(info.fileName());
    for (int n = 2; QFileInfo::exists(target); ++n) {
      target = QDir(to).filePath(QStringLiteral("%1 (%2).%3").arg(info.completeBaseName()).arg(n).arg(info.suffix()));
    }
    if (!QFile::rename(info.absoluteFilePath(), target)) return false;
  }
  QDir().rmdir(from);  // only when empty
  return true;
}

bool trash_snapshots(const QString& plan) {
  const QString dir = snapshot_folder(plan);
  return !QFileInfo(dir).isDir() || QFile::moveToTrash(dir);
}

}  // namespace retiretier::app
