#include "main_window.hpp"
#include "pdf_report.hpp"
#include "retiretier/heir_estate.hpp"

#include <algorithm>

#include <QAction>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QScreen>
#include <QScrollArea>
#include <QSlider>
#include <QScrollBar>
#include <QPainter>
#include <QProgressBar>
#include <QStyle>
#include <QStyleOption>
#include <QPushButton>
#include <QSettings>
#include <QSortFilterProxyModel>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTableView>
#include <QTime>
#include <QToolTip>
#include <QToolBar>
#include <QToolButton>
#include <QHelpEvent>
#include <QVBoxLayout>
#include <limits>

#include <QActionGroup>
#include <QApplication>
#include <QEvent>
#include <QGuiApplication>
#include <QShowEvent>
#include <QLineEdit>
#include <QTimer>

#include "format.hpp"
#include "labels.hpp"
#include "new_plan_dialog.hpp"
#include "passphrase_dialog.hpp"
#include "help_dialog.hpp"
#include "plan_checklist.hpp"
#include "plan_library_dialog.hpp"
#include "snapshots_dialog.hpp"
#include "privacy_dialog.hpp"
#include "retiretier/report.hpp"
#include "retiretier/sankey.hpp"
#include "retiretier/version.hpp"

namespace retiretier::app {

namespace {

QLabel* make_label(QWidget* parent, const QString& text = {}) {
  auto* l = new QLabel(text, parent);
  l->setTextInteractionFlags(Qt::TextSelectableByMouse);
  l->setWordWrap(true);
  return l;
}

QTableView* make_table(QWidget* parent, QSortFilterProxyModel* proxy) {
  auto* view = new QTableView(parent);
  proxy->setSortRole(kRawRole);
  view->setModel(proxy);
  view->setSortingEnabled(true);
  view->sortByColumn(-1, Qt::AscendingOrder);  // file order until a header is clicked
  view->setAlternatingRowColors(true);
  view->setShowGrid(false);
  view->setFrameShape(QFrame::StyledPanel);
  view->setSelectionBehavior(QAbstractItemView::SelectRows);
  view->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  view->horizontalHeader()->setHighlightSections(false);
  view->verticalHeader()->setVisible(false);
  view->verticalHeader()->setDefaultSectionSize(30);
  return view;
}

QString filing_status_label(FilingStatus s) {
  switch (s) {
    case FilingStatus::Single:
      return MainWindow::tr("Single");
    case FilingStatus::MarriedJoint:
      return MainWindow::tr("Married filing jointly");
    case FilingStatus::MarriedSeparate:
      return MainWindow::tr("Married filing separately");
    case FilingStatus::HeadOfHousehold:
      return MainWindow::tr("Head of household");
    case FilingStatus::QualifyingSurvivingSpouse:
      return MainWindow::tr("Qualifying surviving spouse");
  }
  return QString::fromStdString(status_key(s));
}


// A status-bar label that never asks for the width of its text: it shrinks with
// the window and draws its text elided ("...") when it does not fit. text()
// keeps the full text. Unless a tooltip was set explicitly, hovering shows the
// full text.
class ElidedLabel : public QLabel {
 public:
  explicit ElidedLabel(QWidget* parent = nullptr) : QLabel(parent) {
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  }

  QSize minimumSizeHint() const override {
    const QSize m = QLabel::minimumSizeHint();
    return {std::min(m.width(), kMinWidth), m.height()};
  }

 protected:
  bool event(QEvent* event) override {
    // Show the full text on hover, unless the label has a tooltip of its own
    // (the rules badge explains why the rules are stale).
    if (event->type() == QEvent::ToolTip && toolTip().isEmpty() && !text().isEmpty()) {
      QToolTip::showText(static_cast<QHelpEvent*>(event)->globalPos(), text(), this);
      return true;
    }
    return QLabel::event(event);
  }

  void paintEvent(QPaintEvent* event) override {
    // Never change the label's text while painting: QLabel::setText() schedules
    // another repaint (and a layout update), so swapping the text for the
    // elided version and back inside paintEvent() repaints forever and pins
    // the GUI thread at 100% CPU. When the text does not fit, draw the frame
    // and background here and then draw the elided text with QPainter.
    const QString full = text();
    const QRect cr = contentsRect();
    QRect text_rect = cr.adjusted(margin(), margin(), -margin(), -margin());
    const int ind = indent();
    if (ind > 0) {
      if (alignment() & Qt::AlignRight) {
        text_rect.adjust(0, 0, -ind, 0);
      } else {
        text_rect.adjust(ind, 0, 0, 0);
      }
    }
    const QString shown = fontMetrics().elidedText(full, Qt::ElideRight, text_rect.width());
    if (shown == full || textFormat() == Qt::RichText) {
      QLabel::paintEvent(event);
      return;
    }

    QPainter painter(this);
    // Background (including any style sheet) and frame, as QLabel draws them.
    QStyleOption opt;
    opt.initFrom(this);
    style()->drawPrimitive(QStyle::PE_Widget, &opt, &painter, this);
    if (frameShape() != QFrame::NoFrame) drawFrame(&painter);
    painter.setPen(palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled,
                                   foregroundRole()));
    const int align = static_cast<int>(QStyle::visualAlignment(layoutDirection(), alignment()));
    painter.drawText(text_rect, align | Qt::TextSingleLine, shown);
  }

 private:
  static constexpr int kMinWidth = 24;
};

// A wrapping label that carries a check box's long caption, so the check box
// itself stays narrow. Clicking the caption toggles the check box.
class CheckBoxCaption : public QLabel {
 public:
  CheckBoxCaption(QCheckBox* box, const QString& text) : QLabel(text, box->parentWidget()), box_(box) {
    setWordWrap(true);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    setBuddy(box);
  }

  QSize minimumSizeHint() const override {
    const QSize m = QLabel::minimumSizeHint();
    return {std::min(m.width(), 120), m.height()};
  }

 protected:
  void mouseReleaseEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton && box_->isEnabled()) box_->toggle();
    QLabel::mouseReleaseEvent(event);
  }

 private:
  QCheckBox* box_;
};

// Moves a check box's long caption into a wrapping label beside it and returns
// a row widget holding both.
QWidget* wrapping_checkbox_row(QCheckBox* box, QWidget* parent) {
  auto* row = new QWidget(parent);
  auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(6);
  auto* caption = new CheckBoxCaption(box, box->text());
  box->setAccessibleName(box->text());
  box->setText(QString());
  layout->addWidget(box, 0, Qt::AlignTop);
  layout->addWidget(caption, 1);
  return row;
}

// What a tab shows before its first run: a button that turns `toggle` on.
QWidget* run_button_row(const QString& text, const QString& name, QCheckBox* toggle, QWidget* parent) {
  auto* page = new QWidget(parent);
  auto* layout = new QVBoxLayout(page);
  layout->setContentsMargins(0, 8, 0, 0);
  auto* run = new QPushButton(text, page);
  run->setObjectName(name);
  run->setMinimumSize(190, 38);
  layout->addWidget(run, 0, Qt::AlignLeft);
  layout->addStretch(1);
  QObject::connect(run, &QPushButton::clicked, toggle, [toggle] { toggle->setChecked(true); });
  return page;
}

}  // namespace

