#include "best_plan_page.hpp"

#include <QDate>
#include <QDialogButtonBox>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPrintDialog>
#include <QPrinter>
#include <QProgressBar>
#include <QPushButton>
#include <QTextBrowser>
#include <QTextDocument>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <algorithm>
#include <thread>

#include "retiretier/best_plan_report.hpp"

namespace retiretier::app {

namespace {

QString esc(const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); }
QString money(Money m) { return QString::fromStdString(dollar_text(m)); }

QString steps_html(const std::vector<std::string>& steps) {
  QString html = QStringLiteral("<ul>");
  for (const auto& s : steps) html += QStringLiteral("<li>%1</li>").arg(esc(s));
  return html + QStringLiteral("</ul>");
}

QString row_html(const QStringList& cells, const char* tag = "td") {
  QString html = QStringLiteral("<tr>");
  for (int i = 0; i < cells.size(); ++i) {
    html += QStringLiteral("<%1 align=\"%2\">%3</%1>")
                .arg(QLatin1String(tag), i == 0 ? QStringLiteral("left") : QStringLiteral("right"), cells[i]);
  }
  return html + QStringLiteral("</tr>");
}

const QString kTable = QStringLiteral("<table cellpadding=\"5\" cellspacing=\"0\">");

}  // namespace

AccountantSummaryDialog::AccountantSummaryDialog(const QString& html, const QString& print_refused, QWidget* parent)
    : QDialog(parent), html_(html) {
  setObjectName(QStringLiteral("accountant_summary"));
  setWindowTitle(tr("Summary for Your Accountant"));
  resize(860, 700);
  auto* layout = new QVBoxLayout(this);
  text_ = new QTextBrowser(this);
  text_->setHtml(html_);
  layout->addWidget(text_, 1);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  auto* print_button = buttons->addButton(tr("Print…"), QDialogButtonBox::ActionRole);
  print_button->setObjectName(QStringLiteral("accountant_print"));
  print_button->setEnabled(print_refused.isEmpty());
  print_button->setToolTip(print_refused.isEmpty()
                               ? tr("Print the summary, or save it as a PDF from the print window. It holds names and "
                                    "amounts from your plan.")
                               : print_refused);
  buttons->button(QDialogButtonBox::Close)->setToolTip(tr("Go back."));
  connect(print_button, &QPushButton::clicked, this, [this] { print(); });
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  layout->addWidget(buttons);
}

void AccountantSummaryDialog::print() {
  QPrinter printer(QPrinter::HighResolution);
  QPrintDialog ask(&printer, this);
  if (ask.exec() != QDialog::Accepted) return;
  // A document of its own: the one on show has the theme's colors.
  QTextDocument page;
  page.setDefaultFont(QFont(font().family(), 8));
  page.setHtml(html_);
  page.print(&printer);
}

BestPlanPage::BestPlanPage(Hooks hooks, QWidget* parent) : QWidget(parent), hooks_(std::move(hooks)) {
  auto* layout = new QVBoxLayout(this);
  status_ = new QLabel(this);
  status_->setObjectName(QStringLiteral("best_plan_status"));
  status_->setWordWrap(true);
  layout->addWidget(status_);

  auto* row = new QHBoxLayout;
  run_ = new QPushButton(this);
  run_->setObjectName(QStringLiteral("best_plan_run"));
  run_->setMinimumSize(190, 38);
  stop_ = new QPushButton(tr("Stop"), this);
  stop_->setObjectName(QStringLiteral("best_plan_stop"));
  stop_->setToolTip(tr("Stop searching."));
  busy_ = new QProgressBar(this);
  busy_->setRange(0, 0);
  busy_->setMaximumWidth(220);
  save_ = new QPushButton(tr("Save as a variant"), this);
  save_->setObjectName(QStringLiteral("best_plan_save"));
  save_->setToolTip(tr("Add these choices to your plan file as a variant, to see year by year next to your own plan. Your "
                       "plan itself doesn't change."));
  summary_ = new QPushButton(tr("Summary for your accountant…"), this);
  summary_->setObjectName(QStringLiteral("best_plan_summary"));
  summary_->setToolTip(tr("What to do each year, what it assumes and what to ask, to print and go over together."));
  for (auto* b : {stop_, save_, summary_}) b->setMinimumHeight(38);
  save_->setMinimumWidth(150);
  summary_->setMinimumWidth(230);
  for (auto* w : std::initializer_list<QWidget*>{run_, stop_, busy_, save_, summary_}) row->addWidget(w);
  row->addStretch(1);
  layout->addLayout(row);

  text_ = new QTextBrowser(this);
  text_->setObjectName(QStringLiteral("best_plan_text"));
  text_->setFrameShape(QFrame::NoFrame);
  layout->addWidget(text_, 1);

  connect(run_, &QPushButton::clicked, this, [this] { start(); });
  connect(stop_, &QPushButton::clicked, this, [this] { stop(); });
  connect(save_, &QPushButton::clicked, this, [this] { save(); });
  connect(summary_, &QPushButton::clicked, this, [this] { show_summary(); });
  connect(&watcher_, &QFutureWatcher<void>::finished, this, [this] { done(); });
  tick_.setInterval(200);
  connect(&tick_, &QTimer::timeout, this, [this] { refresh(); });
  refresh();
}

