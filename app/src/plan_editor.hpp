#pragma once

#include <QString>
#include <QStringList>
#include <QWidget>
#include <map>
#include <set>
#include <memory>
#include <functional>
#include <optional>
#include <vector>

#include <nlohmann/json.hpp>

#include "plan_needs.hpp"
#include "retiretier/best_plan.hpp"
#include "retiretier/crypto.hpp"
#include "retiretier/json_text.hpp"

class QCheckBox;
class QComboBox;
class QLabel;
class QFormLayout;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QVBoxLayout;

namespace retiretier::app {

// A tabbed form over the plan file's fields: plan settings, deductions,
// projected rules growth, MAGI history, people, recurring income/pensions,
// taxable brokerage account, and scenario variants. A change is saved to the
// file when you leave a field or press Enter (or click Save / Apply), after
// the whole plan checks out; only the changed value's text is rewritten in
// the file. The session then runs it again as for any save. Fields the form
// does not show stay as they are.
//
// A choice that needs another field (filling a bracket needs the bracket) is
// held, not refused: the form keeps it, marks what is still needed, and
// saves them together once the plan checks out.
class PlanEditor : public QWidget {
  Q_OBJECT

 public:
  enum class Kind { Text, Year, Integer, Money, Rate, Date, Choice, Flag };

  explicit PlanEditor(QWidget* parent = nullptr);
  ~PlanEditor() override;

  // Shows the file (after open, and whenever it may have changed on disk).
  // Text the form wrote itself is not reloaded.
  void load(const QString& path);

  // Sets a field as typing would and saves it: true if saved. For tests and
  // scripting; key is the field's path, e.g. "spending", "people/0/roth_balance",
  // "recurring_income/pensions_annuities", "brokerage/balance".
  bool edit(const QString& key, const QString& text);
  QString field_text(const QString& key) const;  // as the file has it: 900000, not $900,000
  bool has_field(const QString& key) const;

  // Fields marked as still needed before the held edits can be saved.
  QStringList missing_fields() const;
  // The same for the selected variant's fields (patch keys).
  QStringList missing_variant_fields() const;
  bool has_held_edits() const { return !held_.empty() || !held_variant_.empty(); }

  // Uncommitted edits in text fields or the variant patch editor.
  bool is_dirty() const { return dirty_; }
  // Commits any currently modified/uncommitted input. Returns true if clean.
  bool commit_pending();
  // Discards uncommitted edits and restores widgets to the saved file state.
  void revert_pending();

  // Modal staged-editing session (used by EditPlanDialog).
  // While staged, field/list edits validate and update the in-memory JSON without
  // writing to disk until apply_staged() is called. discard_staged() restores the
  // baseline snapshot without mutating the file on disk.
  void begin_staged_session();
  bool apply_staged();
  void discard_staged();
  void end_staged_session();
  bool is_staged_session() const { return staged_mode_; }
  bool has_staged_changes() const;
  // Saves the current plan (committing pending edits first) to target_path.
  bool save_as(const QString& target_path);
  bool save_as_encrypted(const QString& target_path, const SecureBuffer& passphrase,
                         KdfProfile profile = KdfProfile::Moderate);
  bool save_as_plain(const QString& target_path);

  // Configures whether the editor reads/writes encrypted envelopes.
  void set_encryption(bool encrypted, const SecureBuffer* passphrase, KdfProfile profile = KdfProfile::Moderate);
  bool is_encrypted() const { return encrypted_; }

  // Wipes all in-memory plaintext JSON, undo/redo history, passphrase, and visible form fields.
  void clear_sensitive_state(bool emit_signals = true);

  // If there are uncommitted edits in the form, seals them into an encrypted envelope
  // before clear_sensitive_state() wipes memory, so unlocking can restore them.
  std::optional<std::string> seal_dirty_fields_for_lock() const;
  void restore_dirty_fields_from_lock(const std::string& envelope, const SecureBuffer& passphrase);

  // Removes the entire "brokerage" object from the plan.
  bool remove_brokerage();

  // Amounts by year (YearlyAmount). The value at key (e.g.
  // "recurring_income/wages" or "people/0/wages") as stored: a string, an
  // object keyed by year, or null when not set.
  nlohmann::json yearly_amount(const QString& key) const;
  // Writes value (a string, an object keyed by year, or null to remove) at
  // key after the whole plan checks out. True if saved or unchanged.
  bool set_yearly_amount(const QString& key, const nlohmann::json& value);
  // The same for a variant's patch (patch_key e.g.
  // "recurring_income/pensions_annuities").
  nlohmann::json variant_yearly_amount(int index, const QString& patch_key) const;
  bool set_variant_yearly_amount(int index, const QString& patch_key, const nlohmann::json& value);
  // Opens the by-year editor for key (or, with variant >= 0, for that
  // variant's patch_key). True if the dialog saved a change.
  bool edit_yearly_amount(const QString& key, int variant = -1);

