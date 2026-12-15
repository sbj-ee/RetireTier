// Desktop app tests (Qt Test, offscreen): what the app shows must be what the
// engine computes, and saving the plan file must run it again.
#include <QComboBox>
#include <QMenu>
#include <QMenuBar>
#include <QFile>
#include <QLabel>
#include <QSettings>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QtTest>
#include <fstream>
#include <nlohmann/json.hpp>

#include "format.hpp"
#include "main_window.hpp"
#include "models.hpp"
#include "plan_session.hpp"
#include "retiretier/real_dollars.hpp"

using namespace retiretier;
using namespace retiretier::app;

namespace {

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

}  // namespace

class AppTest : public QObject {
  Q_OBJECT

 private slots:
  void initTestCase() {
    // Keep the window's settings (last plan, rules folder) out of the user's own.
    QVERIFY(settings_.isValid());
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, settings_.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_.path());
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
    QCOMPARE(m.data(m.index(2, CompareModel::kValueColumn)).toString(), QStringLiteral("$1,116,265"));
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
    QCOMPARE(w.summary_value()->text(), QStringLiteral("$1,116,265"));
    w.units_picker()->setCurrentIndex(1);
    QVERIFY(w.showing_real());
    QCOMPARE(w.summary_value()->text(), QStringLiteral("$770,743"));
    QCOMPARE(w.compare_model().data(w.compare_model().index(2, CompareModel::kValueColumn)).toString(),
             QStringLiteral("$770,743"));

    // A broken save: the banner, and the last results stay.
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write("not json");
    f.close();
    QSignalSpy failed(&w.session(), &PlanSession::failed);
    QVERIFY(failed.wait(20000));
    QVERIFY(w.error_banner()->isVisibleTo(&w));
    QVERIFY(w.error_banner()->text().contains(QStringLiteral("last results")));
    QCOMPARE(w.summary_value()->text(), QStringLiteral("$770,743"));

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
    QVERIFY(!w.tabs()->isTabEnabled(2));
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

  void finds_the_rules() {
    QTemporaryDir dir;
    QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("rules/us-federal")));
    QCOMPARE(default_rules_dir(dir.path()), QDir(dir.filePath(QStringLiteral("rules"))).absolutePath());
    qputenv("RETIRETIER_RULES", kRules.toUtf8());
    QCOMPARE(default_rules_dir(dir.path()), QDir(kRules).absolutePath());
    qunsetenv("RETIRETIER_RULES");
    QTemporaryDir none;
    QCOMPARE(default_rules_dir(none.path()), QDir(kRules).absolutePath());  // the source tree, in a dev build
  }

  void settings_stay_in_the_test_folder() {
    QSettings s;
    QVERIFY(s.fileName().startsWith(settings_.path()));
  }

 private:
  QTemporaryDir settings_;
};

QTEST_MAIN(AppTest)
#include "test_app.moc"
