#include "preferences.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <map>

#include "switchbutton.h"
#include "theme.h"

namespace ferny {

namespace {

// Titles are English source strings from the core.
QString translated(const char *context, const QString &source) {
    const QByteArray utf8 = source.toUtf8();
    return QCoreApplication::translate(context, utf8.constData());
}

QString sectionTitle(const QString &section) {
    if (section == QStringLiteral("editor")) {
        return QCoreApplication::translate("ferny::settings", "Editor");
    }
    if (section == QStringLiteral("files")) {
        return QCoreApplication::translate("ferny::settings", "Files");
    }
    if (section == QStringLiteral("templates")) {
        return QCoreApplication::translate("ferny::settings", "Templates");
    }
    if (section == QStringLiteral("ui")) {
        return QCoreApplication::translate("ferny::settings", "Interface");
    }
    if (section == QStringLiteral("spell")) {
        return QCoreApplication::translate("ferny::settings", "Spell Checking");
    }
    return section;
}

// Where each setting is shown: page and group, in display order. Pure
// presentation; a key missing here still gets a row on its section's page
// (group "Other"), so every descriptor keeps exactly one editor.
struct Placement {
    const char *key;
    const char *page;
    const char *group;
};

constexpr const char *kTheme = QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Theme");
constexpr const char *kInterface = QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Interface");
constexpr const char *kSpelling = QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Spelling");
constexpr const char *kText = QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Text");
constexpr const char *kDisplay = QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Display");
constexpr const char *kLongLine = QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Long Line");
constexpr const char *kIndentation = QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Indentation");
constexpr const char *kTyping = QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Typing");
constexpr const char *kScrolling = QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Scrolling");
constexpr const char *kNewFiles = QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "New Files");
constexpr const char *kOnSave = QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Saving");
constexpr const char *kSession =
    QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Session and External Changes");
constexpr const char *kAuthor = QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Author");
constexpr const char *kOther = QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Other");

constexpr Placement kPlacements[] = {
    {"ui.language", "general", kInterface},
    {"ui.find_bar_position", "general", kInterface},
    {"ui.find_bar_corner", "general", kInterface},
    {"ui.unified_title_bar", "general", kInterface},
    {"files.browser_show_hidden", "general", kInterface},
    {"spell.enabled", "general", kSpelling},
    {"spell.language", "general", kSpelling},
    {"ui.theme", "appearance", kTheme},
    {"ui.accent", "appearance", kTheme},
    {"ui.high_contrast", "appearance", kTheme},
    {"editor.font_family", "appearance", kText},
    {"editor.font_size", "appearance", kText},
    {"editor.color_scheme", "appearance", kText},
    {"editor.line_numbers", "view", kDisplay},
    {"editor.markers_margin", "view", kDisplay},
    {"editor.folding", "view", kDisplay},
    {"editor.indent_guides", "view", kDisplay},
    {"editor.show_invisible", "view", kDisplay},
    {"editor.show_eol", "view", kDisplay},
    {"editor.change_history", "view", kDisplay},
    {"editor.inline_diagnostics", "view", kDisplay},
    {"editor.long_line_marker", "view", kLongLine},
    {"editor.long_line_style", "view", kLongLine},
    {"editor.caret_margin_lines", "view", kScrolling},
    {"editor.scroll_past_end", "view", kScrolling},
    {"editor.indent_width", "editor", kIndentation},
    {"editor.tab_width", "editor", kIndentation},
    {"editor.indent_use_tabs", "editor", kIndentation},
    {"editor.auto_indent", "editor", kIndentation},
    {"editor.detect_indent", "editor", kIndentation},
    {"editor.tab_indents", "editor", kIndentation},
    {"editor.backspace_unindents", "editor", kIndentation},
    {"editor.auto_close", "editor", kTyping},
    {"editor.auto_close_quotes", "editor", kTyping},
    {"editor.smart_home", "editor", kTyping},
    {"editor.newline_strips_trailing", "editor", kTyping},
    {"editor.word_wrap", "editor", kTyping},
    {"editor.virtual_space", "editor", kTyping},
    {"files.default_encoding", "files", kNewFiles},
    {"files.default_eol", "files", kNewFiles},
    {"files.trim_trailing_whitespace", "files", kOnSave},
    {"files.ensure_final_newline", "files", kOnSave},
    {"files.autosave", "files", kOnSave},
    {"files.backup_copies", "files", kOnSave},
    {"files.restore_session", "files", kSession},
    {"files.reload_on_external_change", "files", kSession},
    {"templates.developer", "templates", kAuthor},
    {"templates.initials", "templates", kAuthor},
    {"templates.mail", "templates", kAuthor},
    {"templates.company", "templates", kAuthor},
    {"templates.version", "templates", kAuthor},
};

// A second setting shown on the same row as the first, with a short label.
struct Pair {
    const char *first;
    const char *second;
    const char *label;
};

constexpr Pair kPairs[] = {
    {"editor.font_family", "editor.font_size",
     QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Size")},
    {"editor.long_line_marker", "editor.long_line_style",
     QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Style")},
    {"editor.indent_width", "editor.tab_width",
     QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Tab")},
};

// Synthetic examples shown in empty template fields.
struct Placeholder {
    const char *key;
    const char *text;
};

constexpr Placeholder kPlaceholders[] = {
    {"templates.developer", QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "First Last")},
    {"templates.initials", QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "FL")},
    {"templates.mail", QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "name@example.org")},
};

// One label column for every group and page, so all controls share one axis.
constexpr int kLabelWidth = 224;

QLabel *secondaryText(const QString &text, QWidget *parent) {
    auto *label = new QLabel(text, parent);
    label->setWordWrap(true);
    QFont font = label->font();
    font.setPointSizeF(font.pointSizeF() * 0.9);
    label->setFont(font);
    return label;
}

// Small, bold, upper-case group heading; colours stay the platform's.
QLabel *groupHeading(const QString &text, QWidget *parent) {
    auto *heading = new QLabel(text, parent);
    QFont font = heading->font();
    font.setBold(true);
    font.setCapitalization(QFont::AllUppercase);
    font.setPointSizeF(font.pointSizeF() * 0.85);
    heading->setFont(font);
    return heading;
}

// A titled group: bold heading plus a form aligned on the shared label
// column. Check boxes carry their own text and sit on the field axis.
struct Group {
    QFormLayout *form = nullptr;

