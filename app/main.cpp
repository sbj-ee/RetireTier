// Placeholder Qt shell (TIERLINE_BUILD_QT=ON). The real UI lands after the
// engine; this only proves the core library links into a Qt app.
#include <QApplication>
#include <QLabel>

#include "tierline/version.hpp"

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QLabel label(QStringLiteral("Tierline %1 - engine scaffold; UI not built yet").arg(tierline::kVersion));
  label.setMinimumSize(420, 120);
  label.setAlignment(Qt::AlignCenter);
  label.show();
  return QApplication::exec();
}
