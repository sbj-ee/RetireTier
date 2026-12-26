#include "theme.hpp"

#include <QApplication>
#include <QGuiApplication>
#include <QSettings>
#include <QStyleFactory>
#include <QStyleHints>
#include <QWidget>

namespace retiretier::app {

namespace {

constexpr const char* kThemeSettingsKey = "appearance/theme";

}  // namespace

QString theme_mode_key(ThemeMode mode) {
  switch (mode) {
    case ThemeMode::Light:
      return QStringLiteral("light");
    case ThemeMode::Dark:
      return QStringLiteral("dark");
    case ThemeMode::System:
    default:
      return QStringLiteral("system");
  }
}

ThemeMode parse_theme_mode(const QString& key) {
  const QString k = key.trimmed().toLower();
  if (k == QLatin1String("light")) return ThemeMode::Light;
  if (k == QLatin1String("dark")) return ThemeMode::Dark;
  return ThemeMode::System;
}

ThemeMode load_theme_mode() {
  return parse_theme_mode(QSettings().value(QString::fromLatin1(kThemeSettingsKey), QStringLiteral("system")).toString());
}

void save_theme_mode(ThemeMode mode) {
  QSettings().setValue(QString::fromLatin1(kThemeSettingsKey), theme_mode_key(mode));
}

const QPalette& system_theme_palette() {
  static const QPalette captured = QGuiApplication::palette();
  return captured;
}

bool resolve_dark_mode(ThemeMode mode) {
  if (mode == ThemeMode::Light) return false;
  if (mode == ThemeMode::Dark) return true;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
  if (const auto* hints = QGuiApplication::styleHints()) {
    const Qt::ColorScheme cs = hints->colorScheme();
    if (cs == Qt::ColorScheme::Dark) return true;
    if (cs == Qt::ColorScheme::Light) return false;
  }
#endif
  return system_theme_palette().color(QPalette::Window).lightness() < 128;
}

QPalette build_theme_palette(bool dark) {
  QPalette pal;
  if (dark) {
    const QColor window(QStringLiteral("#161a20"));
    const QColor base(QStringLiteral("#1d222b"));
    const QColor alt_base(QStringLiteral("#232934"));
    const QColor button(QStringLiteral("#252c38"));
    const QColor text(QStringLiteral("#eef2f8"));
    const QColor muted(QStringLiteral("#94a0b2"));
    const QColor mid(QStringLiteral("#374152"));
    const QColor highlight(QStringLiteral("#3b82f6"));
    const QColor link(QStringLiteral("#93c5fd"));

    pal.setColor(QPalette::Window, window);
    pal.setColor(QPalette::WindowText, text);
    pal.setColor(QPalette::Base, base);
    pal.setColor(QPalette::AlternateBase, alt_base);
    pal.setColor(QPalette::ToolTipBase, QColor(QStringLiteral("#252c38")));
    pal.setColor(QPalette::ToolTipText, text);
    pal.setColor(QPalette::Text, text);
    pal.setColor(QPalette::PlaceholderText, muted);
    pal.setColor(QPalette::Button, button);
    pal.setColor(QPalette::ButtonText, text);
    pal.setColor(QPalette::BrightText, Qt::white);
    pal.setColor(QPalette::Light, QColor(QStringLiteral("#343d4d")));
    pal.setColor(QPalette::Midlight, QColor(QStringLiteral("#2c3442")));
    pal.setColor(QPalette::Mid, mid);
    pal.setColor(QPalette::Dark, QColor(QStringLiteral("#11151b")));
    pal.setColor(QPalette::Shadow, QColor(QStringLiteral("#0a0c10")));
    pal.setColor(QPalette::Highlight, highlight);
    pal.setColor(QPalette::HighlightedText, Qt::white);
    pal.setColor(QPalette::Link, link);
    pal.setColor(QPalette::LinkVisited, QColor(QStringLiteral("#a78bfa")));

    const QColor disabled(QStringLiteral("#647082"));
    pal.setColor(QPalette::Disabled, QPalette::WindowText, disabled);
    pal.setColor(QPalette::Disabled, QPalette::Text, disabled);
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, disabled);
  } else {
    const QColor window(QStringLiteral("#f5f7fa"));
    const QColor base(QStringLiteral("#ffffff"));
    const QColor alt_base(QStringLiteral("#f8fafc"));
    const QColor button(QStringLiteral("#ffffff"));
    const QColor text(QStringLiteral("#171c24"));
    const QColor muted(QStringLiteral("#647082"));
    const QColor mid(QStringLiteral("#d4dce6"));
    const QColor highlight(QStringLiteral("#2563eb"));
    const QColor link(QStringLiteral("#1d5fd6"));

    pal.setColor(QPalette::Window, window);
    pal.setColor(QPalette::WindowText, text);
    pal.setColor(QPalette::Base, base);
    pal.setColor(QPalette::AlternateBase, alt_base);
    pal.setColor(QPalette::ToolTipBase, QColor(QStringLiteral("#ffffff")));
    pal.setColor(QPalette::ToolTipText, text);
    pal.setColor(QPalette::Text, text);
    pal.setColor(QPalette::PlaceholderText, muted);
    pal.setColor(QPalette::Button, button);
    pal.setColor(QPalette::ButtonText, text);
    pal.setColor(QPalette::BrightText, Qt::white);
    pal.setColor(QPalette::Light, Qt::white);
    pal.setColor(QPalette::Midlight, QColor(QStringLiteral("#eef2f6")));
    pal.setColor(QPalette::Mid, mid);
    pal.setColor(QPalette::Dark, QColor(QStringLiteral("#9aa5b5")));
    pal.setColor(QPalette::Shadow, QColor(QStringLiteral("#7b8798")));
    pal.setColor(QPalette::Highlight, highlight);
    pal.setColor(QPalette::HighlightedText, Qt::white);
    pal.setColor(QPalette::Link, link);
    pal.setColor(QPalette::LinkVisited, QColor(QStringLiteral("#6d28d9")));

    const QColor disabled(QStringLiteral("#98a2b3"));
    pal.setColor(QPalette::Disabled, QPalette::WindowText, disabled);
    pal.setColor(QPalette::Disabled, QPalette::Text, disabled);
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, disabled);
  }
  return pal;
}