    void addRow(const QString &title, QWidget *field) const {
        auto *label = new QLabel(title, field->parentWidget());
        label->setWordWrap(true);
        label->setFixedWidth(kLabelWidth);
        if (title.isEmpty()) {
            label->setFixedHeight(0);  // only holds the label column's width
        }
        label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        label->setBuddy(field);
        form->addRow(label, field);
    }
    // An empty fixed-width label keeps the axis in groups without labels.
    void addField(QWidget *field) const { addRow(QString(), field); }
};

// A small picture of the window in a theme's colours; `right`, if given,
// paints the right half (the System card shows light and dark).
QIcon themeMiniature(const QHash<QString, QColor> &left, const QHash<QString, QColor> &right) {
    const QSize size(88, 54);
    QPixmap pixmap(size * 2);
    pixmap.setDevicePixelRatio(2);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    const auto paint = [&p, size](const QHash<QString, QColor> &t) {
        const auto c = [&t](const char *token) { return t.value(QLatin1String(token)); };
        QPainterPath frame;
        frame.addRoundedRect(QRectF(0.5, 0.5, size.width() - 1, size.height() - 1), 6, 6);
        p.setClipPath(frame, Qt::IntersectClip);
        p.fillRect(QRect(QPoint(0, 0), size), c("window"));
        p.fillRect(QRect(0, 0, size.width(), 10), c("chrome"));
        p.fillRect(QRect(0, 10, 26, size.height() - 10), c("sidebar"));
        p.fillRect(QRect(30, 16, size.width() - 36, size.height() - 22), c("field"));
        p.fillRect(QRect(36, 22, 28, 3), c("accent"));
        p.fillRect(QRect(36, 30, 40, 3), c("text_muted"));
        p.fillRect(QRect(36, 38, 32, 3), c("text_subtle"));
        p.fillRect(QRect(4, 16, 18, 3), c("text_muted"));
        p.setClipping(false);
        p.setPen(QPen(c("border"), 1));
        p.setBrush(Qt::NoBrush);
        p.drawPath(frame);
    };
    paint(left);
    if (!right.isEmpty()) {
        p.setClipRect(QRect(size.width() / 2, 0, size.width() / 2, size.height()));
        paint(right);
    }
    p.end();
    return QIcon(pixmap);
}

QIcon swatch(const QColor &color) {
    QPixmap pixmap(QSize(18, 18) * 2);
    pixmap.setDevicePixelRatio(2);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawEllipse(QRectF(1, 1, 16, 16));
    p.end();
    return QIcon(pixmap);
}

// A row of checkable buttons for a choice setting; the selected value is
// kept in the container's "value" property (read by valueOf).
QWidget *buttonRow(const QStringList &values, const QString &current, QWidget *parent,
                   QList<QAbstractButton *> &buttons,
                   const std::function<QToolButton *(const QString &)> &make) {
    auto *holder = new QWidget(parent);
    auto *row = new QHBoxLayout(holder);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);
    auto *group = new QButtonGroup(holder);
    holder->setProperty("value", current);
    for (const QString &value : values) {
        QToolButton *button = make(value);
        button->setCheckable(true);
        button->setChecked(value == current);
        button->setProperty("value", value);
        group->addButton(button);
        row->addWidget(button);
        buttons.append(button);
        QObject::connect(button, &QToolButton::clicked, holder,
                         [holder, value]() { holder->setProperty("value", value); });
    }
    row->addStretch(1);
    return holder;
}

}  // namespace

