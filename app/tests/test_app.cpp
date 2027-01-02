#include <QDate>
#include <QTableView>
#include <QRegularExpression>
#include <QHeaderView>
#include <QToolButton>
// Desktop app tests (Qt Test, offscreen): what the app shows must be what the
// engine computes, and saving the plan file must run it again.
#include <QCheckBox>
#include <QApplication>
#include <QComboBox>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QDialog>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QPlainTextEdit>
#include <QListWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QTableWidget>
#include <QTimer>
#include <QSpinBox>
#include <QAction>
#include <QScrollArea>
#include <QStatusBar>
#include <QTabBar>
#include <QGroupBox>
#include <QFormLayout>
#include <QMenu>
#include <QMenuBar>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QSettings>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QtTest>
#include <fstream>
#include <nlohmann/json.hpp>

#include "chart.hpp"
#include "format.hpp"
#include "minisign_test_helper.hpp"
#include "update_dialog.hpp"
#include "theme.hpp"
#include "retiretier/version.hpp"
#include <QDir>
#include <QImage>
#include "labels.hpp"
#include "new_plan_dialog.hpp"
#include "main_window.hpp"
#include "help_dialog.hpp"
#include "plan_checklist.hpp"
#include "plan_library_dialog.hpp"
#include "snapshots_dialog.hpp"
#include <QListWidget>
#include <QTableWidget>
#include <QTextBrowser>
#include "passphrase_dialog.hpp"
#include "pdf_report.hpp"
#include "privacy_dialog.hpp"
#ifndef _WIN32
#include <sys/stat.h>
#endif
#include "models.hpp"
#include "plan_editor.hpp"
#include "plan_session.hpp"
#include "retiretier/real_dollars.hpp"
#include "retiretier/heir_estate.hpp"
#include "retiretier/strategy_search.hpp"
#include "retiretier/stress.hpp"

using namespace retiretier;
using namespace retiretier::app;

namespace {
// Counts paints and layout requests delivered while the event loop runs.
struct EventCounter : QObject {
  int paints = 0;
  int layouts = 0;
  int resizes = 0;
  bool eventFilter(QObject*, QEvent* e) override {
    switch (e->type()) {
      case QEvent::Paint: ++paints; break;
      case QEvent::LayoutRequest: ++layouts; break;
      case QEvent::Resize: ++resizes; break;
      default: break;
    }
    return false;
  }
};


const QString kSource = QStringLiteral(RETIRETIER_SOURCE_DIR);
const QString kRules = kSource + QStringLiteral("/rules");

nlohmann::json read(const QString& path) {
  std::ifstream in(QFile::encodeName(path).toStdString());
  return nlohmann::json::parse(in);
}

// Writes the file the way an editor that saves in place does.
void write(const QString& path, const nlohmann::json& doc) {
  QFile f(path);
  QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
  f.write(QByteArray::fromStdString(doc.dump(2)));
}

// The way an editor that saves by renaming a new file over the old one does.
void write_by_rename(const QString& path, const nlohmann::json& doc) {
  const QString tmp = path + QStringLiteral(".tmp");
  write(tmp, doc);
  QFile::remove(path);
  QVERIFY(QFile::rename(tmp, path));
}

  // Drives the modal by-year dialog opened by a "By year..." button.
struct YearlyDialogScript {
  bool by_year = false;
  QString flat;
  std::vector<std::pair<QString, QString>> rows;  // replaces the table's rows
  bool set_rows = false;
  bool cancel = false;
  bool seen = false;
  QStringList loaded_rows;
  QString loaded_flat;
  bool loaded_by_year = false;
};

static void run_yearly_dialog(YearlyDialogScript& script) {
  QTimer::singleShot(0, [&script] {
    auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    if (!dlg) return;
    script.seen = true;
    auto* table = dlg->findChild<QTableWidget*>(QStringLiteral("yearly_table"));
    auto* flat = dlg->findChild<QLineEdit*>(QStringLiteral("yearly_flat_amount"));
    auto* by_year = dlg->findChild<QRadioButton*>(QStringLiteral("yearly_by_year"));
    auto* flat_choice = dlg->findChild<QRadioButton*>(QStringLiteral("yearly_flat"));
    script.loaded_by_year = by_year->isChecked();
    script.loaded_flat = flat->text();
    for (int r = 0; r < table->rowCount(); ++r) {
      script.loaded_rows << table->item(r, 0)->text() + QLatin1Char('=') + table->item(r, 1)->text();
    }
    if (script.by_year) {
      by_year->setChecked(true);
    } else {
      flat_choice->setChecked(true);
      flat->setText(script.flat);
    }
    if (script.set_rows) {
      table->setRowCount(0);
      for (const auto& [y, a] : script.rows) {
        const int r = table->rowCount();
        table->insertRow(r);
        table->setItem(r, 0, new QTableWidgetItem(y));
        table->setItem(r, 1, new QTableWidgetItem(a));
      }
    }
    auto* buttons = dlg->findChild<QDialogButtonBox*>(QStringLiteral("yearly_buttons"));
    if (script.cancel) {
      buttons->button(QDialogButtonBox::Cancel)->click();
    } else {
      buttons->button(QDialogButtonBox::Ok)->click();
      if (dlg->isVisible()) buttons->button(QDialogButtonBox::Cancel)->click();  // refused: close it
    }
  });
}


}  // namespace

class AppTest : public QObject {
  Q_OBJECT

 private slots:
  void initTestCase() {
    // Keep the window's settings (last plan, rules folder) out of the user's own.
    QVERIFY(settings_.isValid());
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, settings_.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_.path());
#ifdef Q_OS_MACOS
    // On macOS, QSettings::setPath() does not move NativeFormat (plist)
    // settings, so use the INI format to keep test settings in the temp folder.
    QSettings::setDefaultFormat(QSettings::IniFormat);
#endif
    QCoreApplication::setOrganizationName(QStringLiteral("RetireTier-tests"));
  }

  void formats_dollars_and_percent() {
    QCOMPARE(dollars(Money{}), QStringLiteral("$0"));
    QCOMPARE(dollars(Money::parse("1234567.49")), QStringLiteral("$1,234,567"));
    QCOMPARE(dollars(Money::parse("999.50")), QStringLiteral("$1,000"));
    QCOMPARE(dollars(Money::parse("-56.50")), QStringLiteral("−$57"));
    QCOMPARE(dollars(Money::parse("0.49")), QStringLiteral("$0"));
    QCOMPARE(percent(Decimal::parse("0.025")), QStringLiteral("2.5%"));
    QCOMPARE(percent(Decimal::parse("0.22")), QStringLiteral("22%"));
    QCOMPARE(percent(Decimal::parse("0.0275")), QStringLiteral("2.75%"));
  }

  void labels_and_errors_are_in_plain_words() {
    QCOMPARE(choice_label(QStringLiteral("mfj")), QStringLiteral("Married filing jointly"));
    QCOMPARE(choice_label(QStringLiteral("us-wi")), QStringLiteral("Wisconsin"));
    QCOMPARE(choice_label(QStringLiteral("something_new")), QStringLiteral("something_new"));

    const auto explain = [](const std::string& text) {
      try {
        (void)parse_plan_json(SecureBuffer::from_string(text), false);
      } catch (const std::exception& e) {
        return friendly_error(QString::fromUtf8(e.what()));
      }
      return QString();
    };
    const QString extra = explain("{\n  \"start_year\": 2026,,\n}\n");
    QVERIFY2(extra.contains(QStringLiteral("line 2")) && extra.contains(QStringLiteral("extra comma")), qPrintable(extra));
    QVERIFY2(!extra.contains(QStringLiteral("json.exception")), qPrintable(extra));
    const QString trailing = explain("{\"a\": 1,\n}");
    QVERIFY2(trailing.contains(QStringLiteral("line 2")) && trailing.contains(QStringLiteral("extra comma")), qPrintable(trailing));
    const QString missing = explain("{\"a\": 1\n \"b\": 2}");
    QVERIFY2(missing.contains(QStringLiteral("comma or colon is probably missing")), qPrintable(missing));
    const QString ends = explain("{\"a\": 1");
    QVERIFY2(ends.contains(QStringLiteral("ends too soon")), qPrintable(ends));
    // The engine's own messages pass through.
    QCOMPARE(friendly_error(QStringLiteral("a joint plan needs two people")), QStringLiteral("a joint plan needs two people"));
  }

  void editor_shows_names_and_saves_codes() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    write(path, read(kSource + QStringLiteral("/docs/example-compare.json")));
    PlanEditor e;
    e.load(path);
    // No list shows a code from the file.
    for (const auto* combo : e.findChildren<QComboBox*>()) {
      for (int i = 0; i < combo->count(); ++i) {
        const QString t = combo->itemText(i);
        QVERIFY2(!t.contains(QLatin1Char('_')) && !t.startsWith(QStringLiteral("us-")) && t != QStringLiteral("mfj") &&
                     t != QStringLiteral("true"),
                 qPrintable(combo->objectName() + QStringLiteral(": ") + t));
      }
    }
    auto* state = e.findChild<QComboBox*>(QStringLiteral("state"));
    QCOMPARE(state->currentText(), QStringLiteral("Wisconsin"));
    state->setCurrentIndex(state->findText(QStringLiteral("Arizona")));
    emit state->activated(state->currentIndex());
    QCOMPARE(read(path)["state"], nlohmann::json("us-az"));
    // A variant's changes read as words.
    bool found = false;
    for (const auto* list : e.findChildren<QListWidget*>()) {
      for (int i = 0; i < list->count(); ++i) {
        found = found || list->item(i)->text() ==
                             QStringLiteral("fill 12% bracket — Conversions: Fill a tax bracket, up to bracket: 12%");
      }
    }
    QVERIFY(found);
  }

  void typed_dollars_accepts_what_people_type() {
    QCOMPARE(typed_dollars(QStringLiteral("$900,000")).value_or(QString()), QStringLiteral("900000"));
    QCOMPARE(typed_dollars(QStringLiteral(" 1,234,567.50 ")).value_or(QString()), QStringLiteral("1234567.50"));
    QCOMPARE(typed_dollars(QStringLiteral("0")).value_or(QString()), QStringLiteral("0"));
    for (const char* bad : {"", "-5", "9,00", "1.234", "500k", "1e6", "$"}) {
      QVERIFY2(!typed_dollars(QLatin1String(bad)), bad);
    }
  }

  void new_plan_dialog_makes_a_plan_that_runs() {
    NewPlanDialog d(QDate(2026, 12, 25), false);
    const auto set = [&](const char* name, const char* text) {
      auto* l = d.findChild<QLineEdit*>(QLatin1String(name));
      QVERIFY2(l, name);
      l->setText(QLatin1String(text));
    };
    // Late in the year, the plan starts next year.
    QCOMPARE(d.findChild<QLineEdit*>(QStringLiteral("new_first_year"))->text(), QStringLiteral("2027"));
    QString error;
    QVERIFY(!d.plan(&error));
    QVERIFY2(error.contains(QStringLiteral("birth date")), qPrintable(error));
    d.accept();  // says why, and stays
    QVERIFY(d.result() != QDialog::Accepted);
    QCOMPARE(d.error_label()->text(), error);

    // Made up.
    set("new_person1_name", "Ash");
    set("new_person1_birth", "3/1/1961");
    set("new_person1_traditional", "$700,000");
    set("new_person1_ss", "32,000");
    QVERIFY(!d.plan(&error));  // the spouse, and the year benefits start
    set("new_person1_ss_from", "2028");
    set("new_person2_name", "Ash");
    set("new_person2_birth", "1963-09-15");
    set("new_spending", "80,000");
    QVERIFY(!d.plan(&error));
    QVERIFY2(error.contains(QStringLiteral("different name")), qPrintable(error));
    set("new_person2_name", "Blair");
    set("new_cash", "forty");
    QVERIFY(!d.plan(&error));
    QVERIFY2(error.contains(QStringLiteral("Cash savings")), qPrintable(error));
    set("new_cash", "$40,000");
    auto* state = d.findChild<QComboBox*>(QStringLiteral("new_state"));
    state->setCurrentIndex(state->findData(QStringLiteral("us-wi")));
    const auto plan = d.plan(&error);
    QVERIFY2(plan.has_value(), qPrintable(error));
    QCOMPARE((*plan)["filing_status"], nlohmann::json("mfj"));
    QCOMPARE((*plan)["end_year"], nlohmann::json(1963 + 95));
    QCOMPARE((*plan)["people"][0]["traditional_balance"], nlohmann::json("700000"));
    QCOMPARE((*plan)["people"][0]["birth_date"], nlohmann::json("1961-03-01"));
    QCOMPARE((*plan)["inflation"], nlohmann::json("0.025"));

    // One person: the spouse's fields don't count.
    auto* status = d.findChild<QComboBox*>(QStringLiteral("new_status"));
    status->setCurrentIndex(status->findData(QStringLiteral("single")));
    const auto single = d.plan(&error);
    QVERIFY2(single.has_value(), qPrintable(error));
    QCOMPARE((*single)["people"].size(), std::size_t{1});

    // Saved, opened and run; encrypted too, and not in the clear.
    QTemporaryDir dir;
    MainWindow w(kRules);
    w.set_kdf_profile_for_test(KdfProfile::Interactive);
    w.show();
    QVERIFY(w.welcome_page()->isVisible());
    QVERIFY(!w.edit_plan_action()->isEnabled());
    QSignalSpy done(&w.session(), &PlanSession::finished);
    const QString path = dir.filePath(QStringLiteral("new.json"));
    QVERIFY2(w.create_plan(path, *plan, std::nullopt, &error), qPrintable(error));
    QVERIFY(done.wait(20000));
    QVERIFY(w.welcome_page()->isHidden());
    QVERIFY(w.edit_plan_action()->isEnabled());
    QCOMPARE(w.result()->nominal[0].years.size(), std::size_t{1963 + 95 - 2027 + 1});
    QCOMPARE(read(path), *plan);

    const QString secret = dir.filePath(QStringLiteral("new.rtplan"));
    QVERIFY2(w.create_plan(secret, *plan, SecureBuffer::from_string("made-up test phrase"), &error), qPrintable(error));
    QVERIFY(done.wait(20000));
    QVERIFY(w.is_encrypted());
    QFile f(secret);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QVERIFY(!f.readAll().contains("Blair"));

    // Only encrypted files allowed: a plain one is refused, and not written.
    PrivacyPolicy only = w.privacy_policy();
    only.encrypted_only_exports = true;
    w.set_privacy_policy(only);
    const QString refused = dir.filePath(QStringLiteral("refused.json"));
    QVERIFY(!w.create_plan(refused, *plan, std::nullopt, &error));
    QVERIFY(!QFileInfo::exists(refused));
    only.encrypted_only_exports = false;
    w.set_privacy_policy(only);
    NewPlanDialog must(QDate(2026, 3, 1), true);
    QVERIFY(must.encrypt());
    QVERIFY(!must.findChild<QCheckBox*>(QStringLiteral("new_encrypt"))->isEnabled());
    QCOMPARE(must.findChild<QLineEdit*>(QStringLiteral("new_first_year"))->text(), QStringLiteral("2026"));
  }

  void plan_library_lists_and_moves_files_without_replacing_any() {
    QTemporaryDir dir, other;
    PlanLibrary lib;
    lib.set_folder(dir.filePath(QStringLiteral("plans")));
    const auto done = qScopeGuard([] { QSettings().remove(QStringLiteral("library")); });
    QVERIFY(lib.plans().empty());  // no folder yet, and looking doesn't make one
    QVERIFY(!QFileInfo::exists(lib.folder()));
    const auto doc = read(kSource + QStringLiteral("/docs/example-compare.json"));
    QString error;

    for (const char* bad : {"", "  ", "a/b", "a:b", ".hidden", "ends."}) {
      QVERIFY2(!PlanLibrary::name_problem(QLatin1String(bad)).isEmpty(), bad);
    }
    const QString first = lib.path_for_new(QStringLiteral("Retire at 62"), false, &error);
    QVERIFY2(!first.isEmpty(), qPrintable(error));
    write(first, doc);
    // The name is taken, encrypted or not.
    QVERIFY(lib.path_for_new(QStringLiteral("Retire at 62"), true, &error).isEmpty());
    QVERIFY(error.contains(QStringLiteral("already have")));

    // Not plans, and a broken one.
    write(QDir(lib.folder()).filePath(QStringLiteral("report.json")), nlohmann::json{{"rows", 3}});
    QFile broken(QDir(lib.folder()).filePath(QStringLiteral("broken.json")));
    QVERIFY(broken.open(QIODevice::WriteOnly));
    broken.write("{ oops");
    broken.close();
    // Encrypted: nothing from inside it.
    const QString secret = lib.path_for_new(QStringLiteral("Secret"), true, &error);
    write_file_atomic_private(QFile::encodeName(secret).toStdString(),
                              encrypt_plan_text(doc.dump(), SecureBuffer::from_string("made up"), KdfProfile::FastTest));
    // Opened from elsewhere.
    const QString away = other.filePath(QStringLiteral("away.json"));
    write(away, doc);
    lib.opened(away);
    lib.opened(first);  // in the folder: listed once

    const auto find = [&](const QString& path) -> std::optional<PlanEntry> {
      for (const auto& e : lib.plans()) {
        if (e.path == path) return e;
      }
      return std::nullopt;
    };
    QCOMPARE(lib.plans().size(), std::size_t{4});
    QCOMPARE(find(first)->people, QStringLiteral("Pat and Lee"));
    QCOMPARE(find(first)->years, QStringLiteral("2026–2035"));
    QVERIFY(find(secret)->encrypted && find(secret)->people.isEmpty() && find(secret)->years.isEmpty());
    QVERIFY(!find(broken.fileName())->readable);
    QVERIFY(!find(away)->in_library);

    // A favorite comes first, and stays one under its new name.
    lib.set_favorite(first, true);
    QCOMPARE(lib.plans().front().path, first);
    QVERIFY(lib.rename(first, QStringLiteral("Secret"), &error).isEmpty());
    QVERIFY(QFileInfo::exists(first));
    const QString renamed = lib.rename(first, QStringLiteral("Retire at 63"), &error);
    QVERIFY2(!renamed.isEmpty(), qPrintable(error));
    QVERIFY(!QFileInfo::exists(first));
    QVERIFY(find(renamed)->favorite);

    // Copies never replace each other.
    const QString copy = lib.duplicate(renamed, &error), copy2 = lib.duplicate(renamed, &error);
    QCOMPARE(QFileInfo(copy).completeBaseName(), QStringLiteral("Retire at 63 copy"));
    QCOMPARE(QFileInfo(copy2).completeBaseName(), QStringLiteral("Retire at 63 copy 2"));
    QCOMPARE(read(copy), doc);

    // Archived under a name the archive already has: both are kept.
    const QString old = lib.archive(copy, &error);
    QCOMPARE(QFileInfo(old).absolutePath(), lib.archive_folder());
    write(copy, doc);
    const QString old2 = lib.archive(copy, &error);
    QVERIFY(old2 != old && QFileInfo::exists(old) && QFileInfo::exists(old2));
    QCOMPARE(lib.archived().size(), std::size_t{2});
    QCOMPARE(lib.restore(old, &error), copy);
    QVERIFY(lib.archive(away, &error).isEmpty());  // not in the folder
    QVERIFY(QFileInfo::exists(away));

    // Off the list, not off the disk.
    lib.forget(away);
    QVERIFY(!find(away) && QFileInfo::exists(away));
    // Settings hold paths, nothing from inside a plan.
    QSettings settings;
    for (const QString& key : settings.allKeys()) {
      QVERIFY(!settings.value(key).toStringList().join(QLatin1Char('\n')).contains(QStringLiteral("Pat")));
    }
  }

  void plans_from_different_files_are_compared() {
    QTemporaryDir dir;
    PlanLibrary lib;
    lib.set_folder(dir.path());
    const auto cleanup = qScopeGuard([] { QSettings().remove(QStringLiteral("library")); });
    auto doc = read(kSource + QStringLiteral("/docs/example-compare.json"));
    QString error;
    const auto path = [&](const char* name, bool encrypted = false) { return lib.path_for_new(QLatin1String(name), encrypted, &error); };
    const QString a = path("Alpha"), b = path("Beta"), broken = path("Broken"), secret = path("Secret", true);
    write(a, doc);
    doc.erase("variants");
    doc["conversions"] = {{"strategy", "fill_bracket"}, {"fill_rate", "0.12"}};
    write(b, doc);
    // The library lists the newest first, so say which that is.
    const auto dated = [](const QString& p, int minutes_ago) {
      QFile f(p);
      return f.open(QIODevice::ReadWrite) && f.setFileTime(QDateTime::currentDateTime().addSecs(-60 * minutes_ago), QFileDevice::FileModificationTime);
    };
    QVERIFY(dated(a, 1) && dated(b, 2));
    write(broken, {{"start_year", 2026}, {"people", nlohmann::json::array()}});  // listed, but can't run
    doc["conversions"]["fill_rate"] = "0.22";
    const std::string text = encrypt_plan_text(doc.dump(), SecureBuffer::from_string("pass"), KdfProfile::FastTest);
    write_file_atomic_private(QFile::encodeName(secret).toStdString(), text);
    const QByteArray before = QCryptographicHash::hash(QByteArray::fromStdString(read(a).dump()), QCryptographicHash::Sha256);

    int asked = 0, shown = 0;
    bool give_up = true;
    ComparePlansDialog::Hooks hooks;
    hooks.rules_dir = kRules;
    hooks.unlock = [&](const QString& p, QWidget*) -> std::optional<SecureBuffer> {
      ++asked;
      if (p != secret || give_up) return std::nullopt;
      return SecureBuffer::from_string("pass");
    };
    hooks.shows_encrypted = [&] { ++shown; };
    ComparePlansDialog d(lib, {a}, std::move(hooks));
    QSignalSpy updated(&d, &ComparePlansDialog::updated);
    QVERIFY(updated.wait(30000));
    QVERIFY(!d.comparison() && d.message()->text().contains(QStringLiteral("two plans or more")));

    // The second plan does what the first one's variant does.
    QVERIFY(d.tick(b));
    QVERIFY(updated.wait(30000));
    QVERIFY2(d.comparison(), qPrintable(d.message()->text()));
    QCOMPARE(d.table()->columnCount(), 2);
    const auto own = run_plan_file(a, kRules);
    QVERIFY(d.comparison()->after_tax);
    const Money second = d.comparison()->left[1];
    QVERIFY(!d.summary()->text().isEmpty());
    d.variants()->setChecked(true);
    QCOMPARE(d.table()->columnCount(), int(own->plans.size()) + 1);
    QVERIFY(d.comparison()->left[1] == second);
    QVERIFY(d.table()->horizontalHeaderItem(1)->text().contains(QStringLiteral("Alpha: fill 12% bracket")));
    d.variants()->setChecked(false);

    // Only what differs: conversions do, the people don't.
    const auto has = [&](const char* label) {
      for (int r = 0; r < d.table()->rowCount(); ++r) {
        if (d.table()->verticalHeaderItem(r)->text() == QLatin1String(label)) return true;
      }
      return false;
    };
    QVERIFY(has("People") && has("Roth conversions"));
    d.findChild<QCheckBox*>(QStringLiteral("compare_plans_differences"))->setChecked(true);
    QVERIFY(!has("People") && has("Roth conversions"));

    // Giving up on a passphrase unticks the plan; with it, the plan joins in.
    d.tick(secret);
    QVERIFY(updated.wait(30000));
    QCOMPARE(d.table()->columnCount(), 2);
    QCOMPARE(shown, 0);
    give_up = false;
    d.tick(secret);
    QVERIFY(updated.wait(30000));
    QCOMPARE(asked, 2);
    QCOMPARE(shown, 1);
    QCOMPARE(d.table()->columnCount(), 3);

    // One that can't run says so, and the others stay.
    QVERIFY(d.tick(broken));
    QVERIFY(updated.wait(30000));
    QCOMPARE(d.table()->columnCount(), 3);
    QVERIFY(d.message()->text().contains(QStringLiteral("Broken can't be compared")));

    // Closed: nothing is left on show, and no file changed.
    d.reject();
    QVERIFY(!d.comparison() && d.table()->columnCount() == 0);
    QCOMPARE(QCryptographicHash::hash(QByteArray::fromStdString(read(a).dump()), QCryptographicHash::Sha256), before);
  }

  void comparing_an_encrypted_plan_closes_when_idle() {
    QTemporaryDir dir;
    MainWindow w(kRules);
    w.set_kdf_profile_for_test(KdfProfile::FastTest);
    w.set_keychain_store_for_test(std::make_unique<UnavailableKeychainStore>("none"));
    w.library().set_folder(dir.path());
    const auto cleanup = qScopeGuard([] { QSettings().remove(QStringLiteral("library")); });
    const auto doc = read(kSource + QStringLiteral("/docs/example-plan.json"));
    QString error;
    const QString plain = w.library().path_for_new(QStringLiteral("Plain"), false, &error);
    const QString secret = w.library().path_for_new(QStringLiteral("Secret"), true, &error);
    write(plain, doc);
    write_file_atomic_private(QFile::encodeName(secret).toStdString(),
                              encrypt_plan_text(doc.dump(), SecureBuffer::from_string("pass"), KdfProfile::FastTest));
    QSignalSpy done(&w.session(), &PlanSession::finished);
    QVERIFY(w.open_encrypted(secret, SecureBuffer::from_string("pass")));
    QVERIFY(done.wait(20000));
    // The open plan's own passphrase is used, without asking. Idle, the window
    // closes and the plan locks.
    bool compared = false;
    QTimer::singleShot(0, &w, [&] {
      ComparePlansDialog* d = w.compare_plans();
      QVERIFY(d && d->tick(plain));
      connect(d, &ComparePlansDialog::updated, &w, [&w, &compared, d] {
        if (compared || !d->comparison()) return;
        compared = true;
        w.set_auto_lock_ms_for_test(60);
      });
    });
    w.findChild<QAction*>(QStringLiteral("action_compare_plans"))->trigger();  // returns when it closes
    QVERIFY(compared);
    QVERIFY(!w.compare_plans());
    QVERIFY(w.is_locked());
  }

  void my_plans_window_searches_and_acts_on_the_selected_plan() {
    QTemporaryDir dir;
    MainWindow w(kRules);
    w.set_kdf_profile_for_test(KdfProfile::FastTest);
    auto kc_ptr = std::make_unique<MemoryKeychainStore>(true, "Memory Keychain (test)");
    auto* kc = kc_ptr.get();
    w.set_keychain_store_for_test(std::move(kc_ptr));
    PlanLibrary& lib = w.library();
    lib.set_folder(dir.path());
    const auto cleanup = qScopeGuard([] { QSettings().remove(QStringLiteral("library")); });
    auto doc = read(kSource + QStringLiteral("/docs/example-compare.json"));
    QString error;
    const QString a = lib.path_for_new(QStringLiteral("Alpha"), false, &error);
    const QString b = lib.path_for_new(QStringLiteral("Beta"), false, &error);
    write(a, doc);
    doc["people"][0]["name"] = "Quinn";
    write(b, doc);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(a);
    QVERIFY(done.wait(20000));

    {
      PlanLibraryDialog d(lib, w.session().path(), false, true);
      connect(&d, &PlanLibraryDialog::moved, &w, &MainWindow::plan_file_moved);
      d.show();
      QCOMPARE(d.selected(), a);
      // The open plan stays put, but can be renamed: the window follows it.
      QVERIFY(!d.archive_selected());
      QVERIFY(!d.trash_selected());
      QVERIFY(QFileInfo::exists(a));
      QVERIFY(!d.rename_selected(QStringLiteral("Beta")));
      QVERIFY(d.message()->text().contains(QStringLiteral("already a plan")));
      QVERIFY(d.rename_selected(QStringLiteral("Gamma")));
      QVERIFY(done.wait(20000));
      QCOMPARE(w.session().path(), QDir(dir.path()).filePath(QStringLiteral("Gamma.json")));

      // A search hides the selected plan: nothing is left to act on.
      d.search()->setText(QStringLiteral("quinn 2035"));
      QVERIFY(d.selected().isEmpty());
      QVERIFY(!d.duplicate_selected());
      QVERIFY(d.select(b));
      // Sorted by a click, the row still acts on its own plan.
      d.search()->clear();
      d.table()->sortItems(1, Qt::DescendingOrder);
      QCOMPARE(d.selected(), b);
      QVERIFY(d.archive_selected());
      QVERIFY(!QFileInfo::exists(b));
      d.show_archived()->setChecked(true);
      QCOMPARE(d.table()->rowCount(), 1);
      QVERIFY(d.archive_selected());  // restores
      QVERIFY(QFileInfo::exists(b));
      d.show_archived()->setChecked(false);
      QCOMPARE(d.table()->rowCount(), 2);

      // Only encrypted copies allowed: no plain duplicate.
      PlanLibraryDialog strict(lib, QString(), false, false);
      QVERIFY(strict.select(b));
      QVERIFY(!strict.duplicate_selected());
    }

    // An encrypted plan's saved passphrase follows a rename.
    const QString secret = lib.path_for_new(QStringLiteral("Secret"), true, &error);
    QVERIFY2(w.create_plan(secret, doc, SecureBuffer::from_string("made up"), &error), qPrintable(error));
    QVERIFY(done.wait(20000));
    QVERIFY(w.store_current_passphrase_in_keychain(&error));
    PlanLibraryDialog d(lib, secret, false, true);
    connect(&d, &PlanLibraryDialog::moved, &w, &MainWindow::plan_file_moved);
    QVERIFY(d.rename_selected(QStringLiteral("Quiet")));
    QVERIFY(done.wait(20000));
    QVERIFY(w.is_encrypted() && !w.is_locked());
    const QString quiet = QDir(dir.path()).filePath(QStringLiteral("Quiet.rtplan"));
    QCOMPARE(w.session().path(), quiet);
    auto moved = retrieve_plan_passphrase(*kc, QFile::encodeName(quiet).toStdString());
    QVERIFY(moved.ok());
    moved.secret->clear();
    QVERIFY(!retrieve_plan_passphrase(*kc, QFile::encodeName(secret).toStdString()).ok());
    // Locked, it can't be renamed.
    PlanLibraryDialog locked(lib, quiet, true, true);
    QVERIFY(!locked.rename_selected(QStringLiteral("Other")));
    QVERIFY(QFileInfo::exists(quiet));
  }

  void snapshots_keep_and_return_the_plan_as_it_was() {
    QTemporaryDir dir;
    PlanLibrary lib;
    lib.set_folder(dir.path());
    const auto cleanup = qScopeGuard([] { QSettings().remove(QStringLiteral("library")); });
    const auto one = read(kSource + QStringLiteral("/docs/example-compare.json"));
    auto two = one, three = one;
    two["end_year"] = 2036;
    three["end_year"] = 2037;
    QString error;
    const QString plan = lib.path_for_new(QStringLiteral("Mine"), false, &error);
    write(plan, one);
    QVERIFY(list_snapshots(plan).empty());
    const QDateTime noon(QDate(2026, 12, 25), QTime(12, 0));
    const QString first = take_snapshot(plan, QStringLiteral("Before the Roth change"), &error, noon);
    QVERIFY2(!first.isEmpty(), qPrintable(error));
    write(plan, two);
    // The same second: both are kept.
    const QString second = take_snapshot(plan, {}, &error, noon);
    QVERIFY(second != first);
    QVERIFY(take_snapshot(plan, QStringLiteral("a/b"), &error).isEmpty());
    auto all = list_snapshots(plan);
    QCOMPARE(all.size(), std::size_t{2});
    QCOMPARE(all[1].note, QStringLiteral("Before the Roth change"));
    QCOMPARE(all[1].when, noon);
    QCOMPARE(read(first), one);
    QCOMPARE(lib.plans().size(), std::size_t{1});  // snapshots aren't listed as plans

    // The plan's text is already a snapshot: no other is made.
    QVERIFY(restore_snapshot(plan, first, &error));
    QCOMPARE(read(plan), one);
    QCOMPARE(list_snapshots(plan).size(), std::size_t{2});
    // It isn't: it is kept first.
    write(plan, three);
    QVERIFY(restore_snapshot(plan, first, &error));
    all = list_snapshots(plan);
    QCOMPARE(all.size(), std::size_t{3});
    QCOMPARE(read(all[0].path), three);

    // They follow the plan's name and place, and join any already there.
    const QString renamed = lib.rename(plan, QStringLiteral("Ours"), &error);
    QCOMPARE(list_snapshots(renamed).size(), std::size_t{3});
    QVERIFY(list_snapshots(plan).empty());
    const QString old = lib.archive(renamed, &error);
    QCOMPARE(list_snapshots(old).size(), std::size_t{3});
    write(renamed, two);
    QVERIFY(!take_snapshot(renamed, {}, &error, noon).isEmpty());
    QVERIFY(QFile::remove(renamed));
    const QString back = lib.restore(old, &error);
    QCOMPARE(back, renamed);
    QCOMPARE(list_snapshots(back).size(), std::size_t{4});
  }

  void snapshots_window_restores_the_open_plan() {
    QTemporaryDir dir;
    MainWindow w(kRules);
    w.set_kdf_profile_for_test(KdfProfile::FastTest);
    w.set_keychain_store_for_test(std::make_unique<UnavailableKeychainStore>("none"));
    w.library().set_folder(dir.path());
    const auto cleanup = qScopeGuard([] { QSettings().remove(QStringLiteral("library")); });
    auto* action = w.findChild<QAction*>(QStringLiteral("action_snapshots"));
    QVERIFY(action && !action->isEnabled());
    auto doc = read(kSource + QStringLiteral("/docs/example-compare.json"));
    QString error;
    QSignalSpy done(&w.session(), &PlanSession::finished);
    const QString plan = dir.filePath(QStringLiteral("Mine.json"));
    QVERIFY(w.create_plan(plan, doc, std::nullopt, &error));
    QVERIFY(done.wait(20000));
    QVERIFY(action->isEnabled());

    const auto restore = [&](const QString& s, QString* e) { return w.restore_open_plan(s, e); };
    const auto copy = [&](const QString& s, QString* e) { return w.open_snapshot_copy(s, e); };
    SnapshotsDialog d(plan, false, true, restore, copy);
    d.note()->setText(QStringLiteral("start"));
    QVERIFY(d.take());
    QCOMPARE(d.table()->rowCount(), 1);
    doc["end_year"] = 2036;
    write(plan, doc);
    QVERIFY(done.wait(20000));
    QCOMPARE(w.result()->plans.size(), std::size_t{4});
    done.clear();
    QVERIFY2(d.restore_selected(), qPrintable(d.message()->text()));
    QVERIFY(done.wait(20000));
    QCOMPARE(read(plan)["end_year"].get<int>(), 2035);
    QCOMPARE(d.table()->rowCount(), 2);  // what it replaced was kept
    done.clear();
    QVERIFY(d.copy_selected());
    QVERIFY(done.wait(20000));
    QVERIFY(w.session().path() != plan);
    QVERIFY(QFileInfo(w.session().path()).completeBaseName().startsWith(QStringLiteral("Mine 20")));

    // Only encrypted files allowed, and the plan isn't.
    SnapshotsDialog strict(plan, false, false, restore, copy);
    QVERIFY(!strict.take() && !strict.restore_selected() && !strict.copy_selected());

    // Encrypted: the copy is too, and one from before a passphrase change
    // doesn't replace the plan.
    const QString secret = dir.filePath(QStringLiteral("Secret.rtplan"));
    done.clear();
    QVERIFY(w.create_plan(secret, doc, SecureBuffer::from_string("made up"), &error));
    QVERIFY(done.wait(20000));
    const QString snap = take_snapshot(secret, {}, &error);
    QVERIFY(is_encrypted_plan_file(QFile::encodeName(snap).toStdString()));
    QVERIFY2(w.restore_open_plan(snap, &error), qPrintable(error));
    QVERIFY(w.change_passphrase(SecureBuffer::from_string("made up"), SecureBuffer::from_string("another"), &error));
    QFile now(secret);
    QVERIFY(now.open(QIODevice::ReadOnly));
    const QByteArray before = now.readAll();
    now.close();
    QVERIFY(!w.restore_open_plan(snap, &error));
    QVERIFY(error.contains(QStringLiteral("passphrase")));
    QVERIFY(now.open(QIODevice::ReadOnly));
    QCOMPARE(now.readAll(), before);
    w.lock_plan(QStringLiteral("test"));
    QVERIFY(!action->isEnabled());
    QVERIFY(!w.restore_open_plan(snap, &error));
  }

  void notes_show_and_a_variant_becomes_the_base() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("p.json"));
    write(path, read(kSource + QStringLiteral("/docs/example-compare.json")));
    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    PlanEditor* e = w.editor();
    auto* shown = w.findChild<QLabel*>(QStringLiteral("summary_own_note"));
    auto* picker = w.plan_picker();
    QVERIFY(shown);
    std::map<std::string, retiretier::Money> before, ending;
    for (std::size_t i = 0; i < w.result()->plans.size(); ++i) {
      before.emplace(w.result()->plans[i].name, w.result()->nominal[i].total_state);
      ending.emplace(w.result()->plans[i].name, ending_value(w.result()->nominal[i]));
    }

    // A name and a note typed together are both saved.
    e->select_variant(1);
    auto* name = e->findChild<QLineEdit*>(QStringLiteral("variant_name"));
    auto* note = e->findChild<QLineEdit*>(QStringLiteral("variant_note"));
    QVERIFY(name && note);
    const QString old_name = name->text();
    note->setText(QStringLiteral("<b>Ask</b> the adviser"));
    QMetaObject::invokeMethod(note, "textEdited", Q_ARG(QString, note->text()));
    QVERIFY(e->is_dirty());
    done.clear();
    QVERIFY(e->commit_pending());
    QVERIFY(!e->is_dirty());
    QVERIFY(done.wait(20000));
    QCOMPARE(w.result()->plans[2].note, std::string("<b>Ask</b> the adviser"));
    picker->setCurrentIndex(2);
    QCOMPARE(shown->text(), QStringLiteral("<b>Ask</b> the adviser"));
    QCOMPARE(shown->textFormat(), Qt::PlainText);

    done.clear();
    QVERIFY(e->make_variant_base(1));
    QVERIFY(done.wait(20000));
    const auto doc = read(path);
    QCOMPARE(QString::fromStdString(doc["name"].get<std::string>()), old_name);
    QCOMPARE(w.result()->plans.front().note, std::string("<b>Ask</b> the adviser"));
    QCOMPARE(w.result()->plans.size(), before.size());
    for (std::size_t i = 0; i < w.result()->plans.size(); ++i) {
      QVERIFY(before.at(w.result()->plans[i].name) == w.result()->nominal[i].total_state);
      QVERIFY(ending.at(w.result()->plans[i].name) == ending_value(w.result()->nominal[i]));
    }
    // One undo puts it back.
    e->undo();
    QCOMPARE(read(path)["variants"][1]["name"].get<std::string>(), old_name.toStdString());
    QVERIFY(e->set_variant_note(1, QString()));
    QVERIFY(!read(path)["variants"][1].contains("description"));
  }

  void checklist_says_what_is_needed_and_where_to_find_it() {
    const auto sections = plan_checklist();
    QVERIFY(sections.size() > 1);
    QString all;
    for (const auto& s : sections) {
      QVERIFY(!s.items.empty());
      for (const auto& i : s.items) {
        QVERIFY(!i.what.isEmpty() && !i.where.isEmpty());
        all += i.what + QLatin1Char('\n');
      }
    }
    // Each amount New plan asks for is in the first part.
    QString first;
    for (const auto& i : sections.front().items) first += i.what + QLatin1Char('\n');
    for (const char* asked : {"Birth date", "Filing status", "Traditional IRA", "Roth IRA", "Social Security", "Spending",
                              "Cash savings"}) {
      QVERIFY2(first.contains(QLatin1String(asked)), asked);
    }
    NewPlanDialog dlg(QDate(2026, 12, 25), false);
    QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("new_checklist")));
    ChecklistDialog d;
    const QString shown = d.text()->toPlainText();
    for (const QString& what : all.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) QVERIFY2(shown.contains(what), qPrintable(what));
  }

  void best_plan_is_found_saved_and_summarized() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("p.json"));
    write(path, read(kSource + QStringLiteral("/tests/data/best-plan.json")));  // short, to be quick
    MainWindow w(kRules);
    auto* go = w.findChild<QAction*>(QStringLiteral("action_best_plan"));
    QVERIFY(go && !go->isEnabled());
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    BestPlanPage* page = w.best_plan_page();
    auto* save = page->findChild<QPushButton*>(QStringLiteral("best_plan_save"));
    auto* summary = page->findChild<QPushButton*>(QStringLiteral("best_plan_summary"));
    auto* status = page->findChild<QLabel*>(QStringLiteral("best_plan_status"));
    QVERIFY(!page->result() && save->isHidden() && summary->isHidden());

    // Stopped: nothing to show, and it can run again.
    QSignalSpy found(page, &BestPlanPage::finished);
    QVERIFY(go->isEnabled());
    go->trigger();
    QCOMPARE(w.tabs()->currentWidget(), page);
    QVERIFY(page->running());
    page->stop();
    QVERIFY(found.wait(60000));
    QVERIFY(!page->result());
    QCOMPARE(status->text(), QStringLiteral("Stopped."));

    page->start();
    QVERIFY(found.wait(300000));
    QVERIFY2(page->result(), qPrintable(status->text()));
    QVERIFY(page->result()->improves);
    const QString text = page->text()->toPlainText();
    for (const char* part : {"The best plan found", "Lee claims Social Security at", "Next to your plan",
                             "What matters most", "In bad markets", "isn't a guarantee or financial advice"}) {
      QVERIFY2(text.contains(QLatin1String(part)), qPrintable(text));
    }
    QVERIFY(!text.contains(QStringLiteral("couldn't be checked")));

    // The accountant's page.
    QVERIFY(!summary->isHidden());
    summary->click();
    auto* dialog = page->findChild<AccountantSummaryDialog*>();
    QVERIFY(dialog);
    const QString sheet = dialog->text()->toPlainText();
    for (const char* part : {"starting point", "What the plan suggests", "Year by year", "Convert to Roth", "What it assumes",
                             "Questions to ask"}) {
      QVERIFY2(sheet.contains(QLatin1String(part)), qPrintable(sheet));
    }
    QVERIFY(dialog->findChild<QPushButton*>(QStringLiteral("accountant_print"))->isEnabled());
    dialog->close();

    // Saved as a variant: it gives what the page said, and the result stays current.
    const auto best = page->result()->best_result.ending_after_tax;
    done.clear();
    save->click();
    QVERIFY(done.count() > 0 || done.wait(20000));
    QTRY_COMPARE(w.result()->plans.size(), std::size_t{2});
    QCOMPARE(QString::fromStdString(w.result()->plans[1].name), QStringLiteral("Best plan"));
    QVERIFY(w.result()->nominal[1].ending_after_tax == best);
    QVERIFY(!page->out_of_date());
    QVERIFY(status->text().contains(QStringLiteral("Saved as the variant")));

    // A change to the plan marks it out of date.
    done.clear();
    QVERIFY(w.editor()->edit(QStringLiteral("cash_balance"), QStringLiteral("61000")));
    QVERIFY(done.count() > 0 || done.wait(20000));
    QTRY_VERIFY(page->out_of_date());
    QVERIFY(status->text().contains(QStringLiteral("has changed")));
    QVERIFY(!save->isEnabled() && !summary->isEnabled());
  }

  void claiming_ages_are_compared() {
    QTemporaryDir dir;
    // A widow, with a short plan to be quick.
    auto doc = read(kSource + QStringLiteral("/docs/example-widowed.json"));
    doc["end_year"] = 2040;
    const QString path = dir.filePath(QStringLiteral("w.json"));
    write(path, doc);
    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    ClaimingPage* page = w.claiming_page();
    auto* run = page->findChild<QPushButton*>(QStringLiteral("claiming_run"));
    auto* status = page->findChild<QLabel*>(QStringLiteral("claiming_status"));
    auto* grid = page->findChild<QTableWidget*>(QStringLiteral("claiming_survivor"));
    auto* year = page->findChild<QComboBox*>(QStringLiteral("claiming_year"));
    auto* summary = page->findChild<QLabel*>(QStringLiteral("claiming_survivor_summary"));
    auto* detail = page->findChild<QLabel*>(QStringLiteral("claiming_survivor_detail"));
    QVERIFY(!page->result() && run->isEnabled());
    QSignalSpy compared(page, &ClaimingPage::finished);
    run->click();
    QVERIFY(compared.wait(120000));
    QVERIFY2(page->result(), qPrintable(status->text()));

    // One person: the survivor grid says it all.
    QVERIFY(grid->currentItem() && grid->currentItem()->text().contains(QStringLiteral("★")));
    const auto* found = page->result();
    QVERIFY(found->survivor && !found->own);
    const SurvivorAges& s = *found->survivor;
    QCOMPARE(grid->rowCount(), int(s.own_ages.size()));
    QCOMPARE(grid->columnCount(), int(s.survivor_ages.size()));
    QCOMPARE(s.result.horizons, (std::vector<int>{2040, 2035, 2030}));

    // The plan's own box agrees with the plan, and the best has the most.
    int best = 0, yours = 0;
    for (int r = 0; r < grid->rowCount(); ++r) {
      for (int c = 0; c < grid->columnCount(); ++c) {
        const auto& cell = s.result.runs[std::size_t(r * grid->columnCount() + c)];
        const auto* item = grid->item(r, c);
        QVERIFY(item->toolTip().contains(dollars(cell.value[0])));
        if (item->text().contains(QStringLiteral("●"))) {
          ++yours;
          QVERIFY(cell.ages == (std::vector<AgeYM>{AgeYM{70, 0}, s.plan_age}));
          QVERIFY(cell.value[0] == *w.result()->nominal.front().ending_after_tax);
        }
        if (!item->text().contains(QStringLiteral("★"))) continue;
        ++best;
        QVERIFY(summary->text().contains(dollars(cell.value[0] - cell.unfunded[0])));
        for (const auto& other : s.result.runs) QVERIFY(other.unfunded[0] > Money{} || other.value[0] <= cell.value[0]);
      }
    }
    QCOMPARE(best, 1);
    QCOMPARE(yours, 1);

    // A box says what is behind it, also for an earlier year.
    grid->setCurrentCell(0, 0);
    QCOMPARE(detail->text(), grid->item(0, 0)->toolTip());
    const QString before = detail->text();
    year->setCurrentIndex(2);
    QCOMPARE(grid->currentRow(), 0);
    QVERIFY(detail->text() != before && detail->text().contains(dollars(s.result.runs[0].value[2])));

    // The best is chosen to begin with. A choice is saved as a variant that
    // gives what the box said, and the comparison stays current.
    auto* save = page->findChild<QPushButton*>(QStringLiteral("claiming_survivor_save"));
    year->setCurrentIndex(0);
    grid->setCurrentCell(1, 2);
    const auto& chosen = s.result.runs[std::size_t(grid->columnCount() + 2)];
    QVERIFY(save->isEnabled());
    done.clear();
    save->click();
    QVERIFY(done.count() > 0 || done.wait(20000));
    QTRY_COMPARE(w.result()->plans.size(), std::size_t{2});
    const NamedPlan& saved = w.result()->plans[1];
    QVERIFY(detail->text().startsWith(QString::fromStdString(saved.name)));
    QVERIFY(*saved.plan.people[0].social_security_claim_age == chosen.ages[0]);
    QVERIFY(*saved.plan.people[0].survivor_benefit_age == chosen.ages[1]);
    QVERIFY(*w.result()->nominal[1].ending_after_tax == chosen.value[0]);
    QVERIFY(!page->out_of_date() && status->text().contains(QStringLiteral("Saved as the variant")));
    // The plan's own ages have nothing to save.
    for (int k = 0; k < grid->rowCount() * grid->columnCount(); ++k) {
      const int r = k / grid->columnCount(), c = k % grid->columnCount();
      if (grid->item(r, c)->text().contains(QStringLiteral("●"))) grid->setCurrentCell(r, c);
    }
    QVERIFY(!save->isEnabled());

    // A change marks it out of date; locking or closing forgets it.
    done.clear();
    QVERIFY(w.editor()->edit(QStringLiteral("spending"), QStringLiteral("41000")));
    QVERIFY(done.count() > 0 || done.wait(20000));
    QTRY_VERIFY(page->out_of_date());
    QVERIFY(status->text().contains(QStringLiteral("has changed")) && !grid->isEnabled() && run->isEnabled());
    page->clear();
    QVERIFY(!page->result() && grid->rowCount() == 0 && detail->text().isEmpty() && !run->isEnabled());
  }

  void claiming_ages_for_two_and_without_a_pia() {
    ClaimingPage page({[] { return kRules; }, [](const QString& name, const auto&, const auto&) { return name; }});
    auto* run = page.findChild<QPushButton*>(QStringLiteral("claiming_run"));
    auto* status = page.findChild<QLabel*>(QStringLiteral("claiming_status"));
    const auto load = [](const char* file) {
      return plan_from_json(read(kSource + QLatin1String(file)));
    };
    page.set_plan(QStringLiteral("a"), load("/docs/example-plan.json"), std::nullopt, "1");
    QVERIFY(!run->isEnabled());
    QVERIFY(status->text().contains(QStringLiteral("PIA")));

    // Two people, one of whom dies: both grids.
    Plan plan = load("/docs/example-claiming.json");
    plan.people[0].death_date = Date{2028, 6, 30};
    plan.end_year = 2031;
    plan.people[0].social_security_claim_age = AgeYM{66, 6};  // not a whole age: still there
    page.set_plan(QStringLiteral("b"), plan, std::nullopt, "2");
    QSignalSpy compared(&page, &ClaimingPage::finished);
    page.start();
    QVERIFY(compared.wait(120000));
    QVERIFY2(page.result(), qPrintable(status->text()));
    QVERIFY(page.result()->survivor && page.result()->own);
    for (const char* name : {"claiming_survivor", "claiming_own"}) {
      const auto* grid = page.findChild<QTableWidget*>(QLatin1String(name));
      QVERIFY(!grid->isHidden() && grid->rowCount() > 1 && grid->columnCount() > 1);
      int yours = 0;
      for (int k = 0; k < grid->rowCount() * grid->columnCount(); ++k) {
        yours += grid->item(k / grid->columnCount(), k % grid->columnCount())->text().contains(QStringLiteral("●"));
      }
      QCOMPARE(yours, 1);
    }

    // Closed while it runs: nothing comes back.
    page.start();
    page.clear();
    QVERIFY(compared.wait(120000));
    QVERIFY(!page.result());
  }

  void accountant_summary_print_can_be_refused() {
    AccountantSummaryDialog d(QStringLiteral("<p>x</p>"), QStringLiteral("Not allowed."));
    auto* print = d.findChild<QPushButton*>(QStringLiteral("accountant_print"));
    QVERIFY(!print->isEnabled());
    QCOMPARE(print->toolTip(), QStringLiteral("Not allowed."));
  }

  void run_buttons_start_the_search_and_the_stress_test() {
    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(kSource + QStringLiteral("/docs/example-compare.json"));
    QVERIFY(done.wait(20000));
    for (const char* name : {"search_run", "stress_run"}) {
      auto* run = w.findChild<QPushButton*>(QLatin1String(name));
      QVERIFY(run);
      const bool search = QLatin1String(name) == QLatin1String("search_run");
      QCheckBox* on = search ? w.search_toggle() : w.stress_toggle();
      QVERIFY(!on->isChecked());
      QVERIFY(!run->parentWidget()->isHidden());
      QVERIFY(on->parentWidget()->isHidden());
      run->click();
      QVERIFY(on->isChecked());
      QVERIFY(run->parentWidget()->isHidden());
      QVERIFY(!on->parentWidget()->isHidden());
      on->setChecked(false);
      QVERIFY(!run->parentWidget()->isHidden());
    }
  }

  void year_table_keeps_the_year_and_hides_empty_columns() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("p.json"));
    write(path, read(kSource + QStringLiteral("/docs/example-compare.json")));
    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    QTableView* v = w.years_view();
    auto* m = v->model();
    auto* note = w.findChild<QLabel*>(QStringLiteral("years_hidden"));
    QVERIFY(note);
    const auto column = [&](const char* header) {
      for (int c = 0; c < m->columnCount(); ++c) {
        if (m->headerData(c, Qt::Horizontal).toString() == QLatin1String(header)) return c;
      }
      return -1;
    };
    // The rows are headed by their years, whatever the order.
    QVERIFY(v->isColumnHidden(column("Year")) && !v->verticalHeader()->isHidden());
    QCOMPARE(m->headerData(0, Qt::Vertical).toInt(), 2026);
    auto* by_year = w.findChild<QToolButton*>(QStringLiteral("years_by_year"));
    QVERIFY(by_year);
    by_year->click();
    QCOMPARE(m->headerData(0, Qt::Vertical).toInt(), 2035);
    v->sortByColumn(column("AGI"), Qt::AscendingOrder);
    for (int r = 0; r < m->rowCount(); ++r) {
      QCOMPARE(m->headerData(r, Qt::Vertical).toString(), m->index(r, 0).data().toString());
    }
    by_year->click();
    QCOMPARE(m->headerData(0, Qt::Vertical).toInt(), 2026);

    // Hidden exactly when every year is $0 or blank.
    int hidden = 0;
    for (int c = 1; c < m->columnCount(); ++c) {
      bool none = true;
      for (int r = 0; r < m->rowCount(); ++r) {
        const QVariant raw = m->index(r, c).data(kRawRole);
        none = none && (raw.metaType().id() == QMetaType::LongLong ? raw.toLongLong() == 0 : raw.toString().isEmpty());
      }
      const QString header = m->headerData(c, Qt::Horizontal).toString();
      QVERIFY2(v->isColumnHidden(c) == none, qPrintable(header));
      if (none) {
        ++hidden;
        QVERIFY2(note->text().contains(header), qPrintable(header));
      }
    }
    QVERIFY(hidden > 0);
    emit note->linkActivated(QStringLiteral("#"));
    for (int c = 1; c < m->columnCount(); ++c) QVERIFY(!v->isColumnHidden(c));
    emit note->linkActivated(QStringLiteral("#"));
    QVERIFY(v->isColumnHidden(column("QCDs")));
    // Locked or closed, nothing is left to read.
    YearTableModel empty;
    QVERIFY(!empty.empty_column(0));
  }

  void help_is_built_in_and_its_links_work() {
    HelpDialog d;
    QVERIFY(!d.show_page(QStringLiteral("nothing.md")));
    static const QRegularExpression link(QStringLiteral("\\]\\(([^)#]+)"));
    for (const QString& page : {QStringLiteral("guide.md"), QStringLiteral("glossary.md")}) {
      QVERIFY(d.show_page(page));
      QVERIFY(d.text()->toPlainText().size() > 500);
      QFile f(QStringLiteral(":/docs/") + page);
      QVERIFY(f.open(QIODevice::ReadOnly));
      const QString source = QString::fromUtf8(f.readAll());
      for (auto it = link.globalMatch(source); it.hasNext();) {
        const QString to = it.next().captured(1);
        QVERIFY2(d.show_page(to), qPrintable(to));
      }
    }
    QVERIFY(d.show_page(QStringLiteral("glossary.md")));
    for (const char* term : {"IRMAA", "MAGI", "QCD", "PIA", "RMD"}) QVERIFY2(d.find(QLatin1String(term)), term);
    QVERIFY(!d.find(QStringLiteral("zebra")));
  }

  void amounts_and_dates_read_as_people_write_them() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("p.json"));
    write(path, read(kSource + QStringLiteral("/docs/example-compare.json")));
    PlanEditor e;
    e.load(path);
    auto* spending = e.findChild<QLineEdit*>(QStringLiteral("spending"));
    auto* birth = e.findChild<QLineEdit*>(QStringLiteral("people/0/birth_date"));
    QVERIFY(spending && birth);
    QCOMPARE(spending->text(), QStringLiteral("$100,000"));
    QCOMPARE(e.field_text(QStringLiteral("spending")), QStringLiteral("100000"));
    QVERIFY(!e.is_dirty());
    const std::string born = read(path)["people"][0]["birth_date"];
    QCOMPARE(e.field_text(QStringLiteral("people/0/birth_date")), QString::fromStdString(born));
    QCOMPARE(birth->text(),
             QDate::fromString(QString::fromStdString(born), Qt::ISODate).toString(QStringLiteral("MM/dd/yyyy")));

    // Any way of typing the same amount changes nothing, and is tidied.
    const auto file = [&] {
      QFile f(path);
      return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };
    const QByteArray before = file();
    for (const char* same : {"100000", "$100000", "100,000", " $100,000.00 "}) {
      QVERIFY(!e.edit(QStringLiteral("spending"), QLatin1String(same)));
      QCOMPARE(spending->text(), QStringLiteral("$100,000"));
      QVERIFY(!e.is_dirty());
    }
    QCOMPARE(file(), before);
    QVERIFY(e.edit(QStringLiteral("spending"), QStringLiteral("$1,234,567.5")));
    QCOMPARE(read(path)["spending"].get<std::string>(), std::string("1234567.50"));
    QCOMPARE(spending->text(), QStringLiteral("$1,234,567.50"));
    // The file keeps dates as it always has.
    QVERIFY(e.edit(QStringLiteral("people/0/birth_date"), QStringLiteral("9/5/1961")));
    QCOMPARE(read(path)["people"][0]["birth_date"].get<std::string>(), std::string("1961-09-05"));
    QCOMPARE(birth->text(), QStringLiteral("09/05/1961"));
    QVERIFY(!e.edit(QStringLiteral("people/0/birth_date"), QStringLiteral("02/30/1961")));
    QCOMPARE(read(path)["people"][0]["birth_date"].get<std::string>(), std::string("1961-09-05"));
  }

  void rare_fields_wait_behind_more_options_unless_in_use() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("p.json"));
    auto doc = read(kSource + QStringLiteral("/docs/example-compare.json"));
    doc["people"][0]["rmd_applicable_age"] = 75;
    write(path, doc);
    PlanEditor e;
    e.load(path);
    const auto hidden = [&](const char* key) { return e.findChild<QWidget*>(QLatin1String(key))->isHidden(); };
    QVERIFY(!hidden("people/0/traditional_balance") && !hidden("spending"));
    QVERIFY(!hidden("people/0/rmd_applicable_age"));  // the plan sets it
    QVERIFY(hidden("people/1/rmd_applicable_age"));
    QVERIFY(hidden("people/0/blind"));

    // The button names what it hides, and opens its own section only.
    auto* box = qobject_cast<QGroupBox*>(e.findChild<QWidget*>(QStringLiteral("people/0/blind"))->parentWidget());
    QVERIFY(box);
    auto* more = box->findChild<QPushButton*>(QStringLiteral("more_options"));
    QVERIFY(more && more->text().startsWith(QStringLiteral("More options (")));
    QVERIFY(more->toolTip().contains(QStringLiteral("Blind")));
    more->click();
    QVERIFY(!hidden("people/0/blind") && hidden("people/1/blind"));
    more->click();
    QVERIFY(hidden("people/0/blind"));

    // Set from elsewhere, it shows; every field can still be edited.
    QVERIFY(e.edit(QStringLiteral("people/1/qcd_annual"), QStringLiteral("5000")));
    QVERIFY(!hidden("people/1/qcd_annual"));
    // Something typed needs it: married filing separately asks about the spouse.
    QVERIFY(hidden("lived_with_spouse"));
    doc["people"].erase(1);
    doc["filing_status"] = "single";
    const QString alone = dir.filePath(QStringLiteral("alone.json"));
    write(alone, doc);
    e.load(alone);
    QVERIFY(hidden("lived_with_spouse"));
    QVERIFY(e.edit(QStringLiteral("filing_status"), QStringLiteral("mfs")));
    QVERIFY(!hidden("lived_with_spouse"));
  }

  void a_late_spouse_is_entered_for_one_person_and_asks_for_the_rest() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("p.json"));
    auto doc = read(kSource + QStringLiteral("/docs/example-compare.json"));
    write(path, doc);
    PlanEditor e;
    e.load(path);
    QVERIFY(!e.findChild<QWidget*>(QStringLiteral("people/0/late_spouse/birth_date")));  // a couple
    write(path, nlohmann::json::parse(R"({"start_year": 2027, "end_year": 2030, "filing_status": "single",
      "investment_return": "0.05",
      "people": [{"name": "Lee", "birth_date": "1964-03-15", "traditional_balance": "100000"}]})"));
    PlanEditor one;
    one.load(path);
    const QString late = QStringLiteral("people/0/late_spouse/");
    const auto widget = [&](const QString& key) { return one.findChild<QWidget*>(key); };
    QVERIFY(widget(late + QStringLiteral("birth_date"))->isHidden());
    // One of them asks for the others, and nothing is saved until they're in.
    const QString before = QString::fromStdString(read(path).dump());
    one.edit(late + QStringLiteral("birth_date"), QStringLiteral("2/10/1958"));
    QVERIFY(!widget(late + QStringLiteral("death_date"))->isHidden());
    QVERIFY(!widget(late + QStringLiteral("social_security_pia"))->isHidden());
    QCOMPARE(QString::fromStdString(read(path).dump()), before);
    one.edit(late + QStringLiteral("death_date"), QStringLiteral("8/10/2024"));
    one.edit(late + QStringLiteral("social_security_pia"), QStringLiteral("$2,400"));
    one.edit(QStringLiteral("people/0/social_security_pia"), QStringLiteral("1500"));
    QCOMPARE(QString::fromStdString(read(path).dump()), before);
    QVERIFY(one.edit(QStringLiteral("people/0/social_security_claim_age"), QStringLiteral("70")));
    const auto saved = read(path)["people"][0];
    QCOMPARE(saved["late_spouse"]["death_date"].get<std::string>(), std::string("2024-08-10"));
    QVERIFY(one.edit(QStringLiteral("people/0/survivor_benefit_age"), QStringLiteral("63")));
    const auto r = retiretier::run_plan(retiretier::plan_from_json(read(path)), (kSource + QStringLiteral("/rules")).toStdString());
    QVERIFY(r.years[0].people[0].social_security > retiretier::Money{});
  }

  void example_opens_as_an_editable_copy_and_best_link_switches() {
    QStandardPaths::setTestModeEnabled(true);
    const auto restore = qScopeGuard([] { QStandardPaths::setTestModeEnabled(false); });
    MainWindow w(kRules);
    w.set_rules_reference_year_for_test(2026, QStringLiteral("2026-12-20"));
    w.show();
    QSignalSpy done(&w.session(), &PlanSession::finished);
    QString error;
    QVERIFY2(w.open_example(&error), qPrintable(error));
    QVERIFY(done.wait(20000));
    QVERIFY(QFileInfo(w.session().path()).isWritable());
    QVERIFY(w.session().path() != kSource + QStringLiteral("/docs/example-compare.json"));

    // Wisconsin's next year isn't out: said calmly, not as stale rules.
    QVERIFY(w.rule_freshness().only_pending_years());
    QVERIFY2(w.stale_rules_label()->text().startsWith(QStringLiteral("Wisconsin figures for 2027")),
             qPrintable(w.stale_rules_label()->text()));
    QVERIFY(!w.rules_badge()->text().contains(QStringLiteral("stale")));

    // The Best line's link shows that plan, and then has nothing to link to.
    QCOMPARE(w.plan_picker()->currentIndex(), 0);
    QVERIFY2(w.summary_best()->text().contains(QStringLiteral("href=\"#1\"")), qPrintable(w.summary_best()->text()));
    emit w.summary_best()->linkActivated(QStringLiteral("#1"));
    QCOMPARE(w.plan_picker()->currentIndex(), 1);
    QVERIFY(!w.summary_best()->text().contains(QStringLiteral("href")));
    QFile::remove(w.session().path());
  }

  void a_broken_file_gets_a_compact_plain_message() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("{\n  \"start_year\": 2026,,\n}\n");
    f.close();
    MainWindow w(kRules);
    w.resize(1280, 780);
    w.show();
    QSignalSpy failed(&w.session(), &PlanSession::failed);
    w.open(path);
    QVERIFY(failed.wait(20000));
    QVERIFY(w.error_banner()->text().contains(QStringLiteral("line 2")));
    QVERIFY(!w.error_banner()->text().contains(QStringLiteral("json.exception")));
    QVERIFY(w.error_banner()->toolTip().contains(QStringLiteral("parse error")));  // the details
    QTest::qWait(50);
    QVERIFY2(w.error_banner()->height() < 120, qPrintable(QString::number(w.error_banner()->height())));
  }

  void year_table_matches_the_engine() {
    const auto r = run_plan_file(kSource + QStringLiteral("/docs/example-aca.json"), kRules);
    QCOMPARE(r->plans.size(), std::size_t{4});
    QVERIFY(r->inflation.has_value());
    QCOMPARE(r->real.size(), r->plans.size());
    YearTableModel m;
    m.set_plan(r->plans[2].plan, r->nominal[2]);
    const auto& years = r->nominal[2].years;
    QCOMPARE(m.rowCount(), static_cast<int>(years.size()));
    const int fed = m.column(QStringLiteral("Federal"));
    const int conv = m.column(QStringLiteral("Converted"));
    const int ptc = m.column(QStringLiteral("Premium credit"));
    const int trad = m.column(QStringLiteral("Traditional end"));
    const int total = m.column(QStringLiteral("Total tax"));
    QVERIFY(fed >= 0 && conv >= 0 && ptc >= 0 && trad >= 0 && total >= 0);
    QCOMPARE(m.column(QStringLiteral("Dividends")), -1);  // no brokerage account in this plan
    for (int row = 0; row < m.rowCount(); ++row) {
      const auto& y = years[static_cast<std::size_t>(row)];
      Money c, t;
      for (const auto& p : y.people) {
        c += p.conversion;
        t += p.traditional_end;
      }
      QCOMPARE(m.data(m.index(row, 0), kRawRole).toInt(), y.year);
      QCOMPARE(m.data(m.index(row, fed), kRawRole).toLongLong(), y.federal.total_federal_tax().cents());
      QCOMPARE(m.data(m.index(row, conv), kRawRole).toLongLong(), c.cents());
      QCOMPARE(m.data(m.index(row, trad), kRawRole).toLongLong(), t.cents());
      QCOMPARE(m.data(m.index(row, total), kRawRole).toLongLong(), y.total_tax.cents());
      QCOMPARE(m.data(m.index(row, ptc), kRawRole).toLongLong(),
               y.premium_tax_credit ? y.premium_tax_credit->credit.cents() : 0);
      QCOMPARE(m.data(m.index(row, total)).toString(), dollars(y.total_tax));
    }
    // Start-year dollars are the engine's own conversion.
    m.set_plan(r->plans[2].plan, r->real[2]);
    const auto expect = to_start_year_dollars(r->plans[2].plan, r->nominal[2], *r->inflation);
    QCOMPARE(m.data(m.index(m.rowCount() - 1, total), kRawRole).toLongLong(), expect.years.back().total_tax.cents());
  }

  void compare_table_matches_the_engine() {
    const auto r = run_plan_file(kSource + QStringLiteral("/docs/example-aca.json"), kRules);
    CompareModel m;
    m.set_plans(r->plans, r->nominal);
    QCOMPARE(m.rowCount(), 4);
    for (int row = 0; row < 4; ++row) {
      const auto& res = r->nominal[static_cast<std::size_t>(row)];
      QCOMPARE(m.data(m.index(row, 0)).toString(), QString::fromStdString(r->plans[static_cast<std::size_t>(row)].name));
      QCOMPARE(m.data(m.index(row, 4), kRawRole).toLongLong(), res.total.cents());
      QCOMPARE(m.data(m.index(row, CompareModel::kValueColumn), kRawRole).toLongLong(), res.ending_after_tax->cents());
    }
    // The hand-written best variant, as the CLI's compare test has it.
    QCOMPARE(m.data(m.index(2, CompareModel::kValueColumn)).toString(), QStringLiteral("$1,122,711"));
  }

  void session_reruns_when_the_file_is_saved() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    auto doc = read(kSource + QStringLiteral("/docs/example-claiming.json"));
    write(path, doc);

    PlanSession s(kRules);
    QSignalSpy done(&s, &PlanSession::finished);
    QSignalSpy failed(&s, &PlanSession::failed);
    s.open(path);
    QVERIFY(done.wait(20000));
    auto first = done.takeFirst().at(0).value<std::shared_ptr<const SessionResult>>();
    QVERIFY(first);
    const Money spending = first->nominal[0].years[0].spending;

    // Saved in place with more spending: runs again.
    doc["spending"] = "95000";
    write(path, doc);
    QVERIFY(done.wait(20000));
    auto second = done.takeFirst().at(0).value<std::shared_ptr<const SessionResult>>();
    QCOMPARE(second->nominal[0].years[0].spending, Money::dollars(95000));
    QVERIFY(second->nominal[0].years[0].spending != spending);

    // Saved by rename: still watched.
    doc["spending"] = "80000";
    write_by_rename(path, doc);
    QVERIFY(done.wait(20000));
    auto third = done.takeFirst().at(0).value<std::shared_ptr<const SessionResult>>();
    QCOMPARE(third->nominal[0].years[0].spending, Money::dollars(80000));

    // A broken file: an error, not a result.
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write("{ \"start_year\": ");
    f.close();
    QVERIFY(failed.wait(20000));
    QVERIFY(failed.takeFirst().at(0).toString().contains(QStringLiteral("not valid JSON")));

    // A plan the engine refuses: its message.
    doc["filing_status"] = "married";
    write(path, doc);
    QVERIFY(failed.wait(20000));
    QVERIFY(!failed.takeFirst().at(0).toString().isEmpty());
    QCOMPARE(done.count(), 0);
  }

  void window_shows_results_errors_and_units() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    auto doc = read(kSource + QStringLiteral("/docs/example-aca.json"));
    write(path, doc);
    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    QVERIFY(w.result());
    QCOMPARE(w.plan_picker()->count(), 4);
    QCOMPARE(w.units_picker()->count(), 2);
    QVERIFY(!w.error_banner()->isVisibleTo(&w));
    QCOMPARE(w.summary_value()->text(), dollars(*w.result()->nominal[0].ending_after_tax));

    // Another plan; then start-year dollars.
    w.plan_picker()->setCurrentIndex(2);
    QCOMPARE(w.summary_value()->text(), QStringLiteral("$1,122,711"));
    w.units_picker()->setCurrentIndex(1);
    QVERIFY(w.showing_real());
    QCOMPARE(w.summary_value()->text(), QStringLiteral("$775,193"));
    QCOMPARE(w.compare_model().data(w.compare_model().index(2, CompareModel::kValueColumn)).toString(),
             QStringLiteral("$775,193"));

    // A broken save: the banner, and the last results stay.
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write("not json");
    f.close();
    QSignalSpy failed(&w.session(), &PlanSession::failed);
    QVERIFY(failed.wait(20000));
    QVERIFY(w.error_banner()->isVisibleTo(&w));
    QVERIFY(w.error_banner()->text().contains(QStringLiteral("last results")));
    QCOMPARE(w.summary_value()->text(), QStringLiteral("$775,193"));

    // Fixed: the banner goes; the plan and units chosen stay chosen.
    write(path, doc);
    QVERIFY(done.wait(20000));
    QVERIFY(!w.error_banner()->isVisibleTo(&w));
    QCOMPARE(w.plan_picker()->currentIndex(), 2);
    QVERIFY(w.showing_real());

    // One plan, no inflation: no comparison tab, nominal only.
    auto single = read(kSource + QStringLiteral("/docs/example-plan.json"));
    write(path, single);
    QVERIFY(done.wait(20000));
    QCOMPARE(w.plan_picker()->count(), 1);
    QVERIFY(!w.units_picker()->isEnabled());
    QVERIFY(!w.showing_real());
    QVERIFY(!w.tabs()->isTabEnabled(w.tabs()->indexOf(w.compare_page())));
  }

  void menu_has_open_and_run_again() {
    MainWindow w(kRules);
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
#ifndef Q_OS_MACOS
    QVERIFY(!w.menuBar()->isNativeMenuBar());
    QVERIFY(w.menuBar()->isVisible());
#endif
    QStringList shortcuts;
    for (QAction* menu : w.menuBar()->actions()) {
      for (QAction* a : menu->menu()->actions()) shortcuts << a->shortcut().toString();
    }
    QVERIFY(shortcuts.contains(QKeySequence(QKeySequence::Open).toString()));
    QVERIFY(shortcuts.contains(QKeySequence(QKeySequence::Refresh).toString()));
  }

  void chart_basics() {
    QCOMPARE(compact_dollars(0), QStringLiteral("$0"));
    QCOMPARE(compact_dollars(99900), QStringLiteral("$999"));
    QCOMPARE(compact_dollars(25000000), QStringLiteral("$250K"));
    QCOMPARE(compact_dollars(150000000), QStringLiteral("$1.5M"));
    QCOMPARE(compact_dollars(-120000), QStringLiteral("\u2212$1.2K"));
    StackedBarChart c;
    c.resize(600, 300);
    c.set_data(QStringLiteral("t"), {2026, 2027, 2028},
               {{QStringLiteral("A"), 0, {100000, 0, 5000000}}, {QStringLiteral("B"), 1, {50000, -10, 0}}});
    QCOMPARE(c.total(0), qint64{150000});
    QCOMPARE(c.total(1), qint64{0});  // a negative draws as zero
    // The axis clears the tallest bar at a round step: $50,000 tallest, 5 ticks of $10,000.
    QCOMPARE(c.axis_max(), qint64{5000000});
    QCOMPARE(c.axis_ticks(), 5);
    c.set_data(QStringLiteral("t"), {2026}, {{QStringLiteral("A"), 0, {4100000}}});  // $41,000: 5 x $10,000
    QCOMPARE(c.axis_max(), qint64{5000000});
    c.set_data(QStringLiteral("t"), {2026}, {{QStringLiteral("A"), 0, {88300000}}});  // $883,000: 4 x $250,000 = $1M
    QCOMPARE(c.axis_max(), qint64{100000000});
    c.set_data(QStringLiteral("t"), {2026, 2027, 2028},
               {{QStringLiteral("A"), 0, {100000, 0, 5000000}}, {QStringLiteral("B"), 1, {50000, -10, 0}}});
    QVERIFY(c.bar_rect(1).isEmpty());
    QVERIFY(c.bar_rect(2).height() > c.bar_rect(0).height());
    QCOMPARE(c.bar_at(c.bar_rect(2).center()), 2);
    QCOMPARE(c.bar_at(QPoint(1, 1)), -1);
    QCOMPARE(c.hover_text(0), QStringLiteral("2026\nB  $500\nA  $1,000\nTotal  $1,500"));

    // Light and dark: the palette's own steps for each, on its own surface.
    const QRect bar = c.bar_rect(2);
    const QPoint inside(bar.center().x(), bar.bottom() - 2);
    QCOMPARE(c.grab().toImage().pixelColor(inside).name(), QStringLiteral("#257de0"));
    QCOMPARE(c.grab().toImage().pixelColor(2, 2).name(), QStringLiteral("#ffffff"));
    QPalette dark = c.palette();
    dark.setColor(QPalette::Window, QColor("#202020"));
    c.setPalette(dark);
    QCOMPARE(c.grab().toImage().pixelColor(inside).name(), QStringLiteral("#338ced"));
    QCOMPARE(c.grab().toImage().pixelColor(2, 2).name(), QStringLiteral("#191919"));
  }

  void charts_match_the_engine() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    write(path, read(kSource + QStringLiteral("/docs/example-aca.json")));
    MainWindow w(kRules);
    w.resize(1100, 720);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    w.tabs()->setCurrentWidget(w.charts_page());

    const auto& years = w.result()->nominal[0].years;
    auto* bal = w.balances_chart();
    auto* tax = w.tax_chart();
    QCOMPARE(bal->years(), static_cast<int>(years.size()));
    QCOMPARE(bal->series().size(), std::size_t{3});  // traditional, Roth, cash: no brokerage account
    for (int i = 0; i < bal->years(); ++i) {
      const auto& y = years[static_cast<std::size_t>(i)];
      Money t;
      for (const auto& p : y.people) t += p.traditional_end + p.roth_end;
      QCOMPARE(bal->total(i), (t + y.cash_end).cents());
      QCOMPARE(tax->total(i), y.total_tax.cents());
    }

    // Hover a year: its figures.
    QTest::mouseMove(tax, tax->bar_rect(2).center());
    QTRY_COMPARE(tax->hovered(), 2);
    QVERIFY(tax->hover_text(2).startsWith(QString::number(years[2].year)));
    QVERIFY(tax->hover_text(2).contains(dollars(years[2].total_tax)));

    // The bottom segment wears slot 1 (the report's traditional / federal blue).
    const QImage img = bal->grab().toImage();
    const QRect bar = bal->bar_rect(0);
    QCOMPARE(img.pixelColor(bar.center().x(), bar.bottom() - 2).name(), QStringLiteral("#257de0"));

    // Start-year dollars: the engine's own conversion.
    w.units_picker()->setCurrentIndex(1);
    const auto& real = w.result()->real[0].years;
    QCOMPARE(tax->total(static_cast<int>(real.size()) - 1), real.back().total_tax.cents());
  }

  void search_matches_the_engine() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    write(path, read(kSource + QStringLiteral("/docs/example-aca.json")));
    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    QVERIFY(!w.result()->search);
    QCOMPARE(w.search_model().rowCount(), 0);

    w.search_toggle()->setChecked(true);
    QVERIFY(w.busy()->isVisibleTo(&w));
    QVERIFY(done.wait(60000));
    QVERIFY(!w.busy()->isVisibleTo(&w));
    QVERIFY(w.result()->search && w.result()->search_real);

    // The same as running the search directly.
    RulesCache cache(kRules.toStdString());
    SearchSpec spec;
    spec.inflation = w.result()->inflation;
    const auto direct = search_strategies(w.result()->plans[0].plan, spec, cache);
    w.units_picker()->setCurrentIndex(1);
    const auto& m = w.search_model();
    QCOMPARE(m.rowCount(), static_cast<int>(direct.runs.size()));
    for (int row = 0; row < m.rowCount(); ++row) {
      const auto& run = direct.runs[static_cast<std::size_t>(row)];
      QCOMPARE(m.data(m.index(row, SearchModel::Value), kRawRole).toLongLong(), run.value.cents());
      QCOMPARE(m.data(m.index(row, SearchModel::Tax), kRawRole).toLongLong(), run.tax.cents());
    }
    // As the CLI reports it (docs/strategy-search.md).
    QCOMPARE(direct.combinations, std::size_t{182});
    QCOMPARE(m.rowCount(), 43);
    QCOMPARE(m.data(m.index(0, SearchModel::Value)).toString(), QStringLiteral("$775,193"));
    QCOMPARE(m.as_written_row(), 26);
    QVERIFY(m.data(m.index(26, SearchModel::Strategy)).toString().contains(QStringLiteral("as written")));
    QVERIFY(w.search_summary()->text().contains(QStringLiteral("ranks 27 of 43")));
    QVERIFY(w.search_summary()->text().contains(QStringLiteral("variants are not used")));

    // Nominal: the nominal search.
    w.units_picker()->setCurrentIndex(0);
    QCOMPARE(m.data(m.index(0, SearchModel::Value), kRawRole).toLongLong(), w.result()->search->runs[0].value.cents());

    // A save reruns the search too; turning it off clears it.
    write(path, read(kSource + QStringLiteral("/docs/example-aca.json")));
    QVERIFY(done.wait(60000));
    QVERIFY(w.result()->search);
    w.search_toggle()->setChecked(false);
    QVERIFY(done.wait(20000));
    QVERIFY(!w.result()->search);
    QCOMPARE(m.rowCount(), 0);
    QVERIFY(w.search_summary()->text().contains(QStringLiteral("Finds a better way")));
  }

  void shares_of_runs() {
    QCOMPARE(share(0, 0), QStringLiteral("—"));
    QCOMPARE(share(69, 69), QStringLiteral("100.0%"));
    QCOMPARE(share(68, 69), QStringLiteral("98.6%"));
    QCOMPARE(share(65, 69), QStringLiteral("94.2%"));
    QCOMPARE(share(1, 3), QStringLiteral("33.3%"));
    QCOMPARE(share(2, 3), QStringLiteral("66.7%"));
    QCOMPARE(share(1, 8), QStringLiteral("12.5%"));  // 12.5 exactly
    QCOMPARE(share(1, 16), QStringLiteral("6.3%"));  // 6.25: half away from zero
    QCOMPARE(share(0, 5), QStringLiteral("0.0%"));
  }

  void range_chart_basics() {
    RangeChart c;
    c.resize(800, 300);
    QCOMPARE(c.row_at(QPoint(400, 150)), -1);
    c.set_data(QStringLiteral("Ending value"),
               {{QStringLiteral("a"), 10000000, 20000000, 30000000, 40000000, 50000000, QStringLiteral("Funded")},
                {QStringLiteral("b"), 0, 5000000, 9000000, 60000000, 72000000, {}}});
    // $720K tops out at $750K: 3 steps of $250K.
    QCOMPARE(c.axis_max(), qint64{75000000});
    QCOMPARE(c.axis_ticks(), 3);
    QVERIFY(c.x_of(0) < c.x_of(10000000));
    QCOMPARE(c.x_of(75000000), c.x_of(99999999));  // clamped to the axis
    for (int i = 0; i < 2; ++i) {
      const QRect box = c.box_rect(i);
      QVERIFY(!box.isEmpty());
      QCOMPARE(c.row_at(box.center()), i);
      QCOMPARE(c.row_at(QPoint(4, box.center().y())), i);  // the name too
    }
    QVERIFY(c.box_rect(0).bottom() < c.box_rect(1).top());
    QCOMPARE(c.box_rect(5), QRect());
    const QStringList lines = c.hover_text(0).split(QLatin1Char('\n'));
    QCOMPARE(lines.size(), 7);
    QCOMPARE(lines.front(), QStringLiteral("a"));
    QVERIFY(lines.contains(QStringLiteral("Median  $300,000")));
    QCOMPARE(lines.back(), QStringLiteral("Funded"));
    QCOMPARE(c.hover_text(1).split(QLatin1Char('\n')).size(), 6);
    // Paints in both themes without trouble.
    QImage light(c.size(), QImage::Format_ARGB32);
    c.render(&light);
    QPalette dark = c.palette();
    dark.setColor(QPalette::Window, QColor("#191919"));
    c.setPalette(dark);
    QImage night(c.size(), QImage::Format_ARGB32);
    c.render(&night);
    QVERIFY(light != night);
    c.clear();
    QVERIFY(c.rows().empty());
  }

  void stress_with_stock_shares_by_account() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    write(path, read(kSource + QStringLiteral("/docs/example-brokerage.json")));
    PlanEditor ed;
    ed.load(path);
    QVERIFY(ed.edit(QStringLiteral("people/0/traditional_stock_share"), QStringLiteral("20")));
    QVERIFY(ed.edit(QStringLiteral("people/0/roth_stock_share"), QStringLiteral("100")));
    QVERIFY(ed.edit(QStringLiteral("brokerage/stock_share"), QStringLiteral("70")));
    QVERIFY(!ed.edit(QStringLiteral("brokerage/stock_share"), QStringLiteral("120")));
    ed.load(path);  // the refused edit goes
    const auto doc = read(path);
    QCOMPARE(Decimal::parse(doc["people"][0]["traditional_stock_share"].get<std::string>()), Decimal::parse("0.2"));
    QCOMPARE(Decimal::parse(doc["people"][0]["roth_stock_share"].get<std::string>()), Decimal::parse("1"));
    QCOMPARE(Decimal::parse(doc["brokerage"]["stock_share"].get<std::string>()), Decimal::parse("0.7"));

    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    w.stress_toggle()->setChecked(true);
    QVERIFY(done.wait(120000));
    QVERIFY(w.result()->stress);
    const QString text = w.stress_summary()->text();
    QVERIFY2(text.contains(QStringLiteral("traditional 20%")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("brokerage 70%")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("Of all its money")), qPrintable(text));
    const auto direct = summarize_stress(run_stress(plans_from_json(read(path)),
                                                    load_return_history(w.returns_file().toStdString()),
                                                    w.result()->stress->spec, kRules.toStdString()));
    QCOMPARE(w.result()->stress->summary.at(0).p50.cents(), direct.at(0).p50.cents());
  }

  void stress_settings_are_saved_with_the_plan() {
    QTemporaryDir dir;
    const QString first = dir.filePath(QStringLiteral("a.json")), second = dir.filePath(QStringLiteral("b.json"));
    auto doc = read(kSource + QStringLiteral("/docs/example-compare.json"));
    write(first, doc);
    doc["stress_test"] = {{"stocks", "0.35"}, {"method", "bootstrap"}, {"runs", 60}};
    write(second, doc);
    {
      MainWindow w(kRules);
      QSignalSpy done(&w.session(), &PlanSession::finished);
      QVERIFY(!w.stress_save()->isEnabled());
      w.open(first);
      QVERIFY(done.wait(20000));
      QVERIFY(!w.stress_save()->isEnabled());  // nothing to save yet
      const QByteArray base = w.editor()->base_fingerprint();
      w.stress_fee()->setValue(0.65);
      w.stress_stocks()->setValue(70);
      QVERIFY(w.stress_save()->isEnabled());
      QVERIFY(!read(first).contains("stress_test"));  // only when asked
      w.stress_save()->click();
      QVERIFY(!w.stress_save()->isEnabled());
      QCOMPARE(w.stress_save()->text(), QStringLiteral("Saved with plan"));
      const auto saved = stress_settings_from_json(read(first)["stress_test"]);
      QVERIFY(saved.fee == Decimal::parse("0.0065") && saved.stock_share == Decimal::parse("0.7"));
      QCOMPARE(w.editor()->base_fingerprint(), base);  // the best plan found still stands
      QVERIFY(done.wait(20000));
      QCOMPARE(w.stress_fee()->value(), 0.65);

      // A change not saved survives another run of the same plan.
      w.stress_fee()->setValue(0.9);
      QVERIFY(w.editor()->edit(QStringLiteral("spending"), QStringLiteral("61000")));
      QVERIFY(done.wait(20000));
      QCOMPARE(w.stress_fee()->value(), 0.9);
      QVERIFY(w.stress_save()->isEnabled());

      // Another plan brings its own, and doesn't inherit these.
      w.open(second);
      QVERIFY(done.wait(20000));
      QCOMPARE(w.stress_stocks()->value(), 35);
      QCOMPARE(w.stress_fee()->value(), 0.0);
      QCOMPARE(w.stress_method()->currentIndex(), 1);
      QCOMPARE(w.stress_runs()->value(), 60);
      QVERIFY(w.stress_runs()->isEnabled());

      // Back to the defaults and saved: the file no longer has any.
      w.stress_stocks()->setValue(60);
      w.stress_method()->setCurrentIndex(0);
      w.stress_runs()->setValue(1000);
      w.stress_save()->click();
      QVERIFY(!read(second).contains("stress_test"));
      QVERIFY(!w.stress_save()->isEnabled());
      w.editor()->undo();
      QVERIFY(done.wait(20000));
      QTRY_COMPARE(w.stress_stocks()->value(), 35);
    }
    // In a new window, and run with them.
    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(first);
    QVERIFY(done.wait(20000));
    QCOMPARE(w.stress_fee()->value(), 0.65);
    QCOMPARE(w.stress_stocks()->value(), 70);
    w.stress_toggle()->setChecked(true);
    QTRY_VERIFY_WITH_TIMEOUT(w.result()->stress, 60000);
    QVERIFY(w.result()->stress->spec.fee == Decimal::parse("0.0065"));
    QVERIFY(w.stress_summary()->text().contains(QStringLiteral("Fees of 0.65% a year")));
    // With the test on, opening another plan runs it with that plan's settings.
    w.open(second);
    QTRY_VERIFY_WITH_TIMEOUT(w.result() && w.result()->path.endsWith(QStringLiteral("b.json")) && w.result()->stress &&
                                 w.result()->stress->result.sequences.size() == 60, 60000);
    QVERIFY(w.stress_model().rowCount() > 0);
  }

  void stress_with_historical_inflation() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    write(path, read(kSource + QStringLiteral("/docs/example-brokerage.json")));
    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    QVERIFY(w.stress_historical_inflation()->isEnabled());
    w.stress_historical_inflation()->setChecked(true);
    w.stress_toggle()->setChecked(true);
    QVERIFY(done.wait(120000));
    QVERIFY(w.result()->stress);
    const auto& st = *w.result()->stress;
    QVERIFY(st.spec.historical_inflation);
    QVERIFY(w.stress_summary()->text().contains(QStringLiteral("Returns and inflation are each year's own")));
    // The same as the engine on its own.
    const auto plans = plans_from_json(read(path));
    const auto history = load_return_history(w.returns_file().toStdString());
    const auto direct = summarize_stress(run_stress(plans, history, st.spec, kRules.toStdString()));
    QCOMPARE(st.summary.at(0).p50.cents(), direct.at(0).p50.cents());
    // Parametric has no history to take inflation from.
    w.stress_method()->setCurrentIndex(2);
    QVERIFY(!w.stress_historical_inflation()->isEnabled());
  }

  void stress_matches_the_engine() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    write(path, read(kSource + QStringLiteral("/docs/example-stress.json")));
    MainWindow w(kRules);
    QVERIFY(!w.returns_file().isEmpty());
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    QVERIFY(!w.result()->stress);
    QCOMPARE(w.stress_model().rowCount(), 0);
    QVERIFY(w.stress_summary()->text().contains(QStringLiteral("Shows how often your money lasts")));
    QVERIFY(!w.stress_runs()->isEnabled());

    w.stress_toggle()->setChecked(true);
    QVERIFY(w.stress_summary()->text().contains(QStringLiteral("Stress testing")));
    QVERIFY(done.wait(120000));
    QVERIFY(w.result()->stress);
    const auto& st = *w.result()->stress;
    QVERIFY(st.plan_inflation);  // rules_growth.cpi_u
    QCOMPARE(st.spec.inflation, Decimal::parse("0.025"));
    QCOMPARE(st.spec.stock_share, Decimal::parse("0.6"));

    // The table shows the engine's summary (the figures below check the run itself).
    const auto& direct = st.summary;
    QCOMPARE(direct.size(), std::size_t{4});
    const auto& m = w.stress_model();
    QCOMPARE(m.rowCount(), 4);
    for (int row = 0; row < 4; ++row) {
      const auto& d = direct[static_cast<std::size_t>(row)];
      QCOMPARE(m.data(m.index(row, StressModel::P10), kRawRole).toLongLong(), d.p10.cents());
      QCOMPARE(m.data(m.index(row, StressModel::Median), kRawRole).toLongLong(), d.p50.cents());
      QCOMPARE(m.data(m.index(row, StressModel::P90), kRawRole).toLongLong(), d.p90.cents());
      QCOMPARE(m.data(m.index(row, StressModel::MedianTax), kRawRole).toLongLong(), d.median_tax.cents());
    }
    // As the CLI reports it (docs/stress-test.md).
    QCOMPARE(m.data(m.index(0, StressModel::Plan)).toString(), QStringLiteral("no conversions"));
    QCOMPARE(m.data(m.index(0, StressModel::Funded)).toString(), QStringLiteral("100.0%"));
    QCOMPARE(m.data(m.index(0, StressModel::P10)).toString(), QStringLiteral("$939,044"));
    QCOMPARE(m.data(m.index(0, StressModel::Median)).toString(), QStringLiteral("$2,335,729"));
    QCOMPARE(m.data(m.index(0, StressModel::P90)).toString(), QStringLiteral("$4,576,545"));
    QCOMPARE(m.data(m.index(0, StressModel::WorstRun)).toString(), QStringLiteral("1966-1995"));
    QCOMPARE(m.data(m.index(0, StressModel::WorstValue)).toString(), QStringLiteral("$233,282"));
    QCOMPARE(m.data(m.index(0, StressModel::BeatsBase)).toString(), QStringLiteral("—"));
    QCOMPARE(m.data(m.index(1, StressModel::BeatsBase)).toString(), QStringLiteral("89.9%"));
    QCOMPARE(m.data(m.index(2, StressModel::Funded)).toString(), QStringLiteral("98.6%"));
    QVERIFY(m.data(m.index(2, StressModel::Funded), Qt::ToolTipRole)
                .toString()
                .contains(QStringLiteral("1966-1995 (first short in 2054)")));
    QCOMPARE(m.data(m.index(3, StressModel::Funded)).toString(), QStringLiteral("94.2%"));
    const QString summary = w.stress_summary()->text();
    QVERIFY(summary.contains(QStringLiteral("69 historical runs of 30 years: every window in 1928–2025")));
    QVERIFY(summary.contains(QStringLiteral("on 2.5% inflation (the plan's)")));
    QVERIFY(summary.contains(QStringLiteral("fill 22%, IRMAA tier 0 runs short in 1 of 69 (1966-1995)")));
    QVERIFY(summary.contains(QStringLiteral("fill 22% bracket runs short in 4 of 69")));
    QCOMPARE(w.stress_chart()->rows().size(), std::size_t{4});
    QCOMPARE(w.stress_chart()->rows()[0].p50, direct[0].p50.cents());

    // Random years: the count and seed come from the controls (set while
    // they are off, so only one bootstrap runs).
    w.stress_toggle()->setChecked(false);
    w.stress_runs()->setValue(50);
    w.stress_seed()->setValue(7);
    w.stress_method()->setCurrentIndex(1);
    QVERIFY(w.stress_runs()->isEnabled());
    w.stress_toggle()->setChecked(true);
    // Results from older settings never show as these.
    QCOMPARE(m.rowCount(), 0);
    for (int i = 0; i < 4 && !(w.result()->stress && w.result()->stress->result.sequences.size() == 50 &&
                                w.result()->stress->spec.seed == 7);
         ++i) {
      QVERIFY(done.wait(120000));
    }
    QCOMPARE(w.result()->stress->result.sequences.size(), std::size_t{50});
    QCOMPARE(w.result()->stress->result.sequences.front().label, std::string("#1"));
    QCOMPARE(m.rowCount(), 4);
    QVERIFY(w.stress_summary()->text().contains(QStringLiteral("50 runs of 30 years drawn at random")));
    QVERIFY(w.stress_summary()->text().contains(QStringLiteral("seed 7")));

    // A plan the stress test cannot take: the plans still run, and the tab says why.
    auto doc = read(kSource + QStringLiteral("/docs/example-stress.json"));
    doc.erase("ending_traditional_tax_rate");
    write(path, doc);
    QVERIFY(done.wait(120000));
    QVERIFY(!w.result()->stress);
    QVERIFY(!w.result()->stress_error.isEmpty());
    QVERIFY(!w.error_banner()->isVisible());
    QCOMPARE(m.rowCount(), 0);
    QVERIFY(w.stress_summary()->text().startsWith(QStringLiteral("The stress test could not run")));

    // No market history.
    write(path, read(kSource + QStringLiteral("/docs/example-stress.json")));
    QVERIFY(done.wait(120000));
    QVERIFY(w.result()->stress);
    w.set_returns_file(QString());
    QVERIFY(done.wait(120000));
    QVERIFY(w.stress_summary()->text().contains(QStringLiteral("no market history")));

    w.stress_toggle()->setChecked(false);
    QVERIFY(done.wait(20000));
    QVERIFY(!w.result()->stress);
    QVERIFY(w.result()->stress_error.isEmpty());
    QVERIFY(w.stress_summary()->text().contains(QStringLiteral("Shows how often your money lasts")));
  }

  void finds_the_returns() {
    QTemporaryDir dir;
    QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("data/returns")));
    const QString here = dir.filePath(QStringLiteral("data/returns/us-annual.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/data/returns/us-annual.json"), here));
    QCOMPARE(default_returns_file(dir.path()), QFileInfo(here).absoluteFilePath());
    const QString source = kSource + QStringLiteral("/data/returns/us-annual.json");
    // Installed: bin/ beside share/retiretier/data/returns.
    QTemporaryDir prefix;
    QVERIFY(QDir(prefix.path()).mkpath(QStringLiteral("bin")));
    QVERIFY(QDir(prefix.path()).mkpath(QStringLiteral("share/retiretier/data/returns")));
    const QString shared = prefix.filePath(QStringLiteral("share/retiretier/data/returns/us-annual.json"));
    QVERIFY(QFile::copy(source, shared));
    QCOMPARE(default_returns_file(prefix.filePath(QStringLiteral("bin"))), QFileInfo(shared).absoluteFilePath());
    qputenv("RETIRETIER_RETURNS", source.toUtf8());
    QCOMPARE(default_returns_file(dir.path()), QFileInfo(source).absoluteFilePath());
    qunsetenv("RETIRETIER_RETURNS");
    QTemporaryDir none;
    const QString installed = QStringLiteral(RETIRETIER_DATA_DIR "/data/returns/us-annual.json");
    QCOMPARE(default_returns_file(none.path()), QFileInfo(installed).isFile() ? installed : source);
  }

  void percent_conversions() {
    QCOMPARE(rate_to_percent(QStringLiteral("0.05")), QStringLiteral("5"));
    QCOMPARE(rate_to_percent(QStringLiteral("0.025")), QStringLiteral("2.5"));
    QCOMPARE(rate_to_percent(QStringLiteral("0.1")), QStringLiteral("10"));
    QCOMPARE(rate_to_percent(QStringLiteral("1")), QStringLiteral("100"));
    QCOMPARE(rate_to_percent(QStringLiteral("x")), QString());
    QCOMPARE(percent_to_rate(QStringLiteral("5")).value(), QStringLiteral("0.05"));
    QCOMPARE(percent_to_rate(QStringLiteral("12.5%")).value(), QStringLiteral("0.125"));
    QCOMPARE(percent_to_rate(QStringLiteral(" 2.5 ")).value(), QStringLiteral("0.025"));
    QVERIFY(!percent_to_rate(QStringLiteral("five")).has_value());
  }

  void editor_saves_only_what_changed() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    QFile::copy(kSource + QStringLiteral("/docs/example-aca.json"), path);
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    const auto file = [&] {
      QFile f(path);
      if (!f.open(QIODevice::ReadOnly)) return QString();
      return QString::fromUtf8(f.readAll());
    };
    const QString original = file();

    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    PlanEditor* e = w.editor();
    QCOMPARE(e->field_text(QStringLiteral("spending")), QStringLiteral("70000"));
    QCOMPARE(e->field_text(QStringLiteral("investment_return")), QStringLiteral("5"));  // a percentage
    QCOMPARE(e->field_text(QStringLiteral("people/1/name")), QStringLiteral("Lee"));
    QCOMPARE(e->field_text(QStringLiteral("conversions/strategy")), QStringLiteral("fill_bracket"));
    const Money before = w.result()->nominal[0].years[0].spending;

    // A change: that value's text, nothing else; then the plan runs again.
    QVERIFY(e->edit(QStringLiteral("spending"), QStringLiteral("$75,000")));
    QString expected = original;
    expected.replace(QStringLiteral("\"spending\": \"70000\""), QStringLiteral("\"spending\": \"75000\""));
    QCOMPARE(file(), expected);
    QVERIFY(done.wait(20000));
    QCOMPARE(w.result()->nominal[0].years[0].spending, Money::dollars(75000));
    QVERIFY(w.result()->nominal[0].years[0].spending != before);
    QCOMPARE(e->field_text(QStringLiteral("spending")), QStringLiteral("75000"));

    // Rates go in as percentages; new fields join their object.
    QVERIFY(e->edit(QStringLiteral("investment_return"), QStringLiteral("4.5%")));
    QVERIFY(file().contains(QStringLiteral("\"investment_return\": \"0.045\"")));
    QVERIFY(e->edit(QStringLiteral("conversions/last_year"), QStringLiteral("2032")));
    QVERIFY(file().contains(QStringLiteral("\"conversions\": {\"strategy\": \"fill_bracket\", \"fill_rate\": \"0.12\", \"last_year\": 2032}")));
    QVERIFY(e->edit(QStringLiteral("people/0/roth_balance"), QStringLiteral("50000")));
    QVERIFY(file().contains(QStringLiteral("\"roth_balance\": \"50000\"")));
    QVERIFY(done.wait(20000));

    // Refused: not a number, a plan the engine rejects, a required field emptied. The file stays.
    const QString kept = file();
    QVERIFY(!e->edit(QStringLiteral("spending"), QStringLiteral("lots")));
    QVERIFY(e->message()->text().contains(QStringLiteral("amount")));
    QVERIFY(!e->edit(QStringLiteral("end_year"), QStringLiteral("2020")));
    QVERIFY(e->message()->text().startsWith(QStringLiteral("Not saved")));
    QVERIFY(!e->edit(QStringLiteral("people/0/birth_date"), QString()));
    QVERIFY(!e->edit(QStringLiteral("people/0/death_date"), QStringLiteral("soon")));
    QCOMPARE(file(), kept);

    // Emptying an optional field removes it.
    QVERIFY(e->edit(QStringLiteral("conversions/last_year"), QString()));
    QVERIFY(file().contains(QStringLiteral("\"conversions\": {\"strategy\": \"fill_bracket\", \"fill_rate\": \"0.12\"}")));
    QVERIFY(done.wait(20000));

    // Undo all the way back: the file as it was, byte for byte. Then redo.
    QVERIFY(e->can_undo());
    while (e->can_undo()) e->undo();
    QCOMPARE(file(), original);
    QCOMPARE(e->field_text(QStringLiteral("spending")), QStringLiteral("70000"));
    e->redo();
    QCOMPARE(file(), expected);
    QVERIFY(done.wait(20000));
    QCOMPARE(w.result()->nominal[0].years[0].spending, Money::dollars(75000));

    // The file's permissions survive the saves.
    QCOMPARE(QFile::permissions(path) & (QFile::ReadOwner | QFile::WriteOwner | QFile::ReadOther),
             QFile::ReadOwner | QFile::WriteOwner);
  }

  void editor_edits_deductions_and_wisconsin_credits() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-plan.json"), path));
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    const auto file = [&] { return read(path); };
    PlanEditor ed;
    ed.load(path);
    for (const char* key : {"medical_expenses", "medical_insurance_premiums", "property_tax", "mortgage_interest",
                            "charitable_gifts", "growth"}) {
      QVERIFY(ed.has_field(QStringLiteral("deductions/") + QLatin1String(key)));
    }
    for (const char* key : {"rent_includes_heat", "rent", "growth"}) {
      QVERIFY(ed.has_field(QStringLiteral("wisconsin_credits/") + QLatin1String(key)));
    }
    QVERIFY(!ed.has_field(QStringLiteral("wisconsin_credits/property_tax")));

    QVERIFY(ed.edit(QStringLiteral("deductions/property_tax"), QStringLiteral("$5,200")));
    QCOMPARE(file()["deductions"]["property_tax"], nlohmann::json("5200"));
    QVERIFY(ed.edit(QStringLiteral("deductions/growth"), QStringLiteral("3")));
    QCOMPARE(file()["deductions"]["growth"], nlohmann::json("0.03"));
    QVERIFY(ed.edit(QStringLiteral("deductions/medical_insurance_premiums"), QStringLiteral("$2,400")));
    QCOMPARE(file()["deductions"]["medical_insurance_premiums"], nlohmann::json("2400"));
    // Rent needs to say whether heat is included.
    QVERIFY(!ed.edit(QStringLiteral("wisconsin_credits/rent"), QStringLiteral("9000")));
    QVERIFY(ed.message()->text().contains(QStringLiteral("Rent includes heat")));
    QVERIFY(!file().contains("wisconsin_credits") || !file()["wisconsin_credits"].contains("rent"));
    QVERIFY(ed.edit(QStringLiteral("wisconsin_credits/rent_includes_heat"), QStringLiteral("true")));
    QCOMPARE(file()["wisconsin_credits"]["rent"], nlohmann::json("9000"));  // kept until then
    QCOMPARE(file()["wisconsin_credits"]["rent_includes_heat"], nlohmann::json(true));
    // The plan still runs, with both.
    const auto r = run_plan_file(path, kRules);
    QCOMPARE(r->plans.front().plan.deductions->property_tax.start, Money::dollars(5200));
    QCOMPARE(r->plans.front().plan.deductions->medical_insurance_premiums.start, Money::dollars(2400));
    QCOMPARE(r->plans.front().plan.wisconsin_credits->rent.start, Money::dollars(9000));
    // Rent is Wisconsin's: without Wisconsin as the state, it is refused.
    QVERIFY(!ed.edit(QStringLiteral("state"), QString()));
    QVERIFY(ed.message()->text().contains(QStringLiteral("us-wi")));

    // Amounts by year are shown but edited in the file.
    auto doc = file();
    doc["deductions"]["mortgage_interest"] = {{"2026", "6100"}, {"2027", "5400"}};
    write(path, doc);
    ed.load(path);
    QCOMPARE(ed.field_text(QStringLiteral("deductions/mortgage_interest")), QStringLiteral("by year (in the file)"));
    QVERIFY(!ed.edit(QStringLiteral("deductions/mortgage_interest"), QStringLiteral("100")));
    QCOMPARE(file()["deductions"]["mortgage_interest"]["2027"], nlohmann::json("5400"));

    // Deductions need no state: with the rent gone, the state can go too.
    QVERIFY(ed.edit(QStringLiteral("wisconsin_credits/rent"), QString()));
    QVERIFY(ed.edit(QStringLiteral("wisconsin_credits/rent_includes_heat"), QString()));
    QVERIFY(!file().contains("wisconsin_credits"));  // the emptied object goes too
    QVERIFY(ed.edit(QStringLiteral("state"), QString()));
    QVERIFY(run_plan_file(path, kRules)->plans.front().plan.deductions);
  }

  void editor_edits_accounts() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-plan.json"), path));
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    const auto file = [&] { return read(path); };
    PlanEditor ed;
    ed.load(path);
    // Every balance in one section, under the same keys as before.
    for (const char* key : {"people/0/traditional_balance", "people/0/roth_balance", "people/1/traditional_balance",
                            "people/1/roth_balance", "cash_balance", "cash_return", "brokerage/balance",
                            "brokerage/basis", "brokerage/dividend_yield", "brokerage/qualified_share",
                            "brokerage/price_return", "brokerage/step_up_at_death", "estate/other_assets",
                            "estate/growth"}) {
      QVERIFY2(ed.has_field(QString::fromUtf8(key)), key);
    }
    QVERIFY(!ed.has_field(QStringLiteral("estate/unused_exclusion_from_spouse")));  // a couple's is figured

    // A brokerage account, from nothing.
    QVERIFY(ed.edit(QStringLiteral("spending"), QStringLiteral("90000")));
    QVERIFY(ed.edit(QStringLiteral("brokerage/balance"), QStringLiteral("$250,000")));
    QVERIFY(ed.edit(QStringLiteral("brokerage/basis"), QStringLiteral("180000")));
    QVERIFY(ed.edit(QStringLiteral("brokerage/dividend_yield"), QStringLiteral("2")));
    QVERIFY(ed.edit(QStringLiteral("brokerage/price_return"), QStringLiteral("5")));
    QCOMPARE(file()["brokerage"], (nlohmann::json{{"balance", "250000"},
                                                  {"basis", "180000"},
                                                  {"dividend_yield", "0.02"},
                                                  {"price_return", "0.05"}}));
    auto r = run_plan_file(path, kRules);
    QVERIFY(r->plans.front().plan.brokerage);
    QCOMPARE(r->plans.front().plan.brokerage->balance, Money::dollars(250000));
    QCOMPARE(r->nominal[0].years.front().dividends, Money::dollars(5000));

    // Planned sales: a row for each of the first 5 years, named by year.
    const int start = file()["start_year"].get<int>();
    const QString second = QStringLiteral("brokerage/planned_sales/%1").arg(start + 1);
    QVERIFY(ed.has_field(QStringLiteral("brokerage/planned_sales/%1").arg(start)));
    QVERIFY(ed.has_field(QStringLiteral("brokerage/planned_sales/%1").arg(start + 4)));
    QVERIFY(!ed.has_field(QStringLiteral("brokerage/planned_sales/%1").arg(start + 5)));
    QVERIFY(ed.edit(second, QStringLiteral("100000")));
    QCOMPARE(file()["brokerage"]["planned_sales"], (nlohmann::json{{std::to_string(start + 1), "100000"}}));
    r = run_plan_file(path, kRules);
    const PlanYear& sold = r->nominal[0].years[1];
    QCOMPARE(sold.planned_sale, Money::dollars(100000));
    QVERIFY(sold.brokerage_sale >= Money::dollars(100000));
    QVERIFY(ed.edit(second, QString()));
    QVERIFY(!file()["brokerage"].contains("planned_sales"));

    // Clearing every brokerage field removes the account.
    for (const char* key : {"brokerage/balance", "brokerage/basis", "brokerage/dividend_yield",
                            "brokerage/price_return"}) {
      QVERIFY(ed.edit(QString::fromUtf8(key), QString()));
    }
    QVERIFY(!file().contains("brokerage"));

    // Other assets for the estate tax warning; cleared, the object goes.
    QVERIFY(ed.edit(QStringLiteral("estate/other_assets"), QStringLiteral("40000000")));
    QVERIFY(ed.edit(QStringLiteral("estate/growth"), QStringLiteral("3")));
    QCOMPARE(file()["estate"], (nlohmann::json{{"other_assets", "40000000"}, {"growth", "0.03"}}));
    r = run_plan_file(path, kRules);
    QVERIFY(r->nominal[0].estate_over_exclusion_from.has_value());
    QVERIFY(ed.edit(QStringLiteral("estate/other_assets"), QString()));
    QVERIFY(ed.edit(QStringLiteral("estate/growth"), QString()));
    QVERIFY(!file().contains("estate"));
  }

  void editor_edits_charitable_carryover() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-plan.json"), path));
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    const auto file = [&] { return read(path); };
    PlanEditor ed;
    ed.load(path);
    // One row for each of the 5 years before start_year (2026), named by year.
    for (int y = 2021; y <= 2025; ++y) {
      QVERIFY(ed.has_field(QStringLiteral("deductions/charitable_carryover/%1").arg(y)));
    }
    QVERIFY(!ed.has_field(QStringLiteral("deductions/charitable_carryover/2026")));
    QVERIFY(!ed.has_field(QStringLiteral("deductions/charitable_carryover/2020")));
    const auto labels = [&] {
      QStringList out;
      for (auto* l : ed.findChildren<QLabel*>()) out << l->text();
      return out;
    };
    // The rows are labeled by the year the gifts were made, oldest first.
    for (int y = 2021; y <= 2025; ++y) QVERIFY(labels().contains(QStringLiteral("Carryover from %1").arg(y)));
    QVERIFY(!labels().contains(QStringLiteral("Carryover from 2020")));
    QVERIFY(!labels().contains(QStringLiteral("Carryover, 1 years back")));

    QVERIFY(ed.edit(QStringLiteral("deductions/charitable_carryover/2025"), QStringLiteral("$4,200")));
    QVERIFY(ed.edit(QStringLiteral("deductions/charitable_carryover/2024"), QStringLiteral("1800")));
    QCOMPARE(file()["deductions"]["charitable_carryover"],
             (nlohmann::json{{"2025", "4200"}, {"2024", "1800"}}));
    const auto r = run_plan_file(path, kRules);
    const auto& carry = r->plans.front().plan.deductions->charitable_carryover;
    QCOMPARE(carry.size(), std::size_t{2});
    QCOMPARE(carry[0].year, 2024);  // oldest first
    QCOMPARE(carry[0].amount, Money::dollars(1800));
    QCOMPARE(carry[1].amount, Money::dollars(4200));

    // The rows are the 5 years before start_year and follow it: a move that
    // keeps the carryover's years in that window is fine, one that leaves
    // one out is refused.
    QVERIFY(ed.edit(QStringLiteral("deductions/charitable_carryover/2021"), QStringLiteral("300")));
    QVERIFY(!ed.edit(QStringLiteral("start_year"), QStringLiteral("2027")));
    QVERIFY(ed.message()->text().contains(QStringLiteral("charitable_carryover")));
    QVERIFY(ed.edit(QStringLiteral("deductions/charitable_carryover/2021"), QString()));
    QVERIFY(ed.edit(QStringLiteral("start_year"), QStringLiteral("2027")));
    QVERIFY(!ed.has_field(QStringLiteral("deductions/charitable_carryover/2021")));
    QCOMPARE(ed.field_text(QStringLiteral("deductions/charitable_carryover/2025")), QStringLiteral("4200"));
    QVERIFY(labels().contains(QStringLiteral("Carryover from 2026")));  // labels follow start_year
    QVERIFY(!labels().contains(QStringLiteral("Carryover from 2021")));
    QCOMPARE(ed.field_text(QStringLiteral("deductions/charitable_carryover/2026")), QString());
    QVERIFY(ed.edit(QStringLiteral("start_year"), QStringLiteral("2026")));

    // Clearing every year removes the object.
    QVERIFY(ed.edit(QStringLiteral("deductions/charitable_carryover/2025"), QString()));
    QCOMPARE(file()["deductions"]["charitable_carryover"], (nlohmann::json{{"2024", "1800"}}));
    QVERIFY(ed.edit(QStringLiteral("deductions/charitable_carryover/2024"), QString()));
    QVERIFY(!file()["deductions"].contains("charitable_carryover"));

    // Without a carryover, the first year can move, and the rows follow it.
    QVERIFY(ed.edit(QStringLiteral("start_year"), QStringLiteral("2027")));
    QVERIFY(ed.has_field(QStringLiteral("deductions/charitable_carryover/2026")));
    QVERIFY(!ed.has_field(QStringLiteral("deductions/charitable_carryover/2021")));
    QVERIFY(ed.edit(QStringLiteral("deductions/charitable_carryover/2026"), QStringLiteral("500")));
    QCOMPARE(file()["deductions"]["charitable_carryover"]["2026"], nlohmann::json("500"));
  }

  void summary_notes_wisconsin_irc_68_estimate() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    auto doc = read(kSource + QStringLiteral("/docs/example-plan.json"));
    doc.erase("variants");
    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    write(path, doc);
    w.open(path);
    QVERIFY(done.wait(20000));
    QVERIFY(!w.summary_notes()->text().contains(QStringLiteral("IRC 68")));

    // Over the applicable amount: the summary mentions the limitation,
    // and the year's note shows the limitation.
    doc["recurring_income"]["pensions_annuities"] = "600000";
    doc["deductions"] = {{"mortgage_interest", "60000"}, {"charitable_gifts", "60000"}};
    write(path, doc);
    QVERIFY(done.wait(20000));
    QVERIFY(w.result());
    QVERIFY(w.summary_notes()->text().contains(QStringLiteral("Wisconsin's IRC 68 limitation")));
    bool noted = false;
    for (const auto& s : w.result()->nominal[0].years[0].notes) {
      noted = noted || s.find("Wisconsin IRC 68 limitation") != std::string::npos;
    }
    QVERIFY(noted);
  }

  void summary_notes_estate_over_exclusion() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    auto doc = read(kSource + QStringLiteral("/docs/example-plan.json"));
    doc.erase("variants");
    doc["estate"] = {{"other_assets", "40000000"}};
    write(path, doc);
    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    QVERIFY(w.result());
    QVERIFY(w.summary_notes()->text().contains(QStringLiteral("would owe federal estate tax")));
    QVERIFY(w.result()->nominal[0].estate_over_exclusion_from.has_value());
  }

  void editor_edits_wisconsin_charitable_carryover() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-plan.json"), path));
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    const auto file = [&] { return read(path); };
    PlanEditor ed;
    ed.load(path);
    const QString wi25 = QStringLiteral("deductions/wi_charitable_carryover/2025");
    const auto row = [&](const QString& key) { return ed.findChild<QLineEdit*>(key); };
    QVERIFY(ed.has_field(wi25));
    QVERIFY(ed.has_field(QStringLiteral("deductions/wi_charitable_carryover/2021")));
    QVERIFY(row(wi25)->isEnabled());  // the plan is in Wisconsin

    // Not in the file, Wisconsin's is the federal carryover: shown greyed.
    QVERIFY(ed.edit(QStringLiteral("deductions/charitable_carryover/2025"), QStringLiteral("4200")));
    QVERIFY(ed.edit(QStringLiteral("deductions/charitable_carryover/2024"), QStringLiteral("1800")));
    QCOMPARE(ed.field_text(wi25), QString());
    QCOMPARE(row(wi25)->placeholderText(), QStringLiteral("federal: 4200"));
    QVERIFY(!file()["deductions"].contains("wi_charitable_carryover"));

    // The first change copies the federal years in, then sets this one.
    QVERIFY(ed.edit(wi25, QStringLiteral("$5,100")));
    QCOMPARE(file()["deductions"]["wi_charitable_carryover"], (nlohmann::json{{"2024", "1800"}, {"2025", "5100"}}));
    QCOMPARE(ed.field_text(QStringLiteral("deductions/wi_charitable_carryover/2024")), QStringLiteral("1800"));
    QCOMPARE(row(wi25)->placeholderText(), QStringLiteral("not set"));
    const auto r = run_plan_file(path, kRules);
    const auto& wi = r->plans.front().plan.deductions->wi_charitable_carryover;
    QVERIFY(wi.has_value());
    QCOMPARE(wi->size(), std::size_t{2});
    QCOMPARE(wi->back().amount, Money::dollars(5100));

    // Cleared, an empty one stays while there is a federal one: none, not
    // the federal amounts.
    QVERIFY(ed.edit(wi25, QString()));
    QVERIFY(ed.edit(QStringLiteral("deductions/wi_charitable_carryover/2024"), QString()));
    QCOMPARE(file()["deductions"]["wi_charitable_carryover"], nlohmann::json::object());
    QCOMPARE(row(wi25)->placeholderText(), QStringLiteral("not set"));

    // Wisconsin's own mortgage interest, in deductions.
    QVERIFY(ed.edit(QStringLiteral("deductions/wi_mortgage_interest"), QStringLiteral("$38,000")));
    QCOMPARE(file()["deductions"]["wi_mortgage_interest"], nlohmann::json("38000"));
    QCOMPARE(run_plan_file(path, kRules)->plans.front().plan.deductions->wi_mortgage_interest->start,
             Money::dollars(38000));
    // It needs Wisconsin: the state cannot go while it is there.
    QVERIFY(!ed.edit(QStringLiteral("state"), QString()));
    QVERIFY(ed.message()->text().contains(QStringLiteral("wi_mortgage_interest")));
    QVERIFY(ed.edit(QStringLiteral("deductions/wi_mortgage_interest"), QString()));
    QVERIFY(!file()["deductions"].contains("wi_mortgage_interest"));

    // Without Wisconsin as the state, the rows are off.
    QVERIFY(ed.edit(QStringLiteral("state"), QString()));
    QVERIFY(!row(wi25)->isEnabled());
    QVERIFY(row(QStringLiteral("deductions/charitable_carryover/2025"))->isEnabled());
  }

  void editor_edits_deductions_where_an_older_file_keeps_them() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-plan.json"), path));
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    const auto file = [&] { return read(path); };
    // A plan written before `deductions`: its expenses are in wisconsin_credits.
    auto doc = file();
    doc["state"] = "us-wi";
    doc["wisconsin_credits"] = {{"property_tax", "4000"}, {"growth", "0.02"}};
    write(path, doc);
    PlanEditor ed;
    ed.load(path);
    QVERIFY(ed.has_field(QStringLiteral("wisconsin_credits/property_tax")));
    QVERIFY(!ed.has_field(QStringLiteral("deductions/property_tax")));
    // Premiums are new: they go in `deductions`, so an older file has no field for them.
    QVERIFY(!ed.has_field(QStringLiteral("wisconsin_credits/medical_insurance_premiums")));
    QVERIFY(!ed.has_field(QStringLiteral("deductions/medical_insurance_premiums")));
    QVERIFY(!ed.has_field(QStringLiteral("deductions/charitable_carryover/2025")));
    QVERIFY(!ed.has_field(QStringLiteral("deductions/wi_charitable_carryover/2025")));
    QVERIFY(!ed.has_field(QStringLiteral("deductions/wi_mortgage_interest")));
    QCOMPARE(ed.field_text(QStringLiteral("wisconsin_credits/growth")), QStringLiteral("2"));
    QVERIFY(ed.edit(QStringLiteral("wisconsin_credits/medical_expenses"), QStringLiteral("7000")));
    QCOMPARE(file()["wisconsin_credits"]["medical_expenses"], nlohmann::json("7000"));
    QVERIFY(!file().contains("deductions"));
    const auto r = run_plan_file(path, kRules);
    QCOMPARE(r->plans.front().plan.deductions->medical_expenses.start, Money::dollars(7000));

    // Once the file has a deductions object (written elsewhere), the form follows it.
    doc = file();
    doc["wisconsin_credits"] = nlohmann::json::object();
    doc["deductions"] = {{"property_tax", "4000"}};
    write(path, doc);
    ed.load(path);
    QVERIFY(ed.has_field(QStringLiteral("deductions/property_tax")));
    QCOMPARE(ed.field_text(QStringLiteral("deductions/property_tax")), QStringLiteral("4000"));
  }

  void editor_follows_other_editors() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    auto doc = read(kSource + QStringLiteral("/docs/example-claiming.json"));
    write(path, doc);
    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    QSignalSpy failed(&w.session(), &PlanSession::failed);
    w.open(path);
    QVERIFY(done.wait(20000));
    QCOMPARE(w.editor()->field_text(QStringLiteral("spending")), QStringLiteral("90000"));

    // Saved by another editor: the form shows it.
    doc["spending"] = "85000";
    write(path, doc);
    QVERIFY(done.wait(20000));
    QCOMPARE(w.editor()->field_text(QStringLiteral("spending")), QStringLiteral("85000"));

    // Broken by another editor: the form waits for it to be fixed.
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write("{ oops");
    f.close();
    QVERIFY(failed.wait(20000));
    QVERIFY(w.editor()->message()->text().contains(QStringLiteral("not valid JSON")));
    QVERIFY(!w.editor()->edit(QStringLiteral("spending"), QStringLiteral("1")));
    write(path, doc);
    QVERIFY(done.wait(20000));
    QVERIFY(w.editor()->edit(QStringLiteral("spending"), QStringLiteral("80000")));

    // A file with one person: the form has one.
    auto single = read(kSource + QStringLiteral("/docs/example-plan.json"));
    write(path, single);
    QVERIFY(done.wait(20000));
    QCOMPARE(w.editor()->has_field(QStringLiteral("people/1/name")), single["people"].size() > 1);
  }


  void editor_edits_income_and_pensions() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-compare.json"), path));
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    const auto file_text = [&] {
      QFile f(path);
      const bool opened = f.open(QIODevice::ReadOnly);
      Q_UNUSED(opened);
      return QString::fromUtf8(f.readAll());
    };
    const QString original = file_text();

    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    PlanEditor* e = w.editor();
    QCOMPARE(e->tabs()->count(), 6);  // Plan, People, Income, Brokerage, Real Estate & Events, Variants
    QCOMPARE(e->field_text(QStringLiteral("recurring_income/taxable_interest")), QStringLiteral("3000"));
    QCOMPARE(e->field_text(QStringLiteral("recurring_income/pensions_annuities")), QString());

    const Money tax_before = w.result()->nominal[0].total_federal;
    QVERIFY(e->edit(QStringLiteral("recurring_income/pensions_annuities"), QStringLiteral("$24,000")));
    QVERIFY(done.wait(20000));
    QCOMPARE(read(path)["recurring_income"]["pensions_annuities"], nlohmann::json("24000"));
    QCOMPARE(w.result()->plans[0].plan.recurring.pensions_annuities.start, Money::dollars(24000));
    QVERIFY(w.result()->nominal[0].total_federal != tax_before);

    QVERIFY(e->edit(QStringLiteral("recurring_income/wages"), QStringLiteral("12000")));
    QVERIFY(e->edit(QStringLiteral("recurring_income/us_government_interest"), QStringLiteral("1500")));
    QVERIFY(done.wait(20000));
    QCOMPARE(w.result()->plans[0].plan.recurring.wages.start, Money::dollars(12000));
    QCOMPARE(w.result()->plans[0].plan.recurring.us_government_interest.start, Money::dollars(1500));

    // Clearing every recurring_income field prunes the empty object cleanly.
    // U.S. government interest is part of taxable interest, so it is cleared first.
    QVERIFY(e->edit(QStringLiteral("recurring_income/us_government_interest"), QString()));
    QVERIFY(e->edit(QStringLiteral("recurring_income/taxable_interest"), QString()));
    QVERIFY(e->edit(QStringLiteral("recurring_income/pensions_annuities"), QString()));
    QVERIFY(e->edit(QStringLiteral("recurring_income/wages"), QString()));
    QVERIFY(!read(path).contains("recurring_income"));

    // Undo restores the original file byte for byte.
    while (e->can_undo()) e->undo();
    QCOMPARE(file_text(), original);
  }

  void editor_keeps_recurring_income_given_by_year() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-compare.json"), path));
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    const auto file = [&] { return read(path); };
    const nlohmann::json wages_by_year = {{"2026", "90000"}, {"2027", "45000"}};
    const nlohmann::json pension_by_year = {{"2028", "12000"}};
    auto doc = file();
    doc["recurring_income"]["wages"] = wages_by_year;
    QVERIFY(doc.contains("variants") && doc["variants"].size() >= 1);
    doc["variants"][0]["patch"]["recurring_income"]["pensions_annuities"] = pension_by_year;
    write(path, doc);
    const nlohmann::json before = file();

    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    PlanEditor* e = w.editor();

    // The base plan's by-year wages are shown, not edited, and stay as they are.
    QCOMPARE(e->field_text(QStringLiteral("recurring_income/wages")), QStringLiteral("by year (in the file)"));
    QVERIFY(!e->edit(QStringLiteral("recurring_income/wages"), QStringLiteral("100")));
    QCOMPARE(file()["recurring_income"]["wages"], wages_by_year);
    // Editing a constant field beside it leaves the map alone, and the plan still runs.
    QVERIFY(e->edit(QStringLiteral("recurring_income/pensions_annuities"), QStringLiteral("24000")));
    QVERIFY(done.wait(20000));
    QCOMPARE(file()["recurring_income"]["wages"], wages_by_year);
    QVERIFY(w.result()->plans[0].plan.recurring.wages.by_year.has_value());
    QVERIFY(e->commit_pending());

    // A variant override given by year is kept too, including through Save.
    e->select_variant(0);
    QVERIFY(!e->edit_variant_field(0, QStringLiteral("recurring_income/pensions_annuities"), QStringLiteral("100")));
    QVERIFY(e->commit_pending());
    QCOMPARE(file()["variants"][0]["patch"]["recurring_income"]["pensions_annuities"], pension_by_year);
    QCOMPARE(file()["recurring_income"]["wages"], wages_by_year);
    QCOMPARE(file()["variants"][0]["patch"]["recurring_income"]["pensions_annuities"],
             before["variants"][0]["patch"]["recurring_income"]["pensions_annuities"]);
  }

  void editor_edits_brokerage_account() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-brokerage.json"), path));
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);

    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    PlanEditor* e = w.editor();

    QCOMPARE(e->field_text(QStringLiteral("brokerage/balance")), QStringLiteral("500000"));
    QCOMPARE(e->field_text(QStringLiteral("brokerage/basis")), QStringLiteral("250000"));
    QCOMPARE(e->field_text(QStringLiteral("brokerage/dividend_yield")), QStringLiteral("1.8"));
    QCOMPARE(e->field_text(QStringLiteral("brokerage/qualified_share")), QStringLiteral("95"));
    QCOMPARE(e->field_text(QStringLiteral("brokerage/price_return")), QStringLiteral("5"));
    QCOMPARE(e->field_text(QStringLiteral("brokerage/step_up_at_death")), QStringLiteral("full"));

    QVERIFY(e->edit(QStringLiteral("brokerage/balance"), QStringLiteral("$600,000")));
    QVERIFY(e->edit(QStringLiteral("brokerage/basis"), QStringLiteral("$300,000")));
    QVERIFY(e->edit(QStringLiteral("brokerage/step_up_at_death"), QStringLiteral("half")));
    QVERIFY(done.wait(20000));
    QVERIFY(w.result()->plans[0].plan.brokerage.has_value());
    QCOMPARE(w.result()->plans[0].plan.brokerage->balance, Money::dollars(600000));
    QCOMPARE(w.result()->plans[0].plan.brokerage->basis, Money::dollars(300000));
    QCOMPARE(w.result()->plans[0].plan.brokerage->step_up_at_death, Brokerage::StepUp::Half);

    // Invalid brokerage value is refused and leaves the file unchanged.
    QVERIFY(!e->edit(QStringLiteral("brokerage/balance"), QStringLiteral("-500")));
    QVERIFY(e->message()->text().startsWith(QStringLiteral("Not saved")));
    QCOMPARE(read(path)["brokerage"]["balance"], nlohmann::json("600000"));

    // Removing brokerage clears the section and updates the engine result.
    QVERIFY(e->remove_brokerage());
    QVERIFY(!read(path).contains("brokerage"));
    QVERIFY(done.wait(20000));
    QVERIFY(!w.result()->plans[0].plan.brokerage.has_value());
    QCOMPARE(w.result()->nominal[0].ending_brokerage, Money{});

    // Undo restores brokerage.
    e->undo();
    QVERIFY(read(path).contains("brokerage"));
    QCOMPARE(e->field_text(QStringLiteral("brokerage/balance")), QStringLiteral("600000"));

    // Adding brokerage to a plan without spending waits for the spending.
    const QString no_spend = dir.filePath(QStringLiteral("no-spend.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-plan.json"), no_spend));
    QFile::setPermissions(no_spend, QFile::ReadOwner | QFile::WriteOwner);
    PlanEditor ed2;
    ed2.load(no_spend);
    QVERIFY(!ed2.edit(QStringLiteral("brokerage/balance"), QStringLiteral("100000")));
    QVERIFY(ed2.message()->text().contains(QStringLiteral("Spending")));
    QVERIFY(!read(no_spend).contains("brokerage"));
  }

  void editor_edits_plan_fields_and_magi_history() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-compare.json"), path));
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);

    PlanEditor ed;
    ed.load(path);
    QCOMPARE(ed.magi_history_count(), 2);

    QVERIFY(ed.edit(QStringLiteral("ss_cola"), QStringLiteral("3")));
    QVERIFY(ed.edit(QStringLiteral("ending_capital_gains_tax_rate"), QStringLiteral("15")));
    QVERIFY(ed.edit(QStringLiteral("withdrawal_limits/max_bracket_rate"), QStringLiteral("22")));
    QVERIFY(ed.edit(QStringLiteral("withdrawal_limits/max_irmaa_tier"), QStringLiteral("0")));
    QVERIFY(ed.edit(QStringLiteral("rules_growth/cpi_u"), QStringLiteral("2.8")));
    QVERIFY(ed.edit(QStringLiteral("capital_loss_carryover/long_term"), QStringLiteral("15000")));
    QVERIFY(ed.edit(QStringLiteral("people/0/blind"), QStringLiteral("true")));
    QVERIFY(ed.edit(QStringLiteral("people/0/qcd_annual"), QStringLiteral("5000")));

    const auto r = run_plan_file(path, kRules);
    const Plan& p = r->plans[0].plan;
    QCOMPARE(p.ss_cola, Decimal::parse("0.03"));
    QCOMPARE(p.ending_capital_gains_tax_rate, Decimal::parse("0.15"));
    QCOMPARE(p.withdrawal_limits.max_bracket_rate, std::optional<Decimal>(Decimal::parse("0.22")));
    QCOMPARE(p.withdrawal_limits.max_irmaa_tier, std::optional<int>(0));
    QCOMPARE(p.rules_growth.cpi_u, Decimal::parse("0.028"));
    QCOMPARE(p.capital_loss_carryover.long_term, Money::dollars(15000));
    QVERIFY(p.people[0].blind);
    QCOMPARE(p.people[0].qcd_annual, Money::dollars(5000));

    // MAGI history add/update/remove.
    QVERIFY(ed.set_magi_history(2024, QStringLiteral("$165,000"), QStringLiteral("mfj")));
    QCOMPARE(read(path)["magi_history"]["2024"]["magi"], nlohmann::json("165000"));
    QVERIFY(ed.set_magi_history(2023, QStringLiteral("130000"), QStringLiteral("mfj")));
    QCOMPARE(ed.magi_history_count(), 3);
    QVERIFY(ed.remove_magi_history(2023));
    QCOMPARE(ed.magi_history_count(), 2);
    QVERIFY(!read(path)["magi_history"].contains("2023"));
  }

  void editor_edits_variants() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-compare.json"), path));
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);

    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    PlanEditor* e = w.editor();

    QCOMPARE(e->variant_count(), 3);
    QCOMPARE(e->variant_field_text(0, QStringLiteral("conversions/fill_rate")), QStringLiteral("12"));
    QCOMPARE(e->variant_field_text(1, QStringLiteral("conversions/max_irmaa_tier")), QStringLiteral("0"));

    // Add a new variant and verify MainWindow updates immediately.
    QVERIFY(e->add_variant(QStringLiteral("higher spending"), nlohmann::json{{"spending", "115000"}}));
    QCOMPARE(e->variant_count(), 4);
    QCOMPARE(e->selected_variant(), 3);
    QVERIFY(done.wait(20000));
    QCOMPARE(w.plan_picker()->count(), 5);
    QCOMPARE(w.compare_model().rowCount(), 5);

    // Edit structured variant fields.
    QVERIFY(e->edit_variant_field(3, QStringLiteral("recurring_income/pensions_annuities"), QStringLiteral("18000")));
    QCOMPARE(e->variant_field_text(3, QStringLiteral("recurring_income/pensions_annuities")), QStringLiteral("18000"));
    QCOMPARE(read(path)["variants"][3]["patch"]["recurring_income"]["pensions_annuities"], nlohmann::json("18000"));

    // Clearing a nested variant field prunes the empty sub-object inside patch.
    QVERIFY(e->edit_variant_field(3, QStringLiteral("recurring_income/pensions_annuities"), QString()));
    QVERIFY(!read(path)["variants"][3]["patch"].contains("recurring_income"));

    // Duplicate, rename, and set_variant_patch.
    QVERIFY(e->duplicate_variant(3));
    QCOMPARE(e->variant_count(), 5);
    QVERIFY(e->rename_variant(4, QStringLiteral("custom patch")));
    QCOMPARE(read(path)["variants"][4]["name"], nlohmann::json("custom patch"));
    QVERIFY(e->set_variant_patch(4, nlohmann::json{{"investment_return", "0.06"}}));
    QCOMPARE(e->variant_field_text(4, QStringLiteral("investment_return")), QStringLiteral("6"));

    // Invalid variant patch is refused.
    QVERIFY(!e->set_variant_patch(4, nlohmann::json{{"end_year", 2020}}));
    QVERIFY(e->message()->text().startsWith(QStringLiteral("Not saved")));

    // Removing all variants removes the "variants" key and disables compare tab.
    while (e->variant_count() > 0) QVERIFY(e->remove_variant(e->variant_count() - 1));
    QVERIFY(!read(path).contains("variants"));
    QVERIFY(done.wait(20000));
    QCOMPARE(w.plan_picker()->count(), 1);
    QVERIFY(!w.tabs()->isTabEnabled(w.tabs()->indexOf(w.compare_page())));
  }

  void editor_dirty_state_save_revert_and_save_as() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-aca.json"), path));
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);

    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    PlanEditor* e = w.editor();

    QVERIFY(!e->is_dirty());
    QVERIFY(!w.windowTitle().contains(QLatin1Char('*')));

    // Simulate uncommitted typing in the spending QLineEdit.
    auto* spending_edit = e->findChild<QLineEdit*>(QStringLiteral("spending"));
    QVERIFY(spending_edit != nullptr);
    QSignalSpy dirty_spy(e, &PlanEditor::dirty_changed);
    spending_edit->setText(QStringLiteral("82000"));
    QMetaObject::invokeMethod(spending_edit, "textEdited", Q_ARG(QString, QStringLiteral("82000")));
    QVERIFY(e->is_dirty());
    // My Plans can't rename the plan now: following it would lose the edit.
    QVERIFY(!w.open_plan_can_be_renamed());
    QVERIFY(dirty_spy.count() >= 1);
    QVERIFY(w.windowTitle().contains(QLatin1Char('*')));

    // Revert restores the saved value and clears dirty state.
    e->revert_pending();
    QVERIFY(!e->is_dirty());
    QCOMPARE(spending_edit->text(), QStringLiteral("$70,000"));
    QVERIFY(!w.windowTitle().contains(QLatin1Char('*')));

    // Uncommitted edit committed via commit_pending (File > Save) saves and recalculates.
    spending_edit->setText(QStringLiteral("82000"));
    QMetaObject::invokeMethod(spending_edit, "textEdited", Q_ARG(QString, QStringLiteral("82000")));
    QVERIFY(e->is_dirty());
    QVERIFY(e->commit_pending());
    QVERIFY(!e->is_dirty());
    QVERIFY(done.wait(20000));
    QCOMPARE(w.result()->nominal[0].years[0].spending, Money::dollars(82000));

    // Save As writes a copy byte-for-byte.
    const QString copy_path = dir.filePath(QStringLiteral("plan-copy.json"));
    QVERIFY(e->save_as(copy_path));
    QVERIFY(QFileInfo::exists(copy_path));
    QCOMPARE(read(copy_path), read(path));

    // File menu exposes Save and Save As shortcuts.
    QStringList shortcuts;
    for (QAction* menu : w.menuBar()->actions()) {
      for (QAction* a : menu->menu()->actions()) shortcuts << a->shortcut().toString();
    }
    QVERIFY(shortcuts.contains(QKeySequence(QKeySequence::Save).toString()));
    QVERIFY(shortcuts.contains(QKeySequence(QKeySequence::SaveAs).toString()));
  }


  void magi_irmaa_chart_and_ssa44() {
    // Unit-check headroom helper across below-Tier-1, mid-tier, and top-tier.
    const std::vector<IrmaaBandThreshold> sample_cliffs{
        {1, Money::dollars(218000).cents(), true},
        {2, Money::dollars(274000).cents(), true},
        {3, Money::dollars(342000).cents(), true},
    };
    QVERIFY(describe_irmaa_headroom(Money::dollars(200000).cents(), sample_cliffs).contains(QStringLiteral("$18,000 below Tier 1")));
    const QString mid = describe_irmaa_headroom(Money::dollars(230000).cents(), sample_cliffs);
    QVERIFY(mid.contains(QStringLiteral("$12,000 over Tier 1")));
    QVERIFY(mid.contains(QStringLiteral("$44,000 below Tier 2")));
    QVERIFY(describe_irmaa_headroom(Money::dollars(400000).cents(), sample_cliffs).contains(QStringLiteral("top IRMAA tier")));

    // Synthetic MFJ plan with high lookback MAGI crossing IRMAA cliffs, and an
    // SSA-44 override year where current-year MAGI drops below Tier 1.
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("magi-ssa44.json"));
    write(path, nlohmann::json::parse(R"({
      "name": "base",
      "start_year": 2026,
      "end_year": 2030,
      "filing_status": "mfj",
      "people": [
        {"name": "Alex", "birth_date": "1959-04-10", "traditional_balance": "800000", "roth_balance": "100000",
         "social_security_annual": "30000", "social_security_start_year": 2026,
         "rmd_applicable_age": 73},
        {"name": "Jordan", "birth_date": "1960-07-20", "traditional_balance": "400000", "roth_balance": "80000",
         "social_security_annual": "24000", "social_security_start_year": 2027}
      ],
      "recurring_income": {
        "wages": {"2026": "220000", "2027": "40000", "2028": "0", "2029": "0", "2030": "0"},
        "taxable_interest": "4000"
      },
      "magi_history": {
        "2024": {"magi": "290000", "filing_status": "mfj"},
        "2025": {"magi": "295000", "filing_status": "mfj"}
      },
      "ssa44_override_years": [2028],
      "investment_return": "0.05",
      "ss_cola": "0.025",
      "inflation": "0.025",
      "rules_growth": {"cpi_u": "0.025", "chained_cpi_u": "0.023", "part_b_premium": "0.05", "awi": "0.035", "part_d_premium": "0.06"}
    })"));

    MainWindow w(kRules);
    w.resize(1100, 720);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    w.tabs()->setCurrentWidget(w.charts_page());
    w.charts_tabs()->setCurrentIndex(1);

    auto* chart = w.magi_irmaa_chart();
    QCOMPARE(chart->years(), 5);
    const auto& rows = chart->rows();
    QVERIFY(!rows[0].cliffs.empty());
    // 2026 uses 2024 lookback ($290K MFJ -> Tier 2 cliff crossing).
    QVERIFY(rows[0].on_medicare);
    QVERIFY(rows[0].active_tier >= 2);
    QVERIFY(rows[0].cliff_crossing);
    QVERIFY(rows[0].surcharge_cents > 0);
    // 2028 is an SSA-44 override year using 2028's own low MAGI -> Tier 0.
    QVERIFY(rows[2].ssa44_override);
    QCOMPARE(rows[2].lookback_tax_year, 2028);
    QCOMPARE(rows[2].active_tier, 0);

    // Hover tooltips carry year, MAGI, lookback/SSA-44, headroom, and surcharge.
    const QString tip0 = chart->hover_text(0);
    QVERIFY(tip0.contains(QStringLiteral("2026")));
    QVERIFY(tip0.contains(QStringLiteral("Annual MAGI:")));
    QVERIFY(tip0.contains(QStringLiteral("Lookback (2024 MAGI):")));
    QVERIFY(tip0.contains(QStringLiteral("Annual IRMAA surcharge:")));
    const QString tip2 = chart->hover_text(2);
    QVERIFY(tip2.contains(QStringLiteral("Form SSA-44 override (2028 MAGI):")));

    // Offscreen paint in light and dark modes + PNG export.
    const QImage light_img = chart->grab().toImage();
    QVERIFY(!light_img.isNull());
    QCOMPARE(light_img.pixelColor(2, 2).name(), QStringLiteral("#ffffff"));

    const QString png_path = dir.filePath(QStringLiteral("magi.png"));
    QVERIFY(chart->export_png(png_path, 2.0));
    const QImage exported(png_path);
    QVERIFY(!exported.isNull());
    QVERIFY(exported.width() >= chart->width());

    // Callout pills never overlap each other.
    const auto callouts = chart->callout_rects();
    for (std::size_t a = 0; a < callouts.size(); ++a) {
      for (std::size_t b = a + 1; b < callouts.size(); ++b) {
        QVERIFY(!callouts[a].intersects(callouts[b]));
      }
    }

    // Switching to start-year (real) dollars deflates MAGI and IRMAA thresholds consistently.
    const qint64 nom_cliff_last = rows.back().cliffs[0].ceiling_cents;
    w.units_picker()->setCurrentIndex(1);
    QVERIFY(chart->rows().back().cliffs[0].ceiling_cents < nom_cliff_last);
    QCOMPARE(chart->rows().back().magi_cents, w.result()->real[0].years.back().federal.irmaa_magi.cents());
  }

  void scenario_comparison_and_milestones() {
    // Synthetic MFJ plan exercising staggered retirement, Medicare deferral,
    // Social Security claim, RMD start, IRMAA cliff, SSA-44 override, death/survivor,
    // and two scenario variants.
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("scenario-compare.json"));
    write(path, nlohmann::json::parse(R"({
      "name": "base",
      "start_year": 2026,
      "end_year": 2036,
      "filing_status": "mfj",
      "people": [
        {"name": "Casey", "birth_date": "1960-06-15", "traditional_balance": "900000", "roth_balance": "120000",
         "retirement_date": "2027-06-30", "defer_medicare_until_retirement": true,
         "wages": "160000",
         "social_security_annual": "32000", "social_security_start_year": 2028},
        {"name": "Morgan", "birth_date": "1962-09-10", "traditional_balance": "500000", "roth_balance": "80000",
         "retirement_date": "2029-12-31", "wages": "110000",
         "social_security_annual": "24000", "social_security_start_year": 2030,
         "death_date": "2034-08-15"}
      ],
      "magi_history": {
        "2024": {"magi": "280000", "filing_status": "mfj"},
        "2025": {"magi": "280000", "filing_status": "mfj"}
      },
      "ssa44_override_years": [2028],
      "investment_return": "0.05",
      "ss_cola": "0.025",
      "inflation": "0.025",
      "spending": "90000",
      "spending_growth": "0.025",
      "cash_balance": "80000",
      "cash_return": "0.03",
      "ending_traditional_tax_rate": "0.22",
      "rules_growth": {"cpi_u": "0.025", "chained_cpi_u": "0.023", "part_b_premium": "0.05", "awi": "0.035", "part_d_premium": "0.06"},
      "variants": [
        {"name": "fill 12% bracket", "patch": {"conversions": {"strategy": "fill_bracket", "fill_rate": "0.12"}}},
        {"name": "fill 22% bracket", "patch": {"conversions": {"strategy": "fill_bracket", "fill_rate": "0.22"}}}
      ]
    })"));

    MainWindow w(kRules);
    w.resize(1100, 760);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    w.tabs()->setCurrentWidget(w.charts_page());
    w.charts_tabs()->setCurrentIndex(2);

    auto* chart = w.scenario_compare_chart();
    QCOMPARE(chart->years(), 11);
    QCOMPARE(chart->series().size(), std::size_t{3});
    QCOMPARE(w.variant_toggles().size(), std::size_t{3});

    // Verify all expected milestone kinds are detected.
    const auto& anns = chart->annotations();
    const auto has_kind = [&](MilestoneKind k) {
      return std::any_of(anns.begin(), anns.end(), [&](const ChartAnnotation& a) { return a.kind == k; });
    };
    QVERIFY(has_kind(MilestoneKind::Retirement));
    QVERIFY(has_kind(MilestoneKind::MedicareStart));
    QVERIFY(has_kind(MilestoneKind::SocialSecurity));
    QVERIFY(has_kind(MilestoneKind::RmdStart));
    QVERIFY(has_kind(MilestoneKind::IrmaaCliff));
    QVERIFY(has_kind(MilestoneKind::Ssa44Override));
    QVERIFY(has_kind(MilestoneKind::SurvivorDeath));

    // Verify zero pairwise overlap among placed annotation pills.
    const auto rects = chart->annotation_rects();
    QVERIFY(!rects.empty());
    for (std::size_t a = 0; a < rects.size(); ++a) {
      for (std::size_t b = a + 1; b < rects.size(); ++b) {
        QVERIFY(!rects[a].intersects(rects[b]));
      }
    }

    // Annotation toggle hides/shows placed pills cleanly.
    w.compare_annotations_toggle()->setChecked(false);
    QVERIFY(chart->annotation_rects().empty());
    w.compare_annotations_toggle()->setChecked(true);
    QVERIFY(!chart->annotation_rects().empty());

    // Metric switching updates values accurately for all 4 metrics.
    const qint64 wealth_end = chart->series()[0].cents.back();
    w.compare_metric_picker()->setCurrentIndex(1);  // Cumulative Taxes
    QCOMPARE(chart->series()[0].cents.back(), w.result()->nominal[0].total.cents());
    w.compare_metric_picker()->setCurrentIndex(2);  // Annual MAGI
    QCOMPARE(chart->series()[0].cents.front(), w.result()->nominal[0].years.front().federal.irmaa_magi.cents());
    w.compare_metric_picker()->setCurrentIndex(3);  // Funded Spending / Cash Flow
    QCOMPARE(chart->series()[0].cents.front(), w.result()->nominal[0].years.front().spending.cents());
    w.compare_metric_picker()->setCurrentIndex(0);  // Back to Ending Wealth
    QCOMPARE(chart->series()[0].cents.back(), wealth_end);

    // Real/nominal dollar toggle updates chart series.
    w.units_picker()->setCurrentIndex(1);
    QVERIFY(chart->series()[0].cents.back() < wealth_end);
    w.units_picker()->setCurrentIndex(0);

    // Variant visibility toggles hide/show series and update hover text.
    QVERIFY(chart->hover_text(10).contains(QStringLiteral("fill 22% bracket")));
    w.variant_toggles()[2]->setChecked(false);
    QVERIFY(!chart->series_visible(2));
    QVERIFY(!chart->hover_text(10).contains(QStringLiteral("fill 22% bracket")));
    w.variant_toggles()[2]->setChecked(true);
    QVERIFY(chart->series_visible(2));

    // Hover text on a milestone year includes the milestone detail.
    QVERIFY(chart->hover_text(1).contains(QStringLiteral("Casey retires")));

    // Offscreen paint + PNG export.
    const QImage img = chart->grab().toImage();
    QVERIFY(!img.isNull());
    const QString png_path = dir.filePath(QStringLiteral("compare.png"));
    QVERIFY(chart->export_png(png_path, 2.0));
    QVERIFY(!QImage(png_path).isNull());
  }

  void sankey_chart_renders_switches_years_and_has_zero_idle_repaints() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("sankey-plan.json"));
    write(path, nlohmann::json::parse(R"({
      "name": "sankey-demo",
      "start_year": 2026,
      "end_year": 2030,
      "filing_status": "mfj",
      "state": "us-wi",
      "people": [
        {"name": "Casey", "birth_date": "1962-05-01", "traditional_balance": "500000", "roth_balance": "100000",
         "wages": "85000", "retirement_date": "2028-01-01", "social_security_annual": "26000",
         "social_security_start_year": 2029},
        {"name": "Devon", "birth_date": "1964-07-10", "traditional_balance": "250000", "roth_balance": "60000"}
      ],
      "spending": "75000",
      "spending_growth": "0.025",
      "cash_balance": "100000",
      "cash_return": "0.03",
      "investment_return": "0.05",
      "ss_cola": "0.025",
      "inflation": "0.03",
      "conversions": {"strategy": "fill_bracket", "fill_rate": "0.22"},
      "rules_growth": {"cpi_u": "0.025", "chained_cpi_u": "0.023", "part_b_premium": "0.05", "awi": "0.035", "part_d_premium": "0.06"}
    })"));

    MainWindow w(kRules);
    w.resize(960, 640);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));

    w.tabs()->setCurrentWidget(w.charts_page());
    QCOMPARE(w.charts_tabs()->count(), 4);
    w.charts_tabs()->setCurrentIndex(3);  // Cashflow Sankey

    auto* chart = w.sankey_chart();
    QVERIFY(chart != nullptr);
    QCOMPARE(chart->year_count(), 5);
    QVERIFY(chart->current_sankey() != nullptr);
    QCOMPARE(chart->current_sankey()->year, 2026);
    QCOMPARE(chart->current_sankey()->source_total(), chart->current_sankey()->use_total());

    // Switching years via picker and slider updates the displayed year cleanly.
    w.sankey_year_picker()->setCurrentIndex(2);
    QCOMPARE(chart->year_index(), 2);
    QCOMPARE(w.sankey_year_slider()->value(), 2);
    QCOMPARE(chart->current_sankey()->year, 2028);

    w.sankey_year_slider()->setValue(4);
    QCOMPARE(chart->year_index(), 4);
    QCOMPARE(w.sankey_year_picker()->currentIndex(), 4);
    QCOMPARE(chart->current_sankey()->year, 2030);

    // Nominal -> Real dollars toggle updates totals and preserves the selected year.
    const qint64 nom_total = chart->current_sankey()->total.cents();
    w.units_picker()->setCurrentIndex(1);
    QCOMPARE(chart->current_sankey()->year, 2030);
    QVERIFY(chart->current_sankey()->total.cents() < nom_total);
    w.units_picker()->setCurrentIndex(0);
    QCOMPARE(chart->current_sankey()->total.cents(), nom_total);

    // Hover over a ribbon highlights it and produces tooltip text.
    const QPointF mid = chart->ribbon_midpoint(0);
    QVERIFY(!mid.isNull());
    QMouseEvent move_evt(QEvent::MouseMove, mid, chart->mapToGlobal(mid.toPoint()), Qt::NoButton, Qt::NoButton,
                         Qt::NoModifier);
    QCoreApplication::sendEvent(chart, &move_evt);
    QCOMPARE(chart->hovered_ribbon(), 0);
    QVERIFY(chart->hover_text().contains(QStringLiteral("->")));
    QVERIFY(chart->hover_text().contains(QStringLiteral("$")));
    QEvent leave_evt(QEvent::Leave);
    QCoreApplication::sendEvent(chart, &leave_evt);
    QCOMPARE(chart->hovered_ribbon(), -1);

    // Render cleanly in both Light and Dark themes and export PNG.
    apply_app_theme(ThemeMode::Dark);
    QVERIFY(!chart->grab().toImage().isNull());
    apply_app_theme(ThemeMode::Light);
    QVERIFY(!chart->grab().toImage().isNull());
    const QString png_path = dir.filePath(QStringLiteral("sankey.png"));
    QVERIFY(chart->export_png(png_path, 2.0));
    QVERIFY(!QImage(png_path).isNull());

    // Zero idle repaints: after the event loop settles, 300 ms idle yields 0 paints.
    struct PaintCounter : QObject {
      int paints = 0;
      bool eventFilter(QObject* /*obj*/, QEvent* ev) override {
        if (ev->type() == QEvent::Paint) ++paints;
        return false;
      }
    };
    // Let the theme switches' and export's paints drain first: on a loaded
    // machine they can come later than any fixed wait. A chart that repaints
    // on its own never goes quiet, so the check below still catches it.
    PaintCounter counter;
    chart->installEventFilter(&counter);
    QElapsedTimer settle;
    settle.start();
    do {
      counter.paints = 0;
      QTest::qWait(100);
    } while (counter.paints > 0 && settle.elapsed() < 3000);
    counter.paints = 0;
    QTest::qWait(300);
    QCOMPARE(counter.paints, 0);
    chart->removeEventFilter(&counter);

    // Empty-state safety.
    SankeyChartWidget empty;
    empty.resize(460, 300);
    QVERIFY(!empty.grab().toImage().isNull());
  }

  void annotated_charts_edge_cases() {
    // Single-person younger plan: no variants, no Medicare/IRMAA years.
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("single-young.json"));
    write(path, nlohmann::json::parse(R"({
      "name": "solo",
      "start_year": 2026,
      "end_year": 2030,
      "filing_status": "single",
      "people": [
        {"name": "Riley", "birth_date": "1975-03-10", "traditional_balance": "300000", "roth_balance": "60000",
         "wages": "95000"}
      ],
      "investment_return": "0.05",
      "ss_cola": "0.025",
      "rules_growth": {"cpi_u": "0.025", "chained_cpi_u": "0.023", "part_b_premium": "0.05", "awi": "0.035", "part_d_premium": "0.06"}
    })"));

    MainWindow w(kRules);
    w.resize(960, 640);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    w.tabs()->setCurrentWidget(w.charts_page());

    // MAGI & IRMAA chart handles zero Medicare years cleanly.
    w.charts_tabs()->setCurrentIndex(1);
    auto* magi = w.magi_irmaa_chart();
    QCOMPARE(magi->years(), 5);
    for (const auto& r : magi->rows()) {
      QVERIFY(!r.on_medicare);
      QCOMPARE(r.active_tier, 0);
      QVERIFY(!r.cliffs.empty());
    }
    QVERIFY(magi->hover_text(0).contains(QStringLiteral("not enrolled")));
    QVERIFY(!magi->grab().toImage().isNull());

    // Scenario Comparison chart handles single plan (no variants) cleanly.
    w.charts_tabs()->setCurrentIndex(2);
    auto* sc = w.scenario_compare_chart();
    QCOMPARE(sc->series().size(), std::size_t{1});
    QVERIFY(w.variant_toggles().empty());
    QVERIFY(!sc->grab().toImage().isNull());

    // Empty-state rendering does not crash.
    MagiIrmaaChart empty_magi;
    empty_magi.resize(480, 300);
    QVERIFY(!empty_magi.grab().toImage().isNull());
    ScenarioCompareChart empty_sc;
    empty_sc.resize(480, 300);
    QVERIFY(!empty_sc.grab().toImage().isNull());
  }

  void finds_the_rules() {
    QTemporaryDir dir;
    QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("rules/us-federal")));
    QCOMPARE(default_rules_dir(dir.path()), QDir(dir.filePath(QStringLiteral("rules"))).absolutePath());
    // Installed: bin/ beside share/retiretier/rules.
    QTemporaryDir prefix;
    QVERIFY(QDir(prefix.path()).mkpath(QStringLiteral("bin")));
    QVERIFY(QDir(prefix.path()).mkpath(QStringLiteral("share/retiretier/rules/us-federal")));
    QCOMPARE(default_rules_dir(prefix.filePath(QStringLiteral("bin"))),
             QDir(prefix.filePath(QStringLiteral("share/retiretier/rules"))).absolutePath());
    qputenv("RETIRETIER_RULES", kRules.toUtf8());
    QCOMPARE(default_rules_dir(dir.path()), QDir(kRules).absolutePath());
    qunsetenv("RETIRETIER_RULES");
    QTemporaryDir none;
    // The install prefix's rules if installed there, else the source tree's (a dev build).
    const QString installed = QStringLiteral(RETIRETIER_DATA_DIR "/rules");
    QCOMPARE(default_rules_dir(none.path()),
             QFileInfo(installed + QStringLiteral("/us-federal")).isDir() ? installed : QDir(kRules).absolutePath());
  }

  void settings_stay_in_the_test_folder() {
    QSettings s;
    QVERIFY(s.fileName().startsWith(settings_.path()));
  }

  void editor_edits_people_work_and_medicare_fields() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    write(path, nlohmann::json::parse(R"({
      "name": "base",
      "start_year": 2026,
      "end_year": 2031,
      "filing_status": "mfj",
      "people": [
        {"name": "Alex", "birth_date": "1961-03-10", "traditional_balance": "500000",
         "social_security_annual": "24000", "social_security_start_year": 2028},
        {"name": "Jordan", "birth_date": "1962-07-20", "traditional_balance": "300000",
         "social_security_annual": "18000", "social_security_start_year": 2029}
      ],
      "magi_history": {"2024": {"magi": "150000", "filing_status": "mfj"},
                        "2025": {"magi": "150000", "filing_status": "mfj"}},
      "investment_return": "0.04",
      "spending": "60000"
    })"));
    const auto file = [&] { return read(path); };
    const nlohmann::json original = file();

    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    PlanEditor* e = w.editor();
    for (const char* key : {"retirement_date", "wages", "traditional_contribution", "roth_contribution",
                            "employer_match", "defer_medicare_until_retirement", "medicare_start_year",
                            "medicare_start_month"}) {
      QVERIFY2(e->has_field(QStringLiteral("people/0/") + QLatin1String(key)), key);
      QVERIFY(e->field_text(QStringLiteral("people/1/") + QLatin1String(key)).isEmpty());
    }
    // Loading a plan without these fields and saving nothing leaves it as it was.
    QVERIFY(e->commit_pending());
    QCOMPARE(file(), original);

    const Money tax_before = w.result()->nominal[0].total_federal;
    QVERIFY(e->edit(QStringLiteral("people/0/wages"), QStringLiteral("90000")));
    QVERIFY(done.wait(20000));
    QCOMPARE(w.result()->plans[0].plan.people[0].wages.start, Money::dollars(90000));
    QVERIFY(w.result()->nominal[0].total_federal != tax_before);
    QVERIFY(e->edit(QStringLiteral("people/0/traditional_contribution"), QStringLiteral("10000")));
    QVERIFY(e->edit(QStringLiteral("people/0/roth_contribution"), QStringLiteral("3000")));
    QVERIFY(e->edit(QStringLiteral("people/0/employer_match"), QStringLiteral("4500")));
    QVERIFY(e->edit(QStringLiteral("people/0/retirement_date"), QStringLiteral("2028-06-01")));
    QVERIFY(done.wait(20000));
    const auto& p0 = w.result()->plans[0].plan.people[0];
    QCOMPARE(p0.traditional_contribution.start, Money::dollars(10000));
    QCOMPARE(p0.roth_contribution.start, Money::dollars(3000));
    QCOMPARE(p0.employer_match.start, Money::dollars(4500));
    QVERIFY(p0.retirement_date.has_value());
    QCOMPARE(p0.retirement_date->year, 2028);
    // Wages stop after retirement.
    const auto& years = w.result()->nominal[0].years;
    QCOMPARE(years[0].people[0].wages, Money::dollars(90000));
    QCOMPARE(years.back().people[0].wages, Money{});

    QVERIFY(e->edit(QStringLiteral("people/0/defer_medicare_until_retirement"), QStringLiteral("true")));
    QVERIFY(done.wait(20000));
    QVERIFY(w.result()->plans[0].plan.people[0].defer_medicare_until_retirement);
    QCOMPARE(e->field_text(QStringLiteral("people/0/defer_medicare_until_retirement")), QStringLiteral("true"));

    // A bad retirement date is refused and the file stays.
    const nlohmann::json saved = file();
    QVERIFY(!e->edit(QStringLiteral("people/0/retirement_date"), QStringLiteral("June 2028")));
    QCOMPARE(file(), saved);

    // Revert discards uncommitted typing.
    auto* wages = e->findChild<QLineEdit*>(QStringLiteral("people/0/wages"));
    QVERIFY(wages != nullptr);
    wages->setText(QStringLiteral("12345"));
    QMetaObject::invokeMethod(wages, "textEdited", Q_ARG(QString, QStringLiteral("12345")));
    QVERIFY(e->is_dirty());
    e->revert_pending();
    QVERIFY(!e->is_dirty());
    QCOMPARE(wages->text(), QStringLiteral("$90,000"));
    QCOMPARE(file(), saved);

    // The second person: a Medicare start year and month instead.
    QVERIFY(!e->edit(QStringLiteral("people/1/medicare_start_month"), QStringLiteral("6")));
    // A month waits for its start year, and both are saved then.
    QVERIFY(!file()["people"][1].contains("medicare_start_month"));
    QVERIFY(e->edit(QStringLiteral("people/1/medicare_start_year"), QStringLiteral("2029")));
    QCOMPARE(file()["people"][1]["medicare_start_month"], nlohmann::json(6));
    QVERIFY(e->edit(QStringLiteral("people/1/wages"), QStringLiteral("50000")));
    QVERIFY(done.wait(20000));
    QCOMPARE(w.result()->plans[0].plan.people[1].medicare_start_year.value_or(0), 2029);
    QCOMPARE(w.result()->plans[0].plan.people[1].medicare_start_month.value_or(0), 6);

    // Save/Reload round-trip.
    const nlohmann::json written = file();
    QCOMPARE(written["people"][0]["retirement_date"], nlohmann::json("2028-06-01"));
    QCOMPARE(written["people"][0]["defer_medicare_until_retirement"], nlohmann::json(true));
    QCOMPARE(written["people"][0]["employer_match"], nlohmann::json("4500"));
    QVERIFY(!written["people"][1].contains("retirement_date"));
    QVERIFY(!written["people"][1].contains("defer_medicare_until_retirement"));
    QVERIFY(run_plan_file(path, kRules));
    PlanEditor again;
    again.load(path);
    QCOMPARE(again.field_text(QStringLiteral("people/0/retirement_date")), QStringLiteral("2028-06-01"));
    QCOMPARE(again.field_text(QStringLiteral("people/0/wages")), QStringLiteral("90000"));
    QCOMPARE(again.field_text(QStringLiteral("people/0/traditional_contribution")), QStringLiteral("10000"));
    QCOMPARE(again.field_text(QStringLiteral("people/0/roth_contribution")), QStringLiteral("3000"));
    QCOMPARE(again.field_text(QStringLiteral("people/0/employer_match")), QStringLiteral("4500"));
    QCOMPARE(again.field_text(QStringLiteral("people/0/defer_medicare_until_retirement")), QStringLiteral("true"));
    QCOMPARE(again.field_text(QStringLiteral("people/1/medicare_start_year")), QStringLiteral("2029"));
    QCOMPARE(again.field_text(QStringLiteral("people/1/medicare_start_month")), QStringLiteral("6"));
    QCOMPARE(again.field_text(QStringLiteral("people/1/wages")), QStringLiteral("50000"));

    // Clearing optional fields removes them.
    QVERIFY(e->edit(QStringLiteral("people/1/medicare_start_month"), QString()));
    QVERIFY(e->edit(QStringLiteral("people/1/medicare_start_year"), QString()));
    QVERIFY(e->edit(QStringLiteral("people/1/wages"), QString()));
    QVERIFY(!file()["people"][1].contains("medicare_start_year"));
    QVERIFY(!file()["people"][1].contains("wages"));
  }

  void editor_edits_ssa44_override_years() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("magi-ssa44.json"));
    write(path, nlohmann::json::parse(R"({
      "name": "base",
      "start_year": 2026,
      "end_year": 2030,
      "filing_status": "mfj",
      "people": [
        {"name": "Alex", "birth_date": "1959-04-10", "traditional_balance": "800000", "roth_balance": "100000",
         "social_security_annual": "30000", "social_security_start_year": 2026, "rmd_applicable_age": 73},
        {"name": "Jordan", "birth_date": "1960-07-20", "traditional_balance": "400000", "roth_balance": "80000",
         "social_security_annual": "24000", "social_security_start_year": 2027}
      ],
      "recurring_income": {
        "wages": {"2026": "220000", "2027": "40000", "2028": "0", "2029": "0", "2030": "0"},
        "taxable_interest": "4000"
      },
      "magi_history": {
        "2024": {"magi": "290000", "filing_status": "mfj"},
        "2025": {"magi": "295000", "filing_status": "mfj"}
      },
      "investment_return": "0.05",
      "ss_cola": "0.025",
      "inflation": "0.025",
      "rules_growth": {"cpi_u": "0.025", "chained_cpi_u": "0.023", "part_b_premium": "0.05", "awi": "0.035",
                        "part_d_premium": "0.06"}
    })"));
    const auto file = [&] { return read(path); };
    const nlohmann::json original = file();

    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    PlanEditor* e = w.editor();
    auto* list = e->findChild<QListWidget*>(QStringLiteral("ssa44_list"));
    auto* year = e->findChild<QLineEdit*>(QStringLiteral("ssa44_year"));
    auto* add = e->findChild<QPushButton*>(QStringLiteral("ssa44_add"));
    auto* remove = e->findChild<QPushButton*>(QStringLiteral("ssa44_remove"));
    QVERIFY(list && year && add && remove);
    QCOMPARE(list->count(), 0);
    QVERIFY(e->ssa44_override_years().empty());
    QVERIFY(!w.result()->nominal[0].years[2].ssa44_override);
    const int tier_before = w.magi_irmaa_chart()->rows()[2].active_tier;
    QVERIFY(tier_before >= 1);

    // Add through the year box and button; the plan runs again.
    year->setText(QStringLiteral("2028"));
    add->click();
    QVERIFY(done.wait(20000));
    QCOMPARE(file()["ssa44_override_years"], nlohmann::json::array({2028}));
    QCOMPARE(list->count(), 1);
    QCOMPARE(year->text(), QString());
    QVERIFY(w.result()->nominal[0].years[2].ssa44_override);
    QVERIFY(w.magi_irmaa_chart()->rows()[2].ssa44_override);
    QCOMPARE(w.magi_irmaa_chart()->rows()[2].active_tier, 0);

    // A second year is kept sorted; bad and repeated years are refused.
    QVERIFY(e->add_ssa44_override_year(2027));
    QCOMPARE(file()["ssa44_override_years"], nlohmann::json::array({2027, 2028}));
    QVERIFY(!e->add_ssa44_override_year(2028));
    year->setText(QStringLiteral("20x8"));
    add->click();
    year->setText(QStringLiteral("2031"));  // not a plan year
    add->click();
    QCOMPARE(file()["ssa44_override_years"], nlohmann::json::array({2027, 2028}));

    // Remove the selected year.
    list->setCurrentRow(0);
    remove->click();
    QVERIFY(done.wait(20000));
    QCOMPARE(file()["ssa44_override_years"], nlohmann::json::array({2028}));

    // Save/Reload round-trip.
    PlanEditor again;
    again.load(path);
    QCOMPARE(again.ssa44_override_years(), std::vector<int>{2028});
    QCOMPARE(again.findChild<QListWidget*>(QStringLiteral("ssa44_list"))->count(), 1);

    // Removing the last year removes the key, and IRMAA goes back to the lookback.
    QVERIFY(e->remove_ssa44_override_year(2028));
    QVERIFY(done.wait(20000));
    QVERIFY(!file().contains("ssa44_override_years"));
    QVERIFY(!w.result()->nominal[0].years[2].ssa44_override);
    QCOMPARE(w.magi_irmaa_chart()->rows()[2].active_tier, tier_before);
    QCOMPARE(file(), original);

    // Undo brings the override back.
    e->undo();
    QCOMPARE(file()["ssa44_override_years"], nlohmann::json::array({2028}));
  }

  void editor_by_year_map_editor() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-compare.json"), path));
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    const auto file = [&] { return read(path); };
    const auto file_text = [&] {
      QFile f(path);
      const bool opened = f.open(QIODevice::ReadOnly);
      Q_UNUSED(opened);
      return QString::fromUtf8(f.readAll());
    };
    const QString original = file_text();

    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    PlanEditor* e = w.editor();
    const QString key = QStringLiteral("recurring_income/pensions_annuities");
    auto* button = e->findChild<QPushButton*>(QStringLiteral("by_year/") + key);
    QVERIFY(button != nullptr);
    QVERIFY(e->findChild<QPushButton*>(QStringLiteral("by_year/people/0/wages")) != nullptr);
    QVERIFY(e->findChild<QPushButton*>(QStringLiteral("by_year/deductions/mortgage_interest")) != nullptr ||
            e->findChild<QPushButton*>(QStringLiteral("by_year/wisconsin_credits/mortgage_interest")) != nullptr);

    // Flat -> by year, with rows entered out of order.
    QVERIFY(e->edit(key, QStringLiteral("18000")));
    QVERIFY(done.wait(20000));
    const Money tax_flat = w.result()->nominal[0].total_federal;
    YearlyDialogScript to_map;
    to_map.by_year = true;
    to_map.set_rows = true;
    to_map.rows = {{QStringLiteral("2028"), QStringLiteral("12000")}, {QStringLiteral("2026"), QStringLiteral("$30,000")}};
    run_yearly_dialog(to_map);
    button->click();
    QVERIFY(to_map.seen);
    QVERIFY(!to_map.loaded_by_year);
    QCOMPARE(to_map.loaded_flat, QStringLiteral("18000"));
    QVERIFY(done.wait(20000));
    const nlohmann::json map1 = {{"2026", "30000"}, {"2028", "12000"}};
    QCOMPARE(file()["recurring_income"]["pensions_annuities"], map1);
    QCOMPARE(e->field_text(key), QStringLiteral("by year (in the file)"));
    QVERIFY(w.result()->plans[0].plan.recurring.pensions_annuities.by_year.has_value());
    QVERIFY(w.result()->nominal[0].total_federal != tax_flat);

    // Opening again shows the rows sorted by year; edit one, add one, remove one.
    YearlyDialogScript edit_rows;
    edit_rows.by_year = true;
    edit_rows.set_rows = true;
    edit_rows.rows = {{QStringLiteral("2026"), QStringLiteral("30000.00")},
                      {QStringLiteral("2027"), QStringLiteral("20000")},
                      {QStringLiteral("2029"), QStringLiteral("9000")}};
    run_yearly_dialog(edit_rows);
    button->click();
    QCOMPARE(edit_rows.loaded_rows, QStringList({QStringLiteral("2026=30000"), QStringLiteral("2028=12000")}));
    QVERIFY(edit_rows.loaded_by_year);
    QVERIFY(done.wait(20000));
    // 2026 keeps its own text: "30000.00" is the same amount as "30000".
    const nlohmann::json map2 = {{"2026", "30000"}, {"2027", "20000"}, {"2029", "9000"}};
    QCOMPARE(file()["recurring_income"]["pensions_annuities"], map2);

    // OK without changes keeps the file byte for byte; Cancel changes nothing.
    const QString unchanged = file_text();
    YearlyDialogScript noop;
    noop.by_year = true;
    run_yearly_dialog(noop);
    button->click();
    QCOMPARE(file_text(), unchanged);
    YearlyDialogScript cancel;
    cancel.cancel = true;
    cancel.by_year = false;
    cancel.flat = QStringLiteral("1");
    run_yearly_dialog(cancel);
    button->click();
    QCOMPARE(file_text(), unchanged);

    // A repeated year or a bad amount is refused.
    YearlyDialogScript bad;
    bad.by_year = true;
    bad.set_rows = true;
    bad.rows = {{QStringLiteral("2026"), QStringLiteral("1")}, {QStringLiteral("2026"), QStringLiteral("2")}};
    run_yearly_dialog(bad);
    button->click();
    QCOMPARE(file_text(), unchanged);

    // Save/Reload round-trip.
    PlanEditor again;
    again.load(path);
    QCOMPARE(again.yearly_amount(key), map2);
    QCOMPARE(again.field_text(key), QStringLiteral("by year (in the file)"));

    // Uncommitted typing elsewhere, then Revert, leaves the map alone.
    auto* interest = e->findChild<QLineEdit*>(QStringLiteral("recurring_income/taxable_interest"));
    interest->setText(QStringLiteral("99"));
    QMetaObject::invokeMethod(interest, "textEdited", Q_ARG(QString, QStringLiteral("99")));
    QVERIFY(e->is_dirty());
    e->revert_pending();
    QVERIFY(!e->is_dirty());
    QCOMPARE(file_text(), unchanged);

    // Back to flat.
    YearlyDialogScript to_flat;
    to_flat.by_year = false;
    to_flat.flat = QStringLiteral("15000");
    run_yearly_dialog(to_flat);
    button->click();
    QVERIFY(done.wait(20000));
    QCOMPARE(file()["recurring_income"]["pensions_annuities"], nlohmann::json("15000"));
    QCOMPARE(e->field_text(key), QStringLiteral("15000"));
    QVERIFY(!w.result()->plans[0].plan.recurring.pensions_annuities.by_year.has_value());

    // Emptying the list removes the field, and the emptied recurring_income stays valid.
    QVERIFY(e->set_yearly_amount(key, nlohmann::json::object({{"2027", "5000"}})));
    QVERIFY(e->set_yearly_amount(key, nlohmann::json()));
    QVERIFY(!file()["recurring_income"].contains("pensions_annuities"));

    // Undo all the way restores the original file byte for byte.
    while (e->can_undo()) e->undo();
    QCOMPARE(file_text(), original);
  }

  void loads_and_runs_multi_bucket_plan_without_data_loss() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("multi-bucket.json"));
    const nlohmann::json doc = nlohmann::json::parse(R"({
      "name": "base",
      "start_year": 2026,
      "end_year": 2028,
      "filing_status": "mfj",
      "state": "us-wi",
      "people": [
        {"name": "Alex", "birth_date": "1960-04-10", "traditional_balance": "300000", "roth_balance": "50000"},
        {"name": "Jordan", "birth_date": "1961-08-20", "traditional_balance": "200000", "roth_balance": "50000"}
      ],
      "investment_return": "0.05",
      "ss_cola": "0.02",
      "spending": "70000",
      "spending_growth": "0.02",
      "cash_buckets": [
        {"name": "Bank Checking", "balance": "25000", "interest_rate": "0.01", "tax_treatment": "ordinary", "withdrawal_priority": 2},
        {"name": "Treasury MMF", "balance": "40000", "interest_rate": "0.04", "tax_treatment": "treasury", "withdrawal_priority": 1}
      ],
      "brokerage_buckets": [
        {"name": "Muni Fund", "balance": "80000", "interest_rate": "0.035", "tax_treatment": "municipal", "state_tax_exempt": true, "withdrawal_priority": 1},
        {"name": "Core Index", "balance": "150000", "basis": "100000", "tax_treatment": "taxable_equity", "dividend_yield": "0.02", "qualified_share": "0.90", "price_return": "0.05", "withdrawal_priority": 2}
      ]
    })");
    write(path, doc);

    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    QVERIFY(w.result() != nullptr);
    QCOMPARE(w.result()->plans.size(), std::size_t{1});
    const auto& pr = w.result()->nominal[0];
    QCOMPARE(pr.years.size(), std::size_t{3});
    QCOMPARE(pr.years[0].cash_buckets.size(), std::size_t{2});
    QCOMPARE(pr.years[0].brokerage_buckets.size(), std::size_t{2});

    // Editing another field preserves cash_buckets and brokerage_buckets intact on round-trip.
    auto* e = w.editor();
    QVERIFY(e != nullptr);
    QVERIFY(e->edit(QStringLiteral("spending"), QStringLiteral("72000")));
    QVERIFY(done.wait(20000));
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const nlohmann::json saved = nlohmann::json::parse(f.readAll().toStdString());
    QCOMPARE(saved["spending"], nlohmann::json("72000"));
    QCOMPARE(saved["cash_buckets"], doc["cash_buckets"]);
    QCOMPARE(saved["brokerage_buckets"], doc["brokerage_buckets"]);
  }

  void loads_runs_and_round_trips_conversion_source_plan() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("conversion-source.json"));
    const nlohmann::json doc = nlohmann::json::parse(R"({
      "name": "base",
      "start_year": 2026,
      "end_year": 2029,
      "filing_status": "mfj",
      "people": [
        {"name": "Alex", "birth_date": "1958-01-01", "traditional_balance": "200000", "roth_balance": "10000"},
        {"name": "Jordan", "birth_date": "1964-01-01", "traditional_balance": "500000", "roth_balance": "20000"}
      ],
      "conversions": {"strategy": "fixed", "amounts": {"2026": "60000", "2027": "60000"}, "source": "younger_first"},
      "investment_return": "0.05",
      "ss_cola": "0.02",
      "variants": [{"name": "Jordan only", "patch": {"conversions": {"source": "Jordan"}}}]
    })");
    write(path, doc);

    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    QVERIFY(w.result() != nullptr);
    QCOMPARE(w.result()->plans.size(), std::size_t{2});
    QCOMPARE(w.result()->plans[0].plan.conversions.source.value_or(""), std::string("younger_first"));
    QCOMPARE(w.result()->plans[1].plan.conversions.source.value_or(""), std::string("Jordan"));
    const auto& pr = w.result()->nominal[0];
    QCOMPARE(pr.years.size(), std::size_t{4});
    QCOMPARE(pr.years[0].people[0].conversion, retiretier::Money{});
    QCOMPARE(pr.years[0].people[1].conversion, retiretier::Money::dollars(60000));
    retiretier::Money trad;
    for (const auto& p : pr.years[0].people) trad += p.traditional_end;

    // Editing another field keeps conversions.source on round-trip.
    auto* e = w.editor();
    QVERIFY(e != nullptr);
    QVERIFY(e->edit(QStringLiteral("investment_return"), QStringLiteral("6%")));
    QVERIFY(done.wait(20000));
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const nlohmann::json saved = nlohmann::json::parse(f.readAll().toStdString());
    QCOMPARE(saved["investment_return"], nlohmann::json("0.06"));
    QCOMPARE(saved["conversions"], doc["conversions"]);
    QCOMPARE(saved["variants"], doc["variants"]);
  }

  void edits_cash_buckets_ring_fence_and_ibond() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("cash-buckets-edit.json"));
    const nlohmann::json doc = nlohmann::json::parse(R"({
      "start_year": 2026,
      "end_year": 2027,
      "filing_status": "single",
      "state": "us-wi",
      "people": [
        {"name": "Pat", "birth_date": "1964-06-01", "traditional_balance": "100000", "roth_balance": "20000"}
      ],
      "investment_return": "0.05",
      "ss_cola": "0.02",
      "spending": "50000",
      "spending_growth": "0",
      "cash_balance": "25000",
      "cash_return": "0.02",
      "brokerage": {"balance": "200000", "basis": "200000", "dividend_yield": "0", "price_return": "0"}
    })");
    write(path, doc);

    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    auto* e = w.editor();
    QVERIFY(e != nullptr);
    QCOMPARE(e->cash_bucket_count(), 0);

    // Add a ring-fenced House Fund bucket and a Series I Bond bucket via PlanEditor.
    QVERIFY(e->set_cash_bucket(QStringLiteral("House Fund"), QStringLiteral("80000"), QStringLiteral("4"),
                               QStringLiteral("treasury"), false, 1, true));
    QVERIFY(done.wait(20000));
    QCOMPARE(e->cash_bucket_count(), 1);

    QVERIFY(e->set_cash_bucket(QStringLiteral("Series I Bonds"), QStringLiteral("30000"), QStringLiteral("4"),
                               QStringLiteral("i_bond"), false, 2, true, QStringLiteral("3000")));
    QVERIFY(done.wait(20000));
    QCOMPARE(e->cash_bucket_count(), 2);

    // Verify JSON persisted cleanly (cash_balance/cash_return removed, buckets written).
    {
      QFile f(path);
      QVERIFY(f.open(QIODevice::ReadOnly));
      const nlohmann::json saved = nlohmann::json::parse(f.readAll().toStdString());
      QVERIFY(!saved.contains("cash_balance"));
      QVERIFY(!saved.contains("cash_return"));
      QCOMPARE(saved["cash_buckets"].size(), std::size_t{2});
      QCOMPARE(saved["cash_buckets"][0]["exclude_from_withdrawals"], nlohmann::json(true));
      QCOMPARE(saved["cash_buckets"][1]["tax_treatment"], nlohmann::json("i_bond"));
      QCOMPARE(saved["cash_buckets"][1]["accrued_interest"], nlohmann::json("3000"));
    }

    // Verify the session re-ran with both buckets preserved and I-bond federal interest deferred.
    QVERIFY(w.result() != nullptr);
    const auto& y0 = w.result()->nominal[0].years[0];
    QCOMPARE(y0.cash_buckets.size(), std::size_t{2});
    QCOMPARE(y0.cash_buckets[0].withdrawal, retiretier::Money{});
    QCOMPARE(y0.cash_buckets[0].end, retiretier::Money::dollars(83200) + y0.cash_buckets[0].deposit);
    QVERIFY(y0.cash_buckets[0].deposit < retiretier::Money::dollars(1));
    QCOMPARE(y0.cash_buckets[1].withdrawal, retiretier::Money{});
    QCOMPARE(y0.cash_buckets[1].redeemed_interest, retiretier::Money{});
    QCOMPARE(y0.cash_buckets[1].deferred_interest_end, retiretier::Money::dollars(4200));
    QCOMPARE(y0.cash_buckets[1].end, retiretier::Money::dollars(31200));

    // Remove the I-bond bucket and verify count drops to 1.
    QVERIFY(e->remove_cash_bucket(QStringLiteral("Series I Bonds")));
    QVERIFY(done.wait(20000));
    QCOMPARE(e->cash_bucket_count(), 1);
  }

  void encrypted_plan_roundtrip_and_passphrase_change() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString plain_path = dir.filePath(QStringLiteral("plain.json"));
    const QString enc_path = dir.filePath(QStringLiteral("plan.rtplan"));
    QVERIFY(QFile::copy(QStringLiteral(RETIRETIER_SOURCE_DIR "/docs/example-compare.json"), plain_path));

    MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    w.set_kdf_profile_for_test(retiretier::KdfProfile::FastTest);
    QSignalSpy done(&w.session(), &PlanSession::finished);

    w.open(plain_path);
    QVERIFY(done.wait(20000));
    QVERIFY(!w.is_encrypted());
    QCOMPARE(w.security_badge()->text(), QStringLiteral("Plain JSON"));

    // Save as encrypted plan.
    const std::string pass1 = "synthetic-qt-passphrase-example-1";
    const std::string pass2 = "synthetic-qt-passphrase-example-2";
    const std::string wrong = "wrong-qt-passphrase-example-0";
    done.clear();
    QVERIFY(w.save_encrypted_to(enc_path, retiretier::SecureBuffer::from_string(pass1)));
    QVERIFY(done.wait(20000));
    QVERIFY(w.is_encrypted());
    QVERIFY(!w.is_locked());
    QVERIFY(w.windowTitle().contains(QStringLiteral("[Encrypted]")));
    QCOMPARE(w.security_badge()->text(), QStringLiteral("Encrypted"));
    QVERIFY(retiretier::is_encrypted_plan_file(enc_path.toStdString()));

    // Edit a field in PlanEditor while encrypted and verify it re-encrypts cleanly on disk.
    done.clear();
    QVERIFY(w.editor()->edit(QStringLiteral("spending"), QStringLiteral("85000")));
    QVERIFY(done.wait(20000));
    QVERIFY(retiretier::is_encrypted_plan_file(enc_path.toStdString()));

    // Open in a second window: wrong passphrase must fail without leaking secrets.
    MainWindow w2(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    w2.set_kdf_profile_for_test(retiretier::KdfProfile::FastTest);
    QString err;
    QVERIFY(!w2.open_encrypted(enc_path, retiretier::SecureBuffer::from_string(wrong), &err));
    QVERIFY(err.contains(QStringLiteral("incorrect passphrase"), Qt::CaseInsensitive));
    QVERIFY(!err.contains(QString::fromStdString(pass1)));
    QVERIFY(!err.contains(QString::fromStdString(wrong)));

    // Correct passphrase opens and runs cleanly.
    QSignalSpy done2(&w2.session(), &PlanSession::finished);
    QVERIFY(w2.open_encrypted(enc_path, retiretier::SecureBuffer::from_string(pass1), &err));
    QVERIFY(done2.wait(20000));
    QVERIFY(w2.is_encrypted());
    QVERIFY(w2.result() != nullptr);
    QCOMPARE(w2.result()->plans[0].plan.spending, retiretier::Money::dollars(85000));

    // Change passphrase: wrong old passphrase fails; right old->new succeeds.
    QVERIFY(!w2.change_passphrase(retiretier::SecureBuffer::from_string(wrong),
                                  retiretier::SecureBuffer::from_string(pass2), &err));
    QVERIFY(w2.change_passphrase(retiretier::SecureBuffer::from_string(pass1),
                                 retiretier::SecureBuffer::from_string(pass2), &err));

    // Verify old passphrase is now rejected and new passphrase opens the file.
    MainWindow w3(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    w3.set_kdf_profile_for_test(retiretier::KdfProfile::FastTest);
    QVERIFY(!w3.open_encrypted(enc_path, retiretier::SecureBuffer::from_string(pass1), &err));
    QSignalSpy done3(&w3.session(), &PlanSession::finished);
    QVERIFY(w3.open_encrypted(enc_path, retiretier::SecureBuffer::from_string(pass2), &err));
    QVERIFY(done3.wait(20000));
    QVERIFY(w3.result() != nullptr);
  }

  void manual_lock_and_auto_lock_wipe_state() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString plain_path = dir.filePath(QStringLiteral("plain.json"));
    const QString enc_path = dir.filePath(QStringLiteral("locked.rtplan"));
    QVERIFY(QFile::copy(QStringLiteral(RETIRETIER_SOURCE_DIR "/docs/example-compare.json"), plain_path));

    const std::string pass = "synthetic-autolock-passphrase-example";
    const std::string wrong = "wrong-autolock-passphrase-example";
    retiretier::encrypt_plan_file(plain_path.toStdString(), enc_path.toStdString(),
                                  retiretier::SecureBuffer::from_string(pass), retiretier::KdfProfile::FastTest);

    MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    w.set_kdf_profile_for_test(retiretier::KdfProfile::FastTest);
    w.show();
    QSignalSpy done(&w.session(), &PlanSession::finished);
    QVERIFY(w.open_encrypted(enc_path, retiretier::SecureBuffer::from_string(pass)));
    QVERIFY(done.wait(20000));
    QVERIFY(w.result() != nullptr);
    QVERIFY(w.years_model().rowCount() > 0);
    QVERIFY(w.compare_model().rowCount() > 0);
    QVERIFY(!w.summary_value()->text().isEmpty());

    // Manual lock wipes visible state and shows lock screen.
    w.lock_plan(QStringLiteral("Locked for test."));
    QVERIFY(w.is_locked());
    QVERIFY(w.result() == nullptr);
    QCOMPARE(w.years_model().rowCount(), 0);
    QCOMPARE(w.compare_model().rowCount(), 0);
    QVERIFY(w.summary_value()->text().isEmpty());
    QVERIFY(w.lock_panel()->isVisible());
    QVERIFY(!w.tabs()->isVisible());
    QVERIFY(!w.edit_plan_dialog()->isVisible());
    QVERIFY(!w.edit_plan_action()->isEnabled());
    QVERIFY(w.windowTitle().contains(QStringLiteral("[Locked]")));
    QCOMPARE(w.security_badge()->text(), QStringLiteral("Locked"));

    // Wrong passphrase on unlock keeps window locked and shows error without leaking secrets.
    QString err;
    QVERIFY(!w.unlock_plan(retiretier::SecureBuffer::from_string(wrong), &err));
    QVERIFY(w.is_locked());
    QVERIFY(w.unlock_error()->isVisible());
    QVERIFY(!w.unlock_error()->text().contains(QString::fromStdString(wrong)));

    // Correct passphrase unlocks and restores plan results.
    done.clear();
    QVERIFY(w.unlock_plan(retiretier::SecureBuffer::from_string(pass), &err));
    QVERIFY(done.wait(20000));
    QVERIFY(!w.is_locked());
    QVERIFY(!w.lock_panel()->isVisible());
    QVERIFY(w.tabs()->isVisible());
    QVERIFY(w.result() != nullptr);
    QVERIFY(w.years_model().rowCount() > 0);
    QVERIFY(w.windowTitle().contains(QStringLiteral("[Encrypted]")));

    // Idle auto-lock timer locks automatically after configured inactivity period.
    w.set_auto_lock_ms_for_test(60);
    for (int step = 0; step < 30 && !w.is_locked(); ++step) QTest::qWait(50);
    QVERIFY(w.is_locked());
    QVERIFY(w.result() == nullptr);
    QCOMPARE(w.years_model().rowCount(), 0);
    QVERIFY(w.lock_panel()->isVisible());
  }

  void privacy_network_switches_and_persistence() {
    // Ensure clean QSettings keys.
    QSettings s;
    s.remove(QStringLiteral("privacy"));

    MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    const PrivacyPolicy def = w.privacy_policy();
    QVERIFY(def.network.allow_update_checks);
    QVERIFY(!def.network.allow_rules_update_checks);
    QVERIFY(!def.network.is_fully_offline());
    QVERIFY(!def.encrypted_only_exports);
    QCOMPARE(w.network_badge()->text(), QStringLiteral("Online checks enabled"));

    // Both network features fail closed by default.
    QString err;
    QVERIFY(w.check_network_allowed(NetworkFeature::AppUpdateCheck, &err));
    QVERIFY(!w.check_network_allowed(NetworkFeature::RulesUpdateCheck, &err));
    QVERIFY(err.contains(QStringLiteral("offline by default"), Qt::CaseInsensitive));

    // PrivacyDialog displays default offline state and toggles cleanly.
    PrivacyDialog dlg(def, QStringLiteral("Memory Keychain (test)"), true, false);
    QVERIFY(dlg.update_checks_box()->isChecked());
    QVERIFY(dlg.startup_checks_box()->isChecked());
    QVERIFY(!dlg.rules_checks_box()->isChecked());
    QVERIFY(!dlg.encrypted_only_box()->isChecked());
    QVERIFY(dlg.offline_status_label()->text().contains(QStringLiteral("only automatic network access")));
    dlg.encrypted_only_box()->setChecked(true);

    // Persisting policy updates badge and survives MainWindow restart.
    w.set_privacy_policy(dlg.policy());
    QVERIFY(w.check_network_allowed(NetworkFeature::AppUpdateCheck));
    QVERIFY(!w.check_network_allowed(NetworkFeature::RulesUpdateCheck));
    QVERIFY(w.network_badge()->text().contains(QStringLiteral("Encrypted-Only")));

    MainWindow w2(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    QVERIFY(w2.privacy_policy().network.allow_update_checks);
    QVERIFY(!w2.privacy_policy().network.allow_rules_update_checks);
    QVERIFY(w2.privacy_policy().encrypted_only_exports);

    // Restore default offline policy for subsequent tests.
    w2.set_privacy_policy(PrivacyPolicy{});
    QVERIFY(w2.privacy_policy().network.is_fully_offline());
    QCOMPARE(w2.network_badge()->text(), QStringLiteral("Offline"));
  }

  void pdf_report_fits_the_page() {
    // Every example plan, and one stretched to 50 years so its tables run
    // over several pages: each section fits the page width, the year tables
    // stay in their size range, and the file is a PDF.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QStringList plans;
    for (const char* name : {"example-plan", "example-compare", "example-brokerage", "example-aca"}) {
      plans << kSource + QStringLiteral("/docs/%1.json").arg(QString::fromLatin1(name));
    }
    {
      auto doc = read(kSource + QStringLiteral("/docs/example-brokerage.json"));
      doc["end_year"] = doc["start_year"].get<int>() + 49;
      const QString path = dir.filePath(QStringLiteral("long.json"));
      write(path, doc);
      plans << path;
    }
    int long_pages = 0;
    for (const auto& plan : plans) {
      const auto result = run_plan_file(plan, kRules);
      QVERIFY2(result, qPrintable(plan));
      for (int selected : {0, static_cast<int>(result->plans.size()) - 1}) {
        const QString out = dir.filePath(QStringLiteral("report-%1.pdf").arg(selected));
        PdfReportLayout layout;
        QString err;
        QVERIFY2(write_pdf_report(out, PdfReportRequest{result.get(), selected, false}, &err, &layout),
                 qPrintable(err));
        QFile f(out);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(f.read(5) == "%PDF-");
        QVERIFY2(layout.max_text_width <= layout.body_width,
                 qPrintable(QStringLiteral("%1: %2 > %3").arg(plan).arg(layout.max_text_width).arg(layout.body_width)));
        // Full size where the fonts allow (8.5 pt); a wider system font
        // shrinks the year tables, never below 6.5 pt.
        QVERIFY(layout.table_point_size >= 6.5 && layout.table_point_size <= 8.5);
        QVERIFY(layout.pages >= 3);  // summary, charts, figures
        QCOMPARE(layout.sections.contains(QStringLiteral("Strategies compared")), result->plans.size() > 1);
        if (plan.endsWith(QStringLiteral("long.json"))) long_pages = layout.pages;
      }
    }
    QVERIFY(long_pages >= 5);  // the 50-year tables run on
  }

  void pdf_report_content() {
    const auto result = run_plan_file(kSource + QStringLiteral("/docs/example-compare.json"), kRules);
    QVERIFY(result);
    QVERIFY(result->plans.size() > 1);
    const PdfReportRequest q{result.get(), 1, false};
    const auto& r = result->nominal[1];

    const QString summary = pdf_summary_html(q);
    QVERIFY(summary.contains(QStringLiteral("Summary: %1").arg(QString::fromStdString(result->plans[1].name).toHtmlEscaped())));
    QVERIFY(summary.contains(dollars(ending_value(r))));
    QVERIFY(summary.contains(dollars(r.total)));
    QVERIFY(summary.contains(QStringLiteral("Compared with %1").arg(QString::fromStdString(result->plans[0].name))));
    QVERIFY(summary.contains(QStringLiteral("Strategies compared")));
    for (const auto& np : result->plans) QVERIFY(summary.contains(QString::fromStdString(np.name).toHtmlEscaped()));

    const QStringList tables = pdf_year_tables_html(q);
    QCOMPARE(tables.size(), 2);
    for (const char* col : {"RMDs", "Converted", "AGI", "Federal", "State", "IRMAA"}) {
      QVERIFY2(tables[0].contains(QString::fromLatin1(col)), col);
    }
    for (const char* col : {"Spending", "Unfunded", "Traditional<br>end", "Roth<br>end", "Federal rules"}) {
      QVERIFY2(tables[1].contains(QString::fromLatin1(col)), col);
    }
    for (const auto& y : r.years) {
      QVERIFY(tables[0].contains(dollars(y.total_tax)));
      QVERIFY(tables[0].contains(QStringLiteral(">%1<").arg(y.year)));
    }

    // Start-year dollars, when the window shows them.
    if (!result->real.empty()) {
      const QString real = pdf_summary_html(PdfReportRequest{result.get(), 1, true});
      QVERIFY(real.contains(QStringLiteral("In %1 dollars").arg(result->plans[1].plan.start_year)));
      QVERIFY(real.contains(dollars(ending_value(result->real[1]))));
    }

    // Nothing to export.
    QString err;
    QVERIFY(!write_pdf_report(QDir::temp().filePath(QStringLiteral("never.pdf")), PdfReportRequest{result.get(), 9, false},
                              &err));
    QVERIFY(!err.isEmpty());
  }

  void pdf_report_from_the_window() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-compare.json"), path));
    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));

    QAction* action = nullptr;
    for (QAction* a : w.menuBar()->actions().first()->menu()->actions()) {
      if (a->text().contains(QStringLiteral("PDF"))) action = a;
    }
    QVERIFY(action);
    QVERIFY(action->isEnabled());

    const QString out = dir.filePath(QStringLiteral("report.pdf"));
    QString err;
    QVERIFY2(w.export_pdf_report_to(out, &err), qPrintable(err));
    QVERIFY(QFileInfo(out).size() > 0);

    // A PDF can't be encrypted, so encrypted-only exports refuse it.
    PrivacyPolicy strict{};
    strict.encrypted_only_exports = true;
    w.set_privacy_policy(strict);
    const QString blocked = dir.filePath(QStringLiteral("blocked.pdf"));
    QVERIFY(!w.export_pdf_report_to(blocked, &err));
    QVERIFY(err.contains(QStringLiteral("encrypted-only"), Qt::CaseInsensitive));
    QVERIFY(!QFile::exists(blocked));
    w.set_privacy_policy(PrivacyPolicy{});
  }

  void encrypted_only_exports_and_backups() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString plain_path = dir.filePath(QStringLiteral("plan.json"));
    const QString blocked_plain = dir.filePath(QStringLiteral("blocked.json"));
    const QString blocked_html = dir.filePath(QStringLiteral("blocked.html"));
    const QString enc_backup = dir.filePath(QStringLiteral("backup.rtplan"));
    const QString enc_report = dir.filePath(QStringLiteral("report.html.enc"));
    QVERIFY(QFile::copy(QStringLiteral(RETIRETIER_SOURCE_DIR "/docs/example-compare.json"), plain_path));

    MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    w.set_kdf_profile_for_test(retiretier::KdfProfile::FastTest);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(plain_path);
    QVERIFY(done.wait(20000));
    QVERIFY(w.result() != nullptr);

    PrivacyPolicy strict{};
    strict.encrypted_only_exports = true;
    w.set_privacy_policy(strict);

    // Plaintext JSON Save As and unencrypted HTML export are blocked.
    QString err;
    QVERIFY(!w.save_plain_to(blocked_plain, &err));
    QVERIFY(err.contains(QStringLiteral("encrypted-only"), Qt::CaseInsensitive));
    QVERIFY(!QFile::exists(blocked_plain));

    QVERIFY(!w.export_report_to(blocked_html, false, nullptr, &err));
    QVERIFY(err.contains(QStringLiteral("encrypted-only"), Qt::CaseInsensitive));
    QVERIFY(!QFile::exists(blocked_html));

    // Encrypted backup succeeds with 0600 permissions and decrypts cleanly.
    const std::string backup_pass = "synthetic-gui-backup-pass-example";
    QVERIFY(w.create_encrypted_backup(enc_backup, retiretier::SecureBuffer::from_string(backup_pass), &err));
    QVERIFY(QFile::exists(enc_backup));
    QVERIFY(retiretier::is_encrypted_plan_file(enc_backup.toStdString()));
#ifndef _WIN32
    struct stat st_bak {};
    QVERIFY(::stat(QFile::encodeName(enc_backup).constData(), &st_bak) == 0);
    QCOMPARE(static_cast<int>(st_bak.st_mode & 0777), 0600);
#endif

    // Encrypted HTML report export succeeds with 0600 permissions and round-trips.
    const retiretier::SecureBuffer rep_pass = retiretier::SecureBuffer::from_string("synthetic-gui-report-pass-example");
    QVERIFY(w.export_report_to(enc_report, true, &rep_pass, &err));
    QVERIFY(QFile::exists(enc_report));
#ifndef _WIN32
    struct stat st_rep {};
    QVERIFY(::stat(QFile::encodeName(enc_report).constData(), &st_rep) == 0);
    QCOMPARE(static_cast<int>(st_rep.st_mode & 0777), 0600);
#endif
    retiretier::DecryptedExport dec = retiretier::read_encrypted_export_file(enc_report.toStdString(), rep_pass);
    QCOMPARE(dec.content_type, std::string("text/html"));
    QVERIFY(dec.plaintext.as_string_view().find("<html") != std::string_view::npos ||
            dec.plaintext.as_string_view().find("<!doctype html>") != std::string_view::npos);
    dec.plaintext.clear();

    // Restore default policy.
    w.set_privacy_policy(PrivacyPolicy{});
  }

  void optional_os_keychain_unlock_and_lock_interaction() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString plain_path = dir.filePath(QStringLiteral("plain.json"));
    const QString enc_path = dir.filePath(QStringLiteral("kc-plan.rtplan"));
    QVERIFY(QFile::copy(QStringLiteral(RETIRETIER_SOURCE_DIR "/docs/example-compare.json"), plain_path));

    const std::string pass1 = "synthetic-kc-pass-one-example";
    const std::string pass2 = "synthetic-kc-pass-two-example";
    const std::string stale = "stale-wrong-kc-pass-example";
    retiretier::encrypt_plan_file(plain_path.toStdString(), enc_path.toStdString(),
                                  retiretier::SecureBuffer::from_string(pass1), retiretier::KdfProfile::FastTest);

    // PassphraseDialog keychain checkbox is opt-in (unchecked by default) and hidden when unavailable.
    {
      PassphraseDialog dlg(PassphraseDialog::Mode::Unlock, QStringLiteral("Unlock"), QStringLiteral("Enter:"));
      dlg.set_keychain_option(true, QStringLiteral("Memory Keychain (test)"));
      QVERIFY(!dlg.remember_in_keychain());
      dlg.set_keychain_option(false, QStringLiteral("Unavailable"));
      QVERIFY(!dlg.remember_in_keychain());
    }

    auto kc_ptr = std::make_unique<retiretier::MemoryKeychainStore>(true, "Memory Keychain (test)");
    auto* kc = kc_ptr.get();

    MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    w.set_kdf_profile_for_test(retiretier::KdfProfile::FastTest);
    w.set_keychain_store_for_test(std::move(kc_ptr));
    w.show();

    // Opening encrypted plan without opting in does NOT populate keychain.
    QSignalSpy done(&w.session(), &PlanSession::finished);
    QVERIFY(w.open_encrypted(enc_path, retiretier::SecureBuffer::from_string(pass1)));
    QVERIFY(done.wait(20000));
    QCOMPARE(kc->entry_count(), static_cast<std::size_t>(0));

    // Explicit opt-in stores passphrase in keychain.
    QString err;
    QVERIFY(w.store_current_passphrase_in_keychain(&err));
    QCOMPARE(kc->entry_count(), static_cast<std::size_t>(1));

    // Locking the plan NEVER auto-unlocks immediately; it stays locked and shows Unlock with Keychain button.
    w.lock_plan(QStringLiteral("Locked by user."));
    QVERIFY(w.is_locked());
    QVERIFY(w.lock_panel()->isVisible());
    QVERIFY(w.unlock_keychain_button()->isVisible());
    QVERIFY(w.unlock_keychain_button()->isEnabled());

    // Explicit Unlock with Keychain succeeds.
    done.clear();
    QVERIFY(w.unlock_with_keychain(&err));
    QVERIFY(done.wait(20000));
    QVERIFY(!w.is_locked());
    QVERIFY(w.result() != nullptr);

    // Rotating passphrase updates the existing keychain entry automatically.
    QVERIFY(w.change_passphrase(retiretier::SecureBuffer::from_string(pass1),
                                retiretier::SecureBuffer::from_string(pass2), &err));
    auto updated = retiretier::retrieve_plan_passphrase(*kc, enc_path.toStdString());
    QVERIFY(updated.ok());
    QVERIFY(updated.secret->equals(retiretier::SecureBuffer::from_string(pass2)));
    updated.secret->clear();

    // Fresh MainWindow with same keychain unlocks via open_with_keychain using the rotated passphrase.
    auto kc2_ptr = std::make_unique<retiretier::MemoryKeychainStore>(true, "Memory Keychain (test)");
    QVERIFY(retiretier::store_plan_passphrase(*kc2_ptr, enc_path.toStdString(),
                                              retiretier::SecureBuffer::from_string(pass2))
                .ok());
    MainWindow w2(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    w2.set_kdf_profile_for_test(retiretier::KdfProfile::FastTest);
    w2.set_keychain_store_for_test(std::move(kc2_ptr));
    QSignalSpy done2(&w2.session(), &PlanSession::finished);
    QVERIFY(w2.open_with_keychain(enc_path, &err));
    QVERIFY(done2.wait(20000));
    QVERIFY(w2.result() != nullptr);

    // Explicit forget removes the saved passphrase.
    QString msg;
    QVERIFY(w2.forget_saved_passphrase(&msg));
    QVERIFY(!w2.open_with_keychain(enc_path, &err));

    // Stale/wrong keychain entry fails cleanly with error message (does not unlock).
    auto stale_kc = std::make_unique<retiretier::MemoryKeychainStore>(true, "Memory Keychain (test)");
    QVERIFY(retiretier::store_plan_passphrase(*stale_kc, enc_path.toStdString(),
                                              retiretier::SecureBuffer::from_string(stale))
                .ok());
    w2.set_keychain_store_for_test(std::move(stale_kc));
    err.clear();
    QVERIFY(!w2.open_with_keychain(enc_path, &err));
    QVERIFY(err.contains(QStringLiteral("did not unlock"), Qt::CaseInsensitive));

    // Unavailable keychain degrades gracefully.
    w2.set_keychain_store_for_test(std::make_unique<retiretier::UnavailableKeychainStore>("no keyring"));
    QVERIFY(!w2.store_current_passphrase_in_keychain(&err));
    QVERIFY(!w2.forget_saved_passphrase(&msg));
  }


  void rule_status_and_stale_warning() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString fed_plan_path = dir.filePath(QStringLiteral("fed-2026.json"));
    {
      QFile f(fed_plan_path);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write(R"({
        "start_year": 2026,
        "end_year": 2027,
        "filing_status": "mfj",
        "investment_return": "0.05",
        "people": [
          {"name": "Alex", "birth_date": "1955-03-15", "traditional_balance": "400000"},
          {"name": "Jordan", "birth_date": "1957-08-20", "traditional_balance": "200000"}
        ]
      })");
    }

    MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    w.set_rules_reference_year_for_test(2026, QStringLiteral("2026-12-20"));
    w.show();

    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(fed_plan_path);
    QVERIFY(done.wait(20000));

    // Fresh state: status bar displays active rule years and no stale banner.
    QVERIFY(w.rules_badge()->text().contains(QStringLiteral("US 2026")));
    QVERIFY(!w.rules_badge()->text().contains(QStringLiteral("(stale)")));
    QVERIFY(!w.stale_rules_banner()->isVisible());

    // Stale state: advance reference year past loaded rules -> warning banner + badge appear.
    w.set_rules_reference_year_for_test(2029, QStringLiteral("2029-06-30"));
    QVERIFY(w.rule_freshness().has_warnings());
    QVERIFY(w.rules_badge()->text().contains(QStringLiteral("(stale)")));
    QVERIFY(w.stale_rules_banner()->isVisible());
    QVERIFY(w.stale_rules_label()->text().contains(QStringLiteral("may be out of date:")));

    // Back to fresh clears warning banner cleanly.
    w.set_rules_reference_year_for_test(2026, QStringLiteral("2026-12-20"));
    QVERIFY(!w.rule_freshness().has_warnings());
    QVERIFY(!w.stale_rules_banner()->isVisible());
  }

  void references_tab_and_filtering() {
    MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    w.set_rules_reference_year_for_test(2026, QStringLiteral("2026-12-20"));
    w.show();

    auto* refs = w.references_view();
    QVERIFY(refs != nullptr);
    QVERIFY(w.tabs()->indexOf(refs) >= 0);
    QVERIFY(refs->packs_table()->rowCount() >= 2);
    const int total = refs->visible_citation_count();
    QVERIFY(total > 50);

    // Search narrows results.
    refs->search_edit()->setText(QStringLiteral("IRMAA"));
    const int irmaa_count = refs->visible_citation_count();
    QVERIFY(irmaa_count > 0);
    QVERIFY(irmaa_count < total);
    QVERIFY(!refs->detail_view()->toPlainText().isEmpty());

    // Jurisdiction filter narrows to us-wi.
    refs->search_edit()->clear();
    const int wi_idx = refs->jurisdiction_filter()->findData(QStringLiteral("us-wi"));
    QVERIFY(wi_idx >= 0);
    refs->jurisdiction_filter()->setCurrentIndex(wi_idx);
    const int wi_count = refs->visible_citation_count();
    QVERIFY(wi_count > 0);
    QVERIFY(wi_count < total);
  }

  void click_to_explain_year_and_summary() {
    MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    w.set_rules_reference_year_for_test(2026, QStringLiteral("2026-12-20"));
    w.show();

    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(QStringLiteral(RETIRETIER_SOURCE_DIR "/docs/example-plan.json"));
    QVERIFY(done.wait(20000));
    QVERIFY(w.years_model().rowCount() >= 3);

    // Click/explain Federal tax column in row 0 (2026).
    const int fed_col = w.years_model().column_for_metric(retiretier::MetricKey::FederalTax);
    QVERIFY(fed_col >= 0);
    QVERIFY(w.explain_year_cell(0, fed_col));
    QVERIFY(w.active_explain_dialog() != nullptr);
    QVERIFY(w.active_explain_dialog()->title_label()->text().contains(QStringLiteral("2026")));
    QVERIFY(w.active_explain_dialog()->steps_table()->rowCount() >= 4);
    QVERIFY(w.active_explain_dialog()->citations_list()->count() >= 1);
    QVERIFY(w.active_explain_dialog()->view_in_references_button()->isEnabled());

    // Clicking "View in References" switches to the References tab and selects the citation.
    w.active_explain_dialog()->view_in_references_button()->click();
    QCOMPARE(w.tabs()->currentWidget(), static_cast<QWidget*>(w.references_view()));
    QVERIFY(w.references_view()->citations_table()->currentRow() >= 0);

    // Explain a Summary metric (Lifetime tax).
    QVERIFY(w.explain_summary_metric(retiretier::MetricKey::SummaryLifetimeTax));
    QVERIFY(w.active_explain_dialog() != nullptr);
    QVERIFY(w.active_explain_dialog()->title_label()->text().contains(QStringLiteral("Lifetime Tax")));
    QVERIFY(w.active_explain_dialog()->steps_table()->rowCount() >= 4);
    QVERIFY(w.active_explain_dialog()->citations_list()->count() >= 1);
    w.active_explain_dialog()->close();
  }


  // True if text contains tell-tale mojibake (UTF-8 decoded as Latin-1 and re-encoded),
  // e.g. U+00C2 U+00B7 ("middle dot" mis-decoded) or U+00E2 U+0080 followed by a Latin-1 continuation byte.
  static bool has_mojibake(const QString& text) {
    for (qsizetype i = 0; i < text.size(); ++i) {
      const char16_t c = text.at(i).unicode();
      if (c == 0x00C2) return true;                                  // U+00C2
      if (c == 0x00E2 && i + 1 < text.size()) {
        const char16_t n = text.at(i + 1).unicode();
        if (n >= 0x0080 && n <= 0x00BF) return true;                 // "â" + continuation
      }
      if (c >= 0x0080 && c <= 0x009F) return true;                   // stray C1 control
    }
    return false;
  }

  void ui_strings_have_no_mojibake() {
    MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    w.set_rules_reference_year_for_test(2026, QStringLiteral("2026-12-20"));
    w.resize(1280, 780);
    w.show();

    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(QStringLiteral(RETIRETIER_SOURCE_DIR "/docs/example-plan.json"));
    QVERIFY(done.wait(20000));
    QVERIFY(w.result() != nullptr);

    // Status-bar rule pill: clean en dash and middle dot.
    const QString badge = w.rules_badge()->text();
    QVERIFY2(badge.startsWith(QStringLiteral("Rules: US 2026\u20132027 \u00B7 WI ")), qPrintable(badge));
    QVERIFY(!has_mojibake(badge));
    QVERIFY(!has_mojibake(w.rules_badge()->toolTip()));

    // Summary title and the Explain buttons.
    int explain_count = 0;
    for (auto* b : w.findChildren<QPushButton*>()) {
      if (!b->objectName().startsWith(QStringLiteral("explain_"))) continue;
      ++explain_count;
      QCOMPARE(b->text(), QStringLiteral("Explain\u2026"));
      QVERIFY(!has_mojibake(b->text()));
    }
    QCOMPARE(explain_count, 5);  // ending value, lifetime tax, spending, balances, heirs

    // Summary title uses " · " and "–" separators.
    bool saw_summary_title = false;
    for (auto* l : w.tabs()->widget(0)->findChildren<QLabel*>()) {
      if (l->text().contains(QChar(0x00B7)) && l->text().contains(QChar(0x2013))) saw_summary_title = true;
    }
    QVERIFY(saw_summary_title);

    // Every visible text in the main window (labels, buttons, tabs, menus, actions, tooltips).
    QStringList texts;
    for (auto* l : w.findChildren<QLabel*>()) texts << l->text() << l->toolTip();
    for (auto* b : w.findChildren<QPushButton*>()) texts << b->text() << b->toolTip();
    for (auto* a : w.findChildren<QAction*>()) texts << a->text() << a->toolTip();
    for (auto* t : w.findChildren<QTabWidget*>())
      for (int i = 0; i < t->count(); ++i) texts << t->tabText(i);
    for (auto* c : w.findChildren<QCheckBox*>()) texts << c->text() << c->toolTip();
    for (auto* t : w.findChildren<QTableWidget*>()) {
      for (int r = 0; r < t->rowCount(); ++r)
        for (int c = 0; c < t->columnCount(); ++c)
          if (t->item(r, c)) texts << t->item(r, c)->text();
      for (int c = 0; c < t->columnCount(); ++c)
        if (t->horizontalHeaderItem(c)) texts << t->horizontalHeaderItem(c)->text();
    }
    for (auto* l : w.findChildren<QListWidget*>())
      for (int i = 0; i < l->count(); ++i) texts << l->item(i)->text();
    QVERIFY(texts.size() > 50);
    for (const QString& t : texts) QVERIFY2(!has_mojibake(t), qPrintable(t));

    // References view: em dash placeholders and bullet warnings.
    auto* refs = w.references_view();
    QVERIFY(refs != nullptr);
    QStringList ref_texts;
    for (auto* t : refs->findChildren<QTableWidget*>())
      for (int r = 0; r < t->rowCount(); ++r)
        for (int c = 0; c < t->columnCount(); ++c)
          if (t->item(r, c)) ref_texts << t->item(r, c)->text();
    for (auto* l : refs->findChildren<QLabel*>()) ref_texts << l->text();
    if (refs->detail_view()) ref_texts << refs->detail_view()->toPlainText();
    QVERIFY(!ref_texts.isEmpty());
    for (const QString& t : ref_texts) QVERIFY2(!has_mojibake(t), qPrintable(t));

    // Explain dialogs (summary metric and a year cell).
    QVERIFY(w.explain_summary_metric(retiretier::MetricKey::SummaryLifetimeTax));
    QVERIFY(w.active_explain_dialog() != nullptr);
    {
      auto* d = w.active_explain_dialog();
      QStringList dt{d->windowTitle(), d->title_label()->text(), d->value_label()->text(),
                     d->rule_year_label()->text()};
      for (auto* l : d->findChildren<QLabel*>()) dt << l->text();
      for (int i = 0; i < d->citations_list()->count(); ++i) dt << d->citations_list()->item(i)->text();
      for (int r = 0; r < d->steps_table()->rowCount(); ++r)
        for (int c = 0; c < d->steps_table()->columnCount(); ++c)
          if (d->steps_table()->item(r, c)) dt << d->steps_table()->item(r, c)->text();
      QVERIFY(d->title_label()->text().contains(QChar(0x2013)));  // "Lifetime Tax Breakdown (start–end)"
      for (const QString& t : dt) QVERIFY2(!has_mojibake(t), qPrintable(t));
      d->close();
    }
    const int fed_col = w.years_model().column_for_metric(retiretier::MetricKey::FederalTax);
    QVERIFY(fed_col >= 0);
    QVERIFY(w.explain_year_cell(0, fed_col));
    QVERIFY(w.active_explain_dialog() != nullptr);
    {
      auto* d = w.active_explain_dialog();
      QStringList dt{d->windowTitle(), d->title_label()->text(), d->rule_year_label()->text()};
      for (auto* l : d->findChildren<QLabel*>()) dt << l->text();
      for (int i = 0; i < d->citations_list()->count(); ++i) dt << d->citations_list()->item(i)->text();
      bool saw_dash = false;
      for (const QString& t : dt) {
        QVERIFY2(!has_mojibake(t), qPrintable(t));
        if (t.contains(QChar(0x2014))) saw_dash = true;
      }
      QVERIFY(saw_dash);
      d->close();
    }
  }

  void edit_plan_dialog_and_summary_explain_do_not_clip() {
    MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    w.resize(1280, 780);
    w.show();

    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(QStringLiteral(RETIRETIER_SOURCE_DIR "/docs/example-plan.json"));
    QVERIFY(done.wait(20000));
    QVERIFY(w.result() != nullptr);
    QTRY_VERIFY(w.tabs()->isVisible());

    // No permanently docked PlanEditor side panel; main tabs span the full window width.
    QVERIFY(w.findChildren<QDockWidget*>().isEmpty());
    QCOMPARE(w.size(), QSize(1280, 780));
    QVERIFY(w.tabs()->width() >= w.width() - 40);

    auto* dlg = w.edit_plan_dialog();
    QVERIFY(dlg != nullptr);
    w.open_edit_plan_dialog();
    for (int i = 0; i < 5; ++i) QApplication::processEvents();
    QVERIFY(dlg->isVisible());
    QVERIFY(dlg->isModal());

    auto* editor_tabs = w.editor()->tabs();
    QVERIFY(editor_tabs != nullptr);
    QVERIFY(editor_tabs->count() >= 6);

    // The editor tab bar fits inside the dialog.
    auto* bar = editor_tabs->tabBar();
    const int bar_right = bar->mapTo(dlg, QPoint(bar->width(), 0)).x();
    QVERIFY2(bar_right <= dlg->width(), qPrintable(QStringLiteral("tab bar right %1 dlg %2").arg(bar_right).arg(dlg->width())));
    QVERIFY(bar->sizeHint().width() <= bar->width() || bar->usesScrollButtons());

    // Every visible widget on every editor tab stays inside its scroll viewport.
    for (int t = 0; t < editor_tabs->count(); ++t) {
      editor_tabs->setCurrentIndex(t);
      for (int i = 0; i < 5; ++i) QApplication::processEvents();
      auto* scroll = qobject_cast<QScrollArea*>(editor_tabs->widget(t));
      QVERIFY(scroll != nullptr);
      QVERIFY(scroll->widgetResizable());
      auto* vp = scroll->viewport();
      QVERIFY2(scroll->widget()->width() <= vp->width(),
               qPrintable(QStringLiteral("tab %1 content %2 viewport %3")
                              .arg(editor_tabs->tabText(t)).arg(scroll->widget()->width()).arg(vp->width())));
      for (auto* c : scroll->widget()->findChildren<QWidget*>()) {
        if (!c->isVisible()) continue;
        const int right = c->mapTo(vp, QPoint(c->width(), 0)).x();
        QVERIFY2(right <= vp->width(),
                 qPrintable(QStringLiteral("tab %1: %2 [%3] right %4 > viewport %5")
                                .arg(editor_tabs->tabText(t), QString::fromLatin1(c->metaObject()->className()),
                                     c->objectName()).arg(right).arg(vp->width())));
      }
    }

    // The Spending field on the Plan tab specifically.
    editor_tabs->setCurrentIndex(0);
    for (int i = 0; i < 5; ++i) QApplication::processEvents();
    auto* spending = w.editor()->findChild<QLineEdit*>(QStringLiteral("spending"));
    QVERIFY(spending != nullptr);
    QVERIFY(spending->isVisible());
    auto* plan_scroll = qobject_cast<QScrollArea*>(editor_tabs->widget(0));
    QVERIFY(plan_scroll != nullptr);
    const int spending_right = spending->mapTo(plan_scroll->viewport(), QPoint(spending->width(), 0)).x();
    QVERIFY(spending_right <= plan_scroll->viewport()->width());
    QVERIFY(spending->width() >= spending->minimumSizeHint().width());
    const int dlg_right = spending->mapTo(dlg, QPoint(spending->width(), 0)).x();
    QVERIFY(dlg_right <= dlg->width());
    dlg->reject();

    // Summary Explain buttons keep a clean right margin inside the Summary page.
    w.tabs()->setCurrentIndex(0);
    for (int i = 0; i < 5; ++i) QApplication::processEvents();
    auto* summary = w.tabs()->widget(0);
    int checked = 0;
    for (auto* b : summary->findChildren<QPushButton*>()) {
      if (!b->objectName().startsWith(QStringLiteral("explain_"))) continue;
      QVERIFY(b->isVisible());
      const int right = b->mapTo(summary, QPoint(b->width(), 0)).x();
      const int margin = summary->width() - right;
      QVERIFY2(margin >= 16, qPrintable(QStringLiteral("%1 right margin %2").arg(b->objectName()).arg(margin)));
      ++checked;
    }
    QCOMPARE(checked, 5);
  }

  void summary_best_indicator_hidden_for_single_plan() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    write(path, read(kSource + QStringLiteral("/docs/example-claiming.json")));
    MainWindow w(kRules);
    w.show();
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    QVERIFY(w.result());
    QCOMPARE(w.result()->plans.size(), std::size_t{1});
    QVERIFY(w.summary_best() != nullptr);
    QVERIFY(w.summary_best()->isHidden());
    QVERIFY(w.summary_best()->text().isEmpty());
    QVERIFY(!w.findChild<QLabel*>(QStringLiteral("summary_title"))->text().startsWith(QStringLiteral("Best")));
    QVERIFY(!w.summary_value()->text().isEmpty());
  }

  void summary_best_indicator_names_best_plan_in_both_units() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    write(path, read(kSource + QStringLiteral("/docs/example-aca.json")));
    MainWindow w(kRules);
    w.show();
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    QVERIFY(w.result());
    QCOMPARE(w.result()->plans.size(), std::size_t{4});
    QCOMPARE(w.units_picker()->count(), 2);
    QVERIFY(w.result()->plans.front().plan.ending_traditional_tax_rate.has_value());

    // Expected winners from the engine's own figures, in the units on show.
    const auto expected = [&](const std::vector<PlanResult>& results) {
      Money best = ending_value(results[0]);
      for (const auto& r : results) best = std::max(best, ending_value(r));
      QStringList names;
      for (std::size_t i = 0; i < results.size(); ++i) {
        if (ending_value(results[i]) == best) names << QString::fromStdString(w.result()->plans[i].name);
      }
      return std::pair<Money, QStringList>{best, names};
    };
    const auto check_units = [&](const std::vector<PlanResult>& results, const QString& units) {
      const auto [best, names] = expected(results);
      QVERIFY(!w.summary_best()->isHidden());
      const QString text = w.summary_best()->text();
      for (const QString& name : names) QVERIFY2(text.contains(name.toHtmlEscaped()), qPrintable(text));
      QVERIFY2(text.contains(dollars(best)), qPrintable(text));
      QVERIFY2(text.contains(units), qPrintable(text));
      QVERIFY2(text.contains(QStringLiteral("after-tax ending value")), qPrintable(text));
      if (names.size() == 1) {
        QVERIFY2(text.contains(QStringLiteral("Best:")), qPrintable(text));
      } else {
        QVERIFY2(text.contains(QStringLiteral("Tie for best:")), qPrintable(text));
      }
      // The badge on the title follows the plan on show.
      for (int i = 0; i < w.plan_picker()->count(); ++i) {
        w.plan_picker()->setCurrentIndex(i);
        const QString name = QString::fromStdString(w.result()->plans[static_cast<std::size_t>(i)].name);
        const bool wins = ending_value(results[static_cast<std::size_t>(i)]) == best;
        const QString title = w.findChild<QLabel*>(QStringLiteral("summary_title"))->text();
        QVERIFY2(title.contains(name), qPrintable(title));
        QCOMPARE(title.startsWith(QStringLiteral("Best · ")), wins);
        QCOMPARE(w.summary_best()->text().contains(QStringLiteral("This plan")), wins);
      }
      w.plan_picker()->setCurrentIndex(0);
    };

    w.units_picker()->setCurrentIndex(0);
    QVERIFY(!w.showing_real());
    check_units(w.result()->nominal, QStringLiteral("in nominal dollars"));
    const QString nominal_text = w.summary_best()->text();

    w.units_picker()->setCurrentIndex(1);
    QVERIFY(w.showing_real());
    check_units(w.result()->real,
                QStringLiteral("in %1 dollars").arg(w.result()->plans.front().plan.start_year));
    QVERIFY(w.summary_best()->text() != nominal_text);

    w.units_picker()->setCurrentIndex(0);
    QCOMPARE(w.summary_best()->text(), nominal_text);

    // Switching to a single-plan file hides it again.
    const QString single = dir.filePath(QStringLiteral("single.json"));
    write(single, read(kSource + QStringLiteral("/docs/example-claiming.json")));
    w.open(single);
    QVERIFY(done.wait(20000));
    QCOMPARE(w.result()->plans.size(), std::size_t{1});
    QVERIFY(w.summary_best()->isHidden());
  }

  void summary_best_indicator_reports_ties() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    auto doc = read(kSource + QStringLiteral("/docs/example-aca.json"));
    // A variant identical to the third variant ties with it for the best value.
    auto copy = doc["variants"][1];
    copy["name"] = "same as the third variant";
    doc["variants"].push_back(copy);
    write(path, doc);
    MainWindow w(kRules);
    w.show();
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    QVERIFY(w.result());
    QCOMPARE(w.result()->plans.size(), std::size_t{5});
    const auto& res = w.result()->nominal;
    QCOMPARE(ending_value(res[2]), ending_value(res[4]));
    Money best = ending_value(res[0]);
    for (const auto& r : res) best = std::max(best, ending_value(r));
    QCOMPARE(ending_value(res[2]), best);
    const QString text = w.summary_best()->text();
    QVERIFY2(text.contains(QStringLiteral("Tie for best:")), qPrintable(text));
    QVERIFY2(text.contains(QString::fromStdString(w.result()->plans[2].name).toHtmlEscaped()), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("same as the third variant")), qPrintable(text));
    QVERIFY2(text.contains(dollars(best)), qPrintable(text));
    // Both tied plans get the title badge; the others do not.
    auto* title = w.findChild<QLabel*>(QStringLiteral("summary_title"));
    w.plan_picker()->setCurrentIndex(4);
    QVERIFY(title->text().startsWith(QStringLiteral("Best · ")));
    QVERIFY(w.summary_best()->text().contains(QStringLiteral("This plan ties for best.")));
    w.plan_picker()->setCurrentIndex(0);
    QVERIFY(!title->text().startsWith(QStringLiteral("Best")));
  }

  void main_window_minimum_width_stays_compact() {
    MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    w.set_rules_reference_year_for_test(2026, QStringLiteral("2026-12-20"));
    w.show();

    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(QStringLiteral(RETIRETIER_SOURCE_DIR "/docs/example-compare.json"));
    QVERIFY(done.wait(20000));
    QVERIFY(w.result() != nullptr);
    QVERIFY(w.result()->plans.size() > 1);
    for (int i = 0; i < 20 && !w.tabs()->isVisible(); ++i) QTest::qWait(50);
    QVERIFY(w.tabs()->isVisible());

    // Stale rules: the warning banner and the stale rules badge are showing.
    w.set_rules_reference_year_for_test(2029, QStringLiteral("2029-06-30"));
    QVERIFY(w.rule_freshness().has_warnings());
    QVERIFY(w.stale_rules_banner()->isVisible());
    for (int i = 0; i < 5; ++i) QApplication::processEvents();

    const auto check = [&](const QString& where) {
      const QSize m = w.minimumSizeHint();
      QVERIFY2(m.width() <= 1000,
               qPrintable(QStringLiteral("%1: minimum width %2").arg(where).arg(m.width())));
      QVERIFY2(m.height() <= 700,
               qPrintable(QStringLiteral("%1: minimum height %2").arg(where).arg(m.height())));
      // The status bar must not be what widens the window.
      QVERIFY2(w.statusBar()->minimumSizeHint().width() <= 600,
               qPrintable(QStringLiteral("%1: status bar minimum width %2")
                              .arg(where)
                              .arg(w.statusBar()->minimumSizeHint().width())));
    };
    check(QStringLiteral("loaded"));

    auto* tabs = w.tabs();
    for (int t = 0; t < tabs->count(); ++t) {
      tabs->setCurrentIndex(t);
      for (int i = 0; i < 5; ++i) QApplication::processEvents();
      check(QStringLiteral("tab ") + tabs->tabText(t));
      if (tabs->widget(t) == w.charts_page()) {
        auto* sub = w.charts_tabs();
        for (int c = 0; c < sub->count(); ++c) {
          sub->setCurrentIndex(c);
          for (int i = 0; i < 5; ++i) QApplication::processEvents();
          check(QStringLiteral("chart ") + sub->tabText(c));
        }
      }
    }

    // With strategy search and the stress test on, still compact.
    w.search_toggle()->setChecked(true);
    w.stress_toggle()->setChecked(true);
    QVERIFY(done.wait(60000) || (w.search_toggle()->isChecked() && w.stress_toggle()->isChecked()));
    for (int t = 0; t < tabs->count(); ++t) {
      tabs->setCurrentIndex(t);
      for (int i = 0; i < 5; ++i) QApplication::processEvents();
      check(QStringLiteral("search+stress, tab ") + tabs->tabText(t));
    }

    // The window can be made narrow: resizing below the old minimum works.
    w.resize(1000, 700);
    for (int i = 0; i < 5; ++i) QApplication::processEvents();
    QVERIFY2(w.width() <= 1000, qPrintable(QStringLiteral("width after resize %1").arg(w.width())));
  }

  // Regression: the eliding status bar labels used to swap in their elided text
  // with setText() while painting, which scheduled another repaint, so once a
  // label's text was elided the GUI thread repainted forever at 100% CPU.
  void event_loop_goes_idle_after_show_and_resize() {
    MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    w.set_rules_reference_year_for_test(2029, QStringLiteral("2029-06-30"));
    w.show();
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(QStringLiteral(RETIRETIER_SOURCE_DIR "/docs/example-compare.json"));
    QVERIFY(done.wait(20000));
    for (int i = 0; i < 20 && !w.tabs()->isVisible(); ++i) QTest::qWait(50);
    QVERIFY(w.tabs()->isVisible());
    QVERIFY(!w.statusBar()->findChildren<QLabel*>().isEmpty());

    EventCounter counter;
    qApp->installEventFilter(&counter);
    const auto settle = [&](const QString& where) {
      for (int i = 0; i < 10; ++i) QApplication::processEvents();
      counter.paints = counter.layouts = counter.resizes = 0;
      QElapsedTimer t;
      t.start();
      while (t.elapsed() < 700) QApplication::processEvents(QEventLoop::AllEvents, 50);
      qApp->removeEventFilter(&counter);
      qApp->installEventFilter(&counter);
      const QString msg = QStringLiteral("%1: %2 paints, %3 layout requests, %4 resizes in 700 ms")
                              .arg(where)
                              .arg(counter.paints)
                              .arg(counter.layouts)
                              .arg(counter.resizes);
      qInfo("%s", qPrintable(msg));
      QVERIFY2(counter.paints < 50 && counter.layouts < 50 && counter.resizes < 50, qPrintable(msg));
    };
    settle(QStringLiteral("after show"));

    // Narrow window: the status text and the stale-rules banner are elided.
    w.resize(700, 600);
    settle(QStringLiteral("after resize to 700"));
    w.resize(1100, 720);
    settle(QStringLiteral("after resize to 1100"));
    w.resize(480, 500);
    settle(QStringLiteral("after resize to 480"));
    qApp->removeEventFilter(&counter);

    // The labels still hold their full text (eliding only affects drawing).
    QVERIFY(w.rules_badge()->text().contains(QStringLiteral("US")));
    QVERIFY(w.minimumSizeHint().width() <= 1000);
  }

  void macos_bundle_resources_discovery() {
    QTemporaryDir bundle;
    QVERIFY(bundle.isValid());
    QVERIFY(QDir(bundle.path()).mkpath(QStringLiteral("RetireTier.app/Contents/MacOS")));
    QVERIFY(QDir(bundle.path()).mkpath(QStringLiteral("RetireTier.app/Contents/Resources/rules/us-federal")));
    QVERIFY(QDir(bundle.path()).mkpath(QStringLiteral("RetireTier.app/Contents/Resources/data/returns")));
    QFile ret(bundle.filePath(QStringLiteral("RetireTier.app/Contents/Resources/data/returns/us-annual.json")));
    QVERIFY(ret.open(QIODevice::WriteOnly));
    ret.write("{}");
    ret.close();

    const QString macos_dir = bundle.filePath(QStringLiteral("RetireTier.app/Contents/MacOS"));
    QCOMPARE(default_rules_dir(macos_dir),
             QDir(bundle.filePath(QStringLiteral("RetireTier.app/Contents/Resources/rules"))).absolutePath());
    QCOMPARE(default_returns_file(macos_dir),
             QFileInfo(bundle.filePath(QStringLiteral("RetireTier.app/Contents/Resources/data/returns/us-annual.json")))
                 .absoluteFilePath());
  }

  void updater_offline_by_default_blocks_network() {
    struct CountingTransport final : UpdateTransport {
      int calls = 0;
      void get(const QUrl&, int, std::function<void(UpdateFetchResult)> done) override {
        ++calls;
        done({false, {}, QStringLiteral("unexpected network call")});
      }
      void cancel() override {}
    };

    MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    QVERIFY(w.check_for_updates_action() != nullptr);
    auto transport = std::make_shared<CountingTransport>();
    w.set_update_transport_for_test(transport);

    auto dlg = w.create_update_dialog();
    PrivacyPolicy off;
    off.network.allow_update_checks = false;
    w.set_privacy_policy(off);
    dlg = w.create_update_dialog();
    dlg->start_check();
    QCOMPARE(transport->calls, 0);
    QVERIFY(dlg->status_text().contains(QStringLiteral("turned off"), Qt::CaseInsensitive));
    auto* priv_btn = dlg->findChild<QPushButton*>(QStringLiteral("update_privacy_button"));
    QVERIFY(priv_btn != nullptr);
    QVERIFY(!priv_btn->isHidden());
  }

  void updater_signed_download_and_tamper_rejection() {
    struct MapTransport final : UpdateTransport {
      QMap<QString, UpdateFetchResult> responses;
      QStringList requested_urls;
      void get(const QUrl& url, int, std::function<void(UpdateFetchResult)> done) override {
        requested_urls.append(url.toString());
        const auto it = responses.find(url.toString());
        if (it == responses.end()) {
          done({false, {}, QStringLiteral("not found")});
          return;
        }
        done(it.value());
      }
      void cancel() override {}
    };

    const auto kp = retiretier::test::make_minisign_test_keypair(0x0123456789ABCDEFULL);
    const QByteArray pkg_bytes("synthetic-deb-payload-for-offline-test");
    const std::string pkg_sha = retiretier::sha256_hex(
        std::string_view(pkg_bytes.constData(), static_cast<std::size_t>(pkg_bytes.size())));
    const std::string sums = pkg_sha + "  retiretier-9.9.9-Linux-amd64.deb\n" +
                             pkg_sha + "  retiretier-9.9.9-Darwin-arm64.dmg\n";
    const std::string sig = retiretier::test::sign_minisign_test(kp, sums, "RetireTier v9.9.9 SHA256SUMS", true);

    const QString release_json = QStringLiteral(
        "{"
        "\"tag_name\": \"v9.9.9\","
        "\"name\": \"RetireTier 9.9.9\","
        "\"body\": \"Synthetic test release notes.\","
        "\"html_url\": \"https://github.com/sbj-ee/RetireTier/releases/tag/v9.9.9\","
        "\"draft\": false,"
        "\"prerelease\": false,"
        "\"assets\": ["
        "  {\"name\": \"retiretier-9.9.9-Linux-amd64.deb\", \"browser_download_url\": \"https://github.com/sbj-ee/RetireTier/releases/download/v9.9.9/retiretier-9.9.9-Linux-amd64.deb\", \"size\": 38},"
        "  {\"name\": \"retiretier-9.9.9-Darwin-arm64.dmg\", \"browser_download_url\": \"https://github.com/sbj-ee/RetireTier/releases/download/v9.9.9/retiretier-9.9.9-Darwin-arm64.dmg\", \"size\": 38},"
        "  {\"name\": \"SHA256SUMS\", \"browser_download_url\": \"https://github.com/sbj-ee/RetireTier/releases/download/v9.9.9/SHA256SUMS\", \"size\": 128},"
        "  {\"name\": \"SHA256SUMS.minisig\", \"browser_download_url\": \"https://github.com/sbj-ee/RetireTier/releases/download/v9.9.9/SHA256SUMS.minisig\", \"size\": 256}"
        "]"
        "}");

    const QString api_url = QString::fromLatin1(retiretier::kDefaultReleaseApiUrl);
    const QString deb_url = QStringLiteral("https://github.com/sbj-ee/RetireTier/releases/download/v9.9.9/retiretier-9.9.9-Linux-amd64.deb");
    const QString dmg_url = QStringLiteral("https://github.com/sbj-ee/RetireTier/releases/download/v9.9.9/retiretier-9.9.9-Darwin-arm64.dmg");
    const QString sums_url = QStringLiteral("https://github.com/sbj-ee/RetireTier/releases/download/v9.9.9/SHA256SUMS");
    const QString sig_url = QStringLiteral("https://github.com/sbj-ee/RetireTier/releases/download/v9.9.9/SHA256SUMS.minisig");

    MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    retiretier::PrivacyPolicy policy = w.privacy_policy();
    policy.network.allow_update_checks = true;
    w.set_privacy_policy(policy);

    QTemporaryDir dl_dir;
    QVERIFY(dl_dir.isValid());
    w.set_update_download_dir_for_test(dl_dir.path());

    // 1. Unconfigured public key fails closed before downloading.
    retiretier::set_update_signing_public_key_unconfigured_for_tests();
    {
      auto transport = std::make_shared<MapTransport>();
      transport->responses[api_url] = {true, release_json.toUtf8(), {}};
      w.set_update_transport_for_test(transport);
      auto dlg = w.create_update_dialog();
      dlg->start_check();
      QVERIFY(dlg->status_text().contains(QStringLiteral("9.9.9")));
      dlg->start_download_and_verify();
      QVERIFY(dlg->status_text().contains(QStringLiteral("not configured"), Qt::CaseInsensitive));
      QCOMPARE(transport->requested_urls.size(), 1);
    }

    // Configure synthetic minisign key for remaining cases.
    retiretier::set_update_signing_public_key_for_tests(kp.pubkey_b64);

    // 2. Valid signed download succeeds and keeps verified file.
    {
      auto transport = std::make_shared<MapTransport>();
      transport->responses[api_url] = {true, release_json.toUtf8(), {}};
      transport->responses[sums_url] = {true, QByteArray::fromStdString(sums), {}};
      transport->responses[sig_url] = {true, QByteArray::fromStdString(sig), {}};
      transport->responses[deb_url] = {true, pkg_bytes, {}};
      transport->responses[dmg_url] = {true, pkg_bytes, {}};
      w.set_update_transport_for_test(transport);

      auto dlg = w.create_update_dialog();
      dlg->set_auto_install_for_test(false);
      dlg->start_check();
      dlg->start_download_and_verify();
      QVERIFY(!dlg->verified_file_path().isEmpty());
      QVERIFY(QFile::exists(dlg->verified_file_path()));
      QVERIFY(dlg->status_text().contains(QStringLiteral("Verified download ready")));
      QFile::remove(dlg->verified_file_path());
    }

    // 3. Tampered minisign signature aborts before downloading package.
    {
      auto transport = std::make_shared<MapTransport>();
      transport->responses[api_url] = {true, release_json.toUtf8(), {}};
      transport->responses[sums_url] = {true, QByteArray::fromStdString(sums + "#tampered\n"), {}};
      transport->responses[sig_url] = {true, QByteArray::fromStdString(sig), {}};
      transport->responses[deb_url] = {true, pkg_bytes, {}};
      transport->responses[dmg_url] = {true, pkg_bytes, {}};
      w.set_update_transport_for_test(transport);

      auto dlg = w.create_update_dialog();
      dlg->start_check();
      dlg->start_download_and_verify();
      QVERIFY(dlg->verified_file_path().isEmpty());
      QVERIFY(dlg->status_text().contains(QStringLiteral("Signature verification failed")));
      QVERIFY(!transport->requested_urls.contains(deb_url));
      QVERIFY(!transport->requested_urls.contains(dmg_url));
    }

    // 4. Tampered package payload fails SHA-256 and deletes unverified file.
    {
      auto transport = std::make_shared<MapTransport>();
      transport->responses[api_url] = {true, release_json.toUtf8(), {}};
      transport->responses[sums_url] = {true, QByteArray::fromStdString(sums), {}};
      transport->responses[sig_url] = {true, QByteArray::fromStdString(sig), {}};
      transport->responses[deb_url] = {true, QByteArray("corrupted-bytes"), {}};
      transport->responses[dmg_url] = {true, QByteArray("corrupted-bytes"), {}};
      w.set_update_transport_for_test(transport);

      auto dlg = w.create_update_dialog();
      dlg->start_check();
      dlg->start_download_and_verify();
      QVERIFY(dlg->verified_file_path().isEmpty());
      QVERIFY(dlg->status_text().contains(QStringLiteral("Checksum verification failed")));
      QVERIFY(!QFile::exists(dl_dir.filePath(QStringLiteral("retiretier-9.9.9-Linux-amd64.deb"))));
      QVERIFY(!QFile::exists(dl_dir.filePath(QStringLiteral("retiretier-9.9.9-Darwin-arm64.dmg"))));
    }

    // 4b. Downgrade: the release page offers v9.9.9, but serves an authentic
    // older signed SHA256SUMS (v9.9.8) and older signed packages.
    {
      const std::string old_sums = pkg_sha + "  retiretier-9.9.8-Linux-amd64.deb\n" +
                                   pkg_sha + "  retiretier-9.9.8-Darwin-arm64.dmg\n";
      const std::string old_sig =
          retiretier::test::sign_minisign_test(kp, old_sums, "RetireTier v9.9.8 SHA256SUMS", true);
      auto transport = std::make_shared<MapTransport>();
      transport->responses[api_url] = {true, release_json.toUtf8(), {}};
      transport->responses[sums_url] = {true, QByteArray::fromStdString(old_sums), {}};
      transport->responses[sig_url] = {true, QByteArray::fromStdString(old_sig), {}};
      transport->responses[deb_url] = {true, pkg_bytes, {}};
      transport->responses[dmg_url] = {true, pkg_bytes, {}};
      w.set_update_transport_for_test(transport);

      auto dlg = w.create_update_dialog();
      dlg->start_check();
      dlg->start_download_and_verify();
      QVERIFY(dlg->verified_file_path().isEmpty());
      QVERIFY2(dlg->status_text().contains(QStringLiteral("Update refused")), qPrintable(dlg->status_text()));
      QVERIFY(!transport->requested_urls.contains(deb_url));
      QVERIFY(!transport->requested_urls.contains(dmg_url));
    }

    // 4c. Mix-and-match: trusted comment names v9.9.9, but the offered package
    // asset is an older file name.
    {
      QString old_pkg_json = release_json;
      old_pkg_json.replace(QStringLiteral("download/v9.9.9/retiretier-9.9.9-"),
                           QStringLiteral("download/v9.9.9/retiretier-9.9.8-"));
      old_pkg_json.replace(QStringLiteral("\"name\": \"retiretier-9.9.9-"), QStringLiteral("\"name\": \"retiretier-9.9.8-"));
      const std::string mixed_sums = pkg_sha + "  retiretier-9.9.8-Linux-amd64.deb\n" +
                                     pkg_sha + "  retiretier-9.9.8-Darwin-arm64.dmg\n";
      const std::string mixed_sig =
          retiretier::test::sign_minisign_test(kp, mixed_sums, "RetireTier v9.9.9 SHA256SUMS", true);
      auto transport = std::make_shared<MapTransport>();
      transport->responses[api_url] = {true, old_pkg_json.toUtf8(), {}};
      transport->responses[sums_url] = {true, QByteArray::fromStdString(mixed_sums), {}};
      transport->responses[sig_url] = {true, QByteArray::fromStdString(mixed_sig), {}};
      w.set_update_transport_for_test(transport);

      auto dlg = w.create_update_dialog();
      dlg->start_check();
      dlg->start_download_and_verify();
      QVERIFY(dlg->verified_file_path().isEmpty());
      QVERIFY2(dlg->status_text().contains(QStringLiteral("Update refused")), qPrintable(dlg->status_text()));
    }

    // 5. Up-to-date release reports up to date.
    {
      auto transport = std::make_shared<MapTransport>();
      QString same_json = release_json;
      same_json.replace(QStringLiteral("v9.9.9"), QStringLiteral("v0.1.0"));
      transport->responses[api_url] = {true, same_json.toUtf8(), {}};
      w.set_update_transport_for_test(transport);

      auto dlg = w.create_update_dialog();
      dlg->start_check();
      QVERIFY(dlg->status_text().contains(QStringLiteral("up to date")));
    }

    retiretier::set_update_signing_public_key_for_tests({});
  }


  void updater_ux_progress_cancel_skip_and_linux_install_relaunch() {
    using namespace retiretier;
    using namespace retiretier::app;

    const auto kp = retiretier::test::make_minisign_test_keypair(0xFEDCBA9876543210ULL);
    retiretier::set_update_signing_public_key_for_tests(kp.pubkey_b64);

    // 1. Verify Linux install command uses absolute paths only (never a shell).
    {
      const QString sha = QStringLiteral("ABCDEF0123456789abcdef0123456789ABCDEF0123456789abcdef0123456789");
      const QStringList cmd = UpdateDialog::linux_install_command(
          QStringLiteral("/tmp/retiretier-9.9.9-Linux-amd64.deb"), sha);
      QCOMPARE(cmd.size(), 4);
      QCOMPARE(cmd.at(0), QStringLiteral("/usr/bin/pkexec"));
      QCOMPARE(cmd.at(1), QStringLiteral("/usr/lib/retiretier/install-update"));
      QVERIFY(QFileInfo(cmd.at(2)).isAbsolute());
      QVERIFY(cmd.at(2).endsWith(QStringLiteral("retiretier-9.9.9-Linux-amd64.deb")));
      QCOMPARE(cmd.at(3), sha.toLower());
    }

    // 2. Verify format_download_progress formatting.
    QCOMPARE(UpdateDialog::format_download_progress(512, 1024), QStringLiteral("512 B / 1.0 KB (50%)"));
    QCOMPARE(UpdateDialog::format_download_progress(2048, -1), QStringLiteral("2.0 KB downloaded"));
    QCOMPARE(UpdateDialog::format_download_progress(0, 0), QStringLiteral("Connecting\u2026"));

    // 3. Verify stage_verified_package rejects tampered SHA-256 (TOCTOU protection).
    {
      QTemporaryDir src_dir;
      QVERIFY(src_dir.isValid());
      const QString src_file = src_dir.filePath(QStringLiteral("pkg.deb"));
      {
        QFile f(src_file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("authentic-deb-bytes");
      }
      const QString good_sha = QString::fromStdString(sha256_hex("authentic-deb-bytes"));

      QTemporaryDir good_stage;
      QString err;
      const QString staged = UpdateDialog::stage_verified_package(src_file, good_sha, good_stage, &err);
      QVERIFY2(!staged.isEmpty(), qPrintable(err));
      QVERIFY(QFile::exists(staged));

      QTemporaryDir bad_stage;
      QString bad_err;
      const QString bad_staged = UpdateDialog::stage_verified_package(
          src_file, QStringLiteral("0000000000000000000000000000000000000000000000000000000000000000"),
          bad_stage, &bad_err);
      QVERIFY(bad_staged.isEmpty());
      QVERIFY(bad_err.contains(QStringLiteral("changed after it was verified")));
    }

    // Synthetic release fixture with Markdown notes and signed SHA256SUMS.
    const QByteArray pkg_bytes("synthetic-signed-deb-payload-v9.9.9");
    const std::string pkg_sha = sha256_hex(
        std::string_view(pkg_bytes.constData(), static_cast<std::size_t>(pkg_bytes.size())));
    const std::string sums_text =
        pkg_sha + "  retiretier-9.9.9-Linux-amd64.deb\n" +
        pkg_sha + "  retiretier-9.9.9-Linux-arm64.deb\n" +
        pkg_sha + "  retiretier-9.9.9-Darwin-arm64.dmg\n";
    const std::string sig_text =
        retiretier::test::sign_minisign_test(kp, sums_text, "RetireTier v9.9.9 SHA256SUMS", true);

    const QString api_url = QString::fromLatin1(kDefaultReleaseApiUrl);
    const QString sums_url = QStringLiteral("https://github.com/sbj-ee/RetireTier/releases/download/v9.9.9/SHA256SUMS");
    const QString sig_url = QStringLiteral("https://github.com/sbj-ee/RetireTier/releases/download/v9.9.9/SHA256SUMS.minisig");
    const QString deb_url = QStringLiteral("https://github.com/sbj-ee/RetireTier/releases/download/v9.9.9/retiretier-9.9.9-Linux-amd64.deb");
    const QString deb_arm_url = QStringLiteral("https://github.com/sbj-ee/RetireTier/releases/download/v9.9.9/retiretier-9.9.9-Linux-arm64.deb");
    const QString dmg_url = QStringLiteral("https://github.com/sbj-ee/RetireTier/releases/download/v9.9.9/retiretier-9.9.9-Darwin-arm64.dmg");

    const QString release_json = QStringLiteral(
        "{"
        "\"tag_name\": \"v9.9.9\","
        "\"name\": \"RetireTier v9.9.9\","
        "\"body\": \"## Highlights\\n\\n- **Faster** updater UX\\n- Clean relaunch\","
        "\"html_url\": \"https://github.com/sbj-ee/RetireTier/releases/tag/v9.9.9\","
        "\"published_at\": \"2026-12-20T18:00:00Z\","
        "\"draft\": false,"
        "\"prerelease\": false,"
        "\"assets\": ["
        "{\"name\": \"retiretier-9.9.9-Linux-amd64.deb\", \"browser_download_url\": \"%1\", \"size\": %6},"
        "{\"name\": \"retiretier-9.9.9-Linux-arm64.deb\", \"browser_download_url\": \"%2\", \"size\": %6},"
        "{\"name\": \"retiretier-9.9.9-Darwin-arm64.dmg\", \"browser_download_url\": \"%3\", \"size\": %6},"
        "{\"name\": \"SHA256SUMS\", \"browser_download_url\": \"%4\", \"size\": 120},"
        "{\"name\": \"SHA256SUMS.minisig\", \"browser_download_url\": \"%5\", \"size\": 250}"
        "]}")
        .arg(deb_url, deb_arm_url, dmg_url, sums_url, sig_url)
        .arg(pkg_bytes.size());

    struct ProgressTransport final : UpdateTransport {
      QMap<QString, UpdateFetchResult> responses;
      bool emit_progress = true;
      bool hold_package_for_cancel = false;
      bool canceled = false;
      std::function<void(UpdateFetchResult)> held_done;

      void get(const QUrl& url, int, std::function<void(UpdateFetchResult)> done) override {
        done(responses.value(url.toString(), {false, {}, QStringLiteral("404")}));
      }
      void get_with_progress(const QUrl& url, int, UpdateProgressCallback progress,
                             std::function<void(UpdateFetchResult)> done) override {
        const auto res = responses.value(url.toString(), {false, {}, QStringLiteral("404")});
        if (emit_progress && progress && res.ok) {
          progress(res.body.size() / 2, res.body.size());
          if (hold_package_for_cancel) {
            held_done = std::move(done);
            return;
          }
          progress(res.body.size(), res.body.size());
        }
        done(res);
      }
      void cancel() override {
        canceled = true;
        held_done = nullptr;
      }
    };

    auto make_transport = [&]() {
      auto t = std::make_shared<ProgressTransport>();
      t->responses[api_url] = {true, release_json.toUtf8(), {}};
      t->responses[sums_url] = {true, QByteArray::fromStdString(sums_text), {}};
      t->responses[sig_url] = {true, QByteArray::fromStdString(sig_text), {}};
      t->responses[deb_url] = {true, pkg_bytes, {}};
      t->responses[deb_arm_url] = {true, pkg_bytes, {}};
      t->responses[dmg_url] = {true, pkg_bytes, {}};
      return t;
    };

    MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
    PrivacyPolicy policy = w.privacy_policy();
    policy.network.allow_update_checks = true;
    w.set_privacy_policy(policy);
    QTemporaryDir dl_dir;
    QVERIFY(dl_dir.isValid());
    w.set_update_download_dir_for_test(dl_dir.path());

    // 4. Offering state: Markdown notes rendered, Install enabled, Skip persists to QSettings.
    {
      UpdateDialog::set_skipped_version({});
      auto t = make_transport();
      w.set_update_transport_for_test(t);
      auto dlg = w.create_update_dialog();
      dlg->start_check();
      QCOMPARE(dlg->stage(), UpdateStage::Offering);
      QVERIFY(dlg->install_button()->isEnabled());
      QVERIFY(dlg->notes_browser()->toPlainText().contains(QStringLiteral("Highlights")));
      QVERIFY(dlg->notes_browser()->toPlainText().contains(QStringLiteral("Faster")));

      dlg->skip_button()->click();
      QCOMPARE(UpdateDialog::skipped_version(), QStringLiteral("v9.9.9"));
      UpdateDialog::set_skipped_version({});
    }

    // 5. Download progress bar updates and Cancel returns cleanly to Offering.
    {
      auto t = make_transport();
      t->hold_package_for_cancel = true;
      w.set_update_transport_for_test(t);
      auto dlg = w.create_update_dialog();
      dlg->start_check();
      dlg->start_download_and_verify();
      QCOMPARE(dlg->stage(), UpdateStage::Downloading);
      QCOMPARE(dlg->progress_bar()->maximum(), 1000);
      QVERIFY(dlg->progress_bar()->value() > 0);
      QVERIFY(dlg->status_text().contains(QStringLiteral("%")));

      dlg->cancel_active();
      QVERIFY(t->canceled);
      QCOMPARE(dlg->stage(), UpdateStage::Offering);
      QVERIFY(dlg->status_text().contains(QStringLiteral("cancelled")));
    }

    // 6. Mocked Linux installer success (exit 0) -> RestartReady -> Restart handler invoked.
    {
      auto t = make_transport();
      w.set_update_transport_for_test(t);
      auto dlg = w.create_update_dialog();
      dlg->set_installer_for_test(QStringLiteral("/bin/sh"),
                                  {QStringLiteral("-c"), QStringLiteral("test -f \"$1\" && exit 0"),
                                   QStringLiteral("sh")});
      bool restarted = false;
      dlg->set_restart_callbacks([]() { return false; }, []() { return true; },
                                 []() { return QStringList(); });
      dlg->set_restart_handler_for_test([&restarted]() { restarted = true; });

      dlg->start_check();
      dlg->start_download_and_verify();
      QTRY_COMPARE(dlg->stage(), UpdateStage::RestartReady);
      QVERIFY(dlg->status_text().contains(QStringLiteral("Restart RetireTier now")));
      QVERIFY(dlg->restart_button()->isVisibleTo(dlg.get()));

      dlg->restart_now();
      QVERIFY(restarted);
    }

    // 7. Mocked Linux installer exit 126 (password prompt dismissed) -> fallback keeps verified .deb.
    {
      auto t = make_transport();
      w.set_update_transport_for_test(t);
      auto dlg = w.create_update_dialog();
      dlg->set_installer_for_test(QStringLiteral("/bin/sh"),
                                  {QStringLiteral("-c"), QStringLiteral("exit 126"), QStringLiteral("sh")});
      dlg->start_check();
      dlg->start_download_and_verify();
      QTRY_COMPARE(dlg->stage(), UpdateStage::Error);
      QVERIFY(dlg->status_text().contains(QStringLiteral("password prompt was dismissed")));
      QVERIFY(QFile::exists(dlg->verified_file_path()));
      QVERIFY(dlg->open_folder_button()->isVisibleTo(dlg.get()));
      QVERIFY(dlg->retry_button()->isVisibleTo(dlg.get()));
    }

    // 8. Mocked Linux installer exit 1 (apt failure) -> includes output and keeps verified .deb.
    {
      auto t = make_transport();
      w.set_update_transport_for_test(t);
      auto dlg = w.create_update_dialog();
      dlg->set_installer_for_test(QStringLiteral("/bin/sh"),
                                  {QStringLiteral("-c"),
                                   QStringLiteral("echo 'dpkg: dependency error'; exit 1"),
                                   QStringLiteral("sh")});
      dlg->start_check();
      dlg->start_download_and_verify();
      QTRY_COMPARE(dlg->stage(), UpdateStage::Error);
      QVERIFY(dlg->status_text().contains(QStringLiteral("apt couldn't install")));
      QVERIFY(dlg->status_text().contains(QStringLiteral("dependency error")));
      QVERIFY(QFile::exists(dlg->verified_file_path()));
    }

    // 9. macOS .dmg mode: verifies SHA-256 and opens the .dmg cleanly.
    {
      auto t = make_transport();
      w.set_update_transport_for_test(t);
      auto dlg = w.create_update_dialog();
      dlg->set_macos_mode_for_test(true);
      QString opened_path;
      dlg->set_open_file_handler_for_test([&opened_path](const QString& path) {
        opened_path = path;
        return true;
      });
      dlg->start_check();
      dlg->start_download_and_verify();
      QCOMPARE(dlg->stage(), UpdateStage::Done);
      QVERIFY(opened_path.endsWith(QStringLiteral("retiretier-9.9.9-Darwin-arm64.dmg")));
      QVERIFY(QFile::exists(opened_path));
      QVERIFY(dlg->status_text().contains(QStringLiteral("disk image is open")));
    }

    // 10. Release missing platform package disables Install and explains why.
    {
      auto t = std::make_shared<ProgressTransport>();
      const QString no_pkg_json = QStringLiteral(
          "{"
          "\"tag_name\": \"v9.9.9\","
          "\"name\": \"RetireTier v9.9.9\","
          "\"body\": \"Notes\","
          "\"html_url\": \"https://github.com/sbj-ee/RetireTier/releases/tag/v9.9.9\","
          "\"draft\": false,"
          "\"prerelease\": false,"
          "\"assets\": []}");
      t->responses[api_url] = {true, no_pkg_json.toUtf8(), {}};
      w.set_update_transport_for_test(t);
      auto dlg = w.create_update_dialog();
      dlg->start_check();
      QCOMPARE(dlg->stage(), UpdateStage::Offering);
      QVERIFY(!dlg->install_button()->isEnabled());
    }

    retiretier::set_update_signing_public_key_for_tests({});
  }


  void theme_toggle_persists_and_stays_idle() {
    QSettings().remove(QStringLiteral("appearance/theme"));
    MainWindow w(kRules);
    w.set_rules_reference_year_for_test(2026, QStringLiteral("2026-12-20"));
    w.show();
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(kSource + QStringLiteral("/docs/example-compare.json"));
    QVERIFY(done.wait(20000));
    for (int i = 0; i < 20 && !w.tabs()->isVisible(); ++i) QTest::qWait(50);

    // Default is System.
    QCOMPARE(w.theme_mode(), ThemeMode::System);
    QVERIFY(w.theme_action(ThemeMode::System)->isChecked());

    // Switch to Dark via action: persists in QSettings and switches live.
    w.theme_action(ThemeMode::Dark)->trigger();
    QCOMPARE(w.theme_mode(), ThemeMode::Dark);
    QVERIFY(w.is_dark_theme());
    QCOMPARE(QSettings().value(QStringLiteral("appearance/theme")).toString(), QStringLiteral("dark"));
    QVERIFY(w.palette().color(QPalette::Window).lightness() < 128);

    // Switch to Light via set_theme_mode: persists and switches live.
    w.set_theme_mode(ThemeMode::Light);
    QCOMPARE(w.theme_mode(), ThemeMode::Light);
    QVERIFY(!w.is_dark_theme());
    QVERIFY(w.theme_action(ThemeMode::Light)->isChecked());
    QCOMPARE(QSettings().value(QStringLiteral("appearance/theme")).toString(), QStringLiteral("light"));
    QVERIFY(w.palette().color(QPalette::Window).lightness() >= 128);

    // Verify zero idle-paint regression after live theme switching.
    struct IdleCounter : QObject {
      int paints = 0;
      int layouts = 0;
      bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() == QEvent::Paint) ++paints;
        if (e->type() == QEvent::LayoutRequest) ++layouts;
        return false;
      }
    };
    IdleCounter counter;
    w.set_theme_mode(ThemeMode::Dark);
    for (int i = 0; i < 10; ++i) QApplication::processEvents();
    qApp->installEventFilter(&counter);
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 500) QApplication::processEvents(QEventLoop::AllEvents, 50);
    qApp->removeEventFilter(&counter);
    QVERIFY2(counter.paints < 20 && counter.layouts < 20,
             qPrintable(QStringLiteral("idle after dark switch: %1 paints, %2 layouts")
                            .arg(counter.paints)
                            .arg(counter.layouts)));

    // Restore System and confirm persistence on a fresh MainWindow.
    w.set_theme_mode(ThemeMode::Light);
    {
      MainWindow w2(kRules);
      QCOMPARE(w2.theme_mode(), ThemeMode::Light);
      QVERIFY(!w2.is_dark_theme());
      QVERIFY(w2.theme_action(ThemeMode::Light)->isChecked());
    }
    w.set_theme_mode(ThemeMode::System);
    QSettings().remove(QStringLiteral("appearance/theme"));
  }

  void balances_chart_includes_brokerage_buckets_without_double_counting_cash() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("buckets.json"));
    write(path, nlohmann::json::parse(R"({
      "start_year": 2027,
      "end_year": 2032,
      "filing_status": "mfj",
      "state": "us-wi",
      "investment_return": "0.06",
      "ss_cola": "0.02",
      "spending": "95000",
      "spending_growth": "0.02",
      "ending_traditional_tax_rate": "0.22",
      "ending_capital_gains_tax_rate": "0.15",
      "people": [
        {
          "name": "Alex",
          "birth_date": "1964-04-10",
          "traditional_balance": "600000",
          "roth_balance": "200000",
          "social_security_annual": "28000",
          "social_security_start_year": 2031
        },
        {
          "name": "Sam",
          "birth_date": "1966-08-15",
          "traditional_balance": "400000",
          "roth_balance": "150000",
          "social_security_annual": "22000",
          "social_security_start_year": 2032
        }
      ],
      "cash_buckets": [
        { "name": "Bank Cash", "balance": "120000", "interest_rate": "0.035", "tax_treatment": "ordinary" }
      ],
      "brokerage_buckets": [
        { "name": "Core Equity", "balance": "450000", "basis": "250000", "tax_treatment": "taxable_equity", "dividend_yield": "0.02", "qualified_share": "0.85", "price_return": "0.05" },
        { "name": "Muni Bonds", "balance": "250000", "interest_rate": "0.035", "tax_treatment": "municipal", "state_tax_exempt": false }
      ]
    })"));

    MainWindow w(kRules);
    w.set_rules_reference_year_for_test(2026, QStringLiteral("2026-12-20"));
    w.resize(1100, 720);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    QSignalSpy fail(&w.session(), &PlanSession::failed);
    w.open(path);
    QVERIFY2(done.count() > 0 || done.wait(5000),
             qPrintable(fail.isEmpty() ? QStringLiteral("timeout") : fail.front().front().toString()));
    QVERIFY(w.result() != nullptr);
    const Plan& p = w.result()->plans[0].plan;
    const PlanResult& r = w.result()->nominal[0];
    // Multi-bucket plan has no legacy plan.brokerage, only brokerage_buckets.
    QVERIFY(!p.brokerage.has_value());
    QVERIFY(p.has_brokerage());

    auto* bal = w.balances_chart();
    QCOMPARE(bal->series().size(), std::size_t{4});
    QCOMPARE(bal->series()[0].name, QStringLiteral("Traditional"));
    QCOMPARE(bal->series()[1].name, QStringLiteral("Roth"));
    QCOMPARE(bal->series()[2].name, QStringLiteral("Brokerage"));
    QCOMPARE(bal->series()[3].name, QStringLiteral("Cash"));

    for (int i = 0; i < bal->years(); ++i) {
      const auto& y = r.years[static_cast<std::size_t>(i)];
      QCOMPARE(bal->series()[2].cents[static_cast<std::size_t>(i)], y.brokerage_end.cents());
      QCOMPARE(bal->series()[3].cents[static_cast<std::size_t>(i)], y.cash_end.cents());
      // Total bar height matches the sum of the 4 disjoint account pools (no double-counting).
      Money trad_roth;
      for (const auto& person : y.people) trad_roth += person.traditional_end + person.roth_end;
      QCOMPARE(bal->total(i), trad_roth.cents() + y.brokerage_end.cents() + y.cash_end.cents());
    }
    QVERIFY(bal->hover_text(0).contains(QStringLiteral("Brokerage")));
    QVERIFY(bal->hover_text(0).contains(QStringLiteral("Cash")));
  }

  void labels_and_dismissible_stale_rules_banner() {
    MainWindow w(kRules);
    w.set_rules_reference_year_for_test(2029, QStringLiteral("2029-06-30"));
    w.show();
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(kSource + QStringLiteral("/docs/example-compare.json"));
    QVERIFY(done.wait(20000));
    for (int i = 0; i < 20 && !w.tabs()->isVisible(); ++i) QTest::qWait(50);

    // Tab labels escape '&' as '&&' so Qt renders literal '&' instead of '_' mnemonic.
    QCOMPARE(w.charts_tabs()->tabText(0), QStringLiteral("Balances && Tax"));
    QCOMPARE(w.charts_tabs()->tabText(1), QStringLiteral("MAGI && IRMAA"));
    QCOMPARE(w.charts_tabs()->tabText(2), QStringLiteral("Scenario Comparison"));

    // Edit Plan… is a prominent toolbar button opening the modal Edit Plan dialog.
    QVERIFY(w.edit_plan_button() != nullptr);
    QVERIFY(!w.edit_plan_button()->isCheckable());
    QCOMPARE(w.edit_plan_button()->text(), QStringLiteral("Edit Plan…"));
    QVERIFY(w.edit_plan_button()->toolTip().contains(QStringLiteral("Ctrl+E")));

    // Stale-rules banner lives in central layout (not crammed into statusBar).
    QVERIFY(w.stale_rules_banner()->isVisible());
    QVERIFY(!w.statusBar()->isAncestorOf(w.stale_rules_banner()));
    QVERIFY(w.centralWidget()->isAncestorOf(w.stale_rules_banner()));

    // Clicking View References link switches to the References tab.
    auto* link = w.stale_rules_banner()->findChild<QLabel*>(QStringLiteral("stale_rules_view_references"));
    QVERIFY(link != nullptr);
    Q_EMIT link->linkActivated(QStringLiteral("#refs"));
    QCOMPARE(w.tabs()->currentWidget(), static_cast<QWidget*>(w.references_view()));

    // Dismiss hides the banner; reloading or changing reference year brings it back.
    QVERIFY(w.stale_rules_dismiss_button() != nullptr);
    w.stale_rules_dismiss_button()->click();
    QVERIFY(!w.stale_rules_banner()->isVisible());
    w.set_rules_reference_year_for_test(2030, QStringLiteral("2030-01-15"));
    QVERIFY(w.stale_rules_banner()->isVisible());

    // Status bar does not dump raw rules path into the main status label; tooltip holds it.
    QVERIFY(w.rules_badge()->toolTip().contains(QDir::toNativeSeparators(kRules)));

    // CompareModel highlights the best scenario row.
    bool saw_best_bg = false;
    for (int row = 0; row < w.compare_model().rowCount(); ++row) {
      if (w.compare_model().data(w.compare_model().index(row, 0), Qt::BackgroundRole).isValid()) {
        saw_best_bg = true;
      }
    }
    QVERIFY(saw_best_bg);
  }

  void state_selector_supports_tn_fl_tx_az_and_round_trips() {
    QTemporaryDir dir;
    const QString path = dir.path() + QStringLiteral("/plan.json");
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-plan.json"), path));
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);

    PlanEditor ed;
    ed.load(path);

    QComboBox* state_combo = nullptr;
    for (QComboBox* cb : ed.findChildren<QComboBox*>()) {
      if (cb->findData(QStringLiteral("us-wi")) >= 0) {
        state_combo = cb;
        break;
      }
    }
    QVERIFY(state_combo != nullptr);

    QVERIFY(state_combo->findData(QString()) >= 0 || state_combo->count() >= 6);
    for (const QString& code : {QStringLiteral("us-wi"), QStringLiteral("us-az"), QStringLiteral("us-fl"),
                                QStringLiteral("us-tn"), QStringLiteral("us-tx")}) {
      QVERIFY2(state_combo->findData(code) >= 0, qPrintable(QStringLiteral("missing state: ") + code));
    }
    for (const QString& excluded : {QStringLiteral("us-ca"), QStringLiteral("us-il"), QStringLiteral("us-wa"),
                                    QStringLiteral("us-dc"), QStringLiteral("us-ma")}) {
      QCOMPARE(state_combo->findData(excluded), -1);
    }

    // Round-trip selecting us-az and us-tn through PlanEditor to disk and back.
    for (const QString& target : {QStringLiteral("us-az"), QStringLiteral("us-tn")}) {
      QVERIFY(ed.edit(QStringLiteral("state"), target));
      QCOMPARE(ed.field_text(QStringLiteral("state")), target);
      const auto parsed = read(path);
      QCOMPARE(QString::fromStdString(parsed.at("state").get<std::string>()), target);
    }
  }

  void editor_edits_real_estate_and_life_events() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString plan_path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-brokerage.json"), plan_path));

    PlanEditor editor;
    editor.load(plan_path);

    // Tab exists with escaped "&&" so Qt displays a literal "&" instead of a mnemonic.
    int events_tab_idx = -1;
    for (int i = 0; i < editor.tabs()->count(); ++i) {
      if (editor.tabs()->tabText(i) == QStringLiteral("Real Estate && Events")) {
        events_tab_idx = i;
        break;
      }
    }
    QVERIFY(events_tab_idx >= 0);

    // Add a pre-existing mortgage.
    QCOMPARE(editor.mortgage_count(), 0);
    QVERIFY(editor.add_or_update_mortgage(QStringLiteral("primary"), QStringLiteral("250000"), QStringLiteral("4.5"), 15));
    QCOMPARE(editor.mortgage_count(), 1);

    // Add a home sale + downsizing purchase + cash-to-brokerage deployment.
    QCOMPARE(editor.life_event_count(), 0);
    QVERIFY(editor.add_life_event({{"year", 2028},
                                   {"label", "Sell primary home"},
                                   {"kind", "home_sale"},
                                   {"sale_price", "800000"},
                                   {"adjusted_basis", "350000"},
                                   {"selling_costs", "40000"},
                                   {"primary_residence", true},
                                   {"section_121_eligible", true},
                                   {"mortgage_id", "primary"},
                                   {"destination", "cash"}}));
    QVERIFY(editor.add_life_event({{"year", 2028},
                                   {"label", "Deploy surplus"},
                                   {"kind", "cash_to_brokerage"},
                                   {"amount", "200000"}}));
    QCOMPARE(editor.life_event_count(), 2);

    // Saved plan parses and runs cleanly in the engine, and YearTableModel shows event/mortgage columns.
    const auto saved = plans_from_json(read(plan_path));
    QCOMPARE(saved[0].plan.mortgages.size(), static_cast<std::size_t>(1));
    QCOMPARE(saved[0].plan.life_events.size(), static_cast<std::size_t>(2));
    const auto res = run_plan(saved[0].plan, kRules.toStdString());

    YearTableModel model;
    model.set_plan(saved[0].plan, res);
    QStringList headers;
    for (int c = 0; c < model.columnCount(); ++c) {
      headers << model.headerData(c, Qt::Horizontal, Qt::DisplayRole).toString();
    }
    QVERIFY(headers.contains(QStringLiteral("Events net")));
    QVERIFY(headers.contains(QStringLiteral("Mortgage P&I")));
    QVERIFY(headers.contains(QStringLiteral("Mortgage end")));

    // Update and remove events and mortgages cleanly.
    QVERIFY(editor.update_life_event(1, {{"year", 2028},
                                         {"label", "Deploy surplus"},
                                         {"kind", "cash_to_brokerage"},
                                         {"amount", "250000"}}));
    QVERIFY(editor.remove_life_event(1));
    QCOMPARE(editor.life_event_count(), 1);
    QVERIFY(editor.remove_mortgage(0));
    QCOMPARE(editor.mortgage_count(), 0);
  }

  void editor_edits_gifts_and_estate_deductions() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString plan_path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-brokerage.json"), plan_path));
    QFile::setPermissions(plan_path, QFile::ReadOwner | QFile::WriteOwner);

    PlanEditor editor;
    editor.load(plan_path);
    // A gift from the event form: the recipients and giver fields are on
    // only for a gift.
    auto* kind = editor.findChild<QComboBox*>(QStringLiteral("event_kind"));
    auto* donees = editor.findChild<QLineEdit*>(QStringLiteral("event_donees"));
    auto* donor = editor.findChild<QLineEdit*>(QStringLiteral("event_donor"));
    QVERIFY(kind && donees && donor);
    kind->setCurrentIndex(kind->findData(QStringLiteral("one_off_expense")));
    QVERIFY(!donees->isEnabled());
    kind->setCurrentIndex(kind->findData(QStringLiteral("gift")));
    QVERIFY(donees->isEnabled() && donor->isEnabled());
    editor.findChild<QLineEdit*>(QStringLiteral("event_year"))->setText(QStringLiteral("2027"));
    editor.findChild<QLineEdit*>(QStringLiteral("event_amount"))->setText(QStringLiteral("100000"));
    donees->setText(QStringLiteral("3"));
    donor->setText(QStringLiteral("Lee"));
    editor.findChild<QPushButton*>(QStringLiteral("life_event_add"))->click();
    QCOMPARE(editor.life_event_count(), 1);

    QVERIFY(editor.edit(QStringLiteral("estate/debts_and_expenses"), QStringLiteral("25000")));
    QVERIFY(editor.edit(QStringLiteral("estate/charitable_share"), QStringLiteral("10")));

    const auto doc = read(plan_path);
    const auto& ev = doc["life_events"][0];
    QCOMPARE(QString::fromStdString(ev["kind"].get<std::string>()), QStringLiteral("gift"));
    QCOMPARE(ev["donees"].get<int>(), 3);
    QCOMPARE(QString::fromStdString(ev["donor"].get<std::string>()), QStringLiteral("Lee"));
    QCOMPARE(QString::fromStdString(doc["estate"]["charitable_share"].get<std::string>()), QStringLiteral("0.10"));

    const auto saved = plans_from_json(doc);
    const Plan& plan = saved[0].plan;
    QVERIFY(plan.life_events.at(0).kind == LifeEventKind::Gift);
    QVERIFY(plan.estate->debts_and_expenses == Money::dollars(25000));
    const auto res = run_plan(plan, kRules.toStdString());
    // 100,000 among 3 from Lee, less 3 x 20,000 (2027): 40,000 taxable.
    QVERIFY(res.years.at(1).taxable_gifts == Money::dollars(40000));
  }

  void editor_edits_lot_method_and_harvesting() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString plan_path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-brokerage.json"), plan_path));
    QFile::setPermissions(plan_path, QFile::ReadOwner | QFile::WriteOwner);
    PlanEditor editor;
    editor.load(plan_path);
    QVERIFY(editor.edit(QStringLiteral("brokerage/lot_method"), QStringLiteral("hifo")));
    QVERIFY(editor.edit(QStringLiteral("brokerage/harvest_losses"), QStringLiteral("5")));
    QVERIFY(editor.edit(QStringLiteral("brokerage/harvest_gains"), QStringLiteral("true")));
    const auto doc = read(plan_path);
    QCOMPARE(QString::fromStdString(doc["brokerage"]["lot_method"].get<std::string>()), QStringLiteral("hifo"));
    QCOMPARE(QString::fromStdString(doc["brokerage"]["harvest_losses"].get<std::string>()), QStringLiteral("0.05"));
    QVERIFY(doc["brokerage"]["harvest_gains"].get<bool>());
    const auto saved = plans_from_json(doc);
    QVERIFY(saved[0].plan.brokerage->lot_method == retiretier::LotMethod::Hifo);
    QVERIFY(saved[0].plan.brokerage->harvest.gains);
    (void)run_plan(saved[0].plan, kRules.toStdString());
  }

  void editor_holds_a_choice_until_what_it_needs_is_filled_in() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    const auto write = [&](const nlohmann::json& doc) {
      QFile f(path);
      QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
      f.write(QByteArray::fromStdString(doc.dump(2)));
    };
    // Made up.
    const nlohmann::json base = {
        {"start_year", 2026},
        {"end_year", 2030},
        {"filing_status", "mfj"},
        {"people",
         {{{"name", "Ash"}, {"birth_date", "1961-03-01"}, {"traditional_balance", "500000"}},
          {{"name", "Blair"}, {"birth_date", "1962-05-01"}, {"roth_balance", "100000"}}}}};
    write(base);
    PlanEditor e;
    e.load(path);
    const auto label = [&](const char* key) {
      auto* w = e.findChild<QWidget*>(QLatin1String(key));
      return qobject_cast<QLabel*>(qobject_cast<QFormLayout*>(w->parentWidget()->layout())->labelForField(w))->text();
    };
    const QString strategy = QStringLiteral("conversions/strategy"), rate = QStringLiteral("conversions/fill_rate");

    // Choosing to fill a bracket is kept, the bracket is marked, and nothing is written.
    QVERIFY(!e.edit(strategy, QStringLiteral("fill_bracket")));
    QCOMPARE(e.field_text(strategy), QStringLiteral("fill_bracket"));
    QCOMPARE(e.missing_fields(), QStringList{rate});
    QCOMPARE(label("conversions/fill_rate"), QStringLiteral("Fill up to bracket % (required)"));
    QCOMPARE(e.findChild<QLineEdit*>(rate)->placeholderText(), QStringLiteral("required"));
    QVERIFY(e.message()->text().contains(QStringLiteral("\"Strategy\" also needs: Fill up to bracket %.")));
    QVERIFY(e.is_dirty());
    QVERIFY(!e.commit_pending());
    QCOMPARE(read(path), base);

    // An unrelated change still saves, and the choice stays.
    QVERIFY(e.edit(QStringLiteral("end_year"), QStringLiteral("2031")));
    QCOMPARE(e.field_text(strategy), QStringLiteral("fill_bracket"));
    QVERIFY(!read(path).contains("conversions"));

    // The bracket completes it: both are saved, as one change.
    QVERIFY(e.edit(rate, QStringLiteral("22")));
    QCOMPARE(read(path)["conversions"], (nlohmann::json{{"strategy", "fill_bracket"}, {"fill_rate", "0.22"}}));
    QVERIFY(e.missing_fields().isEmpty());
    QVERIFY(!e.is_dirty());
    QCOMPARE(label("conversions/fill_rate"), QStringLiteral("Fill up to bracket % *"));

    // Emptying the bracket waits too; choosing none settles it.
    QVERIFY(!e.edit(rate, QString()));
    QCOMPARE(e.missing_fields(), QStringList{rate});
    QVERIFY(e.edit(strategy, QStringLiteral("none")));
    QCOMPARE(read(path)["conversions"], (nlohmann::json{{"strategy", "none"}}));
    QCOMPARE(label("conversions/fill_rate"), QStringLiteral("Fill up to bracket %"));

    // Going back to the saved choice, or reverting, drops what was held.
    QVERIFY(!e.edit(strategy, QStringLiteral("fill_bracket")));
    QVERIFY(!e.edit(strategy, QStringLiteral("none")));
    QVERIFY(e.missing_fields().isEmpty());
    QVERIFY(!e.is_dirty());
    QVERIFY(!e.edit(strategy, QStringLiteral("fill_bracket")));
    e.revert_pending();
    QCOMPARE(e.field_text(strategy), QStringLiteral("none"));
    QVERIFY(!e.is_dirty());

    // Picked from the list on screen: the cursor goes to the bracket.
    e.resize(700, 600);
    e.show();
    auto* combo = e.findChild<QComboBox*>(strategy);
    combo->setCurrentIndex(combo->findData(QStringLiteral("fill_bracket")));
    emit combo->activated(combo->currentIndex());
    QCOMPARE(combo->currentData().toString(), QStringLiteral("fill_bracket"));
    QCOMPARE(e.focusWidget(), e.findChild<QWidget*>(rate));
    e.revert_pending();

    // PIA and claiming age need each other, for both people.
    QVERIFY(!e.edit(QStringLiteral("people/0/social_security_pia"), QStringLiteral("2400")));
    QCOMPARE(e.missing_fields().size(), 3);
    QVERIFY(e.message()->text().contains(QStringLiteral("Blair")));
    QVERIFY(e.message()->text().contains(QStringLiteral("People tab")));
    QVERIFY(!e.edit(QStringLiteral("people/0/social_security_claim_age"), QStringLiteral("67")));
    QVERIFY(!e.edit(QStringLiteral("people/1/social_security_pia"), QStringLiteral("1800")));
    QCOMPARE(e.missing_fields(), QStringList{QStringLiteral("people/1/social_security_claim_age")});
    QVERIFY(e.edit(QStringLiteral("people/1/social_security_claim_age"), QStringLiteral("65")));
    QCOMPARE(read(path)["people"][0]["social_security_pia"], nlohmann::json("2400"));
    QCOMPARE(read(path)["people"][1]["social_security_claim_age"], nlohmann::json("65"));

    // A need on another tab.
    QVERIFY(e.edit(QStringLiteral("spending"), QStringLiteral("40000")));
    QVERIFY(e.edit(QStringLiteral("brokerage/balance"), QStringLiteral("50000")));
    QVERIFY(!e.edit(QStringLiteral("people/0/death_date"), QStringLiteral("2028-06-01")));
    QCOMPARE(e.missing_fields(), QStringList{QStringLiteral("brokerage/step_up_at_death")});
    QVERIFY(e.edit(QStringLiteral("brokerage/step_up_at_death"), QStringLiteral("half")));
    QCOMPARE(read(path)["people"][0]["death_date"], nlohmann::json("2028-06-01"));

    // A held value that is wrong in itself is reported once its needs are met, and can be fixed.
    QVERIFY(!e.edit(QStringLiteral("people/1/medicare_start_month"), QStringLiteral("13")));
    QCOMPARE(e.missing_fields(), QStringList{QStringLiteral("people/1/medicare_start_year")});
    e.edit(QStringLiteral("people/1/medicare_start_year"), QStringLiteral("2028"));
    QVERIFY(!read(path)["people"][1].contains("medicare_start_month"));
    QVERIFY(e.edit(QStringLiteral("people/1/medicare_start_month"), QStringLiteral("3")));
    QCOMPARE(read(path)["people"][1]["medicare_start_month"], nlohmann::json(3));
    QCOMPARE(read(path)["people"][1]["medicare_start_year"], nlohmann::json(2028));
    QVERIFY(!e.is_dirty());

    // Annual benefits are to be cleared for a PIA.
    nlohmann::json single = base;
    single["filing_status"] = "single";
    single["people"].erase(1);
    single["people"][0]["social_security_annual"] = "24000";
    single["people"][0]["social_security_start_year"] = 2028;
    write(single);
    e.load(path);
    QVERIFY(!e.edit(QStringLiteral("people/0/social_security_pia"), QStringLiteral("2400")));
    QCOMPARE(label("people/0/social_security_annual"), QStringLiteral("Social Security a year (clear this)"));
    QVERIFY(!e.edit(QStringLiteral("people/0/social_security_annual"), QString()));
    QVERIFY(!e.edit(QStringLiteral("people/0/social_security_claim_age"), QStringLiteral("67")));
    QVERIFY(e.edit(QStringLiteral("people/0/social_security_start_year"), QString()));
    QCOMPARE(read(path)["people"][0]["social_security_pia"], nlohmann::json("2400"));
    QVERIFY(!read(path)["people"][0].contains("social_security_annual"));

    // In the staged dialog: OK is refused while something is missing, Cancel drops it.
    const auto saved = read(path);
    e.begin_staged_session();
    QVERIFY(!e.edit(strategy, QStringLiteral("fill_bracket")));
    QVERIFY(!e.apply_staged());
    QVERIFY(e.message()->text().contains(QStringLiteral("Fill up to bracket %")));
    e.edit(rate, QStringLiteral("12"));
    QVERIFY(e.apply_staged());
    QCOMPARE(read(path)["conversions"]["strategy"], nlohmann::json("fill_bracket"));
    QVERIFY(!e.edit(rate, QString()));
    e.discard_staged();
    QCOMPARE(e.field_text(rate), QStringLiteral("12"));
    QVERIFY(e.missing_fields().isEmpty());
  }

  void editor_holds_a_variant_choice_until_what_it_needs_is_filled_in() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    // Made up.
    f.write(R"({"start_year": 2026, "end_year": 2030, "filing_status": "single",
      "people": [{"name": "Ash", "birth_date": "1961-03-01", "traditional_balance": "500000"}],
      "variants": [{"name": "convert", "patch": {}}, {"name": "other", "patch": {}}]})");
    f.close();
    PlanEditor e;
    e.load(path);
    e.select_variant(0);
    const QString strategy = QStringLiteral("conversions/strategy"), rate = QStringLiteral("conversions/fill_rate");
    // As picking it from the list does.
    auto* combo = e.findChild<QComboBox*>(QStringLiteral("variant_patch/") + strategy);
    combo->setCurrentIndex(combo->findData(QStringLiteral("fill_bracket")));
    emit combo->activated(combo->currentIndex());
    QCOMPARE(combo->currentData().toString(), QStringLiteral("fill_bracket"));
    QCOMPARE(e.missing_variant_fields(), QStringList{rate});
    QVERIFY(!e.commit_pending());
    QVERIFY(e.edit_variant_field(0, rate, QStringLiteral("24")));
    QCOMPARE(read(path)["variants"][0]["patch"]["conversions"],
             (nlohmann::json{{"strategy", "fill_bracket"}, {"fill_rate", "0.24"}}));
    QVERIFY(!e.is_dirty());

    // Another variant starts clean.
    e.select_variant(1);
    QVERIFY(!e.edit_variant_field(1, strategy, QStringLiteral("fill_bracket")));
    e.select_variant(0);
    QVERIFY(e.missing_variant_fields().isEmpty());
    QVERIFY(!e.is_dirty());
    QVERIFY(!read(path)["variants"][1]["patch"].contains("conversions"));
  }

  void editor_edits_spending_guardrails() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString plan_path = dir.filePath(QStringLiteral("plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-brokerage.json"), plan_path));
    QFile::setPermissions(plan_path, QFile::ReadOwner | QFile::WriteOwner);
    PlanEditor editor;
    editor.load(plan_path);
    QVERIFY(editor.edit(QStringLiteral("spending_guardrails/band"), QStringLiteral("20")));
    QVERIFY(editor.edit(QStringLiteral("spending_guardrails/adjustment"), QStringLiteral("10")));
    QVERIFY(editor.edit(QStringLiteral("spending_guardrails/no_raise_after_loss"), QStringLiteral("true")));
    const auto doc = read(plan_path);
    QCOMPARE(QString::fromStdString(doc["spending_guardrails"]["band"].get<std::string>()), QStringLiteral("0.20"));
    QCOMPARE(QString::fromStdString(doc["spending_guardrails"]["adjustment"].get<std::string>()), QStringLiteral("0.10"));
    QVERIFY(doc["spending_guardrails"]["no_raise_after_loss"].get<bool>());
    const auto saved = plans_from_json(doc);
    QVERIFY(saved[0].plan.spending_guardrails.has_value());
    QVERIFY(saved[0].plan.spending_guardrails->no_raise_after_loss);
    (void)run_plan(saved[0].plan, kRules.toStdString());
  }

  void heir_estate_editor_summary_and_compare() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("heir-plan.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-compare.json"), path));
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);

    // The editor's heir marginal tax rate field writes heir_marginal_rate.
    PlanEditor ed;
    ed.load(path);
    QVERIFY(ed.edit(QStringLiteral("heir_marginal_rate"), QStringLiteral("32")));
    QCOMPARE(ed.field_text(QStringLiteral("heir_marginal_rate")), QStringLiteral("32"));
    {
      const auto r = run_plan_file(path, kRules);
      QCOMPARE(r->plans[0].plan.heir_marginal_rate, std::optional<Decimal>(Decimal::parse("0.32")));
    }
    QVERIFY(ed.edit(QStringLiteral("heir_marginal_rate"), QString()));

    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    QVERIFY(w.result());
    const auto& plans = w.result()->plans;
    QVERIFY(plans.size() >= 2);
    const HeirEstateSummary h0 = heir_estate(plans[0].plan, w.result()->nominal[0]);
    QVERIFY(h0.heir_rate_is_default);
    QCOMPARE(w.summary_heirs()->text(), dollars(h0.net_after_tax_estate));
    QVERIFY(w.summary_heirs_note()->text().contains(QStringLiteral("(default)")));
    QVERIFY(w.summary_heirs_note()->text().contains(dollars(h0.traditional_heir_tax)));

    const CompareModel& m = w.compare_model();
    QCOMPARE(m.columnCount(), CompareModel::kHeirEstateColumn + 1);
    QCOMPARE(m.headerData(CompareModel::kHeirEstateColumn, Qt::Horizontal).toString(),
             QStringLiteral("After-tax heirs"));
    for (int row = 0; row < m.rowCount(); ++row) {
      const auto i = static_cast<std::size_t>(row);
      const HeirEstateSummary h = heir_estate(plans[i].plan, w.result()->nominal[i]);
      QCOMPARE(m.data(m.index(row, CompareModel::kHeirGrossColumn), kRawRole).toLongLong(), h.gross_ending.cents());
      QCOMPARE(m.data(m.index(row, CompareModel::kHeirTaxColumn), kRawRole).toLongLong(),
               h.traditional_heir_tax.cents());
      QCOMPARE(m.data(m.index(row, CompareModel::kEstateTaxColumn), kRawRole).toLongLong(), h.estate_tax.cents());
      QCOMPARE(m.data(m.index(row, CompareModel::kHeirEstateColumn), kRawRole).toLongLong(),
               h.net_after_tax_estate.cents());
    }

    // Start-year dollars: the card follows the units shown.
    w.units_picker()->setCurrentIndex(1);
    QVERIFY(w.showing_real());
    const HeirEstateSummary hr = heir_estate(plans[0].plan, w.result()->real[0]);
    QCOMPARE(w.summary_heirs()->text(), dollars(hr.net_after_tax_estate));
    QVERIFY(w.explain_summary_metric(retiretier::MetricKey::SummaryHeirEstate));
  }

  void fan_chart_renders_themes_hover_resize_and_zero_idle_paints() {
    FanChart chart;
    std::vector<FanBandPoint> pts;
    for (int i = 0; i < 10; ++i) {
      const qint64 base_c = (500'000 + i * 35'000) * 100LL;
      pts.push_back({2026 + i, base_c - 150'000 * 100LL, base_c - 75'000 * 100LL, base_c,
                     base_c + 90'000 * 100LL, base_c + 200'000 * 100LL, base_c + 10'000 * 100LL});
    }
    chart.set_data(QStringLiteral("Portfolio balance fan chart"),
                   QStringLiteral("Success rate: 95.0% (950 / 1000 trials)"), 0.95,
                   QStringLiteral("Ending 2035: 10th $665,000  ·  Median $815,000  ·  90th $1,015,000"), pts);
    QCOMPARE(chart.points().size(), std::size_t{10});
    QVERIFY(chart.axis_max() > 0);
    QVERIFY(chart.badge_text().contains(QStringLiteral("95.0%")));

    // Light theme render.
    chart.setPalette(build_theme_palette(false));
    chart.resize(720, 320);
    chart.show();
    QApplication::processEvents();
    const QImage light_img = chart.grab().toImage();
    QVERIFY(!light_img.isNull());
    QVERIFY(light_img.pixelColor(4, 4).lightness() > 128);

    // Dark theme render.
    chart.setPalette(build_theme_palette(true));
    chart.update();
    QApplication::processEvents();
    const QImage dark_img = chart.grab().toImage();
    QVERIFY(!dark_img.isNull());
    QVERIFY(dark_img.pixelColor(4, 4).lightness() < 128);

    // Resize safety (tiny and large).
    chart.resize(120, 90);
    QApplication::processEvents();
    QVERIFY(!chart.grab().isNull());
    chart.resize(900, 400);
    QApplication::processEvents();

    // Hover text & index_at.
    const QPoint mid(chart.width() / 2, chart.height() / 2);
    const int idx = chart.index_at(mid);
    QVERIFY(idx >= 0 && idx < 10);
    const QString tip = chart.hover_text(idx);
    QVERIFY(tip.contains(QString::number(2026 + idx)));
    QVERIFY(tip.contains(QStringLiteral("90th percentile")));
    QVERIFY(tip.contains(QStringLiteral("Median (50th)")));
    QVERIFY(tip.contains(QStringLiteral("10th")));
    QVERIFY(tip.contains(QStringLiteral("Baseline plan")));

    // PNG export.
    QTemporaryDir tmp;
    const QString png_path = tmp.filePath(QStringLiteral("fan.png"));
    QVERIFY(chart.export_png(png_path));
    QVERIFY(QFileInfo(png_path).size() > 100);

    // Zero idle repaints: after initial paint settles, no paint events fire while idle.
    struct PaintCounter : QObject {
      int count = 0;
      bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() == QEvent::Paint) ++count;
        return false;
      }
    };
    for (int i = 0; i < 5; ++i) QApplication::processEvents();
    PaintCounter pc;
    chart.installEventFilter(&pc);
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 200) QApplication::processEvents(QEventLoop::AllEvents, 25);
    chart.removeEventFilter(&pc);
    QCOMPARE(pc.count, 0);
  }

  void parametric_monte_carlo_end_to_end() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    write(path, read(kSource + QStringLiteral("/docs/example-stress.json")));
    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));

    // Select Parametric Monte Carlo (index 2) and configure small fast trial count.
    w.stress_method()->setCurrentIndex(2);
    QVERIFY(!w.stress_stocks()->isEnabled());
    QVERIFY(w.stress_mean()->isEnabled());
    QVERIFY(w.stress_stddev()->isEnabled());
    QVERIFY(w.stress_runs()->isEnabled());
    QVERIFY(w.stress_seed()->isEnabled());

    w.stress_runs()->setValue(40);
    w.stress_seed()->setValue(11);
    w.stress_mean()->setValue(7.0);
    w.stress_stddev()->setValue(12.0);
    w.stress_toggle()->setChecked(true);
    for (int i = 0; i < 6 && !(w.result()->stress &&
                               w.result()->stress->spec.method == StressSpec::Method::Parametric &&
                               w.result()->stress->result.sequences.size() == 40 &&
                               w.result()->stress->spec.seed == 11);
         ++i) {
      QVERIFY(done.wait(120000));
    }
    QVERIFY(w.result()->stress.has_value());
    const auto& st = *w.result()->stress;
    QCOMPARE(st.spec.method, StressSpec::Method::Parametric);
    QCOMPARE(st.result.sequences.size(), std::size_t{40});
    QVERIFY(w.stress_summary()->text().contains(QStringLiteral("parametric Monte Carlo")));
    QCOMPARE(w.stress_fan_chart()->points().size(), st.result.plans[0].bands.size());
    QVERIFY(w.stress_fan_chart()->badge_text().contains(QStringLiteral("Success rate:")));
    for (const auto& pt : w.stress_fan_chart()->points()) {
      QVERIFY(pt.p10 <= pt.p25 && pt.p25 <= pt.p50 && pt.p50 <= pt.p75 && pt.p75 <= pt.p90);
    }

    // A yearly fee: run again with it, less left, and named in the summary.
    const Money before_fee = st.result.plans[0].bands.back().p50;
    QVERIFY(!w.stress_summary()->text().contains(QStringLiteral("Fees of")));
    w.stress_fee()->setValue(0.75);
    for (int i = 0; i < 6 && !(w.result()->stress && w.result()->stress->spec.fee == Decimal::parse("0.0075")); ++i) {
      QVERIFY(done.wait(120000));
    }
    QVERIFY(w.result()->stress && w.result()->stress->spec.fee == Decimal::parse("0.0075"));
    QVERIFY(w.result()->stress->result.plans[0].bands.back().p50 < before_fee);
    QVERIFY(w.stress_summary()->text().contains(QStringLiteral("Fees of 0.75% a year")));

    // Zero volatility collapses all percentile bands.
    w.stress_stddev()->setValue(0.0);
    for (int i = 0; i < 6 && !(w.result()->stress && w.result()->stress->spec.stddev_return.is_zero()); ++i) {
      QVERIFY(done.wait(120000));
    }
    QVERIFY(w.result()->stress && w.result()->stress->spec.stddev_return.is_zero());
    for (const auto& pt : w.stress_fan_chart()->points()) {
      QCOMPARE(pt.p10, pt.p50);
      QCOMPARE(pt.p50, pt.p90);
    }
  }

  void early_withdrawal_editor_and_table() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("early.json"));
    write(path, nlohmann::json::parse(R"({
      "name": "early",
      "start_year": 2026,
      "end_year": 2027,
      "filing_status": "single",
      "people": [
        {"name": "Alex", "birth_date": "1972-06-15", "traditional_balance": "400000", "roth_balance": "100000",
         "planned_withdrawals": {"2026": "50000"}}
      ],
      "investment_return": "0.00",
      "ss_cola": "0.02",
      "rules_growth": {"cpi_u": "0.025", "chained_cpi_u": "0.023", "part_b_premium": "0.05", "awi": "0.035", "part_d_premium": "0.06"}
    })"));

    MainWindow w(kRules);
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    QVERIFY(w.result() != nullptr);
    QCOMPARE(w.result()->nominal[0].total_early_withdrawal_penalty, Money::dollars(5000));

    bool found_col = false;
    auto* ym = w.years_view()->model();
    for (int col = 0; col < ym->columnCount(); ++col) {
      if (ym->headerData(col, Qt::Horizontal).toString() == QStringLiteral("Early Penalty")) {
        found_col = true;
        break;
      }
    }
    QVERIFY(found_col);
    QVERIFY(w.summary_tax()->text().contains(QStringLiteral("early penalty")));

    auto* ed = w.editor();
    QVERIFY(ed->has_field(QStringLiteral("people/0/rule_of_55_balance")));
    QVERIFY(ed->has_field(QStringLiteral("people/0/separation_year")));
    QVERIFY(ed->has_field(QStringLiteral("people/0/roth_contribution_basis")));
    QVERIFY(ed->has_field(QStringLiteral("people/0/sepp/start_year")));
    QVERIFY(ed->has_field(QStringLiteral("people/0/sepp/method")));
    QVERIFY(ed->has_field(QStringLiteral("people/0/sepp/annual_amount")));
    QVERIFY(ed->has_field(QStringLiteral("people/0/sepp/initial_balance")));
    QVERIFY(ed->has_field(QStringLiteral("people/0/sepp/interest_rate")));
    QVERIFY(ed->edit(QStringLiteral("people/0/roth_contribution_basis"), QStringLiteral("40000")));
    QCOMPARE(ed->field_text(QStringLiteral("people/0/roth_contribution_basis")), QStringLiteral("40000"));
  }

  void edit_plan_modal_dialog_apply_ok_cancel() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("modal-plan.json"));
    write(path, read(kSource + QStringLiteral("/docs/example-compare.json")));

    MainWindow w(kRules);
    w.resize(1280, 780);
    w.show();
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(path);
    QVERIFY(done.wait(20000));
    QVERIFY(w.result() != nullptr);

    // No docked PlanEditor; main content gets full width.
    QVERIFY(w.findChildren<QDockWidget*>().isEmpty());
    QVERIFY(w.tabs()->width() >= w.width() - 40);

    // Edit Plan… action has Ctrl+E shortcut and opens the modal dialog.
    QVERIFY(w.edit_plan_action() != nullptr);
    QCOMPARE(w.edit_plan_action()->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_E));
    QVERIFY(!w.edit_plan_action()->toolTip().trimmed().isEmpty());

    const nlohmann::json original_disk = read(path);
    const QString original_spending = w.editor()->field_text(QStringLiteral("spending"));
    QVERIFY(!original_spending.isEmpty());

    w.edit_plan_action()->trigger();
    for (int i = 0; i < 5; ++i) QApplication::processEvents();
    auto* dlg = w.edit_plan_dialog();
    QVERIFY(dlg != nullptr);
    QVERIFY(dlg->isVisible());
    QVERIFY(dlg->isModal());

    // Edit spending inside the modal dialog and click Cancel -> disk & active plan stay unchanged.
    auto* spending_edit = w.editor()->findChild<QLineEdit*>(QStringLiteral("spending"));
    QVERIFY(spending_edit != nullptr);
    spending_edit->setText(QStringLiteral("99999"));
    Q_EMIT spending_edit->editingFinished();
    QCOMPARE(read(path), original_disk);  // staged only, not written yet
    dlg->cancel_button()->click();
    for (int i = 0; i < 5; ++i) QApplication::processEvents();
    QVERIFY(!dlg->isVisible());
    QCOMPARE(read(path), original_disk);
    QCOMPARE(w.editor()->field_text(QStringLiteral("spending")), original_spending);

    // Re-open, edit spending, click Apply -> dialog stays open, disk updates, MainWindow reruns.
    done.clear();
    w.edit_plan_action()->trigger();
    for (int i = 0; i < 5; ++i) QApplication::processEvents();
    QVERIFY(dlg->isVisible());
    spending_edit->setText(QStringLiteral("88000"));
    dlg->apply_button()->click();
    QVERIFY(dlg->isVisible());  // Apply keeps dialog open
    QVERIFY(done.wait(20000));
    QCOMPARE(w.editor()->field_text(QStringLiteral("spending")), QStringLiteral("88000"));
    const nlohmann::json after_apply_disk = read(path);
    QCOMPARE(QString::fromStdString(after_apply_disk["spending"].get<std::string>()), QStringLiteral("88000"));

    // Subsequent edit followed by Cancel preserves the Applied change and discards only the new edit.
    spending_edit->setText(QStringLiteral("77777"));
    Q_EMIT spending_edit->editingFinished();
    dlg->cancel_button()->click();
    for (int i = 0; i < 5; ++i) QApplication::processEvents();
    QVERIFY(!dlg->isVisible());
    QCOMPARE(read(path), after_apply_disk);
    QCOMPARE(w.editor()->field_text(QStringLiteral("spending")), QStringLiteral("88000"));

    // Re-open, edit spending, click OK -> saves, reruns, and closes dialog.
    done.clear();
    w.edit_plan_action()->trigger();
    for (int i = 0; i < 5; ++i) QApplication::processEvents();
    QVERIFY(dlg->isVisible());
    spending_edit->setText(QStringLiteral("91000"));
    dlg->ok_button()->click();
    for (int i = 0; i < 5; ++i) QApplication::processEvents();
    QVERIFY(!dlg->isVisible());
    QVERIFY(done.wait(20000));
    QCOMPARE(w.editor()->field_text(QStringLiteral("spending")), QStringLiteral("91000"));
    QCOMPARE(QString::fromStdString(read(path)["spending"].get<std::string>()), QStringLiteral("91000"));
  }


  void modal_dialogs_have_elevated_surface_and_border() {
    struct CountingTransport final : UpdateTransport {
      void get(const QUrl&, int, std::function<void(UpdateFetchResult)> done) override {
        done({false, {}, QStringLiteral("offline test")});
      }
      void cancel() override {}
    };
    for (const bool dark : {true, false}) {
      MainWindow w(kRules);
      w.show();
      QSignalSpy done(&w.session(), &PlanSession::finished);
      w.open(kSource + QStringLiteral("/docs/example-compare.json"));
      QVERIFY(done.wait(20000));
      w.set_update_transport_for_test(std::make_shared<CountingTransport>());

      auto upd = w.create_update_dialog();
      w.open_edit_plan_dialog();
      for (int i = 0; i < 5; ++i) QApplication::processEvents();
      auto* edit = w.edit_plan_dialog();
      QVERIFY(edit != nullptr);
      // The main window applies the saved theme when it opens; choose the theme after that.
      apply_app_theme(dark ? ThemeMode::Dark : ThemeMode::Light);
      const QColor canvas_now = QApplication::palette().color(QPalette::Window);
      const QColor canvas = canvas_now;

      QList<QDialog*> dialogs{upd.get(), edit};
      for (QDialog* dlg : dialogs) {
        dlg->show();
        for (int i = 0; i < 5; ++i) QApplication::processEvents();
        const QImage img = dlg->grab().toImage().convertToFormat(QImage::Format_ARGB32);
        QVERIFY(!img.isNull());
        const QString tag = QStringLiteral("%1 %2").arg(QString::fromLatin1(dlg->metaObject()->className()),
                                                        dark ? QStringLiteral("dark") : QStringLiteral("light"));
        img.save(QDir::temp().filePath(QStringLiteral("rt-polish-%1-%2.png")
                                           .arg(QString::fromLatin1(dlg->metaObject()->className()),
                                                dark ? QStringLiteral("dark") : QStringLiteral("light"))));
        // Border: the outermost pixels on each edge differ clearly from the surface just inside.
        // Sample inside the top-left corner margin: clear of text and buttons in every state.
        const QColor surface = img.pixelColor(6, 6);
        const QList<QColor> edges{img.pixelColor(0, img.height() / 2), img.pixelColor(img.width() - 1, img.height() / 2),
                                  img.pixelColor(img.width() / 2, 0), img.pixelColor(img.width() / 2, img.height() - 1)};
        for (const QColor& edge : edges) {
          const int diff = std::abs(edge.red() - surface.red()) + std::abs(edge.green() - surface.green()) +
                           std::abs(edge.blue() - surface.blue());
          QVERIFY2(diff >= 60, qPrintable(QStringLiteral("%1: edge %2 vs surface %3 (diff %4)")
                                             .arg(tag, edge.name(), surface.name())
                                             .arg(diff)));
        }
        if (dark) {
          // Elevated surface: clearly lighter than the dark main window canvas.
          QVERIFY2(surface.lightness() >= canvas.lightness() + 15,
                   qPrintable(QStringLiteral("%1: surface %2 not clearly lighter than canvas %3")
                                  .arg(tag, surface.name(), canvas.name())));
        } else {
          QVERIFY2(surface.lightness() >= canvas.lightness(),
                   qPrintable(QStringLiteral("%1: surface %2 darker than canvas %3")
                                  .arg(tag, surface.name(), canvas.name())));
        }
        // Text stays high contrast against the dialog surface.
        const QColor text = dlg->palette().color(QPalette::WindowText);
        QVERIFY2(std::abs(text.lightness() - surface.lightness()) >= 120,
                 qPrintable(QStringLiteral("%1: text %2 vs surface %3").arg(tag, text.name(), surface.name())));
        qInfo().noquote() << tag << "surface" << surface.name() << "edge" << edges[0].name() << "canvas"
                          << canvas.name() << "text" << text.name() << "size" << img.size();
      }
      edit->reject();
    }
    apply_app_theme(ThemeMode::Light);
  }

  void update_dialog_up_to_date_is_compact() {
    struct SameVersionTransport final : UpdateTransport {
      void get(const QUrl&, int, std::function<void(UpdateFetchResult)> done) override {
        const QString json = QStringLiteral(
            "{\"tag_name\": \"v%1\", \"name\": \"RetireTier %1\", \"body\": \"Synthetic notes.\","
            " \"html_url\": \"https://github.com/sbj-ee/RetireTier/releases/tag/v%1\","
            " \"draft\": false, \"prerelease\": false, \"assets\": []}")
                                 .arg(QString::fromLatin1(kVersion));
        done({true, json.toUtf8(), {}});
      }
      void cancel() override {}
    };
    MainWindow w(kRules);
    retiretier::PrivacyPolicy policy = w.privacy_policy();
    policy.network.allow_update_checks = true;
    w.set_privacy_policy(policy);
    w.set_update_transport_for_test(std::make_shared<SameVersionTransport>());
    auto dlg = w.create_update_dialog();
    dlg->show();
    dlg->start_check();
    QTRY_COMPARE(dlg->stage(), UpdateStage::UpToDate);
    for (int i = 0; i < 5; ++i) QApplication::processEvents();
    QTest::qWait(20);

    auto* heading = dlg->findChild<QLabel*>(QStringLiteral("updateHeading"));
    auto* status = dlg->findChild<QLabel*>(QStringLiteral("updateStatus"));
    QVERIFY(heading && status);
    QVERIFY(heading->text().contains(QStringLiteral("RetireTier is up to date")));
    QVERIFY(status->text().contains(QStringLiteral("you are up to date")));
    const int heading_bottom = heading->geometry().bottom();
    const int status_top = status->geometry().top();
    const int gap = status_top - heading_bottom - 1;
    qInfo() << "up-to-date gap" << gap << "dialog size" << dlg->size() << "heading" << heading->geometry()
            << "status" << status->geometry();
    dlg->grab().save(QDir::temp().filePath(QStringLiteral("rt-polish-uptodate.png")));
    QVERIFY2(gap <= 12, qPrintable(QStringLiteral("gap between heading and body is %1 px").arg(gap)));
    // The body sits right below the heading, and the buttons right below the body.
    QVERIFY(status->geometry().top() > heading->geometry().top());
    // Compact: the dialog is no longer held at the tall release-notes height.
    QVERIFY2(dlg->height() < 300, qPrintable(QStringLiteral("dialog height %1").arg(dlg->height())));
  }

  void lived_with_spouse_is_mfs_only_in_editor() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("plan.json"));
    auto doc = read(kSource + QStringLiteral("/docs/example-plan.json"));
    // A one-person mfs plan with the flag set, so switching to single/hoh/qss is valid.
    doc["filing_status"] = "mfs";
    doc["lived_with_spouse"] = true;
    auto people = doc["people"];
    doc["people"] = nlohmann::json::array({people[0]});
    doc["magi_history"] = {{"2024", {{"magi", "50000"}, {"filing_status", "mfs"}, {"lived_with_spouse", true}}},
                           {"2025", {{"magi", "52000"}, {"filing_status", "single"}}}};
    write(path, doc);

    PlanEditor ed;
    ed.load(path);
    auto* status = ed.findChild<QComboBox*>(QStringLiteral("filing_status"));
    auto* lived = ed.findChild<QComboBox*>(QStringLiteral("lived_with_spouse"));
    auto* magi_status = ed.findChild<QComboBox*>(QStringLiteral("magi_filing_status"));
    auto* magi_lived = ed.findChild<QComboBox*>(QStringLiteral("magi_lived_with_spouse"));
    QVERIFY(status && lived && magi_status && magi_lived);

    // Plan tab: mfs -> enabled.
    QCOMPARE(status->currentData().toString(), QStringLiteral("mfs"));
    QVERIFY(lived->isEnabled());
    QCOMPARE(lived->currentData().toString(), QStringLiteral("true"));
    QVERIFY(lived->toolTip().contains(QStringLiteral("only applies to Married Filing Separately")));
    QVERIFY(lived->toolTip().contains(QStringLiteral("(not set)")));

    // Switching away from mfs clears and disables it.
    QVERIFY(ed.edit(QStringLiteral("filing_status"), QStringLiteral("single")));
    QCOMPARE(status->currentData().toString(), QStringLiteral("single"));
    QVERIFY(!lived->isEnabled());
    QCOMPARE(lived->currentIndex(), 0);
    QVERIFY(!read(path).contains("lived_with_spouse"));

    // Back to mfs: enabled again, still (not set).
    QVERIFY(ed.edit(QStringLiteral("filing_status"), QStringLiteral("mfs")));
    QVERIFY(lived->isEnabled());
    QCOMPARE(lived->currentIndex(), 0);
    QVERIFY(ed.edit(QStringLiteral("lived_with_spouse"), QStringLiteral("false")));
    QCOMPARE(read(path)["lived_with_spouse"], nlohmann::json(false));
    QVERIFY(ed.edit(QStringLiteral("filing_status"), QStringLiteral("hoh")));
    QVERIFY(!lived->isEnabled());
    QVERIFY(!read(path).contains("lived_with_spouse"));

    // MAGI history row editor.
    QListWidget* magi_list = nullptr;
    for (auto* lw : ed.findChildren<QListWidget*>()) {
      if (lw->count() == 2 && lw->item(0)->text().startsWith(QStringLiteral("2024:"))) magi_list = lw;
    }
    QVERIFY(magi_list != nullptr);
    // Default row editor state is mfj -> disabled.
    QCOMPARE(magi_status->currentData().toString(), QStringLiteral("mfj"));
    QVERIFY(!magi_lived->isEnabled());
    QVERIFY(magi_lived->toolTip().contains(QStringLiteral("only applies to Married Filing Separately")));
    QVERIFY(magi_lived->toolTip().contains(QStringLiteral("(not set)")));

    magi_list->setCurrentRow(0);  // 2024: mfs, lived true
    QCOMPARE(magi_status->currentData().toString(), QStringLiteral("mfs"));
    QVERIFY(magi_lived->isEnabled());
    QCOMPARE(magi_lived->currentData().toString(), QStringLiteral("true"));

    // Choose mfj for that year: cleared and disabled; saving omits the flag.
    magi_status->setCurrentIndex(magi_status->findData(QStringLiteral("mfj")));
    QVERIFY(!magi_lived->isEnabled());
    QCOMPARE(magi_lived->currentIndex(), 0);
    QPushButton* save = nullptr;
    for (auto* b : ed.findChildren<QPushButton*>()) {
      if (b->text() == QStringLiteral("Add / Update year")) save = b;
    }
    QVERIFY(save != nullptr);
    save->click();
    QVERIFY(!read(path)["magi_history"]["2024"].contains("lived_with_spouse"));
    QCOMPARE(read(path)["magi_history"]["2024"]["filing_status"], nlohmann::json("mfj"));

    // Choose mfs again: enabled.
    magi_status->setCurrentIndex(magi_status->findData(QStringLiteral("mfs")));
    QVERIFY(magi_lived->isEnabled());
    magi_lived->setCurrentIndex(2);  // false
    save->click();
    QCOMPARE(read(path)["magi_history"]["2024"]["lived_with_spouse"], nlohmann::json(false));

    // Selecting the single 2025 row disables it.
    magi_list->setCurrentRow(1);
    QCOMPARE(magi_status->currentData().toString(), QStringLiteral("single"));
    QVERIFY(!magi_lived->isEnabled());
    QCOMPARE(magi_lived->currentIndex(), 0);

    // An mfj plan on load: disabled from the start.
    const QString mfj_path = dir.filePath(QStringLiteral("mfj.json"));
    QVERIFY(QFile::copy(kSource + QStringLiteral("/docs/example-plan.json"), mfj_path));
    PlanEditor ed2;
    ed2.load(mfj_path);
    auto* lived2 = ed2.findChild<QComboBox*>(QStringLiteral("lived_with_spouse"));
    QVERIFY(lived2 != nullptr);
    QVERIFY(!lived2->isEnabled());
  }


  void edit_plan_dialog_internal_contrast() {
    auto dist = [](const QColor& a, const QColor& b) {
      return std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue());
    };
    // Brightest (dark theme) or darkest (light theme) pixel inside a label-like widget, i.e. its text.
    auto text_pixel = [](const QImage& img, bool dark) {
      QColor best = img.pixelColor(0, 0);
      for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
          const QColor c = img.pixelColor(x, y);
          if (dark ? c.lightness() > best.lightness() : c.lightness() < best.lightness()) best = c;
        }
      }
      return best;
    };
    for (const bool dark : {true, false}) {
      MainWindow w(kRules);
      w.show();
      QSignalSpy done(&w.session(), &PlanSession::finished);
      w.open(kSource + QStringLiteral("/docs/example-compare.json"));
      QVERIFY(done.wait(20000));
      w.open_edit_plan_dialog();
      for (int i = 0; i < 5; ++i) QApplication::processEvents();
      apply_app_theme(dark ? ThemeMode::Dark : ThemeMode::Light);
      auto* dlg = w.edit_plan_dialog();
      QVERIFY(dlg != nullptr && dlg->isVisible());
      for (int i = 0; i < 5; ++i) QApplication::processEvents();
      const QString tag = dark ? QStringLiteral("dark") : QStringLiteral("light");
      const QImage full = dlg->grab().toImage().convertToFormat(QImage::Format_ARGB32);
      full.save(QDir::temp().filePath(QStringLiteral("rt-polish-internal-%1.png").arg(tag)));
      const QColor dialog_surface = full.pixelColor(6, 6);

      auto local = [](QWidget* child) {
        QImage img = child->grab().toImage().convertToFormat(QImage::Format_ARGB32);
        return img;
      };
      auto bg_of_parent = [&](QWidget* child) {
        const QPoint p = child->mapTo(dlg, QPoint(0, 0));
        const QPoint sample(std::max(2, p.x() - 3), p.y() + child->height() / 2);
        // Scrolled out of the visible dialog area: report black so the caller
        // compares against the widget's own fill instead.
        if (!full.rect().contains(sample)) return QColor(Qt::black);
        return full.pixelColor(sample);
      };

      // Tab bar: selected vs unselected tabs are visibly different, and unselected text is readable.
      auto* tabs = dlg->findChild<QTabWidget*>();
      QVERIFY(tabs != nullptr);
      QTabBar* bar = tabs->tabBar();
      const QImage bar_img = local(bar);
      const QRect sel = bar->tabRect(tabs->currentIndex());
      const QRect unsel = bar->tabRect(tabs->currentIndex() == 0 ? 1 : 0);
      const QColor sel_bg = bar_img.pixelColor(sel.left() + 4, sel.center().y());
      const QColor unsel_bg = bar_img.pixelColor(unsel.left() + 4, unsel.center().y());
      const QColor sel_accent = bar_img.pixelColor(sel.center().x(), sel.top() + 1);
      QVERIFY2(dist(sel_bg, unsel_bg) >= 20,
               qPrintable(QStringLiteral("%1: selected tab %2 vs unselected %3").arg(tag, sel_bg.name(), unsel_bg.name())));
      QVERIFY2(sel_accent.blue() > sel_accent.red() + 60,
               qPrintable(QStringLiteral("%1: selected tab accent %2").arg(tag, sel_accent.name())));
      const QColor unsel_text = text_pixel(bar_img.copy(unsel), dark);
      QVERIFY2(std::abs(unsel_text.lightness() - unsel_bg.lightness()) >= 70,
               qPrintable(QStringLiteral("%1: unselected tab text %2 on %3")
                              .arg(tag, unsel_text.name(), unsel_bg.name())));

      // Tab pane border.
      const QPoint pane_p = tabs->mapTo(dlg, QPoint(0, 0));
      // The pane frame is drawn inside the tab widget; scan inward from its left side.
      const int pane_y = pane_p.y() + tabs->height() / 2;
      QColor pane_inside = full.pixelColor(pane_p.x() + 14, pane_y);
      QColor pane_edge = pane_inside;
      for (int x = pane_p.x(); x < pane_p.x() + 14; ++x) {
        const QColor c = full.pixelColor(x, pane_y);
        if (dist(c, pane_inside) > dist(pane_edge, pane_inside)) pane_edge = c;
      }
      QVERIFY2(dist(pane_edge, pane_inside) >= 60,
               qPrintable(QStringLiteral("%1: pane edge %2 vs inside %3").arg(tag, pane_edge.name(), pane_inside.name())));

      // Section (QGroupBox) border and title.
      QGroupBox* group = nullptr;
      for (auto* g : dlg->findChildren<QGroupBox*>()) {
        if (g->isVisible() && g->title() == QStringLiteral("Plan")) group = g;
      }
      QVERIFY(group != nullptr);
      const QImage group_img = local(group);
      const QColor group_bg = group_img.pixelColor(group->width() / 2, group->height() - 4);
      QColor group_edge = group_bg;
      for (int x = 0; x < 4; ++x) {
        const QColor c = group_img.pixelColor(x, group->height() / 2);
        if (dist(c, group_bg) > dist(group_edge, group_bg)) group_edge = c;
      }
      QVERIFY2(dist(group_edge, group_bg) >= 60,
               qPrintable(QStringLiteral("%1: group border %2 vs fill %3").arg(tag, group_edge.name(), group_bg.name())));
      const QColor group_title = text_pixel(group_img.copy(0, 0, group->width() / 3, 16), dark);
      QVERIFY2(std::abs(group_title.lightness() - group_bg.lightness()) >= 120,
               qPrintable(QStringLiteral("%1: section title %2 on %3").arg(tag, group_title.name(), group_bg.name())));

      // Field labels and input borders.
      auto* name = dlg->findChild<QLineEdit*>(QStringLiteral("name"));
      QVERIFY(name != nullptr);
      auto* form = qobject_cast<QFormLayout*>(name->parentWidget()->layout());
      QVERIFY(form != nullptr);
      auto* name_label = qobject_cast<QLabel*>(form->labelForField(name));
      QVERIFY(name_label != nullptr);
      const QImage label_img = local(name_label);
      const QColor label_bg = label_img.pixelColor(label_img.width() - 1, label_img.height() / 2);
      const QColor label_text = text_pixel(label_img, dark);
      QVERIFY2(std::abs(label_text.lightness() - label_bg.lightness()) >= 120,
               qPrintable(QStringLiteral("%1: field label %2 on %3").arg(tag, label_text.name(), label_bg.name())));

      QList<QWidget*> inputs{name, dlg->findChild<QComboBox*>(QStringLiteral("filing_status"))};
      // Lists and multi-line editors live on other tabs: show each tab in turn.
      const int saved_tab = tabs->currentIndex();
      for (int t = 0; t < tabs->count(); ++t) {
        tabs->setCurrentIndex(t);
        for (int i = 0; i < 3; ++i) QApplication::processEvents();
        for (auto* lw : tabs->widget(t)->findChildren<QListWidget*>()) inputs << lw;
        for (auto* pt : tabs->widget(t)->findChildren<QPlainTextEdit*>()) inputs << pt;
      }
      QVERIFY(inputs[1] != nullptr);
      for (QWidget* in : inputs) {
        if (!in) continue;
        const QImage img = local(in);
        const QColor fill = img.pixelColor(img.width() / 2, 3);
        QColor edge = fill;
        for (int y = 0; y < 3; ++y) {
          const QColor c = img.pixelColor(img.width() / 2, y);
          if (dist(c, fill) > dist(edge, fill)) edge = c;
        }
        QColor around = bg_of_parent(in);
        // Widgets grabbed from a tab that is not showing are not in the dialog
        // snapshot; compare their border with their own fill instead.
        if (around == QColor(Qt::black) && fill != QColor(Qt::black)) around = fill;
        QVERIFY2(dist(edge, around) >= 60,
                 qPrintable(QStringLiteral("%1: %2 border %3 vs surroundings %4")
                                .arg(tag, QString::fromLatin1(in->metaObject()->className()), edge.name(), around.name())));
        qInfo().noquote() << tag << in->metaObject()->className() << in->objectName() << "border" << edge.name()
                          << "fill" << fill.name() << "around" << around.name();
      }

      tabs->setCurrentIndex(saved_tab);
      for (int i = 0; i < 3; ++i) QApplication::processEvents();

      // Check boxes, if any are visible: indicator border stands out.
      for (auto* cb : dlg->findChildren<QCheckBox*>()) {
        if (!cb->isVisible()) continue;
        const QImage img = local(cb);
        const QColor around = bg_of_parent(cb);
        int best = 0;
        for (int y = 0; y < img.height(); ++y) {
          for (int x = 0; x < std::min(img.width(), img.height() + 4); ++x) {
            best = std::max(best, dist(img.pixelColor(x, y), around));
          }
        }
        QVERIFY2(best >= 60, qPrintable(QStringLiteral("%1: checkbox indicator contrast %2").arg(tag).arg(best)));
        break;
      }

      // Buttons: crisp border on Cancel/Apply, primary OK filled with the accent color and white text.
      auto* ok = dlg->ok_button();
      auto* cancel = dlg->cancel_button();
      auto* apply = dlg->apply_button();
      QVERIFY(ok && cancel && apply);
      QVERIFY(ok->isDefault());
      const QImage ok_img = local(ok);
      const QColor ok_fill = ok_img.pixelColor(ok->width() / 2, 3);
      QVERIFY2(ok_fill.blue() > ok_fill.red() + 60,
               qPrintable(QStringLiteral("%1: OK fill %2 is not the primary accent").arg(tag, ok_fill.name())));
      const QColor ok_text = text_pixel(ok_img, true);
      QVERIFY2(ok_text.lightness() >= 200,
               qPrintable(QStringLiteral("%1: OK text %2").arg(tag, ok_text.name())));
      for (QPushButton* b : {cancel, apply}) {
        const QImage img = local(b);
        const QColor fill = img.pixelColor(img.width() / 2, 3);
        QColor edge = fill;
        for (int y = 0; y < 3; ++y) {
          const QColor c = img.pixelColor(img.width() / 2, y);
          if (dist(c, fill) > dist(edge, fill)) edge = c;
        }
        QVERIFY2(dist(edge, dialog_surface) >= 60,
                 qPrintable(QStringLiteral("%1: %2 border %3 vs dialog %4")
                                .arg(tag, b->text(), edge.name(), dialog_surface.name())));
        const QColor txt = text_pixel(img, dark);
        QVERIFY2(std::abs(txt.lightness() - fill.lightness()) >= 100,
                 qPrintable(QStringLiteral("%1: %2 text %3 on %4").arg(tag, b->text(), txt.name(), fill.name())));
        qInfo().noquote() << tag << b->text() << "border" << edge.name() << "fill" << fill.name() << "text" << txt.name();
      }
      qInfo().noquote() << tag << "dialog" << dialog_surface.name() << "tabs sel" << sel_bg.name() << "unsel"
                        << unsel_bg.name() << "accent" << sel_accent.name() << "unsel text" << unsel_text.name()
                        << "pane edge" << pane_edge.name() << "group edge" << group_edge.name() << "group title"
                        << group_title.name() << "label" << label_text.name() << "on" << label_bg.name() << "OK"
                        << ok_fill.name() << "OK text" << ok_text.name();
      dlg->reject();
    }
    apply_app_theme(ThemeMode::Light);
  }

  void edit_plan_dialog_complete_tooltip_coverage() {
    MainWindow w(kRules);
    w.show();
    QSignalSpy done(&w.session(), &PlanSession::finished);
    w.open(kSource + QStringLiteral("/docs/example-compare.json"));
    QVERIFY(done.wait(20000));

    // Toolbar button & action tooltip.
    QVERIFY(!w.edit_plan_action()->toolTip().trimmed().isEmpty());
    QVERIFY(!w.edit_plan_button()->toolTip().trimmed().isEmpty());

    w.open_edit_plan_dialog();
    for (int i = 0; i < 5; ++i) QApplication::processEvents();
    auto* dlg = w.edit_plan_dialog();
    QVERIFY(dlg->isVisible());

    // Dialog OK / Apply / Cancel tooltips.
    QVERIFY(!dlg->ok_button()->toolTip().trimmed().isEmpty());
    QVERIFY(!dlg->apply_button()->toolTip().trimmed().isEmpty());
    QVERIFY(!dlg->cancel_button()->toolTip().trimmed().isEmpty());

    // Every tab in PlanEditor has a plain-English tab tooltip.
    auto* tabs = w.editor()->tabs();
    QVERIFY(tabs != nullptr);
    QCOMPARE(tabs->count(), 6);
    for (int i = 0; i < tabs->count(); ++i) {
      QVERIFY2(!tabs->tabToolTip(i).trimmed().isEmpty(),
               qPrintable(QStringLiteral("Missing tab tooltip on tab %1 (%2)").arg(i).arg(tabs->tabText(i))));
    }

    // Recursively check every interactive editor control across all tabs.
    int checked_controls = 0;
    QStringList missing;
    for (auto* child : dlg->findChildren<QWidget*>()) {
      // Skip Qt internal child widgets (e.g. qt_spinbox_lineedit inside QSpinBox, scroll bar internals).
      if (child->objectName().startsWith(QStringLiteral("qt_"))) continue;
      const bool is_control =
          qobject_cast<QLineEdit*>(child) != nullptr ||
          qobject_cast<QSpinBox*>(child) != nullptr ||
          qobject_cast<QDoubleSpinBox*>(child) != nullptr ||
          qobject_cast<QComboBox*>(child) != nullptr ||
          qobject_cast<QCheckBox*>(child) != nullptr ||
          qobject_cast<QDateEdit*>(child) != nullptr ||
          qobject_cast<QPlainTextEdit*>(child) != nullptr ||
          qobject_cast<QPushButton*>(child) != nullptr ||
          qobject_cast<QListWidget*>(child) != nullptr;
      if (!is_control) continue;
      ++checked_controls;
      if (child->toolTip().trimmed().isEmpty()) {
        missing << QStringLiteral("%1 [objectName=%2]")
                       .arg(QString::fromLatin1(child->metaObject()->className()), child->objectName());
      }
    }
    qInfo() << "EditPlanDialog tooltip coverage verified:" << tabs->count() << "tabs and" << checked_controls
            << "interactive controls.";
    QVERIFY2(missing.isEmpty(),
             qPrintable(QStringLiteral("Missing tooltips on %1 control(s): %2")
                            .arg(missing.size())
                            .arg(missing.join(QStringLiteral(", ")))));
    QVERIFY2(checked_controls >= 100,
             qPrintable(QStringLiteral("Expected >= 100 editor controls checked, got %1").arg(checked_controls)));

    dlg->reject();
  }


  void startup_update_check_defaults_migration_and_daily_limit() {
    struct CountingTransport final : UpdateTransport {
      int calls = 0;
      void get(const QUrl&, int, std::function<void(UpdateFetchResult)> done) override {
        ++calls;
        done({false, {}, QStringLiteral("offline test")});
      }
      void cancel() override {}
    };

    QSettings settings;
    settings.remove(QStringLiteral("privacy"));
    settings.remove(QStringLiteral("updates"));

    UpdateDialog::migrate_update_check_settings();
    QVERIFY(UpdateDialog::startup_update_check_enabled());
    {
      MainWindow fresh(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
      QVERIFY(fresh.privacy_policy().network.allow_update_checks);
      QVERIFY(!fresh.privacy_policy().network.allow_rules_update_checks);
    }

    // Existing user who never saved privacy settings: the check turns on.
    settings.remove(QStringLiteral("privacy"));
    settings.remove(QStringLiteral("updates"));
    settings.sync();
    UpdateDialog::migrate_update_check_settings();
    QVERIFY(settings.value(QStringLiteral("privacy/allow_update_checks")).toBool());
    QVERIFY(UpdateDialog::startup_update_check_enabled());

    // Existing user who saved update checks off stays off.
    settings.remove(QStringLiteral("privacy"));
    settings.remove(QStringLiteral("updates"));
    settings.setValue(QStringLiteral("privacy/allow_update_checks"), false);
    settings.sync();
    UpdateDialog::migrate_update_check_settings();
    QVERIFY(!settings.value(QStringLiteral("privacy/allow_update_checks")).toBool());
    {
      MainWindow off(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
      QVERIFY(!off.privacy_policy().network.allow_update_checks);
    }

    // Existing user who saved update checks on stays on.
    settings.remove(QStringLiteral("privacy"));
    settings.setValue(QStringLiteral("privacy/allow_update_checks"), true);
    settings.remove(QStringLiteral("privacy/update_checks_default_on_migrated"));
    settings.sync();
    UpdateDialog::migrate_update_check_settings();
    QVERIFY(settings.value(QStringLiteral("privacy/allow_update_checks")).toBool());

    // A later explicit off is not turned back on by the one-time migration.
    settings.setValue(QStringLiteral("privacy/allow_update_checks"), false);
    settings.sync();
    UpdateDialog::migrate_update_check_settings();
    QVERIFY(!settings.value(QStringLiteral("privacy/allow_update_checks")).toBool());

    const QDateTime now = QDateTime::currentDateTimeUtc();
    settings.remove(QStringLiteral("updates/last_startup_check"));
    QVERIFY(UpdateDialog::startup_update_check_due(now));
    UpdateDialog::record_startup_update_check(now);
    QVERIFY(!UpdateDialog::startup_update_check_due(now.addSecs(60 * 60)));
    QVERIFY(!UpdateDialog::startup_update_check_due(now.addSecs(23 * 60 * 60)));
    QVERIFY(UpdateDialog::startup_update_check_due(now.addSecs(24 * 60 * 60)));

    // Disabled startup check makes no network call.
    settings.remove(QStringLiteral("privacy"));
    settings.remove(QStringLiteral("updates"));
    UpdateDialog::migrate_update_check_settings();
    UpdateDialog::set_startup_update_check_enabled(false);
    {
      MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
      auto transport = std::make_shared<CountingTransport>();
      w.set_update_transport_for_test(transport);
      w.run_startup_update_check();
      QCOMPARE(transport->calls, 0);
      QVERIFY(w.startup_update_dialog() == nullptr);
    }

    // Disabled app update checks make no startup network call.
    UpdateDialog::set_startup_update_check_enabled(true);
    {
      MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
      PrivacyPolicy off;
      off.network.allow_update_checks = false;
      w.set_privacy_policy(off);
      auto transport = std::make_shared<CountingTransport>();
      w.set_update_transport_for_test(transport);
      w.run_startup_update_check();
      QCOMPARE(transport->calls, 0);
    }

    // Enabled and due: one call, then not again within a day.
    settings.setValue(QStringLiteral("privacy/allow_update_checks"), true);
    settings.remove(QStringLiteral("updates/last_startup_check"));
    {
      MainWindow w(QStringLiteral(RETIRETIER_SOURCE_DIR "/rules"));
      auto transport = std::make_shared<CountingTransport>();
      w.set_update_transport_for_test(transport);
      w.run_startup_update_check();
      QCOMPARE(transport->calls, 1);
      w.run_startup_update_check();
      QCOMPARE(transport->calls, 1);
    }

    settings.remove(QStringLiteral("privacy"));
    settings.remove(QStringLiteral("updates"));
  }

 private:
  QTemporaryDir settings_;
};

QTEST_MAIN(AppTest)
#include "test_app.moc"