QString build_app_stylesheet(bool dark) {
  if (dark) {
    return QStringLiteral(R"(
QToolBar#view_toolbar {
  background: #1c212a;
  border-bottom: 1px solid #2e3645;
  padding: 5px 10px;
  spacing: 6px;
}
QToolBar#view_toolbar QLabel {
  color: #a9b4c6;
  font-weight: 600;
  padding: 0 2px;
}
QToolButton#edit_plan_button, QToolButton#my_plans_button, QToolButton#best_plan_button {
  background: #252c38;
  color: #eef2f8;
  border: 1px solid #414c60;
  border-radius: 6px;
  padding: 4px 12px;
  min-height: 20px;
  font-weight: 600;
}
QToolButton#edit_plan_button:hover, QToolButton#my_plans_button:hover, QToolButton#best_plan_button:hover {
  background: #2f3848;
  border-color: #5b6b86;
}
QToolButton#edit_plan_button:checked, QToolButton#my_plans_button:checked, QToolButton#best_plan_button:checked {
  background: #1e3a5f;
  color: #dbeafe;
  border: 1px solid #3b82f6;
}
QToolButton#edit_plan_button:checked:hover {
  background: #244673;
  border-color: #60a5fa;
}
QComboBox {
  background: #232a35;
  color: #eef2f8;
  border: 1px solid #3c4658;
  border-radius: 5px;
  padding: 3px 8px;
  min-height: 20px;
}
QComboBox:hover {
  border-color: #566580;
}
QComboBox:focus {
  border-color: #3b82f6;
}
QTabWidget::pane {
  border: 1px solid #2d3544;
  border-radius: 6px;
  background: #1a1f28;
  top: -1px;
}
QTabBar::tab {
  background: transparent;
  color: #9aa6b8;
  border: 1px solid transparent;
  border-bottom: none;
  border-top-left-radius: 6px;
  border-top-right-radius: 6px;
  padding: 6px 13px;
  margin-right: 2px;
  font-weight: 500;
}
QTabBar::tab:hover:!selected {
  color: #e2e8f0;
  background: #222834;
}
QTabBar::tab:selected {
  background: #1a1f28;
  color: #f8fafc;
  border-color: #2d3544;
  border-top: 2px solid #3b82f6;
  font-weight: 600;
}
QFrame#stale_rules_banner {
  background: #2e2512;
  border: 1px solid #7d5f1e;
  border-radius: 6px;
}
QFrame#stale_rules_banner QLabel {
  color: #fde68a;
}
QToolButton#stale_rules_dismiss {
  background: transparent;
  color: #fde68a;
  border: 1px solid transparent;
  border-radius: 4px;
  padding: 1px 6px;
  font-weight: 600;
}
QToolButton#stale_rules_dismiss:hover {
  background: #473818;
  border-color: #8c6b21;
}
QLabel#references_warnings_label {
  background: #2e2512;
  color: #fde68a;
  border: 1px solid #7d5f1e;
  border-radius: 6px;
  padding: 6px 8px;
}
QLabel#rules_badge[stale="true"] {
  background: #362a13;
  color: #fde68a;
  border: 1px solid #8c6b21;
  border-radius: 4px;
  padding: 1px 7px;
}
QLabel#rules_badge[stale="false"] {
  background: #222934;
  color: #cbd5e1;
  border: 1px solid #364152;
  border-radius: 4px;
  padding: 1px 7px;
}
QLabel#network_badge, QLabel#security_badge {
  color: #9aa6b8;
  padding: 1px 6px;
}
QStatusBar {
  background: #14181e;
  border-top: 1px solid #2a313f;
  color: #a9b4c6;
}
QStatusBar::item {
  border: none;
}
QFrame[kpiCard="true"] {
  background: #202631;
  border: 1px solid #303a4b;
  border-radius: 8px;
}
QLabel[kpiHeading="true"] {
  color: #94a3b8;
  font-size: 11px;
  font-weight: 600;
}
QLabel[mutedNote="true"] {
  color: #94a3b8;
}
QLabel#summary_best {
  background: #172e26;
  color: #bbf7d0;
  border: 1px solid #245c47;
  border-radius: 7px;
  padding: 8px 12px;
}
QPushButton[explainBtn="true"] {
  color: #60a5fa;
  border: 1px solid transparent;
  border-radius: 4px;
  padding: 2px 7px;
  font-weight: 500;
}
QPushButton[explainBtn="true"]:hover {
  background: #1e324d;
  border-color: #2f4f7a;
}
QTableView {
  background: #1b2029;
  alternate-background-color: #212733;
  color: #eef2f8;
  border: 1px solid #2d3544;
  border-radius: 6px;
  gridline-color: #2a3240;
  selection-background-color: #254b80;
  selection-color: #ffffff;
}
QTableView::item {
  padding: 4px 10px;
}
QHeaderView::section {
  background: #222936;
  color: #cbd5e1;
  border: none;
  border-bottom: 1px solid #374152;
  border-right: 1px solid #2b3342;
  padding: 6px 10px;
  font-weight: 600;
}
/* Modal dialogs sit on an elevated surface with a crisp border so their
   edges stand out against the darker main window behind them. */