PreferencesDialog::PreferencesDialog(FernyCore &core, QWidget *parent, const QString &configDir)
    : QDialog(parent), m_core(core), m_configDir(configDir) {
    setWindowTitle(tr("Preferences"));
    setMinimumSize(640, 480);
    resize(820, 640);

    // Category list (left) + stacked pages (right). Each page scrolls on its
    // own, so one long page no longer forces scroll bars on all of them.
    // Every descriptor lands exactly once on a page; Trusted Folders is the
    // last category and keeps its immediate revocation (H2.1).
    // Sidebar on the window colour, pages on the base colour, separated by
    // rules; palette roles only, so dark mode and platform themes still work.
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *body = new QHBoxLayout;
    body->setSpacing(0);
    auto *sidebar = new QWidget(this);
    sidebar->setFixedWidth(180);
    auto *sidebarLayout = new QVBoxLayout(sidebar);
    sidebarLayout->setContentsMargins(8, 10, 8, 10);
    auto *categories = new QListWidget(sidebar);
    categories->setFrameShape(QFrame::NoFrame);
    categories->viewport()->setBackgroundRole(QPalette::AlternateBase);
    sidebar->setBackgroundRole(QPalette::AlternateBase);
    sidebar->setAutoFillBackground(true);
    categories->setSpacing(2);
    sidebarLayout->addWidget(categories);
    m_stack = new QStackedWidget(this);
    auto *rule = new QFrame(this);
    rule->setFrameShape(QFrame::VLine);
    rule->setFrameShadow(QFrame::Plain);
    rule->setForegroundRole(QPalette::Mid);
    body->addWidget(sidebar);
    body->addWidget(rule);
    body->addWidget(m_stack, 1);
    layout->addLayout(body, 1);

    // A page: its own scroll area with a title and a one-line description.
    auto addPage = [this, categories](const QString &title,
                                      const QString &description) -> QVBoxLayout * {
        auto *scroll = new QScrollArea(m_stack);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->viewport()->setBackgroundRole(QPalette::Window);
        auto *content = new QWidget(scroll);
        content->setBackgroundRole(QPalette::Window);
        content->setAutoFillBackground(true);
        auto *column = new QVBoxLayout(content);
        column->setContentsMargins(20, 14, 20, 12);
        auto *heading = new QLabel(title, content);
        QFont font = heading->font();
        font.setBold(true);
        font.setPointSizeF(font.pointSizeF() * 1.3);
        heading->setFont(font);
        column->addWidget(heading);
        if (!description.isEmpty()) {
            column->addWidget(secondaryText(description, content));
        }
        column->addSpacing(8);
        scroll->setWidget(content);
        m_stack->addWidget(scroll);
        m_pages.append(scroll);
        categories->addItem(title);
        m_pageTitles.append(title);
        return column;
    };

    const QStringList keys = m_core.settingKeys();

    // Rows in display order: the placement table first, then any key it
    // does not know, on its section's page.
    struct Row {
        QString key;
        QString page;
        const char *group;
    };
    QList<Row> rows;
    for (const Placement &p : kPlacements) {
        if (keys.contains(QLatin1String(p.key))) {
            rows.append({QLatin1String(p.key), QLatin1String(p.page), p.group});
        }
    }
    for (const QString &key : keys) {
        const bool placed = std::any_of(rows.cbegin(), rows.cend(),
                                        [&key](const Row &row) { return row.key == key; });
        if (!placed) {
            rows.append({key, key.section(QLatin1Char('.'), 0, 0), kOther});
        }
    }
    QStringList pageOrder{QStringLiteral("general"), QStringLiteral("appearance"),
                          QStringLiteral("view"),    QStringLiteral("editor"),
                          QStringLiteral("files"),   QStringLiteral("templates")};
    for (const Row &row : std::as_const(rows)) {
        if (!pageOrder.contains(row.page)) {
            pageOrder.append(row.page);
        }
    }

    QHash<QString, QVBoxLayout *> pages;
    for (const QString &page : std::as_const(pageOrder)) {
        const bool used = std::any_of(rows.cbegin(), rows.cend(),
                                      [&page](const Row &row) { return row.page == page; });
        if (!used) {
            continue;
        }
        const QString title = page == QStringLiteral("general")
                                  ? QCoreApplication::translate("ferny::settings", "General")
                              : page == QStringLiteral("appearance") ? tr("Appearance")
                              : page == QStringLiteral("view")       ? tr("View")
                                                                     : sectionTitle(page);
        const QString description =
            page == QStringLiteral("general")      ? tr("Language, spelling and keyboard.")
            : page == QStringLiteral("appearance") ? tr("Theme, font and colours.")
            : page == QStringLiteral("view")       ? tr("What the editor shows and how it scrolls.")
            : page == QStringLiteral("editor")     ? tr("Indentation and typing aids.")
            : page == QStringLiteral("files")      ? tr("Encoding, saving and session.")
            : page == QStringLiteral("templates")
                ? tr("Details inserted into new files created from templates.")
                : QString();
        pages.insert(page, addPage(title, description));
    }

    std::map<QString, Group> groups;  // "page/group"; node-based, references stay valid
    auto groupFor = [&](const QString &page, const char *group) -> Group & {
        const QString id = page + QLatin1Char('/') + QLatin1String(group);
        if (groups.find(id) == groups.end()) {
            QVBoxLayout *column = pages.value(page);
            QWidget *content = column->parentWidget();
            // Past the page title, description and spacing: separate groups.
            if (column->count() > 3) {
                column->addSpacing(10);
            }
            column->addWidget(groupHeading(tr(group), content));
            column->addSpacing(4);
            // Each group is a card (styled by the theme's style sheet).
            auto *card = new QFrame(content);
            card->setObjectName(QStringLiteral("settingsCard"));
            Group g;
            g.form = new QFormLayout(card);
            g.form->setContentsMargins(12, 8, 12, 8);
            g.form->setVerticalSpacing(6);
            g.form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
            g.form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
            g.form->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
            column->addWidget(card);
            groups.emplace(id, g);
        }
        return groups.at(id);
    };

    QHash<QString, QHBoxLayout *> pairRows;  // first key of a pair -> its row
    for (const Row &row : std::as_const(rows)) {
        const QString &key = row.key;
        const QString kind = m_core.settingKind(key);
        const QString value = m_core.settingValue(key);
        const QStringList options = m_core.settingOptions(key);
        const QString title = translated("ferny::settings", m_core.settingTitle(key));
        QWidget *content = pages.value(row.page)->parentWidget();
        Group &group = groupFor(row.page, row.group);
        QWidget *editor = nullptr;
        if (kind == QStringLiteral("bool")) {
            auto *box = new SwitchButton(title, content);
            box->setChecked(value == QStringLiteral("true"));
            group.addField(box);
            editor = box;
        } else if (key == QStringLiteral("ui.theme")) {
            // Cards with a miniature of each theme (painted in refreshThemeWidgets).
            editor =
                buttonRow(options, value, content, m_themeButtons, [content](const QString &v) {
                    auto *card = new QToolButton(content);
                    card->setObjectName(QStringLiteral("themeCard"));
                    card->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
                    card->setIconSize(QSize(88, 54));
                    card->setText(v == QStringLiteral("light")  ? tr("Light")
                                  : v == QStringLiteral("dark") ? tr("Dark")
                                                                : tr("System"));
                    return card;
                });
            editor->setAccessibleName(title);
            group.addRow(title, editor);
        } else if (key == QStringLiteral("ui.accent")) {
            editor =
                buttonRow(options, value, content, m_accentButtons, [content](const QString &v) {
                    auto *dot = new QToolButton(content);
                    dot->setObjectName(QStringLiteral("accentSwatch"));
                    dot->setIconSize(QSize(18, 18));
                    dot->setToolTip(translated("ferny::settings", v));
                    dot->setAccessibleName(translated("ferny::settings", v));
                    return dot;
                });
            editor->setAccessibleName(title);
            group.addRow(title, editor);
        } else {
            if (kind == QStringLiteral("int") && options.size() == 2) {
                auto *spin = new QSpinBox(content);
                spin->setRange(options.at(0).toInt(), options.at(1).toInt());
                // Zero means something other than a number for these keys.
                if (key == QStringLiteral("editor.long_line_marker")) {
                    spin->setSpecialValueText(tr("Off"));
                } else if (key == QStringLiteral("editor.tab_width")) {
                    spin->setSpecialValueText(tr("Same as indentation"));
                }
                if (!spin->specialValueText().isEmpty()) {
                    // The macOS style sizes the box for the digits only.
                    spin->setMinimumWidth(
                        spin->fontMetrics().horizontalAdvance(spin->specialValueText()) + 48);
                }
                spin->setValue(value.toInt());
                editor = spin;
            } else if (kind == QStringLiteral("text")) {
                auto *line = new QLineEdit(value, content);
                line->setMinimumWidth(260);
                for (const Placeholder &p : kPlaceholders) {
                    if (key == QLatin1String(p.key)) {
                        line->setPlaceholderText(tr(p.text));
                    }
                }
                editor = line;
            } else if (kind == QStringLiteral("font")) {
                auto *font = new QFontComboBox(content);
                font->setFontFilters(QFontComboBox::MonospacedFonts);
                font->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
                font->setMinimumContentsLength(20);
                font->setCurrentFont(value.isEmpty()
                                         ? QFontDatabase::systemFont(QFontDatabase::FixedFont)
                                         : QFont(value));
                editor = font;
            } else {
                auto *combo = new QComboBox(content);
                QStringList items = options;
                if (kind == QStringLiteral("encoding")) {
                    items = m_core.supportedEncodings();
                }
                if (kind == QStringLiteral("scheme")) {
                    combo->addItem(tr("Automatic (follows the theme)"), QStringLiteral("auto"));
                    for (const QString &id : m_core.colorSchemeIds()) {
                        combo->addItem(m_core.colorSchemeName(id), id);
                    }
                } else {
                    for (const QString &item : items) {
                        // Choice values are English source strings from the
                        // core; encodings are names and stay as they are.
                        combo->addItem(kind == QStringLiteral("choice")
                                           ? translated("ferny::settings", item)
                                           : item,
                                       item);
                    }
                }
                combo->setCurrentIndex(std::max(0, combo->findData(value)));
                editor = combo;
            }
            const Pair *pair = nullptr;
            for (const Pair &p : kPairs) {
                if (key == QLatin1String(p.first) || key == QLatin1String(p.second)) {
                    pair = &p;
                }
            }
            if (pair && key == QLatin1String(pair->second) &&
                pairRows.contains(QLatin1String(pair->first))) {
                auto *label = new QLabel(tr(pair->label), content);
                label->setBuddy(editor);
                label->setToolTip(title);
                editor->setToolTip(title);
                editor->setAccessibleName(title);
                QHBoxLayout *line = pairRows.value(QLatin1String(pair->first));
                line->addSpacing(8);
                line->addWidget(label);
                line->addWidget(editor);
            } else if (pair && key == QLatin1String(pair->first)) {
                auto *holder = new QWidget(content);
                auto *line = new QHBoxLayout(holder);
                line->setContentsMargins(0, 0, 0, 0);
                line->addWidget(editor);
                pairRows.insert(QLatin1String(pair->first), line);
                group.addRow(title, holder);
            } else if (kind == QStringLiteral("scheme")) {
                // Duplicate to edit a scheme as a file; Import a Geany or
                // Ferny scheme. Both write only under the config folder (T25).
                auto *holder = new QWidget(content);
                auto *column = new QVBoxLayout(holder);
                column->setContentsMargins(0, 0, 0, 0);
                column->addWidget(editor);
                auto *line = new QHBoxLayout;
                auto *duplicate = new QPushButton(tr("D&uplicate…"), holder);
                auto *import = new QPushButton(tr("&Import…"), holder);
                duplicate->setEnabled(!m_configDir.isEmpty());
                import->setEnabled(!m_configDir.isEmpty());
                line->addWidget(duplicate);
                line->addWidget(import);
                line->addStretch(1);
                column->addLayout(line);
                auto *combo = static_cast<QComboBox *>(editor);
                combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
                combo->setMinimumContentsLength(16);
                const auto refill = [this, combo](const QString &select) {
                    const QSignalBlocker block(combo);
                    combo->clear();
                    combo->addItem(tr("Automatic (follows the theme)"), QStringLiteral("auto"));
                    for (const QString &id : m_core.colorSchemeIds()) {
                        combo->addItem(m_core.colorSchemeName(id), id);
                    }
                    combo->setCurrentIndex(std::max(0, combo->findData(select)));
                };
                connect(duplicate, &QPushButton::clicked, this, [this, combo, refill]() {
                    QString id = combo->currentData().toString();
                    if (id == QStringLiteral("auto")) {
                        id = activeThemeVariant() == QStringLiteral("dark")
                                 ? QStringLiteral("ferny-dark")
                                 : QStringLiteral("ferny-light");
                    }
                    const QString path = m_core.duplicateColorScheme(id, m_configDir);
                    if (path.isEmpty()) {
                        QMessageBox::warning(this, tr("Duplicate Colour Scheme"),
                                             tr("The colour scheme could not be copied."));
                        return;
                    }
                    refill(QFileInfo(path).completeBaseName());
                    commit(QStringLiteral("editor.color_scheme"));
                    emit openFileRequested(path);
                });
                connect(import, &QPushButton::clicked, this, [this, refill]() {
                    const QString path =
                        QFileDialog::getOpenFileName(this, tr("Import Colour Scheme"), QString(),
                                                     tr("Colour schemes (*.conf *.toml)"));
                    if (path.isEmpty()) {
                        return;
                    }
                    const QString id = m_core.importColorScheme(path, m_configDir);
                    if (id.isEmpty()) {
                        QMessageBox::warning(this, tr("Import Colour Scheme"),
                                             tr("The file is not a valid colour scheme."));
                        return;
                    }
                    refill(id);
                    commit(QStringLiteral("editor.color_scheme"));
                });
                group.addRow(title, holder);
            } else {
                group.addRow(title, editor);
            }
        }
        m_editors.insert(key, editor);
    }

    if (QVBoxLayout *general = pages.value(QStringLiteral("general"))) {
        Group &keyboard = groupFor(QStringLiteral("general"),
                                   QT_TRANSLATE_NOOP("ferny::PreferencesDialog", "Keyboard"));
        auto *shortcuts = new QPushButton(tr("&Keyboard Shortcuts…"), general->parentWidget());
        keyboard.addField(shortcuts);
        connect(shortcuts, &QPushButton::clicked, this, &PreferencesDialog::editShortcutsRequested);
    }
    // Help text only where the behaviour is confirmed (M3.2); the restart
    // note is part of the Language title.
    if (QVBoxLayout *editorPage = pages.value(QStringLiteral("editor"))) {
        editorPage->addSpacing(12);
        editorPage->addWidget(secondaryText(
            tr("Some options can be overridden per document by .editorconfig and filetype "
               "settings."),
            editorPage->parentWidget()));
    }
    for (QVBoxLayout *column : std::as_const(pages)) {
        column->addStretch(1);
    }

    // Security (H2.1): trusted folders, revoked at once (not on OK).
    QVBoxLayout *security = addPage(
        tr("Security"), tr("Folders where building, running and language servers are allowed."));
    QWidget *securityPage = security->parentWidget();
    security->addWidget(groupHeading(tr("Trusted Folders"), securityPage));
    auto *trusted = new QListWidget(securityPage);
    trusted->setFixedHeight(200);
    trusted->addItems(m_core.trustedFolders());
    security->addWidget(trusted);
    auto *revokeRow = new QHBoxLayout;
    auto *revoke = new QPushButton(tr("&Revoke"), securityPage);
    revokeRow->addWidget(revoke);
    revokeRow->addWidget(
        secondaryText(tr("Revoking a folder takes effect immediately, even if you cancel."),
                      securityPage),
        1);
    security->addLayout(revokeRow);
    security->addStretch(1);
    connect(revoke, &QPushButton::clicked, this, [this, trusted]() {
        if (QListWidgetItem *item = trusted->currentItem();
            item && m_core.revokeFolder(item->text())) {
            delete item;
        }
    });

    auto *bottomRule = new QFrame(this);
    bottomRule->setFrameShape(QFrame::HLine);
    bottomRule->setFrameShadow(QFrame::Plain);
    bottomRule->setForegroundRole(QPalette::Mid);
    layout->addWidget(bottomRule);
    // Changes apply immediately: each editor writes its setting when edited.
    for (auto it = m_editors.cbegin(); it != m_editors.cend(); ++it) {
        const QString key = it.key();
        const auto write = [this, key]() { commit(key); };
        if (auto *button = qobject_cast<QAbstractButton *>(it.value())) {
            connect(button, &QAbstractButton::toggled, this, write);
        } else if (auto *spin = qobject_cast<QSpinBox *>(it.value())) {
            connect(spin, &QSpinBox::valueChanged, this, write);
        } else if (auto *font = qobject_cast<QFontComboBox *>(it.value())) {
            connect(font, &QFontComboBox::currentFontChanged, this, write);
        } else if (auto *line = qobject_cast<QLineEdit *>(it.value())) {
            connect(line, &QLineEdit::editingFinished, this, write);
        } else if (auto *combo = qobject_cast<QComboBox *>(it.value())) {
            connect(combo, &QComboBox::currentIndexChanged, this, write);
        }
    }
    for (QAbstractButton *button : std::as_const(m_themeButtons)) {
        connect(button, &QAbstractButton::clicked, this,
                [this]() { commit(QStringLiteral("ui.theme")); });
    }
    for (QAbstractButton *button : std::as_const(m_accentButtons)) {
        connect(button, &QAbstractButton::clicked, this,
                [this]() { commit(QStringLiteral("ui.accent")); });
    }
    refreshThemeWidgets();

    auto *footer = new QHBoxLayout;
    footer->setContentsMargins(16, 10, 12, 10);
    footer->addWidget(secondaryText(tr("Changes apply immediately."), this), 1);
    auto *buttons = new QDialogButtonBox(this);
    QPushButton *done = buttons->addButton(tr("Done"), QDialogButtonBox::AcceptRole);
    done->setDefault(true);
    footer->addWidget(buttons);
    layout->addLayout(footer);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(categories, &QListWidget::currentRowChanged, m_stack, &QStackedWidget::setCurrentIndex);
    categories->setCurrentRow(0);
}