BestPlanPage::~BestPlanPage() {
  stop();
  watcher_.disconnect(this);
  watcher_.waitForFinished();
}

void BestPlanPage::set_plan(const QString& path, const NamedPlan& base, std::optional<Decimal> inflation,
                            const QByteArray& fingerprint) {
  if (path != path_) clear();
  path_ = path;
  base_ = base;
  inflation_ = inflation;
  if (fingerprint != fingerprint_) message_.clear();
  fingerprint_ = fingerprint;
  refresh();
}

void BestPlanPage::clear() {
  if (running()) {
    stop();
    drop_ = true;
  }
  if (dialog_) dialog_->close();
  path_.clear();
  base_.reset();
  inflation_.reset();
  fingerprint_.clear();
  found_.reset();
  message_.clear();
  text_->clear();
  refresh();
}

void BestPlanPage::stop() {
  if (cancel_) cancel_->store(true);
}

void BestPlanPage::start() {
  if (!base_ || running()) return;
  message_.clear();
  drop_ = false;
  cancel_ = std::make_shared<std::atomic<bool>>(false);
  count_ = std::make_shared<std::atomic<std::size_t>>(0);
  outcome_ = std::make_shared<Outcome>();
  auto job = [result = outcome_, base = *base_, inflation = inflation_, fingerprint = fingerprint_, rules_dir = hooks_.rules_dir(),
              stress = hooks_.stress(), cancel = cancel_, count = count_] {
    Outcome& out = *result;
    try {
      auto found = std::make_shared<Found>();
      found->base = base;
      found->inflation = inflation;
      found->fingerprint = fingerprint;
      found->rules_dir = rules_dir;
      BestPlanSpec spec;
      spec.inflation = inflation;
      spec.cancel = cancel.get();
      spec.done = count.get();
      // One left for the window.
      spec.threads = std::max(2u, std::thread::hardware_concurrency()) - 1;
      const auto dir = QFile::encodeName(rules_dir).toStdString();
      RulesCache rules(dir);
      found->result = find_best_plan(base.plan, spec, rules);
      if (found->result.improves && base.plan.spending && !stress.returns_file.isEmpty()) {
        StressSpec market = stress.spec;
        market.method = StressSpec::Method::Historical;
        market.historical_inflation = false;
        market.inflation = inflation.value_or(stress.default_inflation);
        market.threads = spec.threads;
        try {
          found->market_check =
              market_check(base.plan, found->result,
                           load_return_history(QFile::encodeName(stress.returns_file).toStdString()), market, dir);
        } catch (const std::exception& e) {
          // The plan was found; only this check is missing.
          found->market_check = {std::string("This couldn't be checked: ") + e.what()};
        }
      }
      if (cancel->load()) throw BestPlanCancelled();
      out.found = std::move(found);
    } catch (const BestPlanCancelled&) {
      out.stopped = true;
    } catch (const std::exception& e) {
      out.error = QString::fromUtf8(e.what());
    }
  };
  watcher_.setFuture(QtConcurrent::run(std::move(job)));
  tick_.start();
  refresh();
}