QDialog {
  background-color: #252d3b;
  border: 2px solid #7c8ca8;
}
QMessageBox {
  background-color: #252d3b;
  border: 2px solid #7c8ca8;
}

/* Edit Plan and other modal dialogs: strong internal contrast on the
   elevated #252d3b dialog surface. */
QDialog QLabel {
  color: #f1f5fb;
}
QDialog QLabel:disabled {
  color: #9aa6b8;
}
QDialog QTabWidget::pane {
  background: #1c2431;
  border: 1px solid #6b7c99;
  border-radius: 6px;
  top: -1px;
}
QDialog QTabBar::tab {
  background: #2a3446;
  color: #d5deeb;
  border: 1px solid #5c6c86;
  border-bottom: none;
  border-top-left-radius: 6px;
  border-top-right-radius: 6px;
  padding: 6px 13px;
  margin-right: 2px;
  font-weight: 500;
}
QDialog QTabBar::tab:hover:!selected {
  background: #354258;
  color: #ffffff;
}
QDialog QTabBar::tab:selected {
  background: #1c2431;
  color: #ffffff;
  border-color: #8b9bb4;
  border-top: 2px solid #60a5fa;
  font-weight: 600;
}
QDialog QGroupBox {
  background: #202838;
  border: 1px solid #6b7c99;
  border-radius: 6px;
  margin-top: 12px;
  padding-top: 6px;
}
QDialog QGroupBox::title {
  subcontrol-origin: margin;
  subcontrol-position: top left;
  left: 10px;
  padding: 0 4px;
  color: #f8fafc;
  font-weight: 600;
}
QDialog QLineEdit, QDialog QPlainTextEdit, QDialog QTextEdit, QDialog QSpinBox,
QDialog QDoubleSpinBox, QDialog QDateEdit, QDialog QListWidget, QDialog QTableView,
QDialog QTextBrowser {
  background: #151a23;
  color: #f8fafc;
  border: 1px solid #8b9bb4;
  border-radius: 5px;
}
QDialog QComboBox {
  background: #151a23;
  color: #f8fafc;
  border: 1px solid #8b9bb4;
  border-radius: 5px;
}
QDialog QLineEdit:focus, QDialog QPlainTextEdit:focus, QDialog QComboBox:focus,
QDialog QSpinBox:focus, QDialog QDoubleSpinBox:focus, QDialog QListWidget:focus {
  border: 1px solid #60a5fa;
}
QDialog QLineEdit:disabled, QDialog QComboBox:disabled, QDialog QPlainTextEdit:disabled {
  color: #9aa6b8;
  border-color: #5c6a80;
  background: #1a202b;
}
QDialog QCheckBox {
  color: #f1f5fb;
}
QDialog QCheckBox::indicator, QListWidget#compare_plans_list::indicator {
  width: 14px;
  height: 14px;
  border: 1px solid #8b9bb4;
  background: #151a23;
  border-radius: 3px;
}
QDialog QCheckBox::indicator:checked, QListWidget#compare_plans_list::indicator:checked {
  background: #3b82f6;
  border-color: #93c5fd;
}
QDialog QPushButton {
  background: #323d50;
  color: #f8fafc;
  border: 1px solid #93a4c0;
  border-radius: 6px;
  padding: 4px 14px;
  min-height: 22px;
}
QDialog QPushButton:hover {
  background: #3d4a61;
  border-color: #b6c3d8;
}
QDialog QPushButton:default {
  background: #2563eb;
  color: #ffffff;
  border: 1px solid #93c5fd;
  font-weight: 600;
}
QDialog QPushButton:disabled {
  color: #9aa6b8;
  border-color: #5c6a80;
}
QLabel#error {
  background: #35181c;
  color: #fecdd3;
  border: 1px solid #7f1d1d;
  border-radius: 6px;
  padding: 8px 10px;
}
)");
  }

  return QStringLiteral(R"(
QToolBar#view_toolbar {
  background: #ffffff;
  border-bottom: 1px solid #dde3ec;
  padding: 5px 10px;
  spacing: 6px;
}
QToolBar#view_toolbar QLabel {
  color: #4b5565;
  font-weight: 600;
  padding: 0 2px;
}
QToolButton#edit_plan_button, QToolButton#my_plans_button, QToolButton#best_plan_button {
  background: #ffffff;
  color: #1f2937;
  border: 1px solid #c5cedb;
  border-radius: 6px;
  padding: 4px 12px;
  min-height: 20px;
  font-weight: 600;
}
QToolButton#edit_plan_button:hover, QToolButton#my_plans_button:hover, QToolButton#best_plan_button:hover {
  background: #f1f5f9;
  border-color: #9aa8bc;
}
QToolButton#edit_plan_button:checked, QToolButton#my_plans_button:checked, QToolButton#best_plan_button:checked {
  background: #eff6ff;
  color: #1d4ed8;
  border: 1px solid #2563eb;
}
QToolButton#edit_plan_button:checked:hover {
  background: #dbeafe;
  border-color: #1d4ed8;
}
QComboBox {
  background: #ffffff;
  color: #171c24;
  border: 1px solid #c9d2df;
  border-radius: 5px;
  padding: 3px 8px;
  min-height: 20px;
}
QComboBox:hover {
  border-color: #9aa8bc;
}
QComboBox:focus {
  border-color: #2563eb;
}
QTabWidget::pane {
  border: 1px solid #d9e0ea;
  border-radius: 6px;
  background: #ffffff;
  top: -1px;
}
QTabBar::tab {
  background: transparent;
  color: #526072;
  border: 1px solid transparent;
  border-bottom: none;
  border-top-left-radius: 6px;
  border-top-right-radius: 6px;
  padding: 6px 13px;
  margin-right: 2px;
  font-weight: 500;
}
QTabBar::tab:hover:!selected {
  color: #171c24;
  background: #eaeff5;
}
QTabBar::tab:selected {
  background: #ffffff;
  color: #111827;
  border-color: #d9e0ea;
  border-top: 2px solid #2563eb;
  font-weight: 600;
}
QFrame#stale_rules_banner {
  background: #fef8e6;
  border: 1px solid #e6c25b;
  border-radius: 6px;
}
QFrame#stale_rules_banner QLabel {
  color: #5c3c00;
}
QToolButton#stale_rules_dismiss {
  background: transparent;
  color: #7c5200;
  border: 1px solid transparent;
  border-radius: 4px;
  padding: 1px 6px;
  font-weight: 600;
}
QToolButton#stale_rules_dismiss:hover {
  background: #fae8b6;
  border-color: #d9b044;
}
QLabel#references_warnings_label {
  background: #fef8e6;
  color: #5c3c00;
  border: 1px solid #e6c25b;
  border-radius: 6px;
  padding: 6px 8px;
}
QLabel#rules_badge[stale="true"] {
  background: #fef3c7;
  color: #78350f;
  border: 1px solid #e6c25b;
  border-radius: 4px;
  padding: 1px 7px;
}
QLabel#rules_badge[stale="false"] {
  background: #edf1f7;
  color: #334155;
  border: 1px solid #d4dce6;
  border-radius: 4px;
  padding: 1px 7px;
}
QLabel#network_badge, QLabel#security_badge {
  color: #526072;
  padding: 1px 6px;
}
QStatusBar {
  background: #f0f3f7;
  border-top: 1px solid #dde3ec;
  color: #475569;
}
QStatusBar::item {
  border: none;
}
QFrame[kpiCard="true"] {
  background: #ffffff;
  border: 1px solid #dde4ee;
  border-radius: 8px;
}
QLabel[kpiHeading="true"] {
  color: #5b6778;
  font-size: 11px;
  font-weight: 600;
}
QLabel[mutedNote="true"] {
  color: #5b6778;
}
QLabel#summary_best {
  background: #ecfdf5;
  color: #14532d;
  border: 1px solid #86efac;
  border-radius: 7px;
  padding: 8px 12px;
}
QPushButton[explainBtn="true"] {
  color: #1d5fd6;
  border: 1px solid transparent;
  border-radius: 4px;
  padding: 2px 7px;
  font-weight: 500;
}
QPushButton[explainBtn="true"]:hover {
  background: #eff6ff;
  border-color: #bfdbfe;
}
QTableView {
  background: #ffffff;
  alternate-background-color: #f8fafc;
  color: #171c24;
  border: 1px solid #dde4ee;
  border-radius: 6px;
  gridline-color: #edf1f6;
  selection-background-color: #dbeafe;
  selection-color: #111827;
}
QTableView::item {
  padding: 4px 10px;
}
QHeaderView::section {
  background: #f3f6fa;
  color: #334155;
  border: none;
  border-bottom: 1px solid #d4dce6;
  border-right: 1px solid #e5eaf1;
  padding: 6px 10px;
  font-weight: 600;
}
/* Modal dialogs: a clean white elevated surface with a visible border
   against the light main window behind them. */