QStringList PreferencesDialog::editedKeys() const {
    return m_editors.keys();
}

QStringList PreferencesDialog::pageTitles() const {
    return m_pageTitles;
}

bool PreferencesDialog::pagesFit() {
    show();
    bool fit = true;
    for (QScrollArea *page : std::as_const(m_pages)) {
        m_stack->setCurrentWidget(page);
        QCoreApplication::processEvents();
        fit = fit && page->horizontalScrollBar()->maximum() == 0 &&
              page->verticalScrollBar()->maximum() == 0;
    }
    m_stack->setCurrentIndex(0);
    return fit;
}

QString PreferencesDialog::valueOf(QWidget *editor) const {
    if (const QVariant chosen = editor->property("value"); chosen.isValid()) {
        return chosen.toString();  // theme cards, accent swatches
    }
    if (auto *box = qobject_cast<QAbstractButton *>(editor)) {
        return box->isChecked() ? QStringLiteral("true") : QStringLiteral("false");
    }
    if (auto *spin = qobject_cast<QSpinBox *>(editor)) {
        return QString::number(spin->value());
    }
    if (auto *font = qobject_cast<QFontComboBox *>(editor)) {
        return font->currentFont().family();
    }
    if (auto *line = qobject_cast<QLineEdit *>(editor)) {
        return line->text().trimmed();
    }
    if (auto *combo = qobject_cast<QComboBox *>(editor)) {
        return combo->currentData().toString();
    }
    return QString();
}

