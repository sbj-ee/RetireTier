#pragma once

#include <QString>

namespace retiretier::app {

// What the app shows for a value the plan file keeps as a code ("mfj" ->
// "Married filing jointly"). A code it doesn't know is shown as it is.
QString choice_label(const QString& code);

// A plan that could not be read or run, in plain words. The engine's own
// messages pass through; a JSON syntax error becomes where to look and what
// is probably wrong there.
QString friendly_error(const QString& message);

}  // namespace retiretier::app