QDialog {
  background-color: #ffffff;
  border: 1px solid #8a97ab;
}
QMessageBox {
  background-color: #ffffff;
  border: 1px solid #8a97ab;
}

/* Edit Plan and other modal dialogs: strong internal contrast on the
   white dialog surface. */
QDialog QLabel {
  color: #171c24;
}
QDialog QLabel:disabled {
  color: #6b7686;
}
QDialog QTabWidget::pane {
  background: #f8fafc;
  border: 1px solid #8a97ab;
  border-radius: 6px;
  top: -1px;
}
QDialog QTabBar::tab {
  background: #e8edf4;
  color: #3b4656;
  border: 1px solid #a9b5c6;
  border-bottom: none;
  border-top-left-radius: 6px;
  border-top-right-radius: 6px;
  padding: 6px 13px;
  margin-right: 2px;
  font-weight: 500;
}
QDialog QTabBar::tab:hover:!selected {
  background: #dde5ef;
  color: #171c24;
}
QDialog QTabBar::tab:selected {
  background: #f8fafc;
  color: #0f172a;
  border-color: #8a97ab;
  border-top: 2px solid #2563eb;
  font-weight: 600;
}
QDialog QGroupBox {
  background: #f8fafc;
  border: 1px solid #8a97ab;
  border-radius: 6px;
  margin-top: 12px;
  padding-top: 6px;
}
QDialog QGroupBox::title {
  subcontrol-origin: margin;
  subcontrol-position: top left;
  left: 10px;
  padding: 0 4px;
  color: #0f172a;
  font-weight: 600;
}
QDialog QLineEdit, QDialog QPlainTextEdit, QDialog QTextEdit, QDialog QSpinBox,
QDialog QDoubleSpinBox, QDialog QDateEdit, QDialog QListWidget, QDialog QTableView,
QDialog QTextBrowser {
  background: #ffffff;
  color: #171c24;
  border: 1px solid #7b8798;
  border-radius: 5px;
}
QDialog QComboBox {
  background: #ffffff;
  color: #171c24;
  border: 1px solid #7b8798;
  border-radius: 5px;
}
QDialog QLineEdit:focus, QDialog QPlainTextEdit:focus, QDialog QComboBox:focus,
QDialog QSpinBox:focus, QDialog QDoubleSpinBox:focus, QDialog QListWidget:focus {
  border: 1px solid #2563eb;
}
QDialog QLineEdit:disabled, QDialog QComboBox:disabled, QDialog QPlainTextEdit:disabled {
  color: #6b7686;
  border-color: #b4bdca;
  background: #f1f4f8;
}
QDialog QCheckBox {
  color: #171c24;
}
QDialog QCheckBox::indicator, QListWidget#compare_plans_list::indicator {
  width: 14px;
  height: 14px;
  border: 1px solid #7b8798;
  background: #ffffff;
  border-radius: 3px;
}
QDialog QCheckBox::indicator:checked, QListWidget#compare_plans_list::indicator:checked {
  background: #2563eb;
  border-color: #1d4ed8;
}
QDialog QPushButton {
  background: #ffffff;
  color: #171c24;
  border: 1px solid #7b8798;
  border-radius: 6px;
  padding: 4px 14px;
  min-height: 22px;
}
QDialog QPushButton:hover {
  background: #eef2f7;
  border-color: #5b6778;
}
QDialog QPushButton:default {
  background: #2563eb;
  color: #ffffff;
  border: 1px solid #1d4ed8;
  font-weight: 600;
}
QDialog QPushButton:disabled {
  color: #8a94a3;
  border-color: #c5cedb;
}
QLabel#error {
  background: #fef2f2;
  color: #991b1b;
  border: 1px solid #fca5a5;
  border-radius: 6px;
  padding: 8px 10px;
}
)");
}

