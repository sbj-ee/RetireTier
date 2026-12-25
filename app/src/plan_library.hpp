#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <vector>

namespace retiretier::app {

// A plan file as My Plans lists it. For an encrypted plan only what the file
// system shows is known: people and years stay empty.
struct PlanEntry {
  QString path;
  QString title;   // the file's name without .json or .rtplan
  QString people;  // "Pat and Lee"
  QString years;   // "2026–2035"
  QDateTime changed;
  bool encrypted = false;
  bool readable = true;  // false: a .json file that isn't valid JSON
  bool favorite = false;
  bool in_library = false;  // in the plans folder; otherwise opened from elsewhere
};

// The user's plans: the plan files in one ordinary folder, its Archive
// subfolder, and files opened from other places. The files are the only
// store. Settings keep the folder, and the paths of favorites and of files
// opened elsewhere, never anything from inside a plan.
//
// Nothing here replaces or erases a file: a name in use is refused, and
// deleting goes to the system's trash. A plan's snapshots go where it goes.
class PlanLibrary {
 public:
  PlanLibrary();

  QString folder() const;  // Documents/RetireTier until another is chosen
  void set_folder(const QString& dir);
  QString archive_folder() const;

  // Favorites first, then the latest changed first.
  std::vector<PlanEntry> plans() const;
  std::vector<PlanEntry> archived() const;

  // Remembers a plan opened from outside the folder.
  void opened(const QString& path);
  void forget(const QString& path);  // off the list; the file stays
  void set_favorite(const QString& path, bool on);

  // Why a name can't be a plan's, or empty when it can.
  static QString name_problem(const QString& name);
  // The path a new plan of this name gets; the folder is made if needed.
  // Empty, with the reason, when the name is taken or can't be used.
  QString path_for_new(const QString& name, bool encrypted, QString* error) const;

  // Each gives the file's new path, or empty and the reason.
  QString rename(const QString& path, const QString& name, QString* error);
  QString duplicate(const QString& path, QString* error);
  // A copy of any plan file in the plans folder, as name or "name 2", ...
  QString copy_in(const QString& path, const QString& name, QString* error);
  QString archive(const QString& path, QString* error);
  QString restore(const QString& path, QString* error);
  // True with a message when the plan went but its snapshots could not.
  bool trash(const QString& path, QString* error);

 private:
  std::vector<PlanEntry> list(const QString& dir) const;
  QString move_into(const QString& path, const QString& dir, QString* error);
  void path_changed(const QString& from, const QString& to);
};

}  // namespace retiretier::app