  // Form SSA-44 override years (ssa44_override_years), sorted.
  std::vector<int> ssa44_override_years() const;
  bool add_ssa44_override_year(int year);
  bool remove_ssa44_override_year(int year);

  // MAGI history (IRMAA two-year lookback) helpers.
  int magi_history_count() const;
  bool set_magi_history(int year, const QString& magi, const QString& filing_status,
                        std::optional<bool> lived_with_spouse = std::nullopt);
  bool remove_magi_history(int year);

  // Named cash buckets (cash_buckets) helpers.
  int cash_bucket_count() const;
  bool set_cash_bucket(const QString& name, const QString& balance, const QString& interest_rate_pct,
                       const QString& tax_treatment, bool state_tax_exempt = false, int withdrawal_priority = 0,
                       bool exclude_from_withdrawals = false, const QString& accrued_interest = QString());
  bool remove_cash_bucket(const QString& name);

  // Scenario variants helpers.
  int variant_count() const;
  int selected_variant() const;
  void select_variant(int index);
  bool add_variant(const QString& name, const nlohmann::json& patch = nlohmann::json::object());
  // The choice as a variant of the base plan, under `name` or the first free
  // "name 2", "name 3"...: the name it got, or empty if it wasn't saved.
  QString add_choice_variant(const QString& name, const PlanChoice& choice);
  // The same for Social Security ages alone (ages_patch).
  QString add_ages_variant(const QString& name, const std::vector<AgeYM>& claim_ages, const std::optional<AgeYM>& survivor_age);
  // Changes when the base plan does, and not when only its variants do.
  QByteArray base_fingerprint() const;
  bool duplicate_variant(int index);
  bool remove_variant(int index);
  bool rename_variant(int index, const QString& name);
  bool set_variant_note(int index, const QString& note);  // empty removes it
  // The variant becomes the base plan, and the base a variant in its place.
  // Every plan keeps saying what it did.
  bool make_variant_base(int index);
  bool set_variant_patch(int index, const nlohmann::json& patch);
  bool edit_variant_field(int index, const QString& patch_key, const QString& text);
  QString variant_field_text(int index, const QString& patch_key) const;

  // The file's stress test settings (`stress_test`): null when it has none,
  // nullopt when no plan is loaded.
  std::optional<nlohmann::json> stress_settings() const;
  // Saves them, or removes them for null. Not while other edits are unsaved.
  bool set_stress_settings(const nlohmann::json& settings);

  bool can_undo() const { return !undo_.empty(); }
  bool can_redo() const { return !redo_.empty(); }
  // Pre-existing mortgages (mortgages) helpers.
  int mortgage_count() const;
  bool add_or_update_mortgage(const QString& id, const QString& principal, const QString& rate_pct, int term_years);
  bool remove_mortgage(int index);

  // Real estate & one-off life events (life_events) helpers.
  int life_event_count() const;
  bool add_life_event(const nlohmann::json& entry);
  bool update_life_event(int index, const nlohmann::json& entry);
  bool remove_life_event(int index);

    void undo();
  void redo();

  QLabel* message() const { return message_; }
  QTabWidget* tabs() const { return tabs_; }

 signals:
  void saved();  // the file was written
  void undo_changed();
  void dirty_changed(bool dirty);

 private:
  // Under `name` or the first free "name 2"...; the patch is made from the file.
  QString add_named_variant(const QString& name, const std::function<nlohmann::json(const nlohmann::json&)>& patch);
  struct Field {
    QString key;
    JsonPath path;
    Kind kind = Kind::Text;
    bool optional = true;
    QStringList choices;  // Choice: the JSON values; "" (first) = not set when optional
    QWidget* widget = nullptr;
    // A charitable carryover row: the gift year is this many years before
    // start_year, so the path's last part and the label follow start_year.
    int years_before_start = 0;
    bool wisconsin = false;  // in deductions.wi_charitable_carryover, not charitable_carryover
    // A planned sale row: the plan's nth year (1 is start_year), so the
    // path's last part and the label follow start_year.
    int plan_year = 0;
    QLabel* label = nullptr;
    QString label_text, placeholder;  // as built, before any "required" mark
    QWidget* row = nullptr;           // the widget, or what holds it and its "By year..." button
    bool rare = false;                // behind "More options" unless it is in use
    bool needed = false;              // marked: something in the plan needs it
    bool seen = false;                // was in use since the form was built, so it stays
  };