bool apply_app_theme(ThemeMode mode) {
  // Capture the startup/system palette before any override.
  (void)system_theme_palette();
  const bool dark = resolve_dark_mode(mode);
  if (auto* app = qobject_cast<QApplication*>(QCoreApplication::instance())) {
    if (QStyle* fusion = QStyleFactory::create(QStringLiteral("Fusion"))) {
      app->setStyle(fusion);
    }
    app->setPalette(build_theme_palette(dark));
    app->setStyleSheet(build_app_stylesheet(dark));
    for (QWidget* w : app->allWidgets()) {
      w->update();
    }
  }
  return dark;
}

ChartTheme chart_theme(bool dark) {
  if (dark) {
    return ChartTheme{
        QColor(QStringLiteral("#191919")),      // surface
        QColor(QStringLiteral("#2f3848")),      // card_border
        QColor(QStringLiteral("#eef2f8")),      // primary
        QColor(QStringLiteral("#94a3b8")),      // secondary
        QColor(QStringLiteral("#2b3342")),      // grid
        QColor(QStringLiteral("#475569")),      // axis
        QColor(255, 255, 255, 16),              // wash
        QColor(QStringLiteral("#252c38")),      // tooltip_bg
        QColor(QStringLiteral("#4b5870")),      // tooltip_border
        QColor(0, 0, 0, 90),                    // tooltip_shadow
        {
            QColor(QStringLiteral("#338ced")),  // 0: Traditional / Federal (blue)
            QColor(QStringLiteral("#f27c44")),  // 1: Roth / State (coral-orange)
            QColor(QStringLiteral("#22c49e")),  // 2: Brokerage / IRMAA (emerald-teal)
            QColor(QStringLiteral("#eab308")),  // 3: Cash (warm gold)
        },
    };
  }
  return ChartTheme{
      QColor(QStringLiteral("#ffffff")),      // surface
      QColor(QStringLiteral("#dde4ee")),      // card_border
      QColor(QStringLiteral("#171c24")),      // primary
      QColor(QStringLiteral("#5b6778")),      // secondary
      QColor(QStringLiteral("#e8edf4")),      // grid
      QColor(QStringLiteral("#c2ccd9")),      // axis
      QColor(37, 99, 235, 14),                // wash
      QColor(QStringLiteral("#ffffff")),      // tooltip_bg
      QColor(QStringLiteral("#c5cedb")),      // tooltip_border
      QColor(15, 23, 42, 24),                 // tooltip_shadow
      {
          QColor(QStringLiteral("#257de0")),  // 0: Traditional / Federal (blue)
          QColor(QStringLiteral("#f06c2e")),  // 1: Roth / State (coral-orange)
          QColor(QStringLiteral("#0e9f7e")),  // 2: Brokerage / IRMAA (emerald-teal)
          QColor(QStringLiteral("#e6a100")),  // 3: Cash (warm gold)
      },
  };
}

}  // namespace retiretier::app