MainWindow::MainWindow(const QString& rules_dir, QWidget* parent)
    : QMainWindow(parent),
      session_(rules_dir),
      returns_file_(default_returns_file(QCoreApplication::applicationDirPath())),
      keychain_(create_os_keychain_store()) {
  load_privacy_policy();
  setWindowTitle(QStringLiteral("RetireTier"));
  resize(1280, 780);
  fit_to_screen();

#ifndef Q_OS_MACOS
  // Some Linux desktops advertise a global menu they never show; keep it in the window.
  menuBar()->setNativeMenuBar(false);
#endif
  auto* file = menuBar()->addMenu(tr("&File"));
  auto* new_action = file->addAction(tr("&New plan…"), this, [this] { new_plan_dialog(); });
  new_action->setObjectName(QStringLiteral("action_new_plan"));
  new_action->setShortcut(QKeySequence::New);
  auto* my_plans_action = file->addAction(tr("&My Plans…"), this, [this] { my_plans_dialog(); });
  my_plans_action->setObjectName(QStringLiteral("action_my_plans"));
  my_plans_action->setIconText(tr("My Plans…"));
  my_plans_action->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_M));
  my_plans_action->setToolTip(tr("Find, open and organize your plans (Ctrl+M)."));
  auto* compare_action = file->addAction(tr("&Compare Plans…"), this, [this] { compare_plans_dialog(); });
  compare_action->setObjectName(QStringLiteral("action_compare_plans"));
  compare_action->setToolTip(tr("See plans from different files side by side."));
  auto* open_action = file->addAction(tr("&Open plan…"), this, [this] { choose_file(); });
  open_action->setShortcut(QKeySequence::Open);
  auto* save_action = file->addAction(tr("&Save"), this, [this] { editor_->commit_pending(); });
  save_action->setShortcut(QKeySequence::Save);
  auto* save_as_action = file->addAction(tr("Save &As…"), this, [this] { save_as(); });
  save_as_action->setShortcut(QKeySequence::SaveAs);
  snapshots_action_ = file->addAction(tr("S&napshots…"), this, [this] { snapshots_dialog(); });
  snapshots_action_->setObjectName(QStringLiteral("action_snapshots"));
  snapshots_action_->setToolTip(tr("Keep a dated copy of the plan, or go back to one."));
  snapshots_action_->setEnabled(false);
  save_encrypted_action_ = file->addAction(tr("Save &Encrypted…"), this, [this] { save_encrypted_dialog(); });
  save_encrypted_action_->setEnabled(false);
  create_backup_action_ = file->addAction(tr("Create Encrypted &Backup…"), this, [this] { create_backup_dialog(); });
  create_backup_action_->setEnabled(false);
  export_report_action_ = file->addAction(tr("Export HTML &Report…"), this, [this] { export_report_dialog(false); });
  export_report_action_->setEnabled(false);
  export_encrypted_report_action_ =
      file->addAction(tr("Export Encrypted HTML Report…"), this, [this] { export_report_dialog(true); });
  export_encrypted_report_action_->setEnabled(false);
  export_pdf_action_ = file->addAction(tr("Export &PDF Report…"), this, [this] { export_pdf_dialog(); });
  export_pdf_action_->setEnabled(false);
  file->addSeparator();
  change_passphrase_action_ = file->addAction(tr("Change &Passphrase…"), this, [this] { change_passphrase_dialog(); });
  change_passphrase_action_->setEnabled(false);
  forget_keychain_action_ = file->addAction(tr("&Forget Saved Passphrase"), this, [this] {
    QString msg;
    forget_saved_passphrase(&msg);
    if (!msg.isEmpty()) status_->setText(msg);
  });
  forget_keychain_action_->setEnabled(false);
  lock_now_action_ = file->addAction(tr("&Lock Plan Now"), this, [this] { lock_plan(tr("Plan locked.")); });
  lock_now_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_L));
  lock_now_action_->setEnabled(false);
  auto* auto_lock_menu = file->addMenu(tr("Auto-&Lock Timeout"));
  auto_lock_group_ = new QActionGroup(this);
  auto_lock_group_->setExclusive(true);
  auto_lock_minutes_ = QSettings().value(QStringLiteral("auto_lock_minutes"), 15).toInt();
  for (const int mins : {0, 5, 15, 30, 60}) {
    const QString label = mins == 0 ? tr("Off") : tr("%1 minutes").arg(mins);
    QAction* act = auto_lock_menu->addAction(label, this, [this, mins] { set_auto_lock_minutes(mins); });
    act->setCheckable(true);
    act->setData(mins);
    act->setChecked(mins == auto_lock_minutes_);
    auto_lock_group_->addAction(act);
  }
  file->addSeparator();
  auto* reload = file->addAction(tr("&Run again"), this, [this] { session_.rerun(); });
  reload->setShortcut(QKeySequence::Refresh);
  file->addAction(tr("Rules &folder…"), this, [this] { choose_rules(); });
  file->addAction(tr("Pri&vacy Preferences…"), this, [this] { privacy_preferences_dialog(); });
  file->addSeparator();
  auto* quit = file->addAction(tr("&Quit"), this, [this] { close(); });
  quit->setShortcut(QKeySequence::Quit);

  auto* edit_menu = menuBar()->addMenu(tr("&Edit"));
  auto* undo = edit_menu->addAction(tr("&Undo change to the plan"), this, [this] { editor_->undo(); });
  undo->setShortcut(QKeySequence::Undo);
  auto* redo = edit_menu->addAction(tr("&Redo change to the plan"), this, [this] { editor_->redo(); });
  redo->setShortcut(QKeySequence::Redo);
  undo->setEnabled(false);
  redo->setEnabled(false);
  auto* revert = edit_menu->addAction(tr("Re&vert unsaved edits"), this, [this] { editor_->revert_pending(); });
  revert->setEnabled(false);

  auto* view_menu = menuBar()->addMenu(tr("&View"));
  auto* appearance_menu = view_menu->addMenu(tr("&Appearance"));
  theme_group_ = new QActionGroup(this);
  theme_group_->setExclusive(true);
  theme_system_action_ = appearance_menu->addAction(tr("&System"), this, [this] { set_theme_mode(ThemeMode::System); });
  theme_system_action_->setObjectName(QStringLiteral("action_theme_system"));
  theme_system_action_->setCheckable(true);
  theme_light_action_ = appearance_menu->addAction(tr("&Light"), this, [this] { set_theme_mode(ThemeMode::Light); });
  theme_light_action_->setObjectName(QStringLiteral("action_theme_light"));
  theme_light_action_->setCheckable(true);
  theme_dark_action_ = appearance_menu->addAction(tr("&Dark"), this, [this] { set_theme_mode(ThemeMode::Dark); });
  theme_dark_action_->setObjectName(QStringLiteral("action_theme_dark"));
  theme_dark_action_->setCheckable(true);
  for (QAction* act : {theme_system_action_, theme_light_action_, theme_dark_action_}) {
    theme_group_->addAction(act);
  }
  theme_mode_ = load_theme_mode();
  dark_theme_ = apply_app_theme(theme_mode_);
  if (QAction* active = theme_action(theme_mode_)) active->setChecked(true);

  auto* help_menu = menuBar()->addMenu(tr("&Help"));
  auto* guide_action = help_menu->addAction(tr("User &Guide"), this, [this] { show_help(QStringLiteral("guide.md")); });
  guide_action->setObjectName(QStringLiteral("action_guide"));
  guide_action->setShortcut(QKeySequence::HelpContents);
  guide_action->setToolTip(tr("How to use RetireTier, step by step."));
  auto* glossary_action =
      help_menu->addAction(tr("G&lossary"), this, [this] { show_help(QStringLiteral("glossary.md")); });
  glossary_action->setObjectName(QStringLiteral("action_glossary"));
  glossary_action->setToolTip(tr("What words such as IRMAA, MAGI and QCD mean."));
  auto* checklist_action =
      help_menu->addAction(tr("&What You'll Need for a Plan…"), this, [this] { ChecklistDialog(this).exec(); });
  checklist_action->setObjectName(QStringLiteral("action_checklist"));
  checklist_action->setToolTip(tr("A checklist of what to have at hand and which document shows it."));
  check_for_updates_action_ = help_menu->addAction(
      tr("Check for &Updates…"), this, [this] { check_for_updates_dialog(); });
  check_for_updates_action_->setObjectName(QStringLiteral("action_check_for_updates"));
  help_menu->addSeparator();
  help_menu->addAction(tr("&About RetireTier"), this, [this] { about_dialog(); });

  auto* bar = addToolBar(tr("View"));
  bar->setObjectName(QStringLiteral("view_toolbar"));
  bar->setMovable(false);
  bar->setFloatable(false);
  auto* my_plans_button = new QToolButton(bar);
  my_plans_button->setObjectName(QStringLiteral("my_plans_button"));
  my_plans_button->setDefaultAction(my_plans_action);
  my_plans_button->setToolButtonStyle(Qt::ToolButtonTextOnly);
  my_plans_button->setCursor(Qt::PointingHandCursor);
  bar->addWidget(my_plans_button);
  auto* spacer0 = new QWidget(bar);
  spacer0->setFixedWidth(12);
  bar->addWidget(spacer0);
  bar->addWidget(new QLabel(tr("Plan"), bar));
  plan_picker_ = new QComboBox(bar);
  plan_picker_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
  plan_picker_->setToolTip(tr("The plan the summary and year-by-year tabs show"));
  bar->addWidget(plan_picker_);
  auto* spacer1 = new QWidget(bar);
  spacer1->setFixedWidth(10);
  bar->addWidget(spacer1);
  bar->addWidget(new QLabel(tr("Dollars"), bar));
  units_picker_ = new QComboBox(bar);
  units_picker_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
  bar->addWidget(units_picker_);
  auto* spacer2 = new QWidget(bar);
  spacer2->setFixedWidth(12);
  bar->addWidget(spacer2);
  best_plan_action_ = new QAction(tr("Find my best plan"), this);
  best_plan_action_->setObjectName(QStringLiteral("action_best_plan"));
  best_plan_action_->setToolTip(tr("Search Social Security ages, Roth conversions and withdrawals together for the best plan."));
  best_plan_action_->setEnabled(false);
  auto* best_button = new QToolButton(bar);
  best_button->setObjectName(QStringLiteral("best_plan_button"));
  best_button->setDefaultAction(best_plan_action_);
  best_button->setToolButtonStyle(Qt::ToolButtonTextOnly);
  best_button->setCursor(Qt::PointingHandCursor);
  bar->addWidget(best_button);
  connect(best_plan_action_, &QAction::triggered, this, [this] {
    tabs_->setCurrentWidget(best_plan_page_);
    if (!best_plan_page_->result() || best_plan_page_->out_of_date()) best_plan_page_->start();
  });
  connect(plan_picker_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { show_selection(); });
  connect(units_picker_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { show_selection(); });

  auto* central = new QWidget(this);
  auto* layout = new QVBoxLayout(central);
  error_ = make_label(central);
  error_->setObjectName(QStringLiteral("error"));
  error_->setFrameShape(QFrame::StyledPanel);
  error_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
  error_->hide();
  layout->addWidget(error_);
  empty_ = new QWidget(central);
  empty_->setObjectName(QStringLiteral("welcome_page"));
  {
    auto* outer = new QVBoxLayout(empty_);
    outer->addStretch(1);
    auto* title = make_label(empty_, tr("Welcome to RetireTier"));
    QFont tf = title->font();
    tf.setPointSizeF(tf.pointSizeF() * 1.8);
    tf.setBold(true);
    title->setFont(tf);
    title->setAlignment(Qt::AlignCenter);
    outer->addWidget(title);
    auto* about = make_label(empty_, tr("See your retirement year by year: taxes, Medicare surcharges, withdrawals "
                                        "and what is left, and compare strategies side by side."));
    about->setAlignment(Qt::AlignCenter);
    outer->addWidget(about);
    outer->addSpacing(14);
    auto* row = new QHBoxLayout();
    row->setSpacing(10);
    row->addStretch(1);
    const auto button = [&](const QString& text, const QString& name, const QString& tip, auto action) {
      auto* b = new QPushButton(text, empty_);
      b->setObjectName(name);
      b->setToolTip(tip);
      b->setMinimumSize(140, 38);
      connect(b, &QPushButton::clicked, this, action);
      row->addWidget(b);
    };
    button(tr("New plan…"), QStringLiteral("welcome_new"), tr("Answer a few questions to make a plan."),
           [this] { new_plan_dialog(); });
    button(tr("My Plans…"), QStringLiteral("welcome_plans"), tr("Open one of your plans, or a file from elsewhere."),
           [this] { my_plans_dialog(); });
    button(tr("Try an example"), QStringLiteral("welcome_example"),
           tr("Open a made-up couple's plan to look around. It is your own copy: change anything."), [this] {
             QString error;
             if (!open_example(&error)) failed(error);
           });
    row->addStretch(1);
    outer->addLayout(row);
    outer->addSpacing(14);
    auto* privacy = make_label(empty_, tr("Your plan stays in a file on this computer."));
    privacy->setProperty("mutedNote", true);
    privacy->setAlignment(Qt::AlignCenter);
    outer->addWidget(privacy);
    outer->addStretch(1);
  }
  layout->addWidget(empty_, 1);

  lock_panel_ = new QWidget(central);
  {
    auto* lock_outer = new QVBoxLayout(lock_panel_);
    lock_outer->addStretch(1);
    auto* box = new QFrame(lock_panel_);
    box->setFrameShape(QFrame::StyledPanel);
    box->setMaximumWidth(420);
    auto* box_layout = new QVBoxLayout(box);
    box_layout->setSpacing(10);
    lock_reason_label_ = make_label(box, tr("Plan locked."));
    QFont lf = lock_reason_label_->font();
    lf.setPointSizeF(lf.pointSizeF() * 1.15);
    lf.setBold(true);
    lock_reason_label_->setFont(lf);
    box_layout->addWidget(lock_reason_label_);
    auto* hint = make_label(box, tr("In-memory plan data and keys have been cleared. Enter your passphrase to unlock."));
    box_layout->addWidget(hint);
    unlock_error_ = make_label(box);
    unlock_error_->setStyleSheet(QStringLiteral("QLabel { color: #b00020; }"));
    unlock_error_->hide();
    box_layout->addWidget(unlock_error_);
    unlock_input_ = new QLineEdit(box);
    unlock_input_->setEchoMode(QLineEdit::Password);
    unlock_input_->setPlaceholderText(tr("Passphrase"));
    connect(unlock_input_, &QLineEdit::returnPressed, this, [this] { try_unlock_from_panel(); });
    box_layout->addWidget(unlock_input_);
    auto* unlock_btn = new QPushButton(tr("Unlock"), box);
    connect(unlock_btn, &QPushButton::clicked, this, [this] { try_unlock_from_panel(); });
    box_layout->addWidget(unlock_btn);
    unlock_keychain_button_ = new QPushButton(tr("Unlock with OS Keychain"), box);
    unlock_keychain_button_->hide();
    connect(unlock_keychain_button_, &QPushButton::clicked, this, [this] { unlock_with_keychain(); });
    box_layout->addWidget(unlock_keychain_button_);
    auto* hcenter = new QHBoxLayout();
    hcenter->addStretch(1);
    hcenter->addWidget(box);
    hcenter->addStretch(1);
    lock_outer->addLayout(hcenter);
    lock_outer->addStretch(1);
  }
  lock_panel_->hide();
  layout->addWidget(lock_panel_, 1);

  stale_rules_banner_ = new QFrame(central);
  stale_rules_banner_->setObjectName(QStringLiteral("stale_rules_banner"));
  stale_rules_banner_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Maximum);
  {
    auto* sb_layout = new QHBoxLayout(stale_rules_banner_);
    sb_layout->setContentsMargins(10, 5, 8, 5);
    sb_layout->setSpacing(8);
    auto* icon_lbl = new QLabel(QString::fromUtf8("\xE2\x9A\xA0"), stale_rules_banner_);
    icon_lbl->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    sb_layout->addWidget(icon_lbl, 0, Qt::AlignVCenter);
    stale_rules_label_ = new ElidedLabel(stale_rules_banner_);
    stale_rules_label_->setWordWrap(false);
    sb_layout->addWidget(stale_rules_label_, 1, Qt::AlignVCenter);
    auto* jump_refs = new QLabel(QStringLiteral("<a href=\"#refs\">%1</a>").arg(tr("View References")),
                                 stale_rules_banner_);
    jump_refs->setObjectName(QStringLiteral("stale_rules_view_references"));
    jump_refs->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    connect(jump_refs, &QLabel::linkActivated, this, [this](const QString&) {
      if (tabs_ && references_view_) {
        tabs_->show();
        tabs_->setCurrentWidget(references_view_);
      }
    });
    sb_layout->addWidget(jump_refs, 0, Qt::AlignVCenter);
    stale_rules_dismiss_ = new QToolButton(stale_rules_banner_);
    stale_rules_dismiss_->setObjectName(QStringLiteral("stale_rules_dismiss"));
    stale_rules_dismiss_->setText(QString::fromUtf8("\xC3\x97"));
    stale_rules_dismiss_->setToolTip(tr("Dismiss warning"));
    stale_rules_dismiss_->setAccessibleName(tr("Dismiss stale rules warning"));
    stale_rules_dismiss_->setCursor(Qt::PointingHandCursor);
    stale_rules_dismiss_->setAutoRaise(true);
    connect(stale_rules_dismiss_, &QToolButton::clicked, this, [this] {
      stale_rules_dismissed_ = true;
      stale_rules_banner_->hide();
    });
    sb_layout->addWidget(stale_rules_dismiss_, 0, Qt::AlignVCenter);
  }
  stale_rules_banner_->hide();
  layout->addWidget(stale_rules_banner_);

  tabs_ = new QTabWidget(central);
  layout->addWidget(tabs_, 1);
  tabs_->hide();

  // Summary.
  summary_page_ = new QWidget(tabs_);
  auto* summary_outer = new QVBoxLayout(summary_page_);
  summary_outer->setContentsMargins(0, 0, 0, 0);
  auto* summary_scroll = new QScrollArea(summary_page_);
  summary_scroll->setFrameShape(QFrame::NoFrame);
  summary_scroll->setWidgetResizable(true);
  auto* summary_body = new QWidget(summary_scroll);
  auto* summary_layout = new QVBoxLayout(summary_body);
  summary_layout->setContentsMargins(18, 16, 18, 18);
  summary_layout->setSpacing(12);

  summary_title_ = make_label(summary_body);
  summary_title_->setObjectName(QStringLiteral("summary_title"));
  QFont big = summary_title_->font();
  big.setPointSizeF(big.pointSizeF() * 1.35);
  big.setBold(true);
  summary_title_->setFont(big);
  summary_layout->addWidget(summary_title_);

  summary_units_ = make_label(summary_body);
  summary_units_->setProperty("mutedNote", true);
  summary_layout->addWidget(summary_units_);

  summary_own_note_ = make_label(summary_body);
  summary_own_note_->setObjectName(QStringLiteral("summary_own_note"));
  summary_own_note_->setTextFormat(Qt::PlainText);  // typed by the user
  summary_own_note_->hide();
  summary_layout->addWidget(summary_own_note_);

  // With two or more plans: which plan has the highest ending value, and a
  // "Best" mark when that is the plan on show. Hidden for a single plan.
  summary_best_ = make_label(summary_body);
  summary_best_->setObjectName(QStringLiteral("summary_best"));
  summary_best_->setFrameShape(QFrame::StyledPanel);
  summary_best_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse |
                                         Qt::LinksAccessibleByKeyboard);
  // The link's target is the plan's place in the picker.
  connect(summary_best_, &QLabel::linkActivated, this, [this](const QString& link) {
    bool ok = false;
    const int i = link.mid(1).toInt(&ok);
    if (ok && i >= 0 && i < plan_picker_->count()) plan_picker_->setCurrentIndex(i);
  });
  summary_best_->hide();
  summary_layout->addWidget(summary_best_);

  const auto make_kpi_card = [&](const QString& heading, QWidget* content, std::optional<MetricKey> metric,
                                 const char* obj_name) {
    auto* card = new QFrame(summary_body);
    card->setProperty("kpiCard", true);
    card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto* cl = new QVBoxLayout(card);
    cl->setContentsMargins(14, 12, 14, 12);
    cl->setSpacing(6);
    auto* hdr = new QHBoxLayout();
    hdr->setContentsMargins(0, 0, 0, 0);
    auto* title_lbl = new QLabel(heading, card);
    title_lbl->setProperty("kpiHeading", true);
    hdr->addWidget(title_lbl, 1);
    if (metric && obj_name) {
      auto* btn = new QPushButton(tr("Explain…"), card);
      btn->setObjectName(QString::fromLatin1(obj_name));
      btn->setProperty("explainBtn", true);
      btn->setFlat(true);
      btn->setCursor(Qt::PointingHandCursor);
      btn->setToolTip(tr("Show step-by-step calculation breakdown and official citations"));
      const MetricKey m = *metric;
      connect(btn, &QPushButton::clicked, this, [this, m] { explain_summary_metric(m); });
      hdr->addWidget(btn, 0, Qt::AlignRight | Qt::AlignVCenter);
    }
    cl->addLayout(hdr);
    cl->addWidget(content, 1);
    return card;
  };

  auto* kpi_grid = new QGridLayout();
  kpi_grid->setContentsMargins(0, 2, 0, 0);
  kpi_grid->setHorizontalSpacing(12);
  kpi_grid->setVerticalSpacing(12);
  kpi_grid->setColumnStretch(0, 1);
  kpi_grid->setColumnStretch(1, 1);

  summary_value_ = make_label(summary_body);
  QFont hero = summary_value_->font();
  hero.setPointSizeF(hero.pointSizeF() * 2.0);
  hero.setBold(true);
  summary_value_->setFont(hero);
  summary_value_note_ = make_label(summary_body);
  summary_value_note_->setProperty("mutedNote", true);
  auto* value_box = new QWidget(summary_body);
  auto* value_layout = new QVBoxLayout(value_box);
  value_layout->setContentsMargins(0, 0, 0, 0);
  value_layout->setSpacing(4);
  value_layout->addWidget(summary_value_);
  value_layout->addWidget(summary_value_note_);
  kpi_grid->addWidget(
      make_kpi_card(tr("ENDING VALUE"), value_box, MetricKey::SummaryEndingValue, "explain_summary_value"), 0, 0);

  summary_tax_ = make_label(summary_body);
  QFont metric_font = summary_tax_->font();
  metric_font.setPointSizeF(metric_font.pointSizeF() * 1.1);
  summary_tax_->setFont(metric_font);
  kpi_grid->addWidget(
      make_kpi_card(tr("LIFETIME TAX"), summary_tax_, MetricKey::SummaryLifetimeTax, "explain_summary_tax"), 0, 1);

  summary_funded_ = make_label(summary_body);
  summary_funded_->setFont(metric_font);
  kpi_grid->addWidget(
      make_kpi_card(tr("SPENDING"), summary_funded_, MetricKey::SummarySpending, "explain_summary_spending"), 1, 0);

  summary_balances_ = make_label(summary_body);
  summary_balances_->setFont(metric_font);
  kpi_grid->addWidget(
      make_kpi_card(tr("ENDING BALANCES"), summary_balances_, MetricKey::SummaryEndingBalances, "explain_summary_balances"),
      1, 1);

  summary_heirs_ = make_label(summary_body);
  summary_heirs_->setObjectName(QStringLiteral("summary_heirs"));
  summary_heirs_->setFont(metric_font);
  summary_heirs_note_ = make_label(summary_body);
  summary_heirs_note_->setObjectName(QStringLiteral("summary_heirs_note"));
  summary_heirs_note_->setProperty("mutedNote", true);
  auto* heirs_box = new QWidget(summary_body);
  auto* heirs_layout = new QVBoxLayout(heirs_box);
  heirs_layout->setContentsMargins(0, 0, 0, 0);
  heirs_layout->setSpacing(4);
  heirs_layout->addWidget(summary_heirs_);
  heirs_layout->addWidget(summary_heirs_note_);
  kpi_grid->addWidget(
      make_kpi_card(tr("AFTER-TAX ESTATE TO HEIRS"), heirs_box, MetricKey::SummaryHeirEstate, "explain_summary_heirs"),
      2, 0, 1, 2);

  summary_layout->addLayout(kpi_grid);

  summary_notes_ = make_label(summary_body);
  summary_layout->addWidget(make_kpi_card(tr("NOTES"), summary_notes_, std::nullopt, nullptr));
  summary_layout->addStretch(1);

  summary_scroll->setWidget(summary_body);
  summary_outer->addWidget(summary_scroll);
  tabs_->addTab(summary_page_, tr("Summary"));

  // Charts.
  charts_page_ = new QWidget(tabs_);
  auto* charts_layout = new QVBoxLayout(charts_page_);
  charts_layout->setContentsMargins(0, 0, 0, 0);
  charts_tabs_ = new QTabWidget(charts_page_);
  charts_layout->addWidget(charts_tabs_, 1);

  // Sub-tab 1: Balances & Tax (default, keeps existing charts visible first).
  auto* bal_tax_page = new QWidget(charts_tabs_);
  auto* bal_tax_layout = new QVBoxLayout(bal_tax_page);
  bal_tax_layout->setContentsMargins(12, 12, 12, 10);
  bal_tax_layout->setSpacing(10);
  balances_chart_ = new StackedBarChart(bal_tax_page);
  tax_chart_ = new StackedBarChart(bal_tax_page);
  charts_note_ = make_label(bal_tax_page);
  charts_note_->setProperty("mutedNote", true);
  bal_tax_layout->addWidget(balances_chart_, 3);
  bal_tax_layout->addWidget(tax_chart_, 2);
  bal_tax_layout->addWidget(charts_note_);
  charts_tabs_->addTab(bal_tax_page, tr("Balances && Tax"));

  // Sub-tab 2: MAGI vs. IRMAA Brackets.
  auto* magi_page = new QWidget(charts_tabs_);
  auto* magi_layout = new QVBoxLayout(magi_page);
  auto* magi_bar = new QHBoxLayout();
  magi_bar->addStretch(1);
  auto* magi_export = new QPushButton(tr("Export PNG…"), magi_page);
  connect(magi_export, &QPushButton::clicked, this, [this] {
    export_chart_png(QStringLiteral("magi-irmaa.png"),
                     [this](const QString& path) { return magi_irmaa_chart_->export_png(path); });
  });
  magi_bar->addWidget(magi_export);
  magi_layout->addLayout(magi_bar);
  magi_irmaa_chart_ = new MagiIrmaaChart(magi_page);
  magi_irmaa_note_ = make_label(magi_page);
  magi_layout->addWidget(magi_irmaa_chart_, 1);
  magi_layout->addWidget(magi_irmaa_note_);
  magi_irmaa_note_->setProperty("mutedNote", true);
  charts_tabs_->addTab(magi_page, tr("MAGI && IRMAA"));

  // Sub-tab 3: Scenario Comparison (variant overlays & milestone annotations).
  auto* sc_page = new QWidget(charts_tabs_);
  auto* sc_layout = new QVBoxLayout(sc_page);
  auto* sc_bar = new QHBoxLayout();
  sc_bar->addWidget(new QLabel(tr("Metric:"), sc_page));
  compare_metric_picker_ = new QComboBox(sc_page);
  compare_metric_picker_->addItem(comparison_metric_label(ComparisonMetric::EndingWealth),
                                  static_cast<int>(ComparisonMetric::EndingWealth));
  compare_metric_picker_->addItem(comparison_metric_label(ComparisonMetric::CumulativeTax),
                                  static_cast<int>(ComparisonMetric::CumulativeTax));
  compare_metric_picker_->addItem(comparison_metric_label(ComparisonMetric::AnnualMagi),
                                  static_cast<int>(ComparisonMetric::AnnualMagi));
  compare_metric_picker_->addItem(comparison_metric_label(ComparisonMetric::SpendingCashFlow),
                                  static_cast<int>(ComparisonMetric::SpendingCashFlow));
  compare_metric_picker_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  compare_metric_picker_->setMinimumContentsLength(10);
  connect(compare_metric_picker_, qOverload<int>(&QComboBox::currentIndexChanged), this,
          [this] { fill_scenario_compare(); });
  sc_bar->addWidget(compare_metric_picker_);

  compare_annotations_toggle_ = new QCheckBox(tr("Show annotations"), sc_page);
  compare_annotations_toggle_->setChecked(true);
  connect(compare_annotations_toggle_, &QCheckBox::toggled, this,
          [this](bool on) { scenario_compare_chart_->set_show_annotations(on); });
  sc_bar->addWidget(compare_annotations_toggle_);
  sc_bar->addStretch(1);

  auto* sc_export = new QPushButton(tr("Export PNG…"), sc_page);
  connect(sc_export, &QPushButton::clicked, this, [this] {
    export_chart_png(QStringLiteral("scenario-comparison.png"),
                     [this](const QString& path) { return scenario_compare_chart_->export_png(path); });
  });
  sc_bar->addWidget(sc_export);
  sc_layout->addLayout(sc_bar);

  variant_toggles_bar_ = new QWidget(sc_page);
  variant_toggles_layout_ = new QHBoxLayout(variant_toggles_bar_);
  variant_toggles_layout_->setContentsMargins(0, 0, 0, 0);
  variant_toggles_layout_->setSpacing(10);
  // Many scenarios make this row wide; keep it in a horizontal scroll area so
  // it never sets the window's minimum width.
  auto* variant_scroll = new QScrollArea(sc_page);
  variant_scroll->setObjectName(QStringLiteral("variant_toggles_scroll"));
  variant_scroll->setFrameShape(QFrame::NoFrame);
  variant_scroll->setWidgetResizable(true);
  variant_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  variant_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  variant_scroll->setWidget(variant_toggles_bar_);
  variant_scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  variant_scroll->setMinimumWidth(120);
  variant_scroll->hide();
  sc_layout->addWidget(variant_scroll);
  QTimer::singleShot(0, variant_scroll, [variant_scroll, bar = variant_toggles_bar_] {
    const int bar_h = variant_scroll->horizontalScrollBar()->sizeHint().height();
    variant_scroll->setFixedHeight(std::max(bar->sizeHint().height(), 24) + bar_h);
  });

  scenario_compare_chart_ = new ScenarioCompareChart(sc_page);
  scenario_compare_note_ = make_label(sc_page);
  sc_layout->addWidget(scenario_compare_chart_, 1);
  sc_layout->addWidget(scenario_compare_note_);
  charts_tabs_->addTab(sc_page, tr("Scenario Comparison"));

  // Cashflow Sankey sub-tab.
  auto* sankey_page = new QWidget(charts_tabs_);
  auto* sankey_layout = new QVBoxLayout(sankey_page);
  sankey_layout->setContentsMargins(12, 12, 12, 10);
  sankey_layout->setSpacing(8);
  auto* sankey_bar = new QHBoxLayout();
  sankey_bar->setContentsMargins(0, 0, 0, 0);
  sankey_bar->setSpacing(6);
  sankey_bar->addWidget(new QLabel(tr("Year:"), sankey_page));
  sankey_prev_btn_ = new QPushButton(tr("Prev"), sankey_page);
  sankey_prev_btn_->setToolTip(tr("Previous plan year"));
  sankey_year_picker_ = new QComboBox(sankey_page);
  sankey_year_picker_->setMinimumWidth(84);
  sankey_next_btn_ = new QPushButton(tr("Next"), sankey_page);
  sankey_next_btn_->setToolTip(tr("Next plan year"));
  sankey_year_slider_ = new QSlider(Qt::Horizontal, sankey_page);
  sankey_year_slider_->setMinimum(0);
  sankey_year_slider_->setMaximum(0);
  sankey_year_slider_->setMinimumWidth(60);
  sankey_year_slider_->setToolTip(tr("Scrub through simulated plan years"));
  auto* sankey_export = new QPushButton(tr("Export PNG…"), sankey_page);
  sankey_bar->addWidget(sankey_prev_btn_);
  sankey_bar->addWidget(sankey_year_picker_);
  sankey_bar->addWidget(sankey_next_btn_);
  sankey_bar->addWidget(sankey_year_slider_, 1);
  sankey_bar->addWidget(sankey_export);
  sankey_layout->addLayout(sankey_bar);

  sankey_chart_ = new SankeyChartWidget(sankey_page);
  sankey_note_ = make_label(sankey_page);
  sankey_note_->setProperty("mutedNote", true);
  sankey_note_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  sankey_layout->addWidget(sankey_chart_, 1);
  sankey_layout->addWidget(sankey_note_);
  charts_tabs_->addTab(sankey_page, tr("Cashflow Sankey"));

  auto sync_sankey_year = [this](int idx) {
    if (!sankey_chart_ || sankey_chart_->year_count() == 0) return;
    const int count = sankey_chart_->year_count();
    const int clamped = std::clamp(idx, 0, count - 1);
    {
      const QSignalBlocker b1(sankey_year_picker_);
      const QSignalBlocker b2(sankey_year_slider_);
      sankey_year_picker_->setCurrentIndex(clamped);
      sankey_year_slider_->setValue(clamped);
    }
    sankey_prev_btn_->setEnabled(clamped > 0);
    sankey_next_btn_->setEnabled(clamped + 1 < count);
    sankey_chart_->set_year_index(clamped);
  };
  connect(sankey_year_picker_, qOverload<int>(&QComboBox::currentIndexChanged), this, sync_sankey_year);
  connect(sankey_year_slider_, &QSlider::valueChanged, this, sync_sankey_year);
  connect(sankey_prev_btn_, &QPushButton::clicked, this, [this, sync_sankey_year] {
    sync_sankey_year(sankey_chart_->year_index() - 1);
  });
  connect(sankey_next_btn_, &QPushButton::clicked, this, [this, sync_sankey_year] {
    sync_sankey_year(sankey_chart_->year_index() + 1);
  });
  connect(sankey_export, &QPushButton::clicked, this, [this] {
    const auto* cur = sankey_chart_->current_sankey();
    const QString name = cur ? QStringLiteral("cashflow-sankey-%1.png").arg(cur->year)
                             : QStringLiteral("cashflow-sankey.png");
    export_chart_png(name, [this](const QString& path) { return sankey_chart_->export_png(path); });
  });

  tabs_->addTab(charts_page_, tr("Charts"));

  // Year by year.
  years_sorted_ = new QSortFilterProxyModel(this);
  years_sorted_->setSourceModel(&years_);
  auto* years_page = new QWidget(tabs_);
  auto* years_layout = new QVBoxLayout(years_page);
  years_hidden_ = make_label(years_page);
  years_hidden_->setObjectName(QStringLiteral("years_hidden"));
  years_hidden_->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
  years_hidden_->hide();
  connect(years_hidden_, &QLabel::linkActivated, this, [this] {
    show_empty_columns_ = !show_empty_columns_;
    hide_empty_year_columns();
  });
  years_layout->addWidget(years_hidden_);
  years_view_ = make_table(years_page, years_sorted_);
  years_layout->addWidget(years_view_, 1);
  // The year heads each row, so it stays in view when the table scrolls
  // sideways. The table's corner is that column's header: a click sorts by
  // year again, or the other way round.
  years_view_->verticalHeader()->setVisible(true);
  years_view_->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
  years_view_->verticalHeader()->setDefaultAlignment(Qt::AlignCenter);
  years_view_->verticalHeader()->setFixedWidth(64);
  if (auto* corner = years_view_->findChild<QAbstractButton*>()) {
    auto* corner_layout = new QVBoxLayout(corner);
    corner_layout->setContentsMargins(0, 0, 0, 0);
    auto* by_year = new QToolButton(corner);
    by_year->setObjectName(QStringLiteral("years_by_year"));
    by_year->setText(tr("Year"));
    by_year->setAutoRaise(true);
    by_year->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    by_year->setToolTip(tr("Sort by year"));
    corner_layout->addWidget(by_year);
    connect(by_year, &QToolButton::clicked, this, [this] {
      const bool rising = years_sorted_->sortColumn() <= 0 && years_sorted_->sortOrder() == Qt::AscendingOrder;
      years_view_->sortByColumn(0, rising ? Qt::DescendingOrder : Qt::AscendingOrder);
    });
  }
  years_view_->setToolTip(tr("Click any calculated cell to explain & view citations"));
  connect(years_view_, &QTableView::clicked, this, [this](const QModelIndex& proxy_idx) {
    if (proxy_idx.isValid()) explain_year_cell(proxy_idx.row(), proxy_idx.column());
  });
  tabs_->addTab(years_page, tr("Year by year"));

  // Find my best plan.
  BestPlanPage::Hooks best;
  best.rules_dir = [this] { return session_.rules_dir(); };
  best.stress = [this] {
    StressOptions o;
    o.returns_file = returns_file_;
    const StressSpec shown = stress_spec();
    o.spec.stock_share = shown.stock_share;
    o.spec.fee = shown.fee;
    return o;
  };
  best.save_variant = [this](const PlanChoice& choice) {
    return locked_ ? QString() : editor_->add_choice_variant(tr("Best plan"), choice);
  };
  best.print_refused = [this] {
    return privacy_policy_.encrypted_only_exports
               ? tr("Your privacy settings allow only encrypted exports, and the print window can write a file that isn't.")
               : QString();
  };
  best_plan_page_ = new BestPlanPage(std::move(best), tabs_);
  tabs_->addTab(best_plan_page_, tr("Best plan"));

  // Social Security ages compared.
  ClaimingPage::Hooks claiming;
  claiming.rules_dir = [this] { return session_.rules_dir(); };
  claiming.save_variant = [this](const QString& name, const std::vector<AgeYM>& ages, const std::optional<AgeYM>& survivor) {
    return locked_ ? QString() : editor_->add_ages_variant(name, ages, survivor);
  };
  claiming_page_ = new ClaimingPage(std::move(claiming), tabs_);
  tabs_->addTab(claiming_page_, tr("Claiming ages"));

  // Strategies compared.
  compare_sorted_ = new QSortFilterProxyModel(this);
  compare_sorted_->setSourceModel(&compare_);
  compare_page_ = make_table(tabs_, compare_sorted_);
  tabs_->addTab(compare_page_, tr("Strategies compared"));

  // Strategy search.
  search_page_ = new QWidget(tabs_);
  auto* search_layout = new QVBoxLayout(search_page_);
  search_toggle_ = new QCheckBox(tr("Search again each time the plan is saved. Uncheck to stop and clear the results."),
                                 search_page_);
  search_toggle_row_ = wrapping_checkbox_row(search_toggle_, search_page_);
  search_layout->addWidget(search_toggle_row_);
  search_summary_ = make_label(search_page_);
  search_layout->addWidget(search_summary_);
  search_sorted_ = new QSortFilterProxyModel(this);
  search_sorted_->setSourceModel(&search_model_);
  search_view_ = make_table(search_page_, search_sorted_);
  search_layout->addWidget(search_view_, 1);
  search_start_ = run_button_row(tr("Run strategy search"), QStringLiteral("search_run"), search_toggle_, search_page_);
  search_layout->addWidget(search_start_, 1);
  tabs_->addTab(search_page_, tr("Strategy search"));
  connect(search_toggle_, &QCheckBox::toggled, this, [this](bool on) {
    session_.set_search(on);
    fill_search();
  });
  fill_search();

  // Stress test.
  stress_page_ = new QWidget(tabs_);
  auto* stress_layout = new QVBoxLayout(stress_page_);
  stress_toggle_ = new QCheckBox(tr("Test again each time the plan is saved. Uncheck to stop and clear the results."),
                                 stress_page_);
  stress_toggle_row_ = wrapping_checkbox_row(stress_toggle_, stress_page_);
  stress_layout->addWidget(stress_toggle_row_);
  auto* stress_controls = new QHBoxLayout;
  stress_controls->addWidget(new QLabel(tr("Stocks"), stress_page_));
  stress_stocks_ = new QSpinBox(stress_page_);
  stress_stocks_->setRange(0, 100);
  stress_stocks_->setSingleStep(5);
  stress_stocks_->setValue(60);
  stress_stocks_->setSuffix(QStringLiteral("%"));
  stress_stocks_->setToolTip(tr("The share of each account in the S&P 500, unless the plan gives the account its own; the rest is in 10-year "
                                "Treasuries, rebalanced every year"));
  stress_controls->addWidget(stress_stocks_);
  stress_controls->addSpacing(12);
  stress_controls->addWidget(new QLabel(tr("Fees"), stress_page_));
  stress_fee_ = new QDoubleSpinBox(stress_page_);
  stress_fee_->setRange(0.0, 10.0);
  stress_fee_->setDecimals(2);
  stress_fee_->setSingleStep(0.05);
  stress_fee_->setSuffix(QStringLiteral("%"));
  stress_fee_->setAccessibleName(tr("Fees a year"));
  stress_fee_->setToolTip(tr("What your funds and adviser charge each year, as a share of the balance: a fund's expense "
                             "ratio plus any adviser's fee. It comes out of every return except cash's."));
  stress_controls->addWidget(stress_fee_);
  stress_controls->addSpacing(12);
  stress_controls->addWidget(new QLabel(tr("Sequences"), stress_page_));
  stress_method_ = new QComboBox(stress_page_);
  stress_method_->addItem(tr("Every historical window"));
  stress_method_->addItem(tr("Years drawn at random"));
  stress_method_->addItem(tr("Parametric Monte Carlo"));
  stress_method_->setToolTip(tr("Every run of consecutive years from market history, bootstrap draws from history, "
                                "or parametric Monte Carlo trials (lognormal annual returns)"));
  stress_controls->addWidget(stress_method_);
  stress_historical_inflation_ = new QCheckBox(tr("Historical inflation"), stress_page_);
  stress_historical_inflation_->setToolTip(
      tr("Each run keeps history's nominal returns and that year's inflation: spending, the COLA and brackets follow "
         "it, and fixed amounts (pensions without a COLA, the Social Security tax thresholds, cost basis) do not. "
         "Off: returns are made real and put on the plan's inflation."));
  stress_controls->addWidget(stress_historical_inflation_);
  stress_controls->addSpacing(12);
  stress_controls->addWidget(new QLabel(tr("Mean"), stress_page_));
  stress_mean_ = new QDoubleSpinBox(stress_page_);
  stress_mean_->setRange(-20.0, 30.0);
  stress_mean_->setDecimals(1);
  stress_mean_->setSingleStep(0.5);
  stress_mean_->setValue(7.0);
  stress_mean_->setSuffix(QStringLiteral("%"));
  stress_mean_->setToolTip(tr("Parametric Monte Carlo: annual nominal expected return"));
  stress_controls->addWidget(stress_mean_);
  stress_controls->addWidget(new QLabel(tr("Volatility"), stress_page_));
  stress_stddev_ = new QDoubleSpinBox(stress_page_);
  stress_stddev_->setRange(0.0, 60.0);
  stress_stddev_->setDecimals(1);
  stress_stddev_->setSingleStep(1.0);
  stress_stddev_->setValue(12.0);
  stress_stddev_->setSuffix(QStringLiteral("%"));
  stress_stddev_->setToolTip(tr("Parametric Monte Carlo: annual nominal return standard deviation (0% = deterministic)"));
  stress_controls->addWidget(stress_stddev_);
  stress_controls->addSpacing(12);
  stress_controls->addWidget(new QLabel(tr("Runs"), stress_page_));
  stress_runs_ = new QSpinBox(stress_page_);
  stress_runs_->setRange(10, 100000);
  stress_runs_->setSingleStep(100);
  stress_runs_->setValue(1000);
  stress_controls->addWidget(stress_runs_);
  stress_controls->addWidget(new QLabel(tr("Seed"), stress_page_));
  stress_seed_ = new QSpinBox(stress_page_);
  stress_seed_->setRange(1, std::numeric_limits<int>::max());
  stress_seed_->setValue(1);
  stress_seed_->setToolTip(tr("The same seed produces the exact same draws on every computer"));
  stress_controls->addWidget(stress_seed_);
  stress_controls->addStretch(1);
  // The controls sit in a horizontal scroll area, so their one-row width never
  // sets the window's minimum width; on a narrow window they scroll sideways.
  auto* stress_controls_host = new QWidget(stress_page_);
  stress_controls_host->setLayout(stress_controls);
  auto* stress_controls_scroll = new QScrollArea(stress_page_);
  stress_controls_scroll->setObjectName(QStringLiteral("stress_controls_scroll"));
  stress_controls_scroll->setFrameShape(QFrame::NoFrame);
  stress_controls_scroll->setWidgetResizable(true);
  stress_controls_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  stress_controls_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  stress_controls_scroll->setWidget(stress_controls_host);
  stress_controls_scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  stress_controls_scroll->setMinimumWidth(160);
  stress_save_ = new QPushButton(tr("Save with plan"), stress_page_);
  stress_save_->setObjectName(QStringLiteral("stress_save"));
  stress_save_->setEnabled(false);  // until a plan is open
  auto* stress_settings_row = new QHBoxLayout;
  stress_settings_row->addWidget(stress_controls_scroll, 1);
  auto* stress_save_column = new QVBoxLayout;  // level with the controls, not with their scroll bar
  stress_save_column->setContentsMargins(0, stress_controls->contentsMargins().top(), 0, 0);
  stress_save_column->addWidget(stress_save_);
  stress_save_column->addStretch(1);
  stress_settings_row->addLayout(stress_save_column);
  stress_layout->addLayout(stress_settings_row);
  connect(stress_save_, &QPushButton::clicked, this, [this] { save_stress_settings(); });
  // Size the strip once the controls exist, so it is exactly one row tall
  // (plus room for a horizontal scroll bar when one is needed).
  QTimer::singleShot(0, stress_controls_scroll, [stress_controls_scroll, stress_controls_host] {
    const int bar_h = stress_controls_scroll->horizontalScrollBar()->sizeHint().height();
    stress_controls_scroll->setFixedHeight(stress_controls_host->sizeHint().height() + bar_h);
  });
  stress_summary_ = make_label(stress_page_);
  stress_layout->addWidget(stress_summary_);
  stress_chart_tabs_ = new QTabWidget(stress_page_);
  stress_chart_tabs_->setDocumentMode(true);
  auto* fan_tab = new QWidget(stress_chart_tabs_);
  auto* fan_layout = new QVBoxLayout(fan_tab);
  fan_layout->setContentsMargins(0, 6, 0, 0);
  auto* fan_bar = new QHBoxLayout;
  fan_bar->addStretch(1);
  auto* fan_export = new QPushButton(tr("Export PNG…"), fan_tab);
  connect(fan_export, &QPushButton::clicked, this, [this] {
    export_chart_png(QStringLiteral("monte-carlo-fan-chart.png"),
                     [this](const QString& path) { return stress_fan_chart_->export_png(path); });
  });
  fan_bar->addWidget(fan_export);
  fan_layout->addLayout(fan_bar);
  stress_fan_chart_ = new FanChart(fan_tab);
  fan_layout->addWidget(stress_fan_chart_, 1);
  stress_chart_tabs_->addTab(fan_tab, tr("Fan chart"));
  stress_chart_ = new RangeChart(stress_chart_tabs_);
  stress_chart_tabs_->addTab(stress_chart_, tr("Ending spread"));
  stress_layout->addWidget(stress_chart_tabs_, 2);
  stress_sorted_ = new QSortFilterProxyModel(this);
  stress_sorted_->setSourceModel(&stress_model_);
  stress_view_ = make_table(stress_page_, stress_sorted_);
  stress_layout->addWidget(stress_view_, 1);
  stress_start_ = run_button_row(tr("Run stress test"), QStringLiteral("stress_run"), stress_toggle_, stress_page_);
  stress_layout->addWidget(stress_start_, 1);
  tabs_->addTab(stress_page_, tr("Stress test"));
  references_view_ = new ReferencesView(tabs_);
  tabs_->addTab(references_view_, tr("References"));
  for (QSpinBox* spin : {stress_stocks_, stress_runs_, stress_seed_}) {
    spin->setKeyboardTracking(false);  // run once the number is typed, not on every digit
    connect(spin, qOverload<int>(&QSpinBox::valueChanged), this, [this] { apply_stress(); });
  }
  for (QDoubleSpinBox* dspin : {stress_fee_, stress_mean_, stress_stddev_}) {
    dspin->setKeyboardTracking(false);
    connect(dspin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] { apply_stress(); });
  }
  connect(stress_method_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
    if (idx == 2 && stress_chart_tabs_) stress_chart_tabs_->setCurrentIndex(0);
    apply_stress();
  });
  connect(stress_toggle_, &QCheckBox::toggled, this, [this] { apply_stress(); });
  connect(stress_historical_inflation_, &QCheckBox::toggled, this, [this] { apply_stress(); });
  stress_defaults_ = stress_loaded_ = stress_settings_to_json(stress_spec());
  apply_stress();

  setCentralWidget(central);

  // Modal Edit Plan dialog so Summary, Years, Charts, and Compare always get the full window width.
  edit_plan_dialog_ = new EditPlanDialog(this);
  editor_ = edit_plan_dialog_->editor();
  edit_plan_action_ = new QAction(tr("Edit Plan…"), this);
  edit_plan_action_->setIconText(tr("Edit Plan…"));
  edit_plan_action_->setObjectName(QStringLiteral("action_edit_plan"));
  edit_plan_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));
  edit_plan_action_->setToolTip(
      tr("Open the Edit Plan dialog (Ctrl+E) to modify plan settings, people, income, brokerage, "
         "real estate & life events, and scenario variants."));
  connect(edit_plan_action_, &QAction::triggered, this, &MainWindow::open_edit_plan_dialog);
  edit_menu->addSeparator();
  edit_menu->addAction(edit_plan_action_);
  auto* bar_spacer = new QWidget(bar);
  bar_spacer->setFixedWidth(12);
  bar->addWidget(bar_spacer);
  edit_plan_button_ = new QToolButton(bar);
  edit_plan_button_->setObjectName(QStringLiteral("edit_plan_button"));
  edit_plan_button_->setDefaultAction(edit_plan_action_);
  edit_plan_button_->setToolTip(edit_plan_action_->toolTip());
  edit_plan_button_->setAutoRaise(false);
  edit_plan_button_->setToolButtonStyle(Qt::ToolButtonTextOnly);
  edit_plan_button_->setCursor(Qt::PointingHandCursor);
  bar->addWidget(edit_plan_button_);
  connect(editor_, &PlanEditor::undo_changed, this, [this, undo, redo] {
    undo->setEnabled(editor_->can_undo());
    redo->setEnabled(editor_->can_redo());
  });
  connect(editor_, &PlanEditor::dirty_changed, this, [this, revert](bool dirty) {
    revert->setEnabled(dirty);
    update_stress_save();
    update_window_title();
  });
  status_ = new ElidedLabel(this);
  status_->setContentsMargins(4, 0, 6, 0);
  statusBar()->addWidget(status_, 1);
  rules_badge_ = new ElidedLabel(this);
  rules_badge_->setObjectName(QStringLiteral("rules_badge"));
  rules_badge_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
  rules_badge_->setContentsMargins(6, 0, 6, 0);
  statusBar()->addPermanentWidget(rules_badge_);
  network_badge_ = new QLabel(this);
  network_badge_->setObjectName(QStringLiteral("network_badge"));
  network_badge_->setContentsMargins(6, 0, 6, 0);
  statusBar()->addPermanentWidget(network_badge_);
  security_badge_ = new QLabel(this);
  security_badge_->setObjectName(QStringLiteral("security_badge"));
  security_badge_->setContentsMargins(6, 0, 6, 0);
  statusBar()->addPermanentWidget(security_badge_);
  update_security_ui();
  schedule_startup_update_check();
  busy_ = new QProgressBar(this);
  busy_->setRange(0, 0);  // no measure of progress: just busy
  busy_->setMaximumWidth(120);
  busy_->hide();
  statusBar()->addPermanentWidget(busy_);

  idle_timer_ = new QTimer(this);
  idle_timer_->setSingleShot(true);
  connect(idle_timer_, &QTimer::timeout, this, [this] {
    if (compare_plans_) compare_plans_->reject();  // it can show an encrypted plan with another open
    if (encrypted_ && !locked_) lock_plan(tr("Plan locked after inactivity."));
  });
  if (qApp) qApp->installEventFilter(this);

  connect(&session_, &PlanSession::started, this, [this] {
    QString text = tr("Running");
    if (session_.search()) text += tr(", searching strategies");
    if (session_.stress()) text += tr(", stress testing");
    status_->setText(text + QStringLiteral("…"));
    busy_->show();
  });
  connect(&session_, &PlanSession::finished, this, [this](std::shared_ptr<const SessionResult> r) { finished(std::move(r)); });
  connect(&session_, &PlanSession::failed, this, [this](const QString& m) { failed(m); });
  refresh_rules_info();
}