  // A section with rare fields, and its "More options" button.
  struct Section {
    QWidget* box = nullptr;
    QPushButton* more = nullptr;
    QString title;
  };

  struct VariantField {
    QString patch_key;  // relative to variants[i]/patch, e.g. "conversions/fill_rate"
    Kind kind = Kind::Text;
    QStringList choices;
    QWidget* widget = nullptr;
    QLabel* label = nullptr;
    QString label_text, placeholder;
  };

  void build();
  void pick_date(QLineEdit* line, std::size_t index);
  void build_more_options();   // after every field is made
  void update_more_options();  // which rare fields show, and what the buttons say
  void build_plan_tab(QVBoxLayout* layout);
  void build_people_tab(QVBoxLayout* layout);
  void build_income_tab(QVBoxLayout* layout);
  void build_brokerage_tab(QVBoxLayout* layout);
  void build_events_tab(QVBoxLayout* layout);
  void build_variants_tab(QVBoxLayout* layout);

  QFormLayout* add_section(QVBoxLayout* layout, QWidget* parent, const QString& title);
  void add(QFormLayout* form, QWidget* parent, const QString& label, const QString& key, Kind kind, bool optional,
           const QString& tip = {}, QStringList choices = {}, bool by_year = false);
  void add_variant_field(QFormLayout* form, QWidget* parent, const QString& label, const QString& patch_key,
                         Kind kind, const QString& tip = {}, QStringList choices = {}, bool by_year = false);

  void fill();  // fields, MAGI history, and variants from text_
  void fill_magi_history();
  void fill_ssa44();
  void fill_cash_buckets();
  void fill_mortgages();
  void fill_life_events();
  void update_event_field_states();
  std::optional<nlohmann::json> build_event_json_from_form(QString* error) const;
  // Puts the line edit and a "By year..." button side by side in the form row.
  void add_by_year_button(QFormLayout* form, QWidget* parent, const QString& label, QWidget* line, const QString& key,
                          bool variant);
  bool write_yearly_amount(const JsonPath& path, const nlohmann::json& value, const QString& what);
  void fill_variants();
  void fill_selected_variant();

  bool commit(Field& f);
  std::optional<nlohmann::json> parse_field(const Field& f, const QString& typed, QString* error) const;
  // Writes one field's value (nullopt: removes it) into the document.
  void apply_edit(JsonText& next, const Field& f, const std::optional<nlohmann::json>& value) const;
  void apply_variant_edit(JsonText& next, int index, const QString& patch_key,
                          const std::optional<nlohmann::json>& value) const;
  void apply_held(JsonText& next) const;
  void apply_held_variant(JsonText& next) const;
  // Adds the held edits to next and forgets them if the plan then checks out.
  bool merge_held(JsonText& next);
  void clear_held();
  // Marks the fields the plan's choices need; missing ones stand out while
  // edits are held.
  void show_needs();
  void show_held_message(const QString& problem = {});
  void go_to(QWidget* field_widget);  // its tab, scrolled to, with the focus
  QString place_of(const Field& f) const;  // "Claiming age (Ash)", with the tab when it is another one
  bool commit_doc(JsonText next, const QString& success_message);
  bool write_to(const QString& target, const std::string& text);
  void place_carryover(Field& f);  // its path and label for the file's start_year
  void place_planned_sale(Field& f);  // the same, for a planned sale row
  void show_message(const QString& text, bool error);
  void update_dirty();
  // Enables "Lived with spouse" only while the matching filing status is mfs.
  void update_lived_with_spouse_controls();

  std::optional<nlohmann::json> parse_typed_value(const QString& label, Kind kind, bool optional,
                                                  const QString& typed, QString* error) const;

  Field* field(const QString& key);
  const Field* field(const QString& key) const;
  VariantField* variant_field(const QString& patch_key);
  const VariantField* variant_field(const QString& patch_key) const;
  QString shown(const Field& f) const;  // the field's text from the file
  QString shown_variant_field(int index, const VariantField& vf) const;

  QString path_;
  std::unique_ptr<JsonText> text_;
  std::vector<Field> fields_;
  std::vector<VariantField> variant_fields_;
  std::vector<Section> sections_;
  std::set<QString> open_sections_;  // by title: stays open when the form is built again
  std::vector<std::string> undo_, redo_;
  // Edits kept in the form until the fields they need are filled in: what
  // was typed or chosen, by field. The variant's are the selected one's.
  std::map<QString, QString> held_;
  std::map<QString, QString> held_variant_;
  int held_variant_index_ = -1;
  std::vector<PlanNeed> missing_, missing_variant_;
  int people_ = 0;
  // The file keeps its deductible expenses in wisconsin_credits, as plans
  // written before `deductions` do: the Deductions fields edit them there.
  bool legacy_deductions_ = false;
  bool dirty_ = false;
  bool filling_ = false;
  bool staged_mode_ = false;
  std::optional<std::string> staged_baseline_;
  bool encrypted_ = false;
  KdfProfile kdf_profile_ = KdfProfile::Moderate;
  std::optional<SecureBuffer> passphrase_;

