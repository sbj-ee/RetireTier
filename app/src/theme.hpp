#pragma once

#include <QColor>
#include <QPalette>
#include <QString>

#include <array>

namespace retiretier::app {

enum class ThemeMode {
  System = 0,
  Light = 1,
  Dark = 2,
};

struct ChartTheme {
  QColor surface;
  QColor card_border;
  QColor primary;
  QColor secondary;
  QColor grid;
  QColor axis;
  QColor wash;
  QColor tooltip_bg;
  QColor tooltip_border;
  QColor tooltip_shadow;
  std::array<QColor, 4> series;
};

// Persisted in QSettings under "appearance/theme" ("system", "light", "dark").
ThemeMode load_theme_mode();
void save_theme_mode(ThemeMode mode);
QString theme_mode_key(ThemeMode mode);
ThemeMode parse_theme_mode(const QString& key);

// Captures the OS/startup palette once before any explicit Light/Dark override.
const QPalette& system_theme_palette();

// Resolves whether the given mode should render dark.
bool resolve_dark_mode(ThemeMode mode);

// Builds a cohesive Light or Dark Fusion palette.
QPalette build_theme_palette(bool dark);

// Builds the application stylesheet for the resolved Light or Dark theme.
QString build_app_stylesheet(bool dark);

// Applies the chosen ThemeMode to QApplication (style, palette, stylesheet)
// and returns whether the active theme is dark.
bool apply_app_theme(ThemeMode mode);

// Shared chart color palette for custom QPainter charts.
ChartTheme chart_theme(bool dark);

}  // namespace retiretier::app