MainWindow::~MainWindow() {
  if (qApp) qApp->removeEventFilter(this);
  if (passphrase_) {
    passphrase_->clear();
    passphrase_.reset();
  }
  session_.clear_passphrase();
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
  if (locks_when_idle() && event != nullptr) {
    switch (event->type()) {
      case QEvent::MouseButtonPress:
      case QEvent::MouseMove:
      case QEvent::KeyPress:
      case QEvent::Wheel:
      case QEvent::TouchBegin:
        reset_idle_timer();
        break;
      default:
        break;
    }
  }
  return QMainWindow::eventFilter(watched, event);
}

void MainWindow::open(const QString& path) {
  stale_rules_dismissed_ = false;
  bool file_encrypted = false;
  try {
    file_encrypted = is_encrypted_plan_file(QFile::encodeName(path).toStdString());
  } catch (const std::exception& e) {
    failed(QString::fromUtf8(e.what()));
    return;
  }

  if (!file_encrypted) {
    if (passphrase_) {
      passphrase_->clear();
      passphrase_.reset();
    }
    encrypted_ = false;
    locked_ = false;
    locked_dirty_envelope_.reset();
    lock_panel_->hide();
    idle_timer_->stop();
    remember_opened(path);
    if (session_.rules_dir().isEmpty()) {
      failed(tr("No rules folder found. Choose one with File > Rules folder… (the rules/ folder of RetireTier)."));
    }
    editor_->set_encryption(false, nullptr, kdf_profile_);
    session_.open(path, std::nullopt);
    editor_->load(session_.path());
    sync_stress_settings();
    update_security_ui();
    return;
  }

  // If a passphrase was previously saved in the OS keychain for this plan, try it first.
  QString last_error;
  if (keychain_ && keychain_->is_available()) {
    QString kc_err;
    if (open_with_keychain(path, &kc_err)) {
      status_->setText(tr("Unlocked from OS keychain."));
      return;
    }
    if (!kc_err.isEmpty()) {
      last_error = kc_err;
    }
  }

  // Prompt interactively for the passphrase, retrying on wrong passphrase until accepted or canceled.
  while (true) {
    PassphraseDialog dlg(PassphraseDialog::Mode::Unlock, tr("Unlock encrypted plan"),
                         tr("Enter the passphrase for %1:").arg(QFileInfo(path).fileName()), this);
    if (keychain_) {
      dlg.set_keychain_option(keychain_->is_available(), QString::fromStdString(keychain_->backend_name()));
    }
    if (!last_error.isEmpty()) dlg.set_error(last_error);
    if (dlg.exec() != QDialog::Accepted) return;
    const bool remember = dlg.remember_in_keychain();
    SecureBuffer pass = dlg.take_passphrase();
    QString err;
    if (open_encrypted(path, std::move(pass), &err)) {
      if (remember) {
        store_current_passphrase_in_keychain();
      }
      return;
    }
    last_error = err;
  }
}