  QLabel* message_ = nullptr;
  QTabWidget* tabs_ = nullptr;

  // MAGI history controls (on the Plan tab).
  QListWidget* magi_list_ = nullptr;
  QLineEdit* magi_year_ = nullptr;
  QLineEdit* magi_amount_ = nullptr;
  QComboBox* magi_filing_ = nullptr;
  QComboBox* magi_lived_ = nullptr;
  QLabel* lived_label_ = nullptr;
  QPushButton* magi_remove_ = nullptr;

  // Form SSA-44 override years (on the Plan tab).
  QListWidget* ssa44_list_ = nullptr;
  QLineEdit* ssa44_year_ = nullptr;
  QPushButton* ssa44_add_ = nullptr;
  QPushButton* ssa44_remove_ = nullptr;

  // Cash buckets controls (on the Plan tab).
  QListWidget* cash_bucket_list_ = nullptr;
  QLineEdit* cash_bucket_name_ = nullptr;
  QLineEdit* cash_bucket_balance_ = nullptr;
  QLineEdit* cash_bucket_rate_ = nullptr;
  QComboBox* cash_bucket_tax_ = nullptr;
  QCheckBox* cash_bucket_state_exempt_ = nullptr;
  QLineEdit* cash_bucket_accrued_ = nullptr;
  QLineEdit* cash_bucket_priority_ = nullptr;
  QCheckBox* cash_bucket_exclude_ = nullptr;
  QPushButton* cash_bucket_remove_ = nullptr;

  // Real Estate & Events controls (on the Real Estate && Events tab).
  QListWidget* mortgage_list_ = nullptr;
  QLineEdit* mortgage_id_ = nullptr;
  QLineEdit* mortgage_principal_ = nullptr;
  QLineEdit* mortgage_rate_ = nullptr;
  QLineEdit* mortgage_term_ = nullptr;
  QPushButton* mortgage_remove_ = nullptr;

  QListWidget* event_list_ = nullptr;
  QLineEdit* event_year_ = nullptr;
  QLineEdit* event_label_ = nullptr;
  QComboBox* event_kind_ = nullptr;
  QLineEdit* event_amount_ = nullptr;
  QComboBox* event_dest_ = nullptr;
  QLineEdit* event_purchase_price_ = nullptr;
  QLineEdit* event_down_payment_ = nullptr;
  QLineEdit* event_closing_costs_ = nullptr;
  QLineEdit* event_new_mort_id_ = nullptr;
  QLineEdit* event_new_mort_principal_ = nullptr;
  QLineEdit* event_new_mort_rate_ = nullptr;
  QLineEdit* event_new_mort_term_ = nullptr;
  QLineEdit* event_sale_price_ = nullptr;
  QLineEdit* event_adjusted_basis_ = nullptr;
  QLineEdit* event_selling_costs_ = nullptr;
  QCheckBox* event_primary_res_ = nullptr;
  QCheckBox* event_sec121_ = nullptr;
  QLineEdit* event_linked_mort_id_ = nullptr;
  QLineEdit* event_donees_ = nullptr;  // gift: people it is shared among
  QLineEdit* event_donor_ = nullptr;   // gift: who gives it (empty: split, or the one person)
  QPushButton* event_update_ = nullptr;
  QPushButton* event_remove_ = nullptr;

    // Brokerage controls (on the Brokerage tab).
  QPushButton* brokerage_remove_ = nullptr;

  // Variants controls (on the Variants tab).
  QListWidget* variant_list_ = nullptr;
  QPushButton* variant_add_ = nullptr;
  QPushButton* variant_dup_ = nullptr;
  QPushButton* variant_remove_ = nullptr;
  QPushButton* variant_base_ = nullptr;
  QGroupBox* variant_box_ = nullptr;
  QLineEdit* variant_name_ = nullptr;
  QLineEdit* variant_note_ = nullptr;
  QPlainTextEdit* variant_patch_ = nullptr;
  QPushButton* variant_patch_apply_ = nullptr;
  QPushButton* variant_patch_revert_ = nullptr;
  QString variant_patch_saved_;
};

// "0.05" -> "5"; "" if not a rate.
QString rate_to_percent(const QString& rate);
// "5", "5%", "12.5" -> "0.05", "0.125"; nullopt if not a number.
std::optional<QString> percent_to_rate(QString percent);

}  // namespace retiretier::app
