#pragma once

#include <QString>
#include <QWidget>
#include <memory>
#include <optional>
#include <vector>

#include "retiretier/json_text.hpp"

class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QVBoxLayout;

namespace retiretier::app {

// A form over the plan file's common fields. A change is saved to the file
// when you leave the field (or press Enter), after the whole plan checks
// out; only that value's text changes in the file. The session then runs it
// again as for any save. Fields the form does not show stay as they are.
class PlanEditor : public QWidget {
  Q_OBJECT

 public:
  enum class Kind { Text, Year, Integer, Money, Rate, Date, Choice, Flag };

  explicit PlanEditor(QWidget* parent = nullptr);

  // Shows the file (after open, and whenever it may have changed on disk).
  // Text the form wrote itself is not reloaded.
  void load(const QString& path);

  // Sets a field as typing would and saves it: true if saved. For tests and
  // scripting; key is the field's path, e.g. "spending", "people/0/roth_balance".
  bool edit(const QString& key, const QString& text);
  QString field_text(const QString& key) const;
  bool has_field(const QString& key) const;

  bool can_undo() const { return !undo_.empty(); }
  bool can_redo() const { return !redo_.empty(); }
  void undo();
  void redo();

  QLabel* message() const { return message_; }

 signals:
  void saved();  // the file was written
  void undo_changed();

 private:
  struct Field {
    QString key;
    JsonPath path;
    Kind kind = Kind::Text;
    bool optional = true;
    QStringList choices;  // Choice: the JSON values; "" (first) = not set when optional
    QWidget* widget = nullptr;
  };
  void build();
  void add(QFormLayout* form, const QString& label, const QString& key, Kind kind, bool optional,
           const QString& tip = {}, QStringList choices = {});
  void fill();  // fields from text_
  void commit(Field& f);
  bool write(const std::string& text);
  void show_message(const QString& text, bool error);
  Field* field(const QString& key);
  const Field* field(const QString& key) const;
  QString shown(const Field& f) const;  // the field's text from the file

  QString path_;
  std::unique_ptr<JsonText> text_;
  std::vector<Field> fields_;
  std::vector<std::string> undo_, redo_;
  int people_ = 0;
  // The file keeps its deductible expenses in wisconsin_credits, as plans
  // written before `deductions` do: the Deductions fields edit them there.
  bool legacy_deductions_ = false;
  QLabel* message_ = nullptr;
  QLabel* note_ = nullptr;
  QWidget* body_ = nullptr;
  QVBoxLayout* body_layout_ = nullptr;
  bool filling_ = false;
};

// "0.05" -> "5"; "" if not a rate.
QString rate_to_percent(const QString& rate);
// "5", "5%", "12.5" -> "0.05", "0.125"; nullopt if not a number.
std::optional<QString> percent_to_rate(QString percent);

}  // namespace retiretier::app