bool MainWindow::open_encrypted(const QString& path, SecureBuffer passphrase, QString* error_out) {
  try {
    bool was_enc = false;
    SecureBuffer check = read_plan_file(QFile::encodeName(path).toStdString(), &passphrase, &was_enc);
    if (!was_enc) {
      check.clear();
      passphrase.clear();
      open(path);
      return true;
    }
    // Validate JSON syntax before accepting the unlock.
    (void)parse_plan_json(check, true);
    check.clear();
  } catch (const std::exception& e) {
    passphrase.clear();
    if (error_out) *error_out = QString::fromUtf8(e.what());
    return false;
  }

  if (passphrase_) passphrase_->clear();
  passphrase_ = std::move(passphrase);
  encrypted_ = true;
  locked_ = false;
  locked_dirty_envelope_.reset();
  lock_panel_->hide();

  remember_opened(path);
  if (session_.rules_dir().isEmpty()) {
    failed(tr("No rules folder found. Choose one with File > Rules folder… (the rules/ folder of RetireTier)."));
  }
  editor_->set_encryption(true, &*passphrase_, kdf_profile_);
  session_.open(path, passphrase_->clone());
  editor_->load(session_.path());
  sync_stress_settings();
  update_security_ui();
  reset_idle_timer();
  return true;
}

bool MainWindow::save_encrypted_to(const QString& path, SecureBuffer passphrase) {
  if (session_.path().isEmpty() || locked_) return false;
  if (!editor_->save_as_encrypted(path, passphrase, kdf_profile_)) {
    passphrase.clear();
    return false;
  }
  if (passphrase_) passphrase_->clear();
  passphrase_ = std::move(passphrase);
  encrypted_ = true;
  locked_ = false;
  locked_dirty_envelope_.reset();
  remember_opened(path);
  session_.open(path, passphrase_->clone());
  update_security_ui();
  reset_idle_timer();
  return true;
}

bool MainWindow::change_passphrase(SecureBuffer old_pass, SecureBuffer new_pass, QString* error_out) {
  if (!encrypted_ || locked_ || session_.path().isEmpty()) {
    old_pass.clear();
    new_pass.clear();
    if (error_out) *error_out = tr("No unlocked encrypted plan is open.");
    return false;
  }
  if (editor_->is_dirty() && !editor_->commit_pending()) {
    old_pass.clear();
    new_pass.clear();
    if (error_out) *error_out = tr("Fix or revert uncommitted edits before changing the passphrase.");
    return false;
  }
  try {
    change_plan_file_passphrase(QFile::encodeName(session_.path()).toStdString(), old_pass, new_pass, kdf_profile_);
  } catch (const std::exception& e) {
    old_pass.clear();
    new_pass.clear();
    if (error_out) *error_out = QString::fromUtf8(e.what());
    return false;
  }
  old_pass.clear();
  if (passphrase_) passphrase_->clear();
  passphrase_ = std::move(new_pass);
  editor_->set_encryption(true, &*passphrase_, kdf_profile_);
  session_.set_passphrase(passphrase_->clone());
  if (keychain_ && keychain_->is_available()) {
    const auto plan_p = QFile::encodeName(session_.path()).toStdString();
    auto existing = retrieve_plan_passphrase(*keychain_, plan_p);
    if (existing.secret) existing.secret->clear();
    if (existing.status == KeychainStatus::Ok) {
      const auto updated = store_plan_passphrase(*keychain_, plan_p, *passphrase_);
      if (!updated.ok()) {
        (void)remove_plan_passphrase(*keychain_, plan_p);
      }
    }
  }
  status_->setText(tr("Passphrase updated."));
  reset_idle_timer();
  return true;
}

void MainWindow::wipe_displayed_data() {
  if (active_explain_dialog_) active_explain_dialog_->close();
  result_.reset();
  years_.clear();
  years_hidden_->hide();
  years_hidden_->clear();
  compare_.clear();
  search_model_.set_result(nullptr);
  stress_model_.set_result(nullptr, nullptr);
  if (best_plan_page_) best_plan_page_->clear();
  if (claiming_page_) claiming_page_->clear();
  if (balances_chart_) balances_chart_->clear();
  if (tax_chart_) tax_chart_->clear();
  if (magi_irmaa_chart_) magi_irmaa_chart_->clear();
  if (scenario_compare_chart_) scenario_compare_chart_->clear();
  if (stress_fan_chart_) stress_fan_chart_->clear();
  if (sankey_chart_) sankey_chart_->clear();
  if (sankey_year_picker_) {
    const QSignalBlocker b(sankey_year_picker_);
    sankey_year_picker_->clear();
  }
  if (sankey_year_slider_) {
    const QSignalBlocker b(sankey_year_slider_);
    sankey_year_slider_->setRange(0, 0);
    sankey_year_slider_->setValue(0);
  }
  if (sankey_prev_btn_) sankey_prev_btn_->setEnabled(false);
  if (sankey_next_btn_) sankey_next_btn_->setEnabled(false);
  if (stress_chart_) stress_chart_->clear();
  summary_title_->clear();
  summary_units_->clear();
  summary_own_note_->clear();
  summary_own_note_->hide();
  summary_best_->clear();
  summary_best_->hide();
  summary_value_->clear();
  summary_value_note_->clear();
  summary_tax_->clear();
  summary_funded_->clear();
  summary_balances_->clear();
  summary_notes_->clear();
  search_summary_->clear();
  stress_summary_->clear();
  {
    const QSignalBlocker b1(plan_picker_);
    const QSignalBlocker b2(units_picker_);
    plan_picker_->clear();
    units_picker_->clear();
  }
}

void MainWindow::lock_plan(const QString& reason) {
  if (compare_plans_) compare_plans_->reject();
  if (!encrypted_ || locked_ || session_.path().isEmpty()) return;

  // Preserve uncommitted editor edits in encrypted form before wiping RAM.
  locked_dirty_envelope_ = editor_->seal_dirty_fields_for_lock();

  idle_timer_->stop();
  session_.pause_watching();
  session_.clear_passphrase();
  if (passphrase_) {
    passphrase_->clear();
    passphrase_.reset();
  }

  if (edit_plan_dialog_ && edit_plan_dialog_->isVisible()) {
    edit_plan_dialog_->hide();
  }
  editor_->clear_sensitive_state();
  wipe_displayed_data();

  locked_ = true;
  tabs_->hide();
  error_->hide();
  empty_->hide();
  clear_line_edit_secure(unlock_input_);
  unlock_error_->hide();
  lock_reason_label_->setText(reason.isEmpty() ? tr("Plan locked.") : reason);
  if (unlock_keychain_button_) {
    const bool can_kc = has_keychain_entry_for_current_plan();
    unlock_keychain_button_->setVisible(can_kc);
    unlock_keychain_button_->setEnabled(can_kc);
  }
  lock_panel_->show();
  unlock_input_->setFocus();
  status_->setText(tr("Locked."));
  update_security_ui();
}

bool MainWindow::unlock_plan(SecureBuffer passphrase, QString* error_out) {
  if (!encrypted_ || !locked_ || session_.path().isEmpty()) {
    passphrase.clear();
    return false;
  }
  const QString path = session_.path();
  try {
    bool was_enc = false;
    SecureBuffer check = read_plan_file(QFile::encodeName(path).toStdString(), &passphrase, &was_enc);
    (void)parse_plan_json(check, true);
    check.clear();
  } catch (const std::exception& e) {
    passphrase.clear();
    const QString msg = QString::fromUtf8(e.what());
    if (error_out) *error_out = msg;
    unlock_error_->setText(msg);
    unlock_error_->show();
    return false;
  }

  passphrase_ = std::move(passphrase);
  locked_ = false;
  unlock_error_->hide();
  clear_line_edit_secure(unlock_input_);
  lock_panel_->hide();

  editor_->set_encryption(true, &*passphrase_, kdf_profile_);
  editor_->load(path);
  sync_stress_settings();
  if (locked_dirty_envelope_) {
    try {
      editor_->restore_dirty_fields_from_lock(*locked_dirty_envelope_, *passphrase_);
    } catch (const std::exception&) {
      // Ignore stale dirty envelope if schema changed on disk.
    }
    locked_dirty_envelope_.reset();
  }
  session_.set_passphrase(passphrase_->clone());
  session_.resume_watching();
  session_.rerun();
  update_security_ui();
  reset_idle_timer();
  return true;
}

void MainWindow::try_unlock_from_panel() {
  SecureBuffer pass = qstring_to_secure_buffer(unlock_input_->text());
  clear_line_edit_secure(unlock_input_);
  if (pass.empty()) {
    unlock_error_->setText(tr("Enter your passphrase to unlock."));
    unlock_error_->show();
    return;
  }
  unlock_plan(std::move(pass));
}

void MainWindow::set_auto_lock_minutes(int minutes) {
  auto_lock_minutes_ = std::max(0, minutes);
  auto_lock_ms_override_ = -1;
  QSettings().setValue(QStringLiteral("auto_lock_minutes"), auto_lock_minutes_);
  if (auto_lock_group_) {
    for (QAction* act : auto_lock_group_->actions()) {
      act->setChecked(act->data().toInt() == auto_lock_minutes_);
    }
  }
  reset_idle_timer();
}

void MainWindow::set_auto_lock_ms_for_test(int ms) {
  auto_lock_ms_override_ = ms;
  reset_idle_timer();
}

void MainWindow::reset_idle_timer() {
  if (!idle_timer_) return;
  if (!locks_when_idle()) {
    idle_timer_->stop();
    return;
  }
  const int ms = auto_lock_ms_override_ >= 0 ? auto_lock_ms_override_ : auto_lock_minutes_ * 60 * 1000;
  if (ms <= 0) {
    idle_timer_->stop();
  } else {
    idle_timer_->start(ms);
  }
}

void MainWindow::update_security_ui() {
  const bool has_plan = !session_.path().isEmpty();
  const bool has_results = result_ != nullptr;
  if (save_encrypted_action_) save_encrypted_action_->setEnabled(has_plan && !locked_);
  if (create_backup_action_) create_backup_action_->setEnabled(has_plan && !locked_);
  if (export_report_action_) export_report_action_->setEnabled(has_results && !locked_);
  if (export_encrypted_report_action_) export_encrypted_report_action_->setEnabled(has_results && !locked_);
  if (export_pdf_action_) export_pdf_action_->setEnabled(has_results && !locked_);
  if (best_plan_action_) best_plan_action_->setEnabled(has_results && !locked_);
  if (change_passphrase_action_) change_passphrase_action_->setEnabled(has_plan && encrypted_ && !locked_);
  if (snapshots_action_) snapshots_action_->setEnabled(has_plan && !locked_);
  if (forget_keychain_action_) {
    forget_keychain_action_->setEnabled(has_plan && encrypted_ && keychain_ && keychain_->is_available());
  }
  if (lock_now_action_) lock_now_action_->setEnabled(has_plan && encrypted_ && !locked_);
  if (edit_plan_action_) edit_plan_action_->setEnabled(has_plan && !locked_);
  if (!result_) {  // nothing to pick from yet
    plan_picker_->setEnabled(false);
    units_picker_->setEnabled(false);
  }
  if (network_badge_) {
    if (privacy_policy_.network.is_fully_offline()) {
      network_badge_->setText(privacy_policy_.encrypted_only_exports ? tr("Offline | Encrypted-Only") : tr("Offline"));
    } else {
      network_badge_->setText(privacy_policy_.encrypted_only_exports ? tr("Online checks | Encrypted-Only")
                                                                     : tr("Online checks enabled"));
    }
  }
  if (security_badge_) {
    if (!has_plan) {
      security_badge_->clear();
    } else if (locked_) {
      security_badge_->setText(tr("Locked"));
    } else if (encrypted_) {
      security_badge_->setText(tr("Encrypted"));
    } else {
      security_badge_->setText(tr("Plain JSON"));
    }
  }
  update_window_title();
}

void MainWindow::update_window_title() {
  if (session_.path().isEmpty()) {
    setWindowTitle(QStringLiteral("RetireTier"));
    return;
  }
  const QString name = QFileInfo(session_.path()).fileName();
  const QString dirty_mark = (!locked_ && editor_ && editor_->is_dirty()) ? QStringLiteral("*") : QString();
  QString badge;
  if (locked_) {
    badge = QStringLiteral(" [Locked]");
  } else if (encrypted_) {
    badge = QStringLiteral(" [Encrypted]");
  }
  setWindowTitle(QStringLiteral("%1%2%3 — RetireTier").arg(name, dirty_mark, badge));
}

