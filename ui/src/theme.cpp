#include "theme.h"

#include <QApplication>
#include <QFile>
#include <QGuiApplication>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleHints>

#include <utility>

namespace ferny {
namespace {

QHash<QString, QColor> &tokens() {
    static QHash<QString, QColor> values;
    return values;
}

QString &activeVariant() {
    static QString variant;
    return variant;
}

QString &styleSheet() {
    static QString sheet;
    return sheet;
}

// Renders the SVG through the normal icon loader, then replaces every
// painted pixel's colour with the palette's text colour (keeping alpha).
class TintedIconEngine : public QIconEngine {
public:
    explicit TintedIconEngine(QString path) : m_path(std::move(path)), m_base(m_path) {}

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode,
               QIcon::State state) override {
        const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        const QPixmap tinted = scaledPixmap(rect.size(), mode, state, ratio);
        painter->drawPixmap(rect, tinted);
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        return scaledPixmap(size, mode, state, 1.0);
    }

    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State state,
                         qreal scale) override {
        QPixmap pixmap = m_base.pixmap(size, scale, QIcon::Normal, state);
        if (pixmap.isNull()) {
            return pixmap;
        }
        const QPalette palette = QApplication::palette();
        const QColor color = mode == QIcon::Disabled
                                 ? palette.color(QPalette::Disabled, QPalette::ButtonText)
                                 : palette.color(QPalette::Active, QPalette::ButtonText);
        QPainter painter(&pixmap);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(pixmap.rect(), color);
        return pixmap;
    }

    QIconEngine *clone() const override { return new TintedIconEngine(m_path); }

private:
    QString m_path;
    QIcon m_base;
};

// Every `${token}` replaced by its value; empty if a placeholder is left.
QString fillTemplate(QString sheet, const QHash<QString, QColor> &values) {
    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        sheet.replace(QStringLiteral("${") + it.key() + QLatin1Char('}'),
                      it.value().name(QColor::HexRgb));
    }
    return sheet.contains(QStringLiteral("${")) ? QString() : sheet;
}

QPalette paletteFor(const QHash<QString, QColor> &t) {
    QPalette p;
    const auto set = [&p](QPalette::ColorRole role, const QColor &color) {
        p.setColor(QPalette::All, role, color);
    };
    set(QPalette::Window, t.value(QStringLiteral("window")));
    set(QPalette::WindowText, t.value(QStringLiteral("text")));
    set(QPalette::Base, t.value(QStringLiteral("field")));
    set(QPalette::AlternateBase, t.value(QStringLiteral("sidebar")));
    set(QPalette::ToolTipBase, t.value(QStringLiteral("raised")));
    set(QPalette::ToolTipText, t.value(QStringLiteral("text")));
    set(QPalette::PlaceholderText, t.value(QStringLiteral("text_subtle")));
    set(QPalette::Text, t.value(QStringLiteral("text")));
    set(QPalette::Button, t.value(QStringLiteral("raised")));
    set(QPalette::ButtonText, t.value(QStringLiteral("text")));
    set(QPalette::BrightText, t.value(QStringLiteral("on_accent")));
    set(QPalette::Light, t.value(QStringLiteral("raised")));
    set(QPalette::Midlight, t.value(QStringLiteral("border_soft")));
    set(QPalette::Mid, t.value(QStringLiteral("border")));
    set(QPalette::Dark, t.value(QStringLiteral("border")));
    set(QPalette::Shadow, t.value(QStringLiteral("border")));
    set(QPalette::Highlight, t.value(QStringLiteral("selection")));
    set(QPalette::HighlightedText, t.value(QStringLiteral("text")));
    set(QPalette::Link, t.value(QStringLiteral("accent_text")));
    set(QPalette::LinkVisited, t.value(QStringLiteral("accent_text")));
    set(QPalette::Accent, t.value(QStringLiteral("accent")));
    const QColor dim = t.value(QStringLiteral("text_subtle"));
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
        p.setColor(QPalette::Disabled, role, dim);
    }
    return p;
}

}  // namespace

QString themeVariant(const QString &setting) {
    if (setting == QStringLiteral("dark")) {
        return QStringLiteral("dark");
    }
    if (setting == QStringLiteral("system") &&
        QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark) {
        return QStringLiteral("dark");
    }
    return QStringLiteral("light");
}

QHash<QString, QColor> themeTokens(FernyCore &core, const QString &variant, const QString &accent,
                                   bool highContrast, const QString &configDir) {
    const QStringList flat = core.themeTokens(variant, accent, highContrast, configDir);
    QHash<QString, QColor> values;
    for (qsizetype i = 0; i + 1 < flat.size(); i += 2) {
        values.insert(flat.at(i), QColor::fromString(flat.at(i + 1)));
    }
    return values;
}

bool applyTheme(FernyCore &core, const QString &variant, const QString &accent, bool highContrast,
                const QString &configDir) {
    const QHash<QString, QColor> values =
        themeTokens(core, variant, accent, highContrast, configDir);
    if (values.isEmpty()) {
        return false;
    }
    QFile file(QStringLiteral(":/style/ferny.qss"));
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QString sheet = fillTemplate(QString::fromUtf8(file.readAll()), values);
    if (sheet.isEmpty()) {
        return false;
    }
    if (QApplication::style()->name().compare(QStringLiteral("fusion"), Qt::CaseInsensitive) != 0) {
        QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    }
    tokens() = values;
    activeVariant() = variant;
    styleSheet() = sheet;
    QApplication::setPalette(paletteFor(values));
    qApp->setStyleSheet(sheet);
    return true;
}

QColor themeColor(const QString &token) {
    return tokens().value(token);
}

QString activeThemeVariant() {
    return activeVariant();
}

QString appliedStyleSheet() {
    return styleSheet();
}

QPixmap tintedPixmap(const QString &path, const QSize &size, const QColor &color, qreal ratio) {
    QPixmap pixmap = QIcon(path).pixmap(size, ratio);
    if (!pixmap.isNull()) {
        QPainter painter(&pixmap);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(pixmap.rect(), color);
    }
    return pixmap;
}

QIcon themedIcon(const QString &path) {
    return QIcon(new TintedIconEngine(path));
}

}  // namespace ferny