void BestPlanPage::done() {
  tick_.stop();
  if (!outcome_) return;
  const Outcome out = std::move(*outcome_);
  outcome_.reset();
  if (drop_) {
    drop_ = false;
  } else if (out.stopped) {
    message_ = tr("Stopped.");
  } else if (!out.error.isEmpty()) {
    message_ = tr("The search could not run: %1").arg(out.error);
  } else {
    found_ = out.found;
    text_->setHtml(result_html());
  }
  refresh();
  emit finished();
}

void BestPlanPage::refresh() {
  const bool on = running() && !drop_;
  run_->setVisible(!on);
  run_->setEnabled(base_.has_value() && !running());
  run_->setText(found_ ? tr("Search again") : tr("Find my best plan"));
  stop_->setVisible(on);
  busy_->setVisible(on);
  const bool have = found_ && !on;
  save_->setVisible(have && found_->result.improves);
  save_->setEnabled(!out_of_date());
  summary_->setVisible(have);
  summary_->setEnabled(!out_of_date());
  text_->setEnabled(!out_of_date() && !on);
  if (on) {
    const auto n = count_->load();
    status_->setText(n == 0 ? tr("Starting…") : tr("Searching: %1 combinations tried so far…").arg(QLocale().toString(qulonglong(n))));
  } else if (!message_.isEmpty()) {
    status_->setText(message_);
  } else if (out_of_date()) {
    status_->setText(tr("Your plan has changed since this search. Search again to bring it up to date."));
  } else if (!found_) {
    status_->setText(tr("Tries many combinations of Social Security ages, Roth conversions and ways to withdraw, all "
                        "together, and shows the one that leaves you the most after tax. It starts from your base plan and "
                        "changes nothing. Take what it finds to your accountant or adviser to confirm."));
  } else {
    status_->setText(QString());
  }
  status_->setVisible(!status_->text().isEmpty());
}

