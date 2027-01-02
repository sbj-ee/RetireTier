// RetireTier desktop: opens a plan file, runs it, and runs it again each time
// it is saved.
//
//   retiretier [plan.json] [--rules <rules-dir>]
#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QSettings>

#include "main_window.hpp"
#include "mac_update.hpp"
#include "theme.hpp"
#include "retiretier/version.hpp"

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QApplication::setOrganizationName(QStringLiteral("RetireTier"));
  QApplication::setApplicationName(QStringLiteral("RetireTier"));
  QApplication::setApplicationVersion(QString::fromUtf8(retiretier::kVersion));

  QCommandLineParser args;
  args.setApplicationDescription(QStringLiteral("Local, private retirement planner"));
  args.addHelpOption();
  args.addVersionOption();
  const QCommandLineOption rules_option(QStringLiteral("rules"), QStringLiteral("The rules folder."),
                                        QStringLiteral("dir"));
  args.addOption(rules_option);
  args.addPositionalArgument(QStringLiteral("plan"), QStringLiteral("A plan file to open."));
  args.process(app);

  QString rules = args.value(rules_option);
  if (rules.isEmpty()) rules = QSettings().value(QStringLiteral("rules_dir")).toString();
  if (rules.isEmpty() || !QFileInfo(rules).isDir()) {
    rules = retiretier::app::default_rules_dir(QApplication::applicationDirPath());
  }

#ifdef Q_OS_MACOS
  retiretier::app::macupdate::recover(
      retiretier::app::macupdate::bundleOf(QCoreApplication::applicationFilePath()),
      QString::fromUtf8(retiretier::kVersion));
#endif
  retiretier::app::MainWindow window(rules);
  window.show();
  if (!args.positionalArguments().isEmpty()) {
    window.open(args.positionalArguments().constFirst());
  } else {
    const QString last = QSettings().value(QStringLiteral("last_plan")).toString();
    if (!last.isEmpty() && QFileInfo::exists(last)) window.open(last);
  }
  return QApplication::exec();
}