QStringList PreferencesDialog::apply() {
    QStringList rejected;
    for (auto it = m_editors.cbegin(); it != m_editors.cend(); ++it) {
        if (!m_core.setSetting(it.key(), valueOf(it.value()))) {
            rejected.append(it.key());
        }
    }
    return rejected;
}

void PreferencesDialog::commit(const QString &key) {
    QWidget *editor = m_editors.value(key);
    if (!editor) {
        return;
    }
    const QString value = valueOf(editor);
    if (value == m_core.settingValue(key)) {
        return;
    }
    if (!m_core.setSetting(key, value)) {
        emit settingRejected(key);
        return;
    }
    emit settingChanged(key);
    if (key == QStringLiteral("ui.theme") || key == QStringLiteral("ui.accent") ||
        key == QStringLiteral("ui.high_contrast")) {
        refreshThemeWidgets();
    }
}

void PreferencesDialog::refreshThemeWidgets() {
    const QString accent = m_core.settingValue(QStringLiteral("ui.accent"));
    const bool high =
        m_core.settingValue(QStringLiteral("ui.high_contrast")) == QStringLiteral("true");
    const auto tokens = [&](const QString &variant, const QString &preset) {
        return themeTokens(m_core, variant, preset, high, m_configDir);
    };
    const auto light = tokens(QStringLiteral("light"), accent);
    const auto dark = tokens(QStringLiteral("dark"), accent);
    for (QAbstractButton *card : std::as_const(m_themeButtons)) {
        const QString v = card->property("value").toString();
        card->setIcon(v == QStringLiteral("light")  ? themeMiniature(light, {})
                      : v == QStringLiteral("dark") ? themeMiniature(dark, {})
                                                    : themeMiniature(light, dark));
    }
    // Swatches show each preset as it looks in the active theme.
    const QString variant =
        activeThemeVariant().isEmpty() ? QStringLiteral("light") : activeThemeVariant();
    for (QAbstractButton *dot : std::as_const(m_accentButtons)) {
        dot->setIcon(swatch(
            tokens(variant, dot->property("value").toString()).value(QStringLiteral("accent"))));
    }
}

