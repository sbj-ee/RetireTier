#pragma once

#include <QDateTime>
#include <QString>
#include <vector>

namespace retiretier::app {

// Dated copies of a plan file, kept beside it in Snapshots/<file name>/.
// Each is the file's bytes as they were, so an encrypted plan's are encrypted
// too, with the passphrase it had then. Notes are part of the file names, so
// they can be read without a passphrase.
struct Snapshot {
  QString path;
  QDateTime when;
  QString note;
};

QString snapshot_folder(const QString& plan);
std::vector<Snapshot> list_snapshots(const QString& plan);  // latest first

// Why a note can't be used, or empty when it can. A note may be empty.
QString note_problem(const QString& note);

// The new snapshot's path, or empty and the reason.
QString take_snapshot(const QString& plan, const QString& note, QString* error,
                      const QDateTime& when = QDateTime::currentDateTime());

// Puts a snapshot's contents in the plan file. What the file held is kept as
// a snapshot first, unless one already has it; if that fails, nothing changes.
bool restore_snapshot(const QString& plan, const QString& snapshot, QString* error);

// For a plan that was renamed or moved, or put in the trash.
bool move_snapshots(const QString& from_plan, const QString& to_plan);
bool trash_snapshots(const QString& plan);

}  // namespace retiretier::app