void MainWindow::save_as() {
  if (session_.path().isEmpty() || locked_) return;
  const QString filter = privacy_policy_.encrypted_only_exports
                             ? tr("Encrypted plan (*.rtplan)")
                             : tr("Encrypted plan (*.rtplan);;Plain JSON plan (*.json)");
  QString selected_filter =
      (encrypted_ || privacy_policy_.encrypted_only_exports) ? tr("Encrypted plan (*.rtplan)")
                                                             : tr("Plain JSON plan (*.json)");
  const QString path = QFileDialog::getSaveFileName(this, tr("Save plan as"), session_.path(), filter, &selected_filter);
  if (path.isEmpty()) return;
  const bool want_encrypted = privacy_policy_.encrypted_only_exports ||
                              path.endsWith(QStringLiteral(".rtplan"), Qt::CaseInsensitive) ||
                              selected_filter.contains(QStringLiteral("*.rtplan"));
  if (want_encrypted) {
    if (encrypted_ && passphrase_) {
      save_encrypted_to(path, passphrase_->clone());
    } else {
      PassphraseDialog dlg(PassphraseDialog::Mode::SetNew, tr("Encrypt plan"),
                           tr("Choose a passphrase to encrypt %1:").arg(QFileInfo(path).fileName()), this);
      if (keychain_) {
        dlg.set_keychain_option(keychain_->is_available(), QString::fromStdString(keychain_->backend_name()));
      }
      if (dlg.exec() != QDialog::Accepted) return;
      const bool remember = dlg.remember_in_keychain();
      if (save_encrypted_to(path, dlg.take_passphrase()) && remember) {
        store_current_passphrase_in_keychain();
      }
    }
    return;
  }
  QString err;
  if (!save_plain_to(path, &err) && !err.isEmpty()) {
    QMessageBox::warning(this, tr("Save blocked"), err);
  }
}

void MainWindow::save_encrypted_dialog() {
  if (session_.path().isEmpty() || locked_) return;
  QString suggested = session_.path();
  if (suggested.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) {
    suggested.chop(5);
    suggested += QStringLiteral(".rtplan");
  } else if (!suggested.endsWith(QStringLiteral(".rtplan"), Qt::CaseInsensitive)) {
    suggested += QStringLiteral(".rtplan");
  }
  const QString path =
      QFileDialog::getSaveFileName(this, tr("Save encrypted plan"), suggested, tr("Encrypted plan (*.rtplan)"));
  if (path.isEmpty()) return;
  PassphraseDialog dlg(PassphraseDialog::Mode::SetNew, tr("Encrypt plan"),
                       tr("Choose a passphrase to encrypt %1:").arg(QFileInfo(path).fileName()), this);
  if (keychain_) {
    dlg.set_keychain_option(keychain_->is_available(), QString::fromStdString(keychain_->backend_name()));
  }
  if (dlg.exec() != QDialog::Accepted) return;
  const bool remember = dlg.remember_in_keychain();
  if (save_encrypted_to(path, dlg.take_passphrase()) && remember) {
    store_current_passphrase_in_keychain();
  }
}

void MainWindow::change_passphrase_dialog() {
  if (!encrypted_ || locked_ || session_.path().isEmpty()) return;
  QString last_error;
  while (true) {
    PassphraseDialog dlg(PassphraseDialog::Mode::Change, tr("Change passphrase"),
                         tr("Change the passphrase for %1:").arg(QFileInfo(session_.path()).fileName()), this);
    if (!last_error.isEmpty()) dlg.set_error(last_error);
    if (dlg.exec() != QDialog::Accepted) return;
    QString err;
    if (change_passphrase(dlg.take_current_passphrase(), dlg.take_passphrase(), &err)) return;
    last_error = err;
  }
}

void MainWindow::fit_to_screen() {
  const QScreen* scr = screen() ? screen() : QGuiApplication::primaryScreen();
  if (scr == nullptr) return;
  // The offscreen platform used by the headless tests has a fixed 800x800
  // screen that says nothing about the user's display; leave sizes alone there.
  if (QGuiApplication::platformName() == QLatin1String("offscreen")) return;
  const QRect avail = scr->availableGeometry();
  if (avail.isEmpty()) return;
  // Leave room for the window frame and title bar, and never ask for more
  // than about 90% of the usable screen.
  const int frame_w = 16;
  const int frame_h = 48;
  const int max_w = std::max(320, std::min(avail.width() * 9 / 10, avail.width() - frame_w));
  const int max_h = std::max(240, std::min(avail.height() * 9 / 10, avail.height() - frame_h));
  const QSize target(std::min(width(), max_w), std::min(height(), max_h));
  if (target != size()) resize(target);

  // Keep the whole frame on screen (a restored position may be off-screen).
  QRect frame = frameGeometry();
  frame.setSize(QSize(target.width() + (frame.width() - width()), target.height() + (frame.height() - height())));
  int x = frame.x();
  int y = frame.y();
  if (frame.right() > avail.right()) x = avail.right() - frame.width() + 1;
  if (frame.bottom() > avail.bottom()) y = avail.bottom() - frame.height() + 1;
  x = std::max(x, avail.left());
  y = std::max(y, avail.top());
  if (x != frame.x() || y != frame.y()) move(x + (geometry().x() - frameGeometry().x()),
                                             y + (geometry().y() - frameGeometry().y()));
}

void MainWindow::showEvent(QShowEvent* event) {
  QMainWindow::showEvent(event);
  if (!fitted_once_) {
    fitted_once_ = true;
    fit_to_screen();
  }
}

void MainWindow::closeEvent(QCloseEvent* event) {
  if (!locked_ && !confirm_unsaved()) {
    event->ignore();
    return;
  }
  if (passphrase_) {
    passphrase_->clear();
    passphrase_.reset();
  }
  session_.clear_passphrase();
  editor_->clear_sensitive_state();
  QMainWindow::closeEvent(event);
}

bool MainWindow::confirm_unsaved() {
  if (!editor_ || !editor_->is_dirty()) return true;
  const auto choice = QMessageBox::question(
      this, tr("Unsaved changes"),
      tr("You have uncommitted edits in the plan editor. Save them before leaving this plan?"),
      QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
  if (choice == QMessageBox::Cancel) return false;
  if (choice == QMessageBox::Save) return editor_->commit_pending();
  editor_->revert_pending();
  return true;
}

void MainWindow::open_edit_plan_dialog() {
  if (locked_ || !edit_plan_dialog_) return;
  const QString display_name = session_.path().isEmpty() ? QString() : QFileInfo(session_.path()).fileName();
  edit_plan_dialog_->open_for_editing(display_name);
}

void MainWindow::choose_file() {
  const QString start = QFileInfo(QSettings().value(QStringLiteral("last_plan")).toString()).absolutePath();
  const QString path = QFileDialog::getOpenFileName(
      this, tr("Open plan"), start,
      tr("Plan files (*.rtplan *.json);;Encrypted plans (*.rtplan);;Plain JSON plans (*.json)"));
  if (path.isEmpty()) return;
  if (!locked_ && !confirm_unsaved()) return;
  open(path);
}

void MainWindow::remember_opened(const QString& path) {
  QSettings().setValue(QStringLiteral("last_plan"), QFileInfo(path).absoluteFilePath());
  library_.opened(path);
}

void MainWindow::my_plans_dialog() {
  PlanLibraryDialog dlg(library_, session_.path(), !open_plan_can_be_renamed(), !privacy_policy_.encrypted_only_exports, this);
  connect(&dlg, &PlanLibraryDialog::moved, this, &MainWindow::plan_file_moved);
  if (dlg.exec() != QDialog::Accepted) return;
  if (dlg.wants_new()) {
    new_plan_dialog();
  } else if (dlg.wants_browse()) {
    choose_file();
  } else if (!dlg.wants_compare().isEmpty()) {
    compare_plans_dialog(dlg.wants_compare());
  } else if (!dlg.chosen().isEmpty() && dlg.chosen() != session_.path()) {
    if (!locked_ && !confirm_unsaved()) return;
    open(dlg.chosen());
  }
}

void MainWindow::compare_plans_dialog(const QString& with) {
  QStringList ticked;
  if (!session_.path().isEmpty() && !locked_) ticked << session_.path();
  if (!with.isEmpty() && !ticked.contains(with)) ticked << with;
  ComparePlansDialog::Hooks hooks;
  hooks.rules_dir = session_.rules_dir();
  hooks.unlock = [this](const QString& path, QWidget* parent) { return passphrase_for(path, parent); };
  hooks.shows_encrypted = [this] {
    compare_shows_encrypted_ = true;
    reset_idle_timer();
  };
  ComparePlansDialog dlg(library_, ticked, std::move(hooks), this);
  compare_plans_ = &dlg;
  dlg.exec();
  compare_shows_encrypted_ = false;
  reset_idle_timer();
}

std::optional<SecureBuffer> MainWindow::passphrase_for(const QString& path, QWidget* parent) {
  if (path == session_.path() && passphrase_ && !locked_) return passphrase_->clone();
  const auto opens = [&path](const SecureBuffer& passphrase, QString* error) {
    try {
      read_plan_file(QFile::encodeName(path).toStdString(), &passphrase).clear();
      return true;
    } catch (const std::exception& e) {
      *error = QString::fromUtf8(e.what());
      return false;
    }
  };
  QString error;
  if (keychain_ && keychain_->is_available()) {
    auto saved = retrieve_plan_passphrase(*keychain_, QFile::encodeName(path).toStdString());
    if (saved.ok() && opens(*saved.secret, &error)) return std::move(*saved.secret);
  }
  error.clear();
  while (true) {
    PassphraseDialog dlg(PassphraseDialog::Mode::Unlock, tr("Unlock encrypted plan"),
                         tr("Enter the passphrase for %1:").arg(QFileInfo(path).fileName()), parent);
    if (!error.isEmpty()) dlg.set_error(error);
    if (dlg.exec() != QDialog::Accepted) return std::nullopt;
    SecureBuffer passphrase = dlg.take_passphrase();
    if (opens(passphrase, &error)) return passphrase;
    passphrase.clear();
  }
}

void MainWindow::snapshots_dialog() {
  if (locked_ || session_.path().isEmpty() || !confirm_unsaved()) return;
  SnapshotsDialog dlg(
      session_.path(), encrypted_, encrypted_ || !privacy_policy_.encrypted_only_exports,
      [this](const QString& s, QString* error) { return restore_open_plan(s, error); },
      [this](const QString& s, QString* error) { return open_snapshot_copy(s, error); }, this);
  dlg.exec();
}

bool MainWindow::restore_open_plan(const QString& snapshot, QString* error) {
  const QString path = session_.path();
  const auto refuse = [error](const QString& why) {
    if (error) *error = why;
    return false;
  };
  if (locked_ || path.isEmpty()) return refuse(tr("Unlock the plan first."));
  if (editor_->is_dirty()) return refuse(tr("Save or revert the plan's edits first."));
  // Only a snapshot this window can open again takes the plan's place.
  try {
    bool was_encrypted = false;
    SecureBuffer text = read_plan_file(QFile::encodeName(snapshot).toStdString(), passphrase_ ? &*passphrase_ : nullptr,
                                       &was_encrypted);
    (void)parse_plan_json(text, was_encrypted);
    text.clear();
    if (was_encrypted != encrypted_) return refuse(tr("That snapshot's encryption doesn't match the plan's."));
  } catch (const std::exception&) {
    return refuse(encrypted_ ? tr("The plan's passphrase doesn't open that snapshot, perhaps because it was changed "
                                  "since. Use Open as a new plan and enter the earlier one.")
                             : tr("That snapshot can't be read as a plan."));
  }
  if (!restore_snapshot(path, snapshot, error)) return false;
  if (encrypted_) return open_encrypted(path, passphrase_->clone(), error);
  open(path);
  return true;
}

bool MainWindow::open_snapshot_copy(const QString& snapshot, QString* error) {
  const QString name = QFileInfo(session_.path()).completeBaseName() + QLatin1Char(' ') +
                       QFileInfo(snapshot).completeBaseName().left(10);  // the date
  const QString copy = library_.copy_in(snapshot, name, error);
  if (copy.isEmpty()) return false;
  // After the dialog is gone: this can ask for a passphrase.
  QTimer::singleShot(0, this, [this, copy] { open(copy); });
  return true;
}

bool MainWindow::open_plan_can_be_renamed() const { return !locked_ && !(editor_ && editor_->is_dirty()); }

void MainWindow::plan_file_moved(const QString& from, const QString& to) {
  if (keychain_ && keychain_->is_available()) {
    const std::filesystem::path old_path = QFile::encodeName(from).toStdString();
    auto saved = retrieve_plan_passphrase(*keychain_, old_path);
    // Only forget the old entry once the new one is in.
    if (saved.ok() && store_plan_passphrase(*keychain_, QFile::encodeName(to).toStdString(), *saved.secret).ok()) {
      (void)remove_plan_passphrase(*keychain_, old_path);
    }
    if (saved.secret) saved.secret->clear();
  }
  if (from != session_.path() || locked_) return;
  QString error;
  if (!encrypted_) {
    open(to);
  } else if (passphrase_ && !open_encrypted(to, passphrase_->clone(), &error)) {
    failed(error);
  }
}

void MainWindow::new_plan_dialog() {
  if (!locked_ && !confirm_unsaved()) return;
  NewPlanDialog dlg(QDate::currentDate(), privacy_policy_.encrypted_only_exports, this);
  // A name in use, or going back from the passphrase, returns to what was
  // entered.
  while (dlg.exec() == QDialog::Accepted) {
    const auto plan = dlg.plan(nullptr);
    if (!plan) continue;
    QString error;
    const QString path = library_.path_for_new(dlg.plan_name(), dlg.encrypt(), &error);
    if (path.isEmpty()) {
      dlg.set_error(error);
      continue;
    }
    std::optional<SecureBuffer> passphrase;
    if (dlg.encrypt()) {
      PassphraseDialog ask(PassphraseDialog::Mode::SetNew, tr("Encrypt plan"),
                           tr("Choose a passphrase to encrypt %1:").arg(QFileInfo(path).fileName()), this);
      if (ask.exec() != QDialog::Accepted) continue;
      passphrase = ask.take_passphrase();
    }
    if (create_plan(path, *plan, std::move(passphrase), &error)) return;
    dlg.set_error(tr("The plan could not be saved: %1").arg(error));
  }
}

bool MainWindow::create_plan(const QString& path, const nlohmann::json& plan, std::optional<SecureBuffer> passphrase,
                             QString* error_out) {
  try {
    const std::filesystem::path file = QFile::encodeName(path).toStdString();
    const std::string text = plan.dump(2) + "\n";
    if (!passphrase) {
      require_plaintext_export_allowed(privacy_policy_, "a new plain JSON plan");
      write_file_atomic_private(file, text);
      open(path);
      return true;
    }
    write_file_atomic_private(file, encrypt_plan_text(text, *passphrase, kdf_profile_));
  } catch (const std::exception& e) {
    if (error_out) *error_out = QString::fromUtf8(e.what());
    return false;
  }
  return open_encrypted(path, std::move(*passphrase), error_out);
}

bool MainWindow::open_example(QString* error_out) {
  const QDir dir(QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("examples")));
  const QString path = dir.filePath(QStringLiteral("example-compare.json"));
  if (!QFileInfo::exists(path)) {
    // A resource's copy is read-only: make it one the editor can save.
    if (!QDir().mkpath(dir.path()) || !QFile::copy(QStringLiteral(":/examples/example-compare.json"), path) ||
        !QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner)) {
      if (error_out) *error_out = tr("The example could not be copied to %1.").arg(QDir::toNativeSeparators(path));
      return false;
    }
  }
  open(path);
  return true;
}

void MainWindow::choose_rules() {
  const QString dir = QFileDialog::getExistingDirectory(this, tr("Rules folder"), session_.rules_dir());
  if (dir.isEmpty()) return;
  QSettings().setValue(QStringLiteral("rules_dir"), dir);
  stale_rules_dismissed_ = false;
  session_.set_rules_dir(dir);
  refresh_rules_info();
}

bool MainWindow::showing_real() const {
  return result_ && !result_->real.empty() && units_picker_->currentIndex() == 1;
}

const std::vector<PlanResult>& MainWindow::shown_results() const {
  return showing_real() ? result_->real : result_->nominal;
}

void MainWindow::finished(std::shared_ptr<const SessionResult> result) {
  if (locked_) return;
  const QString keep_plan = plan_picker_->currentText();
  const bool keep_real = units_picker_->currentIndex() == 1;
  result_ = std::move(result);
  busy_->hide();
  editor_->load(session_.path());  // picks up saves from other editors
  sync_stress_settings();
  error_->hide();
  empty_->hide();
  tabs_->show();
  // Showing the results (and the Edit plan dock) can raise the minimum size, so
  // check again that the window still fits on the screen.
  if (isVisible()) QTimer::singleShot(0, this, [this] { fit_to_screen(); });

  {
    const QSignalBlocker block_plans(plan_picker_);
    const QSignalBlocker block_units(units_picker_);
    plan_picker_->clear();
    for (const auto& np : result_->plans) plan_picker_->addItem(QString::fromStdString(np.name));
    const int at = plan_picker_->findText(keep_plan);
    plan_picker_->setCurrentIndex(at >= 0 ? at : 0);
    plan_picker_->setEnabled(result_->plans.size() > 1);
    units_picker_->clear();
    units_picker_->addItem(tr("Nominal"));
    if (result_->inflation) {
      units_picker_->addItem(tr("%1 dollars (%2 inflation taken out)")
                                 .arg(result_->plans.front().plan.start_year)
                                 .arg(percent(*result_->inflation)));
      units_picker_->setCurrentIndex(keep_real ? 1 : 0);
    }
    units_picker_->setEnabled(result_->inflation.has_value());
    units_picker_->setToolTip(result_->inflation ? tr("Start-year dollars divide each year by the plan's inflation")
                                                 : tr("Set \"inflation\" in the plan to see start-year dollars"));
  }
  tabs_->setTabEnabled(tabs_->indexOf(compare_page_), result_->plans.size() > 1);
  best_plan_page_->set_plan(result_->path, result_->plans.front(), result_->inflation, editor_->base_fingerprint());
  claiming_page_->set_plan(result_->path, result_->plans.front().plan, result_->inflation, editor_->base_fingerprint());
  show_selection();
  update_security_ui();
  const auto n = result_->plans.size();
  QString ran = n == 1 ? tr("Ran 1 plan") : tr("Ran %1 plans").arg(n);
  if (result_->search) ran += tr(", %1 strategies").arg(result_->search->combinations);
  if (result_->stress) ran += tr(", %1 stress runs").arg(result_->stress->result.sequences.size());
  const QString status_text = tr("%1 in %2 ms at %3")
                                  .arg(ran)
                                  .arg(result_->milliseconds)
                                  .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")));
  status_->setText(status_text);
  status_->setToolTip(tr("%1\nRules folder: %2").arg(status_text, QDir::toNativeSeparators(session_.rules_dir())));
}