ShortcutsDialog::ShortcutsDialog(FernyCore &core, QWidget *parent)
    : QDialog(parent), m_core(core), m_table(new QTableWidget(this)), m_ids(core.commandIds()) {
    setWindowTitle(tr("Keyboard Shortcuts"));
    resize(640, 520);
    m_table->setColumnCount(3);
    m_table->setHorizontalHeaderLabels({tr("Command"), tr("Id"), tr("Shortcut")});
    m_table->setRowCount(static_cast<int>(m_ids.size()));
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setStretchLastSection(true);
    for (int row = 0; row < m_ids.size(); ++row) {
        QString title = translated("ferny::commands", m_core.commandTitle(m_ids.at(row)));
        title.remove(QLatin1Char('&'));
        m_table->setItem(row, 0, new QTableWidgetItem(title));
        m_table->setItem(row, 1, new QTableWidgetItem(m_ids.at(row)));
        refreshRow(row);
    }
    m_table->resizeColumnsToContents();

    auto *change = new QPushButton(tr("&Change…"), this);
    auto *clear = new QPushButton(tr("C&lear"), this);
    auto *reset = new QPushButton(tr("&Reset to Default"), this);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    auto *row = new QHBoxLayout;
    row->addWidget(change);
    row->addWidget(clear);
    row->addWidget(reset);
    row->addStretch(1);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_table, 1);
    layout->addLayout(row);
    layout->addWidget(buttons);

    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int r, int) { editRow(r); });
    connect(change, &QPushButton::clicked, this, [this]() { editRow(m_table->currentRow()); });
    connect(clear, &QPushButton::clicked, this, [this]() {
        const int r = m_table->currentRow();
        if (r >= 0 && m_core.setCommandShortcuts(m_ids.at(r), QStringList(), false)) {
            refreshRow(r);
        }
    });
    connect(reset, &QPushButton::clicked, this, [this]() {
        const int r = m_table->currentRow();
        if (r >= 0 && m_core.setCommandShortcuts(m_ids.at(r), QStringList(), true)) {
            refreshRow(r);
        }
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

void ShortcutsDialog::refreshRow(int row) {
    QStringList shown;
    const QStringList keys = m_core.commandShortcuts(m_ids.at(row));
    for (const QString &key : keys) {
        shown.append(QKeySequence::fromString(key, QKeySequence::PortableText)
                         .toString(QKeySequence::NativeText));
    }
    m_table->setItem(row, 2, new QTableWidgetItem(shown.join(QStringLiteral(", "))));
}

void ShortcutsDialog::editRow(int row) {
    if (row < 0 || row >= m_ids.size()) {
        return;
    }
    QDialog ask(this);
    ask.setWindowTitle(tr("Change Shortcut"));
    auto *edit = new QKeySequenceEdit(&ask);
    edit->setMaximumSequenceLength(1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &ask);
    auto *layout = new QVBoxLayout(&ask);
    layout->addWidget(new QLabel(tr("Press the new shortcut:"), &ask));
    layout->addWidget(edit);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &ask, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &ask, &QDialog::reject);
    if (ask.exec() != QDialog::Accepted || edit->keySequence().isEmpty()) {
        return;
    }
    const QString key = edit->keySequence().toString(QKeySequence::PortableText);
    const QStringList others = m_core.shortcutConflicts(m_ids.at(row), key);
    if (!others.isEmpty()) {
        const auto answer = QMessageBox::question(this, tr("Shortcut in Use"),
                                                  tr("%1 is also used by %2. Assign it anyway?")
                                                      .arg(key, others.join(QStringLiteral(", "))));
        if (answer != QMessageBox::Yes) {
            return;
        }
    }
    if (!m_core.setCommandShortcuts(m_ids.at(row), {key}, false)) {
        QMessageBox::warning(this, tr("Invalid Shortcut"), tr("That shortcut cannot be used."));
        return;
    }
    refreshRow(row);
}

}  // namespace ferny
