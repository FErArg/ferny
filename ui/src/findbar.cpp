#include "findbar.h"

#include "theme.h"

#include <QColor>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

namespace ferny {

namespace {

// Bar-scoped shortcuts of the search options. On macOS Option alone types
// characters (and Qt disables mnemonics there), so Cmd+Option is used.
#ifdef Q_OS_MACOS
constexpr Qt::KeyboardModifiers kOptionModifiers = Qt::ControlModifier | Qt::AltModifier;
#else
constexpr Qt::KeyboardModifiers kOptionModifiers = Qt::AltModifier;
#endif

// Widest the pattern and replacement fields grow, so the bar reads as one
// unit on wide windows.
constexpr int kFieldMaxWidth = 420;

QString nativeKey(const QKeySequence &key) {
    return key.toString(QKeySequence::NativeText);
}

QString withKeys(const QString &name, const QStringList &keys) {
    return keys.isEmpty() ? name
                          : QStringLiteral("%1 (%2)").arg(name, keys.join(QStringLiteral(", ")));
}

QToolButton *iconButton(QWidget *parent, const QString &icon, const QString &name) {
    auto *button = new QToolButton(parent);
    button->setIcon(ferny::themedIcon(icon));
    button->setAutoRaise(true);
    button->setAccessibleName(name);
    button->setToolTip(name);
    return button;
}

QToolButton *optionButton(QWidget *parent, const QString &label, const QString &name, Qt::Key key) {
    auto *button = new QToolButton(parent);
    button->setText(label);
    button->setCheckable(true);
    button->setAutoRaise(true);
    button->setAccessibleName(name);
    const QKeySequence sequence(QKeyCombination(kOptionModifiers, key));
    button->setToolTip(withKeys(name, {nativeKey(sequence)}));
    auto *shortcut = new QShortcut(sequence, parent);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(shortcut, &QShortcut::activated, button, &QToolButton::toggle);
    return button;
}

}  // namespace

FindBar::FindBar(QWidget *parent)
    : QWidget(parent),
      m_pattern(new QLineEdit(this)),
      m_replacement(new QLineEdit(this)),
      m_replaceButtons(new QWidget(this)),
      m_toggle(new QToolButton(this)),
      m_matchCase(optionButton(this, QStringLiteral("Aa"), tr("Match case"), Qt::Key_C)),
      m_wholeWord(optionButton(this, QStringLiteral("ab"), tr("Whole word"), Qt::Key_W)),
      m_regex(optionButton(this, QStringLiteral(".*"), tr("Regular expression"), Qt::Key_X)),
      m_previous(iconButton(this, QStringLiteral(":/lucide/chevron-up.svg"), tr("Previous match"))),
      m_next(iconButton(this, QStringLiteral(":/lucide/chevron-down.svg"), tr("Next match"))),
      m_float(new QToolButton(this)),
      m_grip(iconButton(this, QStringLiteral(":/lucide/grip-vertical.svg"),
                        tr("Move to another corner"))),
      m_line(new QFrame(this)),
      m_counter(new QLabel(this)),
      m_message(new QLabel(this)) {
    m_pattern->setPlaceholderText(tr("Find"));
    m_pattern->setAccessibleName(tr("Find"));
    m_pattern->setClearButtonEnabled(true);
    m_replacement->setPlaceholderText(tr("Replace with"));
    m_replacement->setAccessibleName(tr("Replace with"));
    for (QLineEdit *field : {m_pattern, m_replacement}) {
        field->setMaximumWidth(kFieldMaxWidth);
    }
    QFont underlined = m_wholeWord->font();
    underlined.setUnderline(true);
    m_wholeWord->setFont(underlined);
    m_message->setTextFormat(Qt::PlainText);
    m_counter->setTextFormat(Qt::PlainText);
    // Wide enough for the longest count, so the row never shifts.
    m_counter->setMinimumWidth(m_counter->fontMetrics().horizontalAdvance(
        tr("%1 of %2").arg(10000).arg(QStringLiteral("10000+"))));

    m_toggle->setCheckable(true);
    m_toggle->setAutoRaise(true);
    auto *close = iconButton(this, QStringLiteral(":/lucide/x.svg"), tr("Close"));
    close->setToolTip(withKeys(tr("Close"), {nativeKey(QKeySequence(Qt::Key_Escape))}));
    auto *replace = new QPushButton(tr("&Replace"), m_replaceButtons);
    auto *replaceAll = new QPushButton(tr("Replace &All"), m_replaceButtons);
    for (QPushButton *button : {replace, replaceAll}) {
        button->setAutoDefault(false);
    }

    auto *findRow = new QHBoxLayout;
    findRow->setSpacing(2);
    for (QWidget *widget : std::initializer_list<QWidget *>{m_matchCase, m_wholeWord, m_regex}) {
        findRow->addWidget(widget);
    }
    findRow->addSpacing(8);
    findRow->addWidget(m_counter);
    findRow->addWidget(m_previous);
    findRow->addWidget(m_next);
    findRow->addWidget(m_message);
    findRow->addStretch(1);
    findRow->addWidget(m_float);
    findRow->addWidget(close);

    auto *replaceRow = new QHBoxLayout(m_replaceButtons);
    replaceRow->setContentsMargins(0, 0, 0, 0);
    replaceRow->addWidget(replace);
    replaceRow->addWidget(replaceAll);
    replaceRow->addStretch(1);

    // Column 0 the toggle, column 1 both fields (so they line up), column 2
    // the rest of each row.
    auto *grid = new QGridLayout;
    grid->setContentsMargins(6, 4, 6, 4);
    grid->setHorizontalSpacing(4);
    grid->setVerticalSpacing(4);
    auto *leading = new QHBoxLayout;
    leading->setSpacing(0);
    leading->addWidget(m_grip);
    leading->addWidget(m_toggle);
    grid->addLayout(leading, 0, 0);
    grid->addWidget(m_pattern, 0, 1);
    grid->addLayout(findRow, 0, 2);
    grid->addWidget(m_replacement, 1, 1);
    grid->addWidget(m_replaceButtons, 1, 2);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(2, 1);

    // A line on top separates the bar from the editor and the panels.
    QFrame *line = m_line;
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    m_float->setCheckable(true);
    m_float->setAutoRaise(true);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(line);
    layout->addLayout(grid);

    setTabOrder(m_grip, m_toggle);
    setTabOrder(m_toggle, m_pattern);
    setTabOrder(m_pattern, m_matchCase);
    setTabOrder(m_matchCase, m_wholeWord);
    setTabOrder(m_wholeWord, m_regex);
    setTabOrder(m_regex, m_previous);
    setTabOrder(m_previous, m_next);
    setTabOrder(m_next, m_float);
    setTabOrder(m_float, close);
    setTabOrder(close, m_replacement);
    setTabOrder(m_replacement, replace);
    setTabOrder(replace, replaceAll);

    connect(m_toggle, &QToolButton::toggled, this, [this](bool visible) {
        setReplaceVisible(visible);
        (visible ? m_replacement : m_pattern)->setFocus();
    });
    connect(m_next, &QToolButton::clicked, this, &FindBar::findNext);
    connect(m_previous, &QToolButton::clicked, this, &FindBar::findPrevious);
    connect(replace, &QPushButton::clicked, this, &FindBar::replaceOne);
    connect(replaceAll, &QPushButton::clicked, this, &FindBar::replaceAll);
    connect(close, &QToolButton::clicked, this, [this]() {
        hide();
        Q_EMIT closed();
    });
    connect(m_pattern, &QLineEdit::textChanged, this, [this]() {
        setMessage(QString());
        Q_EMIT queryChanged();
    });
    for (QToolButton *option : {m_matchCase, m_wholeWord, m_regex}) {
        connect(option, &QToolButton::toggled, this, &FindBar::queryChanged);
    }
    connect(m_float, &QToolButton::toggled, this, &FindBar::floatingRequested);
    m_grip->setCursor(Qt::OpenHandCursor);
    m_grip->installEventFilter(this);
    connect(m_grip, &QToolButton::clicked, this, &FindBar::cornerPickRequested);
    setFloating(false);
    setShortcutHints({}, {}, {});
    setReplaceVisible(false);
    hide();
}

void FindBar::open(bool replace, const QString &seed) {
    if (!seed.isEmpty() && !seed.contains(QLatin1Char('\n'))) {
        m_pattern->setText(seed);
    }
    {
        const QSignalBlocker blocker(m_toggle);
        m_toggle->setChecked(replace);
    }
    setReplaceVisible(replace);
    show();
    m_pattern->setFocus();
    m_pattern->selectAll();
}

QString FindBar::pattern() const {
    return m_pattern->text();
}

QString FindBar::replacement() const {
    return m_replacement->text();
}

quint32 FindBar::flags() const {
    return (m_regex->isChecked() ? 1u : 0u) | (m_matchCase->isChecked() ? 2u : 0u) |
           (m_wholeWord->isChecked() ? 4u : 0u);
}

void FindBar::setPattern(const QString &pattern) {
    m_pattern->setText(pattern);
}

void FindBar::setReplacement(const QString &replacement) {
    m_replacement->setText(replacement);
}

void FindBar::setFlags(quint32 flags) {
    m_regex->setChecked((flags & 1u) != 0);
    m_matchCase->setChecked((flags & 2u) != 0);
    m_wholeWord->setChecked((flags & 4u) != 0);
}

void FindBar::setMessage(const QString &message) {
    m_message->setText(message);
}

void FindBar::setCounter(const QString &text, bool error) {
    m_counter->setText(text);
    QPalette palette = this->palette();
    const QColor danger = ferny::themeColor(QStringLiteral("danger"));
    if (error) {
        // The theme's error colour (readable on both themes); before any
        // theme, Ferny's historical red.
        palette.setColor(QPalette::WindowText,
                         danger.isValid() ? danger : QColor(0xB3, 0x26, 0x1E));
    }
    m_counter->setPalette(palette);
}

void FindBar::setShortcutHints(const QStringList &findNext, const QStringList &findPrevious,
                               const QStringList &replace) {
    m_next->setToolTip(withKeys(tr("Next match"),
                                QStringList{nativeKey(QKeySequence(Qt::Key_Return))} + findNext));
    m_previous->setToolTip(withKeys(
        tr("Previous match"),
        QStringList{nativeKey(QKeySequence(QKeyCombination(Qt::ShiftModifier, Qt::Key_Return)))} +
            findPrevious));
    m_replaceKeys = replace;
    updateToggle();
}

void FindBar::setFloating(bool floating) {
    m_floating = floating;
    {
        const QSignalBlocker blocker(m_float);
        m_float->setChecked(floating);
    }
    m_float->setIcon(ferny::themedIcon(floating
                                           ? QStringLiteral(":/lucide/panel-bottom.svg")
                                           : QStringLiteral(":/lucide/picture-in-picture-2.svg")));
    const QString name = floating ? tr("Dock at the bottom") : tr("Float over the editor");
    m_float->setAccessibleName(name);
    m_float->setToolTip(name);
    m_line->setVisible(!floating);
    m_grip->setVisible(floating);
    // Floating, the bar paints its own background over the editor.
    setAutoFillBackground(floating);
    update();
}

void FindBar::paintEvent(QPaintEvent *event) {
    QWidget::paintEvent(event);
    if (m_floating) {
        QPainter painter(this);
        painter.setPen(palette().color(QPalette::Mid));
        painter.drawRect(rect().adjusted(0, 0, -1, -1));
    }
}

bool FindBar::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_grip) {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        if (event->type() == QEvent::MouseButtonPress && mouse->button() == Qt::LeftButton) {
            Q_EMIT cornerDragStarted();
        } else if (event->type() == QEvent::MouseButtonRelease &&
                   mouse->button() == Qt::LeftButton &&
                   !m_grip->rect().contains(mouse->position().toPoint())) {
            Q_EMIT cornerDragFinished(mouse->globalPosition().toPoint());
        }
    }
    return QWidget::eventFilter(watched, event);
}

void FindBar::setReplaceVisible(bool visible) {
    m_replacement->setVisible(visible);
    m_replaceButtons->setVisible(visible);
    updateToggle();
}

void FindBar::updateToggle() {
    const bool visible = m_toggle->isChecked();
    m_toggle->setIcon(ferny::themedIcon(visible ? QStringLiteral(":/lucide/chevron-down.svg")
                                                : QStringLiteral(":/lucide/chevron-right.svg")));
    const QString name = visible ? tr("Hide replace") : tr("Show replace");
    m_toggle->setAccessibleName(name);
    m_toggle->setToolTip(withKeys(name, m_replaceKeys));
}

void FindBar::keyPressEvent(QKeyEvent *event) {
    switch (event->key()) {
        case Qt::Key_Escape:
            hide();
            Q_EMIT closed();
            return;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            if (m_replacement->hasFocus()) {
                Q_EMIT replaceOne();
            } else if (event->modifiers() & Qt::ShiftModifier) {
                Q_EMIT findPrevious();
            } else {
                Q_EMIT findNext();
            }
            return;
        default:
            QWidget::keyPressEvent(event);
    }
}

}  // namespace ferny
