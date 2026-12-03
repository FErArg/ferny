// Interface theme (v0.6.51): colour tokens from the Rust core applied as a
// Fusion palette plus one style sheet template shipped in the resources.
#pragma once

#include <QColor>
#include <QHash>
#include <QIcon>
#include <QPixmap>
#include <QString>

#include "ferny_bridge/src/core_object.cxxqt.h"

namespace ferny {

// Resolves the `ui.theme` setting (`light`, `dark`, `system`) to the built-in
// variant to paint with: `light` or `dark`.
QString themeVariant(const QString &setting);

// The tokens of `variant` with the accent preset, the high-contrast overlay
// and the user's override in `configDir/themes/` (empty: none); empty if
// the variant is unknown. A rejected override is left out (T25).
QHash<QString, QColor> themeTokens(FernyCore &core, const QString &variant, const QString &accent,
                                   bool highContrast, const QString &configDir);

// Applies those tokens to the whole application: Fusion style, palette and
// the filled style sheet. Returns false (and changes nothing) if the core
// has no such theme or the template could not be filled.
bool applyTheme(FernyCore &core, const QString &variant, const QString &accent = QString(),
                bool highContrast = false, const QString &configDir = QString());

// The current value of a theme token (invalid colour if unknown or before
// the first applyTheme).
QColor themeColor(const QString &token);

// The active variant (`light` or `dark`; empty before the first applyTheme).
QString activeThemeVariant();

// The application style sheet as last applied (for the smoke test).
QString appliedStyleSheet();

// A Lucide SVG icon tinted at paint time with the palette's text colour
// (or its disabled colour), so it follows theme changes.
QIcon themedIcon(const QString &path);

// A Lucide SVG painted once in `color` (for icons with a meaning colour,
// such as the restricted banner's warning).
QPixmap tintedPixmap(const QString &path, const QSize &size, const QColor &color, qreal ratio);

}  // namespace ferny