void MainWindow::failed(const QString& message) {
  if (locked_) return;
  busy_->hide();
  if (!session_.path().isEmpty()) editor_->load(session_.path());
  sync_stress_settings();
  const QString plain = friendly_error(message);
  error_->setText(result_ ? tr("The plan could not run: %1\nShowing the last results that ran.").arg(plain)
                          : tr("The plan could not run: %1").arg(plain));
  error_->setToolTip(plain == message ? QString() : message);  // the parser's own words
  error_->show();
  status_->setText(tr("Error at %1").arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss"))));
}

void MainWindow::show_selection() {
  if (!result_) return;
  const auto& results = shown_results();
  const int i = std::max(0, plan_picker_->currentIndex());
  const auto& np = result_->plans.at(static_cast<std::size_t>(i));
  const auto& r = results.at(static_cast<std::size_t>(i));
  years_.set_plan(np.plan, r);
  hide_empty_year_columns();
  compare_.set_plans(result_->plans, results);
  fill_summary(np.plan, r);
  fill_summary_best();
  fill_charts(np.plan, r);
  fill_search();
  fill_stress();
  refresh_rules_info();
}

void MainWindow::set_returns_file(const QString& path) {
  returns_file_ = path;
  apply_stress();
}

StressSpec MainWindow::stress_spec() const {
  const auto hundredths = [](const QDoubleSpinBox* box) {
    return Decimal::from_units(static_cast<std::int64_t>(std::llround(box->value() * 100.0)), 4);
  };
  const int idx = stress_method_->currentIndex();
  StressSpec spec;
  spec.stock_share = Decimal::from_units(stress_stocks_->value(), 2);
  spec.method = idx == 2   ? StressSpec::Method::Parametric
                : idx == 1 ? StressSpec::Method::Bootstrap
                           : StressSpec::Method::Historical;
  spec.historical_inflation = stress_historical_inflation_->isChecked();
  spec.fee = hundredths(stress_fee_);
  spec.runs = stress_runs_->value();
  spec.seed = static_cast<std::uint64_t>(stress_seed_->value());
  spec.mean_return = hundredths(stress_mean_);
  spec.stddev_return = hundredths(stress_stddev_);
  return spec;
}

void MainWindow::show_stress_spec(const StressSpec& spec) {
  const auto percent_of = [](const Decimal& d) { return std::stod(d.to_string()) * 100.0; };
  const QSignalBlocker blocks[] = {QSignalBlocker(stress_stocks_),  QSignalBlocker(stress_fee_),
                                   QSignalBlocker(stress_method_),  QSignalBlocker(stress_historical_inflation_),
                                   QSignalBlocker(stress_runs_),    QSignalBlocker(stress_seed_),
                                   QSignalBlocker(stress_mean_),    QSignalBlocker(stress_stddev_)};
  stress_stocks_->setValue(static_cast<int>(std::lround(percent_of(spec.stock_share))));
  stress_fee_->setValue(percent_of(spec.fee));
  stress_method_->setCurrentIndex(spec.method == StressSpec::Method::Parametric  ? 2
                                  : spec.method == StressSpec::Method::Bootstrap ? 1
                                                                                 : 0);
  stress_historical_inflation_->setChecked(spec.historical_inflation);
  stress_runs_->setValue(spec.runs);
  stress_seed_->setValue(static_cast<int>(spec.seed));
  stress_mean_->setValue(percent_of(spec.mean_return));
  stress_stddev_->setValue(percent_of(spec.stddev_return));
}

void MainWindow::sync_stress_settings() {
  const auto saved = editor_->stress_settings();
  if (!saved) {  // locked, or a file that can't be read
    update_stress_save();
    return;
  }
  const bool other_plan = stress_path_ != session_.path();
  stress_path_ = session_.path();
  if (*saved != stress_saved_ || (other_plan && !saved->is_null())) {
    try {
      show_stress_spec(stress_settings_from_json(saved->is_null() ? stress_defaults_ : *saved));
      stress_saved_ = *saved;
      stress_loaded_ = stress_settings_to_json(stress_spec());
      if (stress_toggle_->isChecked()) {
        apply_stress();
      } else {
        enable_stress_controls();
      }
    } catch (const std::exception&) {
      // The plan can't run with these either, and the window says why.
    }
  }
  update_stress_save();
}

void MainWindow::save_stress_settings() {
  const nlohmann::json shown = stress_settings_to_json(stress_spec());
  const nlohmann::json saved = shown == stress_defaults_ ? nlohmann::json(nullptr) : shown;
  if (locked_ || !editor_->set_stress_settings(saved)) {
    status_->setText(tr("The stress test settings weren't saved. %1").arg(editor_->message()->text()));
    return;
  }
  stress_saved_ = saved;
  stress_loaded_ = shown;
  update_stress_save();
}

void MainWindow::update_stress_save() {
  if (!editor_) return;  // the window is still being built
  const bool open = !locked_ && editor_->stress_settings().has_value();
  const bool changed = stress_settings_to_json(stress_spec()) != stress_loaded_;
  const bool edits = editor_->is_dirty();
  stress_save_->setEnabled(open && changed && !edits);
  stress_save_->setText(open && !changed && !stress_saved_.is_null() ? tr("Saved with plan") : tr("Save with plan"));
  stress_save_->setToolTip(edits ? tr("Save or revert the plan's other edits first")
                                 : tr("Keeps these settings in the plan file, so they are here when you open it again"));
}

void MainWindow::enable_stress_controls() {
  const int idx = stress_method_->currentIndex();
  const bool bootstrap = idx == 1;
  const bool parametric = idx == 2;
  stress_stocks_->setEnabled(!parametric);
  stress_historical_inflation_->setEnabled(!parametric);
  stress_mean_->setEnabled(parametric);
  stress_stddev_->setEnabled(parametric);
  stress_runs_->setEnabled(bootstrap || parametric);
  stress_seed_->setEnabled(bootstrap || parametric);
}

void MainWindow::apply_stress() {
  enable_stress_controls();
  update_stress_save();
  if (stress_toggle_->isChecked()) {
    StressOptions o;
    o.returns_file = returns_file_;
    o.spec = stress_spec();
    if (o.spec.method == StressSpec::Method::Parametric) o.spec.historical_inflation = false;
    session_.set_stress(std::move(o));
  } else {
    session_.set_stress(std::nullopt);
  }
  fill_stress();
}

void MainWindow::fill_stress() {
  // Only a result run with the settings now shown; a rerun is on its way otherwise.
  const SessionStress* s = result_ && result_->stress && stress_toggle_->isChecked() ? &*result_->stress : nullptr;
  if (s) {
    const StressSpec wanted = stress_spec();
    const auto& spec = s->spec;
    const bool parametric = wanted.method == StressSpec::Method::Parametric;
    const bool drawn = parametric || wanted.method == StressSpec::Method::Bootstrap;
    if (spec.method != wanted.method || spec.fee != wanted.fee ||
        (!parametric && (spec.stock_share != wanted.stock_share || spec.historical_inflation != wanted.historical_inflation)) ||
        (drawn && (spec.runs != wanted.runs || spec.seed != wanted.seed)) ||
        (parametric && (spec.mean_return != wanted.mean_return || spec.stddev_return != wanted.stddev_return))) {
      s = nullptr;
    }
  }
  stress_model_.set_result(s ? &s->result : nullptr, s ? &s->summary : nullptr);
  const bool stress_on = stress_toggle_->isChecked();
  stress_toggle_row_->setVisible(stress_on);
  stress_chart_tabs_->setVisible(stress_on);
  stress_view_->setVisible(stress_on);
  stress_start_->setVisible(!stress_on);
  if (!s) {
    stress_fan_chart_->clear();
    stress_chart_->clear();
    if (!stress_toggle_->isChecked()) {
      stress_summary_->setText(tr("Shows how often your money lasts. It runs every plan in the file through past markets "
                                  "since 1928, or through random ones, and shows how often each runs out and how far "
                                  "apart the outcomes are."));
    } else if (result_ && !result_->stress_error.isEmpty() && !session_.running()) {
      stress_summary_->setText(tr("The stress test could not run: %1").arg(result_->stress_error));
    } else {
      stress_summary_->setText(tr("Stress testing…"));
    }
    return;
  }
  const auto& spec = s->spec;
  const int start = result_->plans.front().plan.start_year;
  const int end = result_->plans.front().plan.end_year;
  const auto runs = s->result.sequences.size();
  QString text;
  if (spec.method == StressSpec::Method::Parametric) {
    text = tr("%1 parametric Monte Carlo trials of %2 years (seed %3): annual nominal return mean %4, volatility %5 "
              "(lognormal), on %6 inflation (%7). Ending values are after tax, in %8 dollars.")
               .arg(runs)
               .arg(end - start + 1)
               .arg(spec.seed)
               .arg(percent(spec.mean_return), percent(spec.stddev_return), percent(spec.inflation),
                    s->plan_inflation ? tr("the plan's") : tr("the plan sets none, so 2.5% is assumed"))
               .arg(start);
  } else {
    text = spec.method == StressSpec::Method::Historical
               ? tr("%1 historical runs of %2 years: every window in %3–%4.")
                     .arg(runs)
                     .arg(end - start + 1)
                     .arg(s->history_first)
                     .arg(s->history_last)
               : tr("%1 runs of %2 years drawn at random from %3–%4 (seed %5).")
                     .arg(runs)
                     .arg(end - start + 1)
                     .arg(s->history_first)
                     .arg(s->history_last)
                     .arg(spec.seed);
    if (spec.historical_inflation) {
      text += tr(" %1 stocks, the rest 10-year Treasuries; cash earns T-bill returns. Returns and inflation are each "
                 "year's own: spending, the COLA and brackets follow that year's inflation. Ending values are after "
                 "tax, in %2 dollars.")
                  .arg(percent(spec.stock_share))
                  .arg(start);
    } else {
      text += tr(" %1 stocks, the rest 10-year Treasuries; cash earns T-bill returns. Returns are made real, then put "
                 "on %2 inflation (%3). Ending values are after tax, in %4 dollars.")
                  .arg(percent(spec.stock_share), percent(spec.inflation),
                       s->plan_inflation ? tr("the plan's") : tr("the plan sets none, so 2.5% is assumed"))
                  .arg(start);
    }
  }
  if (!spec.fee.is_zero()) text += tr(" Fees of %1 a year come out of every return except cash's.").arg(percent(spec.fee));
  for (const auto& p : s->result.plans) {
    if (p.own_stock_shares.empty()) continue;
    text += spec.method == StressSpec::Method::Parametric
                ? tr(" %1's stock shares by account don't apply here: every account gets the same return.")
                      .arg(QString::fromStdString(p.name))
                : tr(" In %1, stocks are %2; other accounts %3.")
                      .arg(QString::fromStdString(p.name), QString::fromStdString(p.own_stock_shares),
                           percent(spec.stock_share));
    if (p.stocks_at_start && p.stocks_at_end) {
      text += tr(" Of all its money, %1 is in stocks at the start and %2 at the end (median).")
                  .arg(percent(*p.stocks_at_start), percent(*p.stocks_at_end));
    }
  }
  QStringList shorts;
  for (std::size_t i = 0; i < s->summary.size(); ++i) {
    const auto& p = s->summary[i];
    if (p.short_runs.empty()) continue;
    QStringList labels;
    for (std::size_t n = 0; n < p.short_runs.size() && n < 5; ++n) {
      labels << QString::fromStdString(s->result.sequences.at(p.short_runs[n]).label);
    }
    if (p.short_runs.size() > 5) labels << tr("%1 more").arg(p.short_runs.size() - 5);
    shorts << tr("%1 runs short in %2 of %3 (%4).")
                  .arg(QString::fromStdString(p.name))
                  .arg(p.short_runs.size())
                  .arg(p.runs)
                  .arg(labels.join(QStringLiteral(", ")));
  }
  for (const auto& p : s->summary) {
    if (!p.guardrails) continue;
    shorts << tr("%1's guardrails cut spending in %2 of %3 runs and raised it in %4. Lifetime spending was %5 at "
                 "the median (%6 as planned); the lowest year's was %7 at the median and %8 at the 10th percentile.")
                  .arg(QString::fromStdString(p.name))
                  .arg(p.runs_with_cuts)
                  .arg(p.runs)
                  .arg(p.runs_with_raises)
                  .arg(dollars(p.median_spending_real), dollars(p.planned_spending_real),
                       dollars(p.lowest_spending_p50), dollars(p.lowest_spending_p10));
  }
  if (shorts.isEmpty()) {
    text += s->summary.size() == 1 ? tr(" The plan never runs short of money.")
                                   : tr(" No plan runs short of money.");
  } else {
    text += QLatin1Char(' ') + shorts.join(QLatin1Char(' '));
  }
  text += spec.method == StressSpec::Method::Parametric ? tr(" Parametric model, not a forecast.")
                                                        : tr(" Past returns, not a forecast.");
  stress_summary_->setText(text);

  // Populate year-by-year fan chart for the selected plan.
  const std::size_t sel =
      std::min<std::size_t>(static_cast<std::size_t>(std::max(0, plan_picker_->currentIndex())), s->result.plans.size() - 1);
  const auto& pr = s->result.plans[sel];
  const auto& ps = s->summary[sel];
  const bool use_real = showing_real();
  const auto& det_vec = use_real ? result_->real : result_->nominal;
  const PlanResult* det = sel < det_vec.size() ? &det_vec[sel] : nullptr;
  std::vector<FanBandPoint> fan_points;
  fan_points.reserve(pr.bands.size());
  for (std::size_t i = 0; i < pr.bands.size(); ++i) {
    const auto& b = pr.bands[i];
    FanBandPoint pt;
    pt.year = b.year;
    pt.p10 = (use_real ? b.p10_real : b.p10).cents();
    pt.p25 = (use_real ? b.p25_real : b.p25).cents();
    pt.p50 = (use_real ? b.p50_real : b.p50).cents();
    pt.p75 = (use_real ? b.p75_real : b.p75).cents();
    pt.p90 = (use_real ? b.p90_real : b.p90).cents();
    if (det && i < det->years.size()) {
      const auto& y = det->years[i];
      Money tot = y.cash_end + y.brokerage_end;
      for (const auto& person : y.people) tot += person.traditional_end + person.roth_end;
      pt.baseline = tot.cents();
    }
    fan_points.push_back(pt);
  }
  const double rate = runs > 0 ? static_cast<double>(ps.funded) / static_cast<double>(runs) : 1.0;
  const QString badge = tr("Success rate: %1 (%2 / %3 trials)").arg(share(ps.funded, runs)).arg(ps.funded).arg(runs);
  const QString units = use_real ? tr("%1 dollars").arg(start) : tr("nominal dollars");
  const QString fan_title = tr("Portfolio balance fan chart — %1 (%2)").arg(QString::fromStdString(pr.name), units);
  QString fan_sub;
  if (!fan_points.empty()) {
    const auto& last = fan_points.back();
    fan_sub = tr("Ending %1: 10th %2  ·  Median %3  ·  90th %4")
                  .arg(last.year)
                  .arg(dollars(Money::from_cents(last.p10)), dollars(Money::from_cents(last.p50)),
                       dollars(Money::from_cents(last.p90)));
  }
  stress_fan_chart_->set_data(fan_title, badge, rate, fan_sub, std::move(fan_points));

  std::vector<RangeRow> rows;
  for (const auto& p : s->summary) {
    rows.push_back({QString::fromStdString(p.name), p.p10.cents(), p.p25.cents(), p.p50.cents(), p.p75.cents(),
                    p.p90.cents(), tr("Funded in %1 of runs").arg(share(p.funded, p.runs))});
  }
  stress_chart_->set_data(tr("Ending value after tax across %1 runs (%2 dollars)").arg(runs).arg(start), std::move(rows));
}

void MainWindow::fill_charts(const Plan& plan, const PlanResult& r) {
  ChartPair series = chart_series(plan, r);
  const QString units = showing_real() ? tr(" (%1 dollars)").arg(plan.start_year) : QString();
  balances_chart_->set_data(tr("Balances at the end of each year") + units, series.years, std::move(series.balances));
  tax_chart_->set_data(tr("Tax each year") + units, series.years, std::move(series.taxes));
  charts_note_->setText(r.irmaa_unknown ? tr("IRMAA is unknown in some years (no MAGI on record) and shows as $0 "
                                             "there. Hover a year for its figures; the year-by-year tab has them all.")
                                        : tr("Hover a year for its figures; the year-by-year tab has them all."));

  // MAGI vs. IRMAA Brackets chart.
  const int plan_idx = std::max(0, plan_picker_->currentIndex());
  const PlanResult& nom = result_->nominal.at(static_cast<std::size_t>(plan_idx));
  const std::optional<Decimal> real_inf = showing_real() ? result_->inflation : std::nullopt;
  auto magi_rows = build_magi_irmaa_data(plan, nom, r, session_.rules_dir(), real_inf);
  magi_irmaa_chart_->set_data(tr("Annual MAGI vs. IRMAA brackets") + units, std::move(magi_rows));
  QString magi_note = tr("Dashed lines show IRMAA cliff thresholds for each year's filing status. "
                         "Hover any year for MAGI, lookback or Form SSA-44 tier, headroom, and annual surcharge.");
  if (r.irmaa_unknown) {
    magi_note += tr(" Years with missing lookback MAGI are marked with a dashed ring.");
  }
  magi_irmaa_note_->setText(magi_note);

  // Scenario Comparison chart.
  rebuild_variant_toggles();
  fill_scenario_compare();

  // Cashflow Sankey chart.
  if (sankey_chart_) {
    const int prev_year = sankey_chart_->current_sankey() ? sankey_chart_->current_sankey()->year : -1;
    std::vector<CashflowSankey> sankeys;
    sankeys.reserve(r.years.size());
    int selected_idx = 0;
    {
      const QSignalBlocker b1(sankey_year_picker_);
      const QSignalBlocker b2(sankey_year_slider_);
      sankey_year_picker_->clear();
      for (std::size_t i = 0; i < r.years.size(); ++i) {
        sankeys.push_back(build_year_sankey(r.years[i]));
        sankey_year_picker_->addItem(QString::number(r.years[i].year), r.years[i].year);
        if (r.years[i].year == prev_year) selected_idx = static_cast<int>(i);
      }
      const int max_idx = sankeys.empty() ? 0 : static_cast<int>(sankeys.size()) - 1;
      sankey_year_slider_->setRange(0, max_idx);
      sankey_year_slider_->setValue(selected_idx);
      if (!sankeys.empty()) sankey_year_picker_->setCurrentIndex(selected_idx);
    }
    sankey_chart_->set_data(tr("Household cashflow") + units, std::move(sankeys));
    if (sankey_chart_->year_count() > 0) sankey_chart_->set_year_index(selected_idx);
    const int count = sankey_chart_->year_count();
    sankey_prev_btn_->setEnabled(count > 0 && selected_idx > 0);
    sankey_next_btn_->setEnabled(count > 0 && selected_idx + 1 < count);
    sankey_note_->setText(
        tr("Sources (left) balance Uses (right) through total household cashflow. "
           "Step through years above or hover any ribbon for exact figures."));
  }
}

void MainWindow::rebuild_variant_toggles() {
  if (!result_) return;
  // Preserve prior check states by plan name.
  std::map<QString, bool> prior;
  for (const QCheckBox* cb : variant_toggles_) {
    prior[cb->text()] = cb->isChecked();
  }
  while (QLayoutItem* item = variant_toggles_layout_->takeAt(0)) {
    delete item->widget();
    delete item;
  }
  variant_toggles_.clear();

  const bool multi = result_->plans.size() > 1;
  variant_toggles_bar_->setVisible(multi);
  if (auto* vs = findChild<QScrollArea*>(QStringLiteral("variant_toggles_scroll"))) vs->setVisible(multi);
  if (!multi) return;

  variant_toggles_layout_->addWidget(new QLabel(tr("Scenarios:"), variant_toggles_bar_));
  for (std::size_t i = 0; i < result_->plans.size(); ++i) {
    const QString name = QString::fromStdString(result_->plans[i].name);
    auto* cb = new QCheckBox(name, variant_toggles_bar_);
    const auto it = prior.find(name);
    cb->setChecked(it == prior.end() ? true : it->second);
    const int idx = static_cast<int>(i);
    connect(cb, &QCheckBox::toggled, this,
            [this, idx](bool checked) { scenario_compare_chart_->set_series_visible(idx, checked); });
    variant_toggles_layout_->addWidget(cb);
    variant_toggles_.push_back(cb);
  }
  variant_toggles_layout_->addStretch(1);
}

void MainWindow::fill_scenario_compare() {
  if (!result_ || result_->plans.empty()) return;
  const auto& results = shown_results();
  const auto metric = static_cast<ComparisonMetric>(compare_metric_picker_->currentData().toInt());
  const Plan& base_plan = result_->plans.front().plan;
  const PlanResult& base_res = results.front();

  std::vector<int> years;
  years.reserve(base_res.years.size());
  for (const auto& y : base_res.years) years.push_back(y.year);

  auto series = build_scenario_series(result_->plans, results, metric);
  for (std::size_t i = 0; i < series.size() && i < variant_toggles_.size(); ++i) {
    series[i].visible = variant_toggles_[i]->isChecked();
  }
  // Annotate milestones from the currently selected plan (or base plan).
  const int sel_idx = std::clamp(plan_picker_->currentIndex(), 0, static_cast<int>(result_->plans.size()) - 1);
  auto milestones = extract_plan_milestones(result_->plans[static_cast<std::size_t>(sel_idx)].plan,
                                            results[static_cast<std::size_t>(sel_idx)]);

  const QString units = showing_real() ? tr(" (%1 dollars)").arg(base_plan.start_year) : QString();
  scenario_compare_chart_->set_data(comparison_metric_label(metric) + units, std::move(years), std::move(series),
                                    std::move(milestones));
  scenario_compare_chart_->set_show_annotations(compare_annotations_toggle_->isChecked());
  scenario_compare_note_->setText(
      result_->plans.size() > 1
          ? tr("Comparing base plan and %1 scenario variant(s). Milestone pills show events from the selected plan; "
               "hover any year for values and deltas vs. base.")
                .arg(result_->plans.size() - 1)
          : tr("Showing base plan trajectory with life and tax milestone annotations. Add variants in Edit plan to "
               "overlay scenarios side by side."));
}

void MainWindow::export_chart_png(const QString& suggested_name, const std::function<bool(const QString&)>& saver) {
  try {
    require_plaintext_export_allowed(privacy_policy_, "unencrypted PNG chart export");
  } catch (const EncryptedOnlyExportError& e) {
    QMessageBox::warning(this, tr("Export blocked"), QString::fromUtf8(e.what()));
    return;
  }
  const QString dir = session_.path().isEmpty() ? QDir::homePath() : QFileInfo(session_.path()).absolutePath();
  const QString dest = QFileDialog::getSaveFileName(this, tr("Export chart as PNG"),
                                                    QDir(dir).filePath(suggested_name),
                                                    tr("PNG images (*.png)"));
  if (dest.isEmpty()) return;
  if (saver(dest)) {
    statusBar()->showMessage(tr("Exported chart to %1").arg(QFileInfo(dest).fileName()), 5000);
  } else {
    QMessageBox::warning(this, tr("Export failed"), tr("Could not write %1.").arg(dest));
  }
}

void MainWindow::show_help(const QString& page) {
  // One window, beside the plan rather than over it.
  if (!help_) help_ = new HelpDialog(this);
  help_->show_page(page);
  help_->show();
  help_->raise();
  help_->activateWindow();
}

void MainWindow::hide_empty_year_columns() {
  QStringList empty;
  for (int c = 0; c < years_.columnCount(); ++c) {
    const bool none = years_.empty_column(c);
    if (none) empty << years_.headerData(c, Qt::Horizontal).toString();
    // The year is the row's header.
    years_view_->setColumnHidden(c, c == 0 || (none && !show_empty_columns_));
  }
  years_hidden_->setVisible(!empty.isEmpty());
  years_hidden_->setText(
      show_empty_columns_
          ? QStringLiteral("<a href=\"#\">%1</a>").arg(tr("Hide the columns with nothing in them"))
          : tr("Not shown, because they have nothing in any year: %1.").arg(empty.join(QStringLiteral(", ")).toHtmlEscaped()) +
                QStringLiteral(" <a href=\"#\">%1</a>").arg(tr("Show them")));
}

void MainWindow::fill_search() {
  const bool real = showing_real();
  const SearchResult* r = !result_ ? nullptr : real && result_->search_real ? &*result_->search_real
                                              : result_->search ? &*result_->search : nullptr;
  search_model_.set_result(r);
  const bool search_on = search_toggle_->isChecked();
  search_toggle_row_->setVisible(search_on);
  search_view_->setVisible(search_on);
  search_start_->setVisible(!search_on);
  if (!r) {
    search_summary_->setText(search_toggle_->isChecked()
                                 ? tr("Searching…")
                                 : tr("Finds a better way to convert and withdraw. It runs your base plan with many "
                                      "combinations of Roth conversions, income limits and withdrawal order, and ranks "
                                      "them by what is left at the end."));
    return;
  }
  const auto& best = r->runs.front();
  const QString measure = r->after_tax ? tr("the value after tax at the end") : tr("the total of the ending balances");
  const QString units = real ? tr("in %1 dollars").arg(result_->plans.front().plan.start_year) : tr("in nominal dollars");
  QString text = tr("Tried %1 combinations: %2 different results, ranked by %3, %4. Best: %5, %6.")
                     .arg(r->combinations)
                     .arg(r->runs.size())
                     .arg(measure, units, QString::fromStdString(best.strategy.label()), dollars(best.value));
  if (r->as_written_rank == 1) {
    text += tr(" The plan as written is already the best.");
  } else if (r->as_written_rank > 0) {
    text += tr(" The plan as written ranks %1 of %2").arg(r->as_written_rank).arg(r->runs.size());
    if (best.unfunded == Money{} && r->as_written.unfunded == Money{}) {
      text += tr(", %1 behind the best.").arg(dollars(best.value - r->as_written.value));
    } else {
      text += QLatin1Char('.');
    }
  }
  if (result_->plans.size() > 1) text += tr(" Searched the base plan; its variants are not used.");
  text += tr(" Best only under the plan's assumptions (returns, inflation, tax law).");
  search_summary_->setText(text);
}

// "A", "A and B", "A, B and C".
QString join_names(const QStringList& names) {
  if (names.size() <= 1) return names.join(QString());
  return MainWindow::tr("%1 and %2").arg(QStringList(names.mid(0, names.size() - 1)).join(QStringLiteral(", ")), names.back());
}

void MainWindow::fill_summary(const Plan& plan, const PlanResult& r) {
  const bool real = showing_real();
  summary_title_->setText(QStringLiteral("%1 · %2–%3 · %4")
                              .arg(QString::fromStdString(result_->plans.at(static_cast<std::size_t>(std::max(0, plan_picker_->currentIndex()))).name))
                              .arg(plan.start_year)
                              .arg(plan.end_year)
                              .arg(filing_status_label(plan.filing.status)));
  summary_units_->setText(real ? tr("In %1 dollars: each year divided by %2 inflation a year since %1.")
                                     .arg(plan.start_year)
                                     .arg(percent(*result_->inflation))
                               : tr("In nominal dollars: each year's own."));
  summary_value_->setText(dollars(ending_value(r)));
  summary_value_note_->setText(
      r.ending_after_tax
          ? tr("After tax at the end of %1: traditional money counted after %2 tax.")
                .arg(plan.end_year)
                .arg(percent(*plan.ending_traditional_tax_rate))
          : tr("The total of the balances at the end of %1. Set ending_traditional_tax_rate to value them after tax.")
                .arg(plan.end_year));
  QString tax_detail = tr("%1 (federal %2, state %3, IRMAA %4")
                           .arg(dollars(r.total), dollars(r.total_federal), dollars(r.total_state),
                                dollars(r.total_irmaa));
  if (r.total_payroll > Money{}) tax_detail += tr(", payroll %1").arg(dollars(r.total_payroll));
  if (r.total_early_withdrawal_penalty > Money{}) {
    tax_detail += tr(", early penalty %1").arg(dollars(r.total_early_withdrawal_penalty));
  }
  tax_detail += QStringLiteral(")");
  summary_tax_->setText(tax_detail);
  if (!plan.spending) {
    summary_funded_->setText(tr("No spending in the plan: taxes are reported, not paid from the accounts."));
  } else if (r.total_unfunded == Money{}) {
    summary_funded_->setText(tr("Fully funded: every year's spending and tax is paid."));
  } else {
    int first = 0;
    for (const auto& y : r.years) {
      if (y.unfunded > Money{}) {
        first = y.year;
        break;
      }
    }
    summary_funded_->setText(tr("Short by %1 in all, from %2.").arg(dollars(r.total_unfunded)).arg(first));
  }
  QString balances = tr("traditional %1, Roth %2").arg(dollars(r.ending_traditional), dollars(r.ending_roth));
  if (plan.spending || r.ending_cash.cents() != 0) balances += tr(", cash %1").arg(dollars(r.ending_cash));
  if (plan.has_brokerage() || r.ending_brokerage.cents() != 0) {
    balances += tr(", brokerage %1").arg(dollars(r.ending_brokerage));
  }
  summary_balances_->setText(balances);
  const HeirEstateSummary heirs = heir_estate(plan, r);
  summary_heirs_->setText(dollars(heirs.net_after_tax_estate));
  QString heirs_note =
      tr("Gross ending balances %1, less %2 of heir income tax on traditional %3 at %4%5. Roth %6 and cash %7 "
         "pass tax-free; brokerage %8 at market value (step-up in basis removes %9 of unrealized gain).")
          .arg(dollars(heirs.gross_ending), dollars(heirs.traditional_heir_tax), dollars(heirs.traditional),
               percent(heirs.heir_marginal_rate), heirs.heir_rate_is_default ? tr(" (default)") : QString(),
               dollars(heirs.roth), dollars(heirs.cash), dollars(heirs.brokerage),
               dollars(heirs.brokerage_gain_stepped_up));
  if (heirs.ird_deduction > Money{}) {
    heirs_note += tr(" The heir tax is after deducting %1 of estate tax on the traditional balance (IRC 691(c)).")
                      .arg(dollars(heirs.ird_deduction));
  }
  if (heirs.mortgage > Money{}) {
    heirs_note += tr(" Mortgage still owed at the end: %1 (not subtracted; the home's value is not modeled).")
                      .arg(dollars(heirs.mortgage));
  }
  summary_heirs_note_->setText(heirs_note);
  const QStringList notes = plan_summary_notes(r, real);
  summary_notes_->setText(notes.isEmpty() ? tr("None.") : notes.join(QLatin1Char('\n')));
}

void MainWindow::fill_summary_best() {
  const auto on_show = static_cast<std::size_t>(std::max(0, plan_picker_->currentIndex()));
  const QString own_note =
      on_show < result_->plans.size() ? QString::fromStdString(result_->plans[on_show].note).trimmed() : QString();
  summary_own_note_->setText(own_note);
  summary_own_note_->setVisible(!own_note.isEmpty());

  const auto& results = shown_results();
  const std::size_t n = std::min(result_->plans.size(), results.size());
  if (n < 2) {
    summary_best_->clear();
    summary_best_->hide();
    return;
  }
  // The same ending value Summary and Strategies compared show: after tax when
  // the plan sets ending_traditional_tax_rate, otherwise the balances' total.
  Money best = ending_value(results[0]);
  for (std::size_t i = 1; i < n; ++i) best = std::max(best, ending_value(results[i]));
  QStringList winners;
  std::size_t first_winner = n;
  bool all_after_tax = true;
  for (std::size_t i = 0; i < n; ++i) {
    if (ending_value(results[i]) == best) {
      if (first_winner == n) first_winner = i;
      winners << QString::fromStdString(result_->plans[i].name);
      all_after_tax = all_after_tax && results[i].ending_after_tax.has_value();
    }
  }
  const std::size_t selected = static_cast<std::size_t>(std::max(0, plan_picker_->currentIndex()));
  const bool selected_wins = selected < n && ending_value(results[selected]) == best;
  const QString units = showing_real() ? tr("in %1 dollars").arg(result_->plans.front().plan.start_year)
                                       : tr("in nominal dollars");
  const QString metric = all_after_tax ? tr("after-tax ending value") : tr("ending value");
  QString text;
  if (winners.size() == 1) {
    text = tr("<b>Best:</b> %1, highest %2 at %3 (%4).")
               .arg(winners.front().toHtmlEscaped(), metric, dollars(best), units);
  } else {
    text = tr("<b>Tie for best:</b> %1, highest %2 at %3 (%4).")
               .arg(join_names(winners).toHtmlEscaped(), metric, dollars(best), units);
  }
  if (selected_wins) {
    text += winners.size() == 1 ? tr(" This plan is the best.") : tr(" This plan ties for best.");
  } else {
    text += QStringLiteral(" <a href=\"#%1\">%2</a>").arg(first_winner).arg(tr("Show it"));
  }
  if (summary_best_->text() != text) summary_best_->setText(text);
  summary_best_->show();

  // Mark the plan on show in the title when it is (tied for) the best.
  if (selected_wins) {
    const QString marked = tr("Best · ") + summary_title_->text();
    if (summary_title_->text() != marked) summary_title_->setText(marked);
  }
}



void MainWindow::schedule_startup_update_check() {
  // App tests set this organization so constructing a window never reaches the network.
  if (QCoreApplication::organizationName() == QLatin1String("RetireTier-tests")) return;
  if (qEnvironmentVariableIsSet("RETIRETIER_NO_STARTUP_UPDATE_CHECK")) return;
  QTimer::singleShot(UpdateDialog::kStartupCheckDelayMs, this, [this] { run_startup_update_check(); });
}

void MainWindow::run_startup_update_check() {
  if (!UpdateDialog::startup_update_check_enabled()) return;
  if (!privacy_policy_.network.allows(NetworkFeature::AppUpdateCheck)) return;
  const QDateTime now = QDateTime::currentDateTimeUtc();
  if (!UpdateDialog::startup_update_check_due(now)) return;
  UpdateDialog::record_startup_update_check(now);
  startup_update_dialog_ = create_update_dialog();
  startup_update_dialog_->setModal(false);
  startup_update_dialog_->start_background_check();
}

void MainWindow::load_privacy_policy() {
  UpdateDialog::migrate_update_check_settings();
  QSettings s;
  privacy_policy_.network.allow_update_checks = s.value(QStringLiteral("privacy/allow_update_checks"), true).toBool();
  privacy_policy_.network.allow_rules_update_checks =
      s.value(QStringLiteral("privacy/allow_rules_update_checks"), false).toBool();
  privacy_policy_.encrypted_only_exports = s.value(QStringLiteral("privacy/encrypted_only_exports"), false).toBool();
}

void MainWindow::save_privacy_policy() const {
  QSettings s;
  s.setValue(QStringLiteral("privacy/allow_update_checks"), privacy_policy_.network.allow_update_checks);
  s.setValue(QStringLiteral("privacy/allow_rules_update_checks"), privacy_policy_.network.allow_rules_update_checks);
  s.setValue(QStringLiteral("privacy/encrypted_only_exports"), privacy_policy_.encrypted_only_exports);
}

void MainWindow::set_privacy_policy(const PrivacyPolicy& policy) {
  privacy_policy_ = policy;
  save_privacy_policy();
  update_security_ui();
}

bool MainWindow::check_network_allowed(NetworkFeature feature, QString* error_out) const {
  try {
    require_network_allowed(privacy_policy_.network, feature);
    return true;
  } catch (const NetworkDisabledError& e) {
    if (error_out) *error_out = QString::fromUtf8(e.what());
    return false;
  }
}

bool MainWindow::save_plain_to(const QString& path, QString* error_out) {
  if (session_.path().isEmpty() || locked_) {
    if (error_out) *error_out = tr("No unlocked plan is open.");
    return false;
  }
  try {
    require_plaintext_export_allowed(privacy_policy_, "plain JSON Save As");
  } catch (const EncryptedOnlyExportError& e) {
    if (error_out) *error_out = QString::fromUtf8(e.what());
    return false;
  }
  if (!editor_->save_as_plain(path)) {
    if (error_out) *error_out = tr("Failed to save plain JSON plan.");
    return false;
  }
  open(path);
  return true;
}

bool MainWindow::create_encrypted_backup(const QString& out_path, SecureBuffer backup_passphrase, QString* error_out) {
  if (session_.path().isEmpty() || locked_) {
    backup_passphrase.clear();
    if (error_out) *error_out = tr("No unlocked plan is open.");
    return false;
  }
  if (editor_->is_dirty() && !editor_->commit_pending()) {
    backup_passphrase.clear();
    if (error_out) *error_out = tr("Fix or revert uncommitted edits before creating a backup.");
    return false;
  }
  try {
    create_encrypted_plan_backup(QFile::encodeName(session_.path()).toStdString(),
                                 QFile::encodeName(out_path).toStdString(),
                                 (encrypted_ && passphrase_) ? &*passphrase_ : nullptr, backup_passphrase,
                                 kdf_profile_);
  } catch (const std::exception& e) {
    backup_passphrase.clear();
    if (error_out) *error_out = QString::fromUtf8(e.what());
    return false;
  }
  backup_passphrase.clear();
  status_->setText(tr("Created encrypted backup: %1").arg(QFileInfo(out_path).fileName()));
  return true;
}

bool MainWindow::export_report_to(const QString& out_path, bool encrypt, const SecureBuffer* passphrase,
                                  QString* error_out) {
  if (!result_ || locked_) {
    if (error_out) *error_out = tr("No unlocked plan results are available to export.");
    return false;
  }
  if (!encrypt) {
    try {
      require_plaintext_export_allowed(privacy_policy_, "unencrypted HTML report export");
    } catch (const EncryptedOnlyExportError& e) {
      if (error_out) *error_out = QString::fromUtf8(e.what());
      return false;
    }
  }

  std::optional<ReportStress> rep_stress;
  if (result_->stress) {
    rep_stress = ReportStress{result_->stress->spec, result_->stress->history_first, result_->stress->history_last,
                              result_->stress->result};
  }
  std::optional<ReportSearch> rep_search;
  if (result_->search) {
    rep_search = ReportSearch{*result_->search, result_->search_real};
  }
  const Decimal infl = result_->inflation.value_or(Decimal{});
  const std::string html =
      report_html(report_data(result_->plans, result_->nominal, rep_stress ? &*rep_stress : nullptr, nullptr, infl,
                              rep_search ? &*rep_search : nullptr));

  try {
    if (encrypt) {
      const SecureBuffer* eff_pass = passphrase ? passphrase : (passphrase_ ? &*passphrase_ : nullptr);
      if (!eff_pass || eff_pass->empty()) {
        if (error_out) *error_out = tr("A passphrase is required to write an encrypted report.");
        return false;
      }
      write_encrypted_export_file(QFile::encodeName(out_path).toStdString(), html, "text/html", *eff_pass,
                                  kdf_profile_);
      status_->setText(tr("Exported encrypted HTML report: %1").arg(QFileInfo(out_path).fileName()));
    } else {
      QFile f(out_path);
      if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
          f.write(html.data(), static_cast<qint64>(html.size())) != static_cast<qint64>(html.size())) {
        if (error_out) *error_out = tr("Cannot write report file: %1").arg(out_path);
        return false;
      }
      status_->setText(tr("Exported HTML report: %1").arg(QFileInfo(out_path).fileName()));
    }
  } catch (const std::exception& e) {
    if (error_out) *error_out = QString::fromUtf8(e.what());
    return false;
  }
  return true;
}

