// Desktop app tests (Qt Test, offscreen): what the app shows must be what the
// engine computes, and saving the plan file must run it again.
#include <QCheckBox>
#include <QComboBox>
#include <QProgressBar>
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

#include "chart.hpp"
#include "format.hpp"
#include "main_window.hpp"
#include "models.hpp"
#include "plan_editor.hpp"
#include "plan_session.hpp"
#include "retiretier/real_dollars.hpp"
#include "retiretier/strategy_search.hpp"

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
    QCOMPARE(m.data(m.index(0, SearchModel::Value)).toString(), QStringLiteral("$770,743"));
    QCOMPARE(m.as_written_row(), 29);
    QVERIFY(m.data(m.index(29, SearchModel::Strategy)).toString().contains(QStringLiteral("as written")));
    QVERIFY(w.search_summary()->text().contains(QStringLiteral("ranks 30 of 43")));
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
    QVERIFY(w.search_summary()->text().contains(QStringLiteral("Turn the search on")));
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
      f.open(QIODevice::ReadOnly);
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