QString BestPlanPage::result_html() const {
  const Found& f = *found_;
  const BestPlanResult& r = f.result;
  RulesCache rules(QFile::encodeName(f.rules_dir).toStdString());
  const auto h = [](const QString& t) { return QStringLiteral("<h3>%1</h3>").arg(t); };
  const auto p = [](const QString& t) { return QStringLiteral("<p>%1</p>").arg(t); };
  const auto& was = r.as_written.measures;
  const auto& best = r.best.measures;
  const int end = f.base.plan.end_year;
  const QString units = f.inflation ? tr("%1 dollars").arg(f.base.plan.start_year) : tr("dollars of each year");
  const QString tried = QLocale().toString(qulonglong(r.tried));
  QString html;
  if (!r.improves) {
    html += QStringLiteral("<h2>%1</h2>").arg(tr("Your plan is already the best found"));
    html += p(r.tried_all ? tr("All %1 combinations were tried, and none did better.").arg(tried)
                          : tr("%1 combinations were tried, though not all there are, and none did better.").arg(tried));
  } else {
    html += QStringLiteral("<h2>%1</h2>").arg(tr("The best plan found"));
    html += steps_html(choice_steps(f.base.plan, r.best.choice, rules));
    QString gain;
    if (best.unfunded < was.unfunded) {
      gain = tr("It covers <b>%1</b> more of your spending than your plan does now.").arg(money(was.unfunded - best.unfunded));
      if (best.value > was.value) {
        gain += QLatin1Char(' ') + tr("It also leaves <b>%1</b> more after tax at the end of %2.")
                                       .arg(money(best.value - was.value)).arg(end);
      }
    } else {
      gain = tr("It leaves <b>%1</b> more after tax at the end of %2 than your plan does now.")
                 .arg(money(best.value - was.value)).arg(end);
    }
    html += p(gain);
    if (best.unfunded > Money{}) {
      html += p(tr("Even so, %1 of spending isn't covered. Spending less or working longer would help more than these "
                   "choices.").arg(money(best.unfunded)));
    }
  }
  if (const auto cautions = best_plan_cautions(f.base.plan, r); !cautions.empty()) {
    html += h(tr("Keep in mind")) + steps_html(cautions);
  }
  if (r.improves) {
    html += h(tr("Next to your plan")) + kTable;
    html += row_html({QString(), tr("Best found"), tr("Your plan")}, "th");
    html += row_html({tr("Left at the end of %1, after tax").arg(end), money(best.value), money(was.value)});
    html += row_html({tr("Lifetime tax"), money(best.tax), money(was.tax)});
    if (best.unfunded > Money{} || was.unfunded > Money{}) {
      html += row_html({tr("Spending not covered"), money(best.unfunded), money(was.unfunded)});
    }
    html += QStringLiteral("</table>");
    if (!r.parts.empty()) {
      html += h(tr("What matters most"));
      html += p(tr("How much less there would be with that part left as your plan has it. The parts affect each other, so "
                   "they don't add up to the total."));
      html += kTable;
      for (const auto& part : r.parts) {
        QString worth = money(part.worth);
        if (part.unfunded > Money{}) worth += tr(", and %1 of spending not covered").arg(money(part.unfunded));
        html += row_html({esc(part_name(part.what)), worth});
      }
      html += QStringLiteral("</table>");
    }
    html += h(tr("If the plan ended sooner or later")) + kTable;
    html += row_html({tr("Left, after tax, at the end of"), tr("Best found"), tr("Your plan")}, "th");
    for (std::size_t k = 0; k < std::min(r.best.horizons.size(), r.as_written.horizons.size()); ++k) {
      html += row_html({QString::number(r.best.horizons[k].year), money(r.best.horizons[k].value),
                        money(r.as_written.horizons[k].value)});
    }
    html += QStringLiteral("</table>");
    if (!f.market_check.empty()) html += h(tr("In bad markets")) + steps_html(f.market_check);
    if (!r.alternatives.empty()) {
      html += h(tr("Nearly as good"));
      for (const auto& a : r.alternatives) {
        html += p(tr("%1 left after tax. What differs:").arg(money(a.measures.value)));
        html += steps_html(different_steps(f.base.plan, a.choice, r.best.choice, rules));
      }
    }
  }
  html += h(tr("About this search"));
  QString about = tr("Figures are in %1.").arg(units);
  if (r.improves) {
    about += QLatin1Char(' ') + (r.tried_all ? tr("All %1 combinations were tried.").arg(tried)
                                             : tr("%1 combinations were tried, not all there are, so a slightly better one "
                                                  "may exist.").arg(tried));
  }
  about += QLatin1Char(' ') + tr("It is best only under your plan's assumptions about returns, inflation, tax law and how long "
                                 "you live. It isn't a guarantee or financial advice.");
  html += p(about);
  return html;
}

QString BestPlanPage::summary_html() const {
  if (!found_) return {};
  AccountantSummaryOptions options;
  options.plan_name = found_->base.name;
  options.date = QLocale().toString(QDate::currentDate(), QLocale::LongFormat).toStdString();
  options.inflation = found_->inflation;
  options.market_check = found_->market_check;
  RulesCache rules(QFile::encodeName(found_->rules_dir).toStdString());
  return QString::fromStdString(accountant_summary_html(found_->base.plan, found_->result, options, rules));
}

void BestPlanPage::show_summary() {
  if (!found_ || out_of_date()) return;
  try {
    dialog_ = new AccountantSummaryDialog(summary_html(), hooks_.print_refused(), this);
  } catch (const std::exception& e) {
    QMessageBox::warning(this, tr("Summary for your accountant"), QString::fromUtf8(e.what()));
    return;
  }
  dialog_->setAttribute(Qt::WA_DeleteOnClose);
  dialog_->setWindowModality(Qt::WindowModal);
  dialog_->show();
}

void BestPlanPage::save() {
  if (!found_ || out_of_date()) return;
  const PlanChoice choice = found_->result.best.choice;  // saving can bring new results
  const QString name = hooks_.save_variant(choice);
  message_ = name.isEmpty() ? tr("It wasn't saved. Save or revert the plan's other edits first, then try again.")
                            : tr("Saved as the variant \"%1\". Pick it at the top of the window to see it year by year.").arg(name);
  refresh();
}

}  // namespace retiretier::app