bool MainWindow::export_pdf_report_to(const QString& out_path, QString* error_out) {
  if (!result_ || locked_) {
    if (error_out) *error_out = tr("No unlocked plan results are available to export.");
    return false;
  }
  try {
    require_plaintext_export_allowed(privacy_policy_, "unencrypted PDF report export");
  } catch (const EncryptedOnlyExportError& e) {
    if (error_out) *error_out = QString::fromUtf8(e.what());
    return false;
  }
  const PdfReportRequest request{result_.get(), std::max(0, plan_picker_->currentIndex()), showing_real()};
  if (!write_pdf_report(out_path, request, error_out)) return false;
  status_->setText(tr("Exported PDF report: %1").arg(QFileInfo(out_path).fileName()));
  return true;
}

void MainWindow::export_pdf_dialog() {
  if (!result_ || locked_) return;
  if (privacy_policy_.encrypted_only_exports) {
    QMessageBox::information(this, tr("Export PDF report"),
                             tr("Encrypted-only exports are on (File > Privacy Preferences), and a PDF can't be "
                                "encrypted. Use Export Encrypted HTML Report instead."));
    return;
  }
  const QFileInfo fi(session_.path());
  const QString suggested = QDir(fi.absolutePath()).filePath(fi.completeBaseName() + QStringLiteral("-report.pdf"));
  QString out = QFileDialog::getSaveFileName(this, tr("Export PDF report"), suggested, tr("PDF documents (*.pdf)"));
  if (out.isEmpty()) return;
  if (!out.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive)) out += QStringLiteral(".pdf");
  QString err;
  if (!export_pdf_report_to(out, &err)) QMessageBox::warning(this, tr("Export failed"), err);
}

void MainWindow::create_backup_dialog() {
  if (session_.path().isEmpty() || locked_) return;
  const QFileInfo fi(session_.path());
  const QString suggested = QDir(fi.absolutePath()).filePath(fi.completeBaseName() + QStringLiteral("-backup.rtplan"));
  const QString out =
      QFileDialog::getSaveFileName(this, tr("Create encrypted backup"), suggested, tr("Encrypted plan (*.rtplan)"));
  if (out.isEmpty()) return;

  SecureBuffer backup_pass;
  if (encrypted_ && passphrase_) {
    backup_pass = passphrase_->clone();
  } else {
    PassphraseDialog dlg(PassphraseDialog::Mode::SetNew, tr("Encrypted backup passphrase"),
                         tr("Choose a passphrase to encrypt backup %1:").arg(QFileInfo(out).fileName()), this);
    if (dlg.exec() != QDialog::Accepted) return;
    backup_pass = dlg.take_passphrase();
  }
  QString err;
  if (!create_encrypted_backup(out, std::move(backup_pass), &err)) {
    QMessageBox::warning(this, tr("Backup failed"), err);
  }
}

void MainWindow::export_report_dialog(bool force_encrypted) {
  if (!result_ || locked_) return;
  const bool encrypt = force_encrypted || privacy_policy_.encrypted_only_exports;
  const QFileInfo fi(session_.path());
  const QString suggested = QDir(fi.absolutePath())
                                .filePath(fi.completeBaseName() +
                                          (encrypt ? QStringLiteral("-report.html.enc") : QStringLiteral("-report.html")));
  const QString filter = encrypt ? tr("Encrypted HTML report (*.html.enc)") : tr("HTML report (*.html)");
  const QString out = QFileDialog::getSaveFileName(
      this, encrypt ? tr("Export encrypted HTML report") : tr("Export HTML report"), suggested, filter);
  if (out.isEmpty()) return;

  std::optional<SecureBuffer> pass;
  if (encrypt && (!encrypted_ || !passphrase_)) {
    PassphraseDialog dlg(PassphraseDialog::Mode::SetNew, tr("Encrypted report passphrase"),
                         tr("Choose a passphrase to encrypt %1:").arg(QFileInfo(out).fileName()), this);
    if (dlg.exec() != QDialog::Accepted) return;
    pass = dlg.take_passphrase();
  }
  QString err;
  if (!export_report_to(out, encrypt, pass ? &*pass : nullptr, &err)) {
    QMessageBox::warning(this, tr("Export failed"), err);
  }
  if (pass) pass->clear();
}

void MainWindow::privacy_preferences_dialog() {
  const QString backend =
      keychain_ ? QString::fromStdString(keychain_->backend_name()) : tr("Unavailable");
  const bool available = keychain_ && keychain_->is_available();
  PrivacyDialog dlg(privacy_policy_, backend, available, encrypted_ && !session_.path().isEmpty(), this,
                    UpdateDialog::startup_update_check_enabled());
  connect(&dlg, &PrivacyDialog::forget_keychain_requested, this, [this] {
    QString msg;
    forget_saved_passphrase(&msg);
    if (!msg.isEmpty()) status_->setText(msg);
  });
  if (dlg.exec() == QDialog::Accepted) {
    UpdateDialog::set_startup_update_check_enabled(dlg.check_at_startup());
    set_privacy_policy(dlg.policy());
  }
}

void MainWindow::set_update_transport_for_test(std::shared_ptr<UpdateTransport> transport) {
  update_transport_ = std::move(transport);
}

void MainWindow::set_update_download_dir_for_test(const QString& dir) {
  update_download_dir_override_ = dir;
}

std::unique_ptr<UpdateDialog> MainWindow::create_update_dialog() {
  auto transport = update_transport_ ? update_transport_ : make_qt_update_transport(this);
  auto dlg = std::make_unique<UpdateDialog>(
      privacy_policy_, std::move(transport), QString::fromLatin1(kVersion),
      update_download_dir_override_, this);
  UpdateDialog* raw_dlg = dlg.get();
  connect(raw_dlg, &UpdateDialog::open_privacy_preferences_requested, this, [this, raw_dlg]() {
    privacy_preferences_dialog();
    raw_dlg->set_privacy_policy(privacy_policy_);
    if (privacy_policy_.network.allows(NetworkFeature::AppUpdateCheck)) {
      raw_dlg->start_check();
    }
  });
  dlg->set_restart_callbacks(
      [this]() { return !locked_ && editor_ && editor_->is_dirty(); },
      [this]() { return close(); },
      [this]() {
        QStringList args;
        if (!session_.path().isEmpty()) args << session_.path();
        return args;
      });
  return dlg;
}

void MainWindow::check_for_updates_dialog() {
  auto dlg = create_update_dialog();
  if (privacy_policy_.network.allows(NetworkFeature::AppUpdateCheck)) {
    dlg->start_check();
  }
  dlg->exec();
}

void MainWindow::about_dialog() {
  QMessageBox::about(
      this, tr("About RetireTier"),
      tr("<h3>RetireTier %1</h3>"
         "<p>Local, private retirement scenario planner.</p>"
         "<p>The startup update check is RetireTier's only automatic network access. "
         "It contacts the GitHub releases API for sbj-ee/RetireTier, at most once a day. "
         "Turn it off with Check for updates at startup in File > Privacy Preferences. "
         "RetireTier never transmits plan files, balances, or passphrases.</p>")
          .arg(QString::fromLatin1(kVersion)));
}

void MainWindow::set_keychain_store_for_test(std::unique_ptr<KeychainStore> store) {
  keychain_ = std::move(store);
  update_security_ui();
}

bool MainWindow::has_keychain_entry_for_current_plan() const {
  if (!keychain_ || !keychain_->is_available() || session_.path().isEmpty()) return false;
  auto lookup = retrieve_plan_passphrase(*keychain_, QFile::encodeName(session_.path()).toStdString());
  const bool found = lookup.ok();
  if (lookup.secret) lookup.secret->clear();
  return found;
}

bool MainWindow::open_with_keychain(const QString& path, QString* error_out) {
  if (!keychain_ || !keychain_->is_available()) return false;
  auto lookup = retrieve_plan_passphrase(*keychain_, QFile::encodeName(path).toStdString());
  if (!lookup.ok()) return false;
  QString err;
  if (open_encrypted(path, std::move(*lookup.secret), &err)) {
    return true;
  }
  // Stale or wrong passphrase in keychain: report clearly so caller falls back to interactive prompt.
  if (error_out) {
    *error_out = tr("Saved keychain passphrase did not unlock this plan. Enter your passphrase.");
  }
  return false;
}

bool MainWindow::unlock_with_keychain(QString* error_out) {
  if (!encrypted_ || !locked_ || session_.path().isEmpty()) return false;
  if (!keychain_ || !keychain_->is_available()) {
    const QString msg = tr("OS keychain is not available.");
    if (error_out) *error_out = msg;
    unlock_error_->setText(msg);
    unlock_error_->show();
    return false;
  }
  auto lookup = retrieve_plan_passphrase(*keychain_, QFile::encodeName(session_.path()).toStdString());
  if (!lookup.ok()) {
    const QString msg = tr("No saved passphrase found in OS keychain.");
    if (error_out) *error_out = msg;
    unlock_error_->setText(msg);
    unlock_error_->show();
    return false;
  }
  QString err;
  if (unlock_plan(std::move(*lookup.secret), &err)) {
    status_->setText(tr("Unlocked from OS keychain."));
    return true;
  }
  const QString msg = tr("Saved keychain passphrase did not unlock this plan. Enter your passphrase.");
  if (error_out) *error_out = msg;
  unlock_error_->setText(msg);
  unlock_error_->show();
  return false;
}

bool MainWindow::store_current_passphrase_in_keychain(QString* error_out) {
  if (!encrypted_ || locked_ || !passphrase_ || session_.path().isEmpty()) {
    if (error_out) *error_out = tr("No unlocked encrypted plan is open.");
    return false;
  }
  if (!keychain_ || !keychain_->is_available()) {
    if (error_out) *error_out = tr("OS keychain is not available.");
    return false;
  }
  const auto res = store_plan_passphrase(*keychain_, QFile::encodeName(session_.path()).toStdString(), *passphrase_);
  if (!res.ok()) {
    if (error_out) *error_out = QString::fromStdString(res.message);
    return false;
  }
  return true;
}

bool MainWindow::forget_saved_passphrase(QString* message_out) {
  if (session_.path().isEmpty()) {
    if (message_out) *message_out = tr("No plan is open.");
    return false;
  }
  if (!keychain_ || !keychain_->is_available()) {
    if (message_out) *message_out = tr("OS keychain is not available.");
    return false;
  }
  const auto res = remove_plan_passphrase(*keychain_, QFile::encodeName(session_.path()).toStdString());
  if (res.ok()) {
    if (unlock_keychain_button_) unlock_keychain_button_->hide();
    if (message_out) *message_out = tr("Removed saved passphrase from OS keychain.");
    return true;
  }
  if (res.status == KeychainStatus::NotFound) {
    if (message_out) *message_out = tr("No saved passphrase was stored for this plan.");
    return true;
  }
  if (message_out) *message_out = QString::fromStdString(res.message);
  return false;
}


void MainWindow::set_rules_reference_year_for_test(int year, const QString& date) {
  stale_rules_dismissed_ = false;
  rules_ref_year_override_ = year;
  rules_ref_date_override_ = date;
  refresh_rules_info();
}

void MainWindow::refresh_rules_info() {
  const QString dir = session_.rules_dir();
  if (dir != loaded_catalog_rules_dir_) {
    loaded_catalog_rules_dir_ = dir;
    citation_catalog_ =
        dir.isEmpty() ? CitationCatalog{} : load_citation_catalog(QFile::encodeName(dir).toStdString());
  }

  RuleFreshnessOptions opts;
  if (rules_ref_year_override_ > 0) opts.reference_year = rules_ref_year_override_;
  if (!rules_ref_date_override_.isEmpty()) opts.reference_date = rules_ref_date_override_.toStdString();

  std::string plan_state;
  if (result_ && !result_->plans.empty()) {
    const int i = std::max(0, plan_picker_->currentIndex());
    const auto idx = static_cast<std::size_t>(std::min<int>(i, static_cast<int>(result_->plans.size()) - 1));
    const Plan& plan = result_->plans[idx].plan;
    opts.plan_start_year = plan.start_year;
    opts.plan_end_year = plan.end_year;
    if (plan.state && !plan.state->empty()) {
      plan_state = *plan.state;
      opts.plan_state = plan_state;
    }
  }

  rule_freshness_ =
      dir.isEmpty() ? RuleFreshnessSummary{} : assess_rule_freshness(QFile::encodeName(dir).toStdString(), opts);

  if (rules_badge_) {
    rules_badge_->setText(QString::fromStdString(rule_freshness_.status_bar_text(plan_state)));
    const QString path_tip = dir.isEmpty() ? QString() : tr("Rules folder: %1").arg(QDir::toNativeSeparators(dir));
    if (rule_freshness_.has_warnings()) {
      QStringList tips;
      for (const auto& w : rule_freshness_.warnings) tips.append(QString::fromStdString(w.message));
      if (!path_tip.isEmpty()) tips.append(path_tip);
      rules_badge_->setToolTip(tips.join(QLatin1Char('\n')));
      rules_badge_->setProperty("stale", true);
    } else {
      QString tip = tr("All loaded tax rule packs are current.");
      if (!path_tip.isEmpty()) tip += QLatin1Char('\n') + path_tip;
      rules_badge_->setToolTip(tip);
      rules_badge_->setProperty("stale", false);
    }
    rules_badge_->style()->unpolish(rules_badge_);
    rules_badge_->style()->polish(rules_badge_);
  }

  if (stale_rules_banner_ && stale_rules_label_) {
    if (rule_freshness_.has_warnings()) {
      QString msg = QString::fromStdString(rule_freshness_.warnings.front().message);
      if (rule_freshness_.warnings.size() > 1) {
        msg += tr(" (+%1 more)").arg(rule_freshness_.warnings.size() - 1);
      }
      // A year not out yet is expected; anything else may need an update.
      const QString full_msg = rule_freshness_.only_pending_years() ? msg : tr("Tax rules may be out of date: %1").arg(msg);
      stale_rules_label_->setText(full_msg);
      stale_rules_label_->setToolTip(full_msg);
      stale_rules_banner_->setVisible(!stale_rules_dismissed_);
    } else {
      stale_rules_dismissed_ = false;
      stale_rules_label_->clear();
      stale_rules_label_->setToolTip(QString());
      stale_rules_banner_->hide();
    }
  }

  if (references_view_) {
    references_view_->set_data(citation_catalog_, rule_freshness_);
  }
}

bool MainWindow::explain_year_cell(int proxy_row, int proxy_column) {
  if (!result_ || locked_ || !years_sorted_) return false;
  const QModelIndex proxy_idx = years_sorted_->index(proxy_row, proxy_column);
  if (!proxy_idx.isValid()) return false;
  const QModelIndex src_idx = years_sorted_->mapToSource(proxy_idx);
  if (!src_idx.isValid()) return false;

  const auto metric = years_.metric_for_column(src_idx.column());
  if (!metric) return false;

  const auto& results = shown_results();
  const int i = std::max(0, plan_picker_->currentIndex());
  const auto idx = static_cast<std::size_t>(std::min<int>(i, static_cast<int>(result_->plans.size()) - 1));
  const Plan& plan = result_->plans[idx].plan;
  const PlanResult& r = results[idx];
  const auto year_idx = static_cast<std::size_t>(src_idx.row());
  if (year_idx >= r.years.size()) return false;

  const auto ex = ::retiretier::explain_year_metric(plan, r, year_idx, *metric, citation_catalog_);
  open_explain_dialog(ex);
  return true;
}

bool MainWindow::explain_summary_metric(MetricKey metric) {
  if (!result_ || locked_) return false;
  const auto& results = shown_results();
  const int i = std::max(0, plan_picker_->currentIndex());
  const auto idx = static_cast<std::size_t>(std::min<int>(i, static_cast<int>(result_->plans.size()) - 1));
  const Plan& plan = result_->plans[idx].plan;
  const PlanResult& r = results[idx];

  const auto ex = ::retiretier::explain_summary_metric(plan, r, metric, citation_catalog_);
  open_explain_dialog(ex);
  return true;
}

void MainWindow::open_explain_dialog(const CalculationExplanation& explanation) {
  if (active_explain_dialog_) active_explain_dialog_->close();
  auto* dlg = new ExplainDialog(explanation, this);
  dlg->setAttribute(Qt::WA_DeleteOnClose);
  connect(dlg, &ExplainDialog::jump_to_citation, this,
          [this](const QString& jur, int tax_year, const QString& ref_id) {
            if (tabs_ && references_view_) {
              tabs_->setCurrentWidget(references_view_);
              references_view_->focus_citation(jur, tax_year, ref_id);
            }
          });
  active_explain_dialog_ = dlg;
  dlg->show();
}

QAction* MainWindow::theme_action(ThemeMode mode) const {
  switch (mode) {
    case ThemeMode::Light:
      return theme_light_action_;
    case ThemeMode::Dark:
      return theme_dark_action_;
    case ThemeMode::System:
    default:
      return theme_system_action_;
  }
}

void MainWindow::set_theme_mode(ThemeMode mode) {
  theme_mode_ = mode;
  save_theme_mode(mode);
  if (QAction* act = theme_action(mode)) {
    const QSignalBlocker block(act);
    act->setChecked(true);
  }
  dark_theme_ = apply_app_theme(mode);
  if (rules_badge_) {
    rules_badge_->style()->unpolish(rules_badge_);
    rules_badge_->style()->polish(rules_badge_);
  }
}

}  // namespace retiretier::app
