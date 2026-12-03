#include "mainwindow.h"

#include "fernyeditor.h"
#include "findbar.h"
#include "mainwindow_helpers.h"
#include "messagewindow.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QInputDialog>
#include <QKeySequence>
#include <QLineEdit>
#include <QPushButton>
#include <QShortcut>
#include <QStatusBar>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItem>

#include <Scintilla.h>

#include <algorithm>
#include <utility>

namespace ferny {

namespace {

// Above this size the find bar does not search while typing, highlight or
// count; it searches on Enter as before. shortcut: a fixed cap, not a time
// budget; move the search off the UI thread if large files need it.
constexpr sptr_t kLiveSearchMaxBytes = 4 * 1024 * 1024;
// Lines kept between a revealed match and the top or bottom edge.
constexpr sptr_t kRevealMarginLines = 2;
// Floating find bar: widest it gets and its gap to the viewport edges (px).
constexpr int kFloatingMaxWidth = 600;
constexpr int kFloatingGap = 12;

// Selects start..end and scrolls so it is not at the very edge: lines
// outside the band get moved about a third from the top. The user's caret
// policy is left alone.
void revealMatch(FernyEditor *editor, std::int64_t start, std::int64_t end, sptr_t topMargin,
                 sptr_t bottomMargin) {
    editor->send(SCI_SETSEL, static_cast<uptr_t>(start), static_cast<sptr_t>(end));
    const sptr_t line = editor->send(SCI_LINEFROMPOSITION, static_cast<uptr_t>(start));
    editor->send(SCI_ENSUREVISIBLE, static_cast<uptr_t>(line));
    const sptr_t visible = editor->send(SCI_VISIBLEFROMDOCLINE, static_cast<uptr_t>(line));
    const sptr_t first = editor->send(SCI_GETFIRSTVISIBLELINE);
    const sptr_t onScreen = editor->send(SCI_LINESONSCREEN);
    if (visible < first + topMargin || visible >= first + onScreen - bottomMargin) {
        const sptr_t target = std::max(visible - onScreen / 3, visible - topMargin);
        editor->send(SCI_SETFIRSTVISIBLELINE, static_cast<uptr_t>(std::max<sptr_t>(0, target)));
    }
    editor->send(SCI_SCROLLRANGE, static_cast<uptr_t>(end), static_cast<sptr_t>(start));
}

}  // namespace

// --- Search and replace in the editor and in files ---

void MainWindow::placeFindBar() {
    hideCornerPicker();
    const bool floating =
        m_core.settingValue(QStringLiteral("ui.find_bar_position")) == QStringLiteral("floating");
    FernyEditor *host = floating ? currentEditor() : nullptr;
    if (m_findHost != host) {
        if (m_findHost) {
            m_findHost->removeEventFilter(this);
        }
        m_findHost = host;
        if (host) {
            host->installEventFilter(this);
        }
    }
    m_findBar->setFloating(host != nullptr);
    if (!host) {
        if (m_centralLayout->indexOf(m_findBar) < 0) {
            m_centralLayout->addWidget(m_findBar);
        }
        return;
    }
    m_centralLayout->removeWidget(m_findBar);
    positionFindBar();
}

void MainWindow::positionFindBar() {
    if (!m_findHost || !m_findBar->isFloating()) {
        return;
    }
    const QRect viewport = m_findHost->viewport()->geometry();
    const QRect area(m_findHost->mapTo(centralWidget(), viewport.topLeft()), viewport.size());
    const QString corner = m_core.settingValue(QStringLiteral("ui.find_bar_corner"));
    const bool left = corner.endsWith(QStringLiteral("left"));
    const bool bottom = corner.startsWith(QStringLiteral("bottom"));
    const int width = std::max(1, std::min(kFloatingMaxWidth, area.width() - 3 * kFloatingGap));
    const int height = m_findBar->sizeHint().height();
    m_findBar->setGeometry(
        left ? area.left() + kFloatingGap : area.right() - width - kFloatingGap,
        bottom ? area.bottom() - height - kFloatingGap / 2 : area.top() + kFloatingGap / 2, width,
        height);
    if (m_cornerPicker && m_cornerPicker->isVisible()) {
        m_cornerPicker->setGeometry(area);
        m_cornerPicker->raise();
    }
    m_findBar->raise();
}

int MainWindow::revealMargin(FernyEditor *editor, bool top) const {
    if (editor != m_findHost || !m_findBar->isFloating() || !m_findBar->isVisible()) {
        return static_cast<int>(kRevealMarginLines);
    }
    const QString corner = m_core.settingValue(QStringLiteral("ui.find_bar_corner"));
    if (corner.startsWith(QStringLiteral("top")) != top) {
        return static_cast<int>(kRevealMarginLines);
    }
    const int lineHeight = std::max(1, static_cast<int>(editor->send(SCI_TEXTHEIGHT, 0)));
    const QRect area(editor->viewport()->mapTo(centralWidget(), QPoint(0, 0)),
                     editor->viewport()->size());
    const int covered = top ? m_findBar->geometry().bottom() - area.top()
                            : area.bottom() - m_findBar->geometry().top();
    return static_cast<int>(kRevealMarginLines) + std::max(0, covered) / lineHeight;
}

void MainWindow::showCornerPicker(bool focusCurrent) {
    if (!m_findHost || !m_findBar->isFloating()) {
        return;
    }
    if (!m_cornerPicker) {
        // Transparent container: only the four zone buttons are drawn.
        m_cornerPicker = new QWidget(centralWidget());
        auto *grid = new QGridLayout(m_cornerPicker);
        grid->setContentsMargins(kFloatingGap, kFloatingGap, kFloatingGap, kFloatingGap);
        grid->setSpacing(kFloatingGap);
        const struct {
            const char *corner;
            const char *label;
            int row;
            int column;
        } zones[] = {{"top_left", QT_TR_NOOP("Top left"), 0, 0},
                     {"top_right", QT_TR_NOOP("Top right"), 0, 1},
                     {"bottom_left", QT_TR_NOOP("Bottom left"), 1, 0},
                     {"bottom_right", QT_TR_NOOP("Bottom right"), 1, 1}};
        for (const auto &zone : zones) {
            auto *button = new QPushButton(tr(zone.label), m_cornerPicker);
            button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
            button->setProperty("corner", QString::fromLatin1(zone.corner));
            const QString corner = QString::fromLatin1(zone.corner);
            connect(button, &QPushButton::clicked, this,
                    [this, corner]() { chooseCorner(corner); });
            grid->addWidget(button, zone.row, zone.column);
        }
        auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), m_cornerPicker);
        escape->setContext(Qt::WidgetWithChildrenShortcut);
        connect(escape, &QShortcut::activated, this, &MainWindow::hideCornerPicker);
    }
    m_cornerPicker->show();
    positionFindBar();
    if (focusCurrent) {
        const QString current = m_core.settingValue(QStringLiteral("ui.find_bar_corner"));
        for (QPushButton *button : m_cornerPicker->findChildren<QPushButton *>()) {
            if (button->property("corner").toString() == current) {
                button->setFocus();
            }
        }
    }
}

void MainWindow::hideCornerPicker() {
    if (m_cornerPicker) {
        m_cornerPicker->hide();
    }
}

void MainWindow::chooseCorner(const QString &corner) {
    m_core.setSetting(QStringLiteral("ui.find_bar_corner"), corner);
    hideCornerPicker();
    positionFindBar();
}

void MainWindow::openFindBar(bool replace) {
    FernyEditor *editor = currentEditor();
    QString seed;
    if (editor && !editor->send(SCI_GETSELECTIONEMPTY)) {
        const sptr_t length = editor->send(SCI_GETSELTEXT, 0, 0);
        QByteArray selected(static_cast<qsizetype>(length) + 1, '\0');
        editor->send(SCI_GETSELTEXT, 0, reinterpret_cast<sptr_t>(selected.data()));
        selected.truncate(static_cast<qsizetype>(length));
        seed = QString::fromUtf8(selected);
    }
    m_searchAnchor = editor ? editor->send(SCI_GETSELECTIONSTART) : 0;
    m_searchJump = false;
    placeFindBar();
    m_findBar->open(replace, seed);
    positionFindBar();
    m_searchTimer->start();
}

void MainWindow::clearSearchMarks() {
    if (m_searchEditor) {
        m_searchEditor->send(SCI_SETINDICATORCURRENT, kSearchIndicator);
        m_searchEditor->send(SCI_INDICATORCLEARRANGE, 0, m_searchEditor->send(SCI_GETLENGTH));
    }
    m_searchEditor = nullptr;
    m_searchRanges.clear();
    m_searchTruncated = false;
    m_findBar->setCounter(QString(), false);
}

void MainWindow::refreshSearch() {
    const bool jump = std::exchange(m_searchJump, false);
    clearSearchMarks();
    FernyEditor *editor = currentEditor();
    if (!editor || !m_findBar->isVisible() || m_findBar->pattern().isEmpty() ||
        editor->send(SCI_GETLENGTH) > kLiveSearchMaxBytes) {
        return;
    }
    bool truncated = false;
    const SearchStatus status = m_core.findAllInText(editor->utf8Text(), m_findBar->pattern(),
                                                     m_findBar->flags(), m_searchRanges, truncated);
    if (status == SearchStatus::InvalidPattern) {
        m_findBar->setMessage(tr("Invalid pattern"));
        return;
    }
    if (status != SearchStatus::Found) {
        m_searchRanges.clear();
        m_findBar->setCounter(tr("No results"), true);
        return;
    }
    m_searchEditor = editor;
    m_searchTruncated = truncated;
    editor->send(SCI_SETINDICATORCURRENT, kSearchIndicator);
    for (qsizetype i = 0; i + 1 < m_searchRanges.size(); i += 2) {
        editor->send(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(m_searchRanges.at(i)),
                     static_cast<sptr_t>(m_searchRanges.at(i + 1) - m_searchRanges.at(i)));
    }
    if (jump) {
        // First match at or after where the bar was opened, else the first.
        qsizetype pick = 0;
        for (qsizetype i = 0; i + 1 < m_searchRanges.size(); i += 2) {
            if (m_searchRanges.at(i) >= m_searchAnchor) {
                pick = i;
                break;
            }
        }
        revealMatch(editor, m_searchRanges.at(pick), m_searchRanges.at(pick + 1),
                    revealMargin(editor, true), revealMargin(editor, false));
    }
    updateSearchCounter();
}

void MainWindow::updateSearchCounter() {
    FernyEditor *editor = currentEditor();
    if (!editor || editor != m_searchEditor || m_searchRanges.isEmpty()) {
        return;
    }
    const qsizetype total = m_searchRanges.size() / 2;
    const QString count =
        m_searchTruncated ? QStringLiteral("%1+").arg(total) : QString::number(total);
    const std::int64_t start = editor->send(SCI_GETSELECTIONSTART);
    const std::int64_t end = editor->send(SCI_GETSELECTIONEND);
    // Binary search over the starts of the flattened pairs.
    qsizetype low = 0;
    qsizetype high = total;
    while (low < high) {
        const qsizetype mid = (low + high) / 2;
        if (m_searchRanges.at(mid * 2) < start) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }
    const bool onMatch =
        low < total && m_searchRanges.at(low * 2) == start && m_searchRanges.at(low * 2 + 1) == end;
    m_findBar->setCounter(onMatch ? tr("%1 of %2").arg(low + 1).arg(count)
                                  : tr("%n result(s)", nullptr, static_cast<int>(total)),
                          false);
}

void MainWindow::updateFindBarHints() {
    const auto native = [this](const QString &commandId) {
        QStringList keys;
        for (const QString &key : m_core.commandShortcuts(commandId)) {
            keys.append(QKeySequence::fromString(key, QKeySequence::PortableText)
                            .toString(QKeySequence::NativeText));
        }
        return keys;
    };
    m_findBar->setShortcutHints(native(QStringLiteral("search.find_next")),
                                native(QStringLiteral("search.find_previous")),
                                native(QStringLiteral("search.replace")));
}

bool MainWindow::reportSearch(SearchStatus status) {
    QString message;
    switch (status) {
        case SearchStatus::Found:
            break;
        case SearchStatus::NotFound:
            message = tr("Not found");
            break;
        case SearchStatus::InvalidPattern:
            message = tr("Invalid pattern");
            break;
        case SearchStatus::BadLength:
            message = tr("Enter a pattern");
            break;
    }
    m_findBar->setMessage(message);
    statusBar()->showMessage(message, 3000);
    return status == SearchStatus::Found;
}

bool MainWindow::findInEditor(bool forward) {
    FernyEditor *editor = currentEditor();
    if (!editor || m_findBar->pattern().isEmpty()) {
        openFindBar(false);
        return false;
    }
    const sptr_t from = editor->send(forward ? SCI_GETSELECTIONEND : SCI_GETSELECTIONSTART);
    std::int64_t start = 0;
    std::int64_t end = 0;
    const SearchStatus status = m_core.findInText(editor->utf8Text(), m_findBar->pattern(),
                                                  m_findBar->flags(), from, forward, start, end);
    if (!reportSearch(status)) {
        return false;
    }
    revealMatch(editor, start, end, revealMargin(editor, true), revealMargin(editor, false));
    if (forward ? start < from : end > from) {
        m_findBar->setMessage(forward ? tr("Wrapped to the start") : tr("Wrapped to the end"));
    }
    updateSearchCounter();
    return true;
}

void MainWindow::replaceOne() {
    FernyEditor *editor = currentEditor();
    if (!editor || editor->send(SCI_GETREADONLY)) {
        return;
    }
    const sptr_t start = editor->send(SCI_GETSELECTIONSTART);
    const sptr_t end = editor->send(SCI_GETSELECTIONEND);
    QString replacement;
    const SearchStatus status =
        m_core.replacementFor(editor->utf8Text(), m_findBar->pattern(), m_findBar->flags(), start,
                              end, m_findBar->replacement(), replacement);
    if (status == SearchStatus::Found) {
        const QByteArray utf8 = replacement.toUtf8();
        editor->send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>(utf8.constData()));
    } else if (status != SearchStatus::NotFound) {
        reportSearch(status);
        return;
    }
    findInEditor(true);
}

void MainWindow::replaceAllInEditor() {
    FernyEditor *editor = currentEditor();
    if (!editor || editor->send(SCI_GETREADONLY)) {
        return;
    }
    QByteArray replaced;
    qint32 count = 0;
    const SearchStatus status =
        m_core.replaceAll(editor->utf8Text(), m_findBar->pattern(), m_findBar->flags(),
                          m_findBar->replacement(), replaced, count);
    if (!reportSearch(status)) {
        return;
    }
    // One undoable change; the caret stays where it was.
    const quint32 line = editor->cursorLine();
    const quint32 column = editor->cursorColumn();
    editor->send(SCI_BEGINUNDOACTION);
    editor->send(SCI_TARGETWHOLEDOCUMENT);
    editor->send(SCI_REPLACETARGET, static_cast<uptr_t>(replaced.size()),
                 reinterpret_cast<sptr_t>(replaced.constData()));
    editor->send(SCI_ENDUNDOACTION);
    editor->gotoPosition(line, column);
    m_findBar->setMessage(tr("%n replaced", nullptr, count));
}

void MainWindow::showFindInFilesDialog() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Find in Files"));
    auto *pattern = new QLineEdit(m_findBar->pattern(), &dialog);
    const QString path = m_core.documentPath(documentId());
    // Inside a project: its base folder and file patterns (H2.5a).
    const QString base = m_core.projectBase();
    auto *directory = new QLineEdit(!base.isEmpty()  ? base
                                    : path.isEmpty() ? QDir::currentPath()
                                                     : QFileInfo(path).absolutePath(),
                                    &dialog);
    auto *files = new QLineEdit(m_core.projectPatterns().join(QLatin1Char(' ')), &dialog);
    files->setPlaceholderText(tr("All files (e.g. *.c *.h)"));
    auto *matchCase = new QCheckBox(tr("Match case"), &dialog);
    auto *wholeWord = new QCheckBox(tr("Whole word"), &dialog);
    auto *regex = new QCheckBox(tr("Regular expression"), &dialog);
    const quint32 flags = m_findBar->flags();
    regex->setChecked((flags & 1u) != 0);
    matchCase->setChecked((flags & 2u) != 0);
    wholeWord->setChecked((flags & 4u) != 0);
    auto *form = new QFormLayout(&dialog);
    form->addRow(tr("Search for:"), pattern);
    form->addRow(tr("Directory:"), directory);
    form->addRow(tr("Files:"), files);
    form->addRow(matchCase);
    form->addRow(wholeWord);
    form->addRow(regex);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const quint32 chosen = (regex->isChecked() ? 1u : 0u) | (matchCase->isChecked() ? 2u : 0u) |
                           (wholeWord->isChecked() ? 4u : 0u);
    if (!startFindInFiles(directory->text(), pattern->text(), chosen, files->text())) {
        statusBar()->showMessage(tr("Invalid search pattern."));
    }
}

bool MainWindow::startFindInFiles(const QString &directory, const QString &pattern, quint32 flags,
                                  const QString &filePatterns) {
    const SearchStatus status = m_core.startFindInFiles(directory, pattern, flags, filePatterns);
    if (status != SearchStatus::Found) {
        return false;
    }
    m_results->clear();
    m_messageDock->show();
    m_messageWindow->showResults(tr("Searching…"));
    return true;
}

void MainWindow::showFindInFilesResults(int hits, bool truncated, bool cancelled, int searched,
                                        int skipped) {
    m_results->clear();
    QList<QTreeWidgetItem *> items;
    for (int i = 0; i < hits; ++i) {
        const CursorPos cursor = m_core.fileHitCursor(i);
        auto *item = new QTreeWidgetItem(
            {m_core.fileHitPath(i), QString::number(cursor.line), m_core.fileHitText(i).trimmed()});
        item->setData(0, Qt::UserRole, cursor.column);
        items.append(item);
    }
    m_results->addTopLevelItems(items);
    m_results->resizeColumnToContents(1);
    QString title =
        tr("%n result(s) in %1 file(s), %2 skipped", nullptr, hits).arg(searched).arg(skipped);
    if (truncated) {
        title += tr(" (limit reached)");
    }
    if (cancelled) {
        title += tr(" (cancelled)");
    }
    m_messageWindow->showResults(title);
}

void MainWindow::openFileHit(QTreeWidgetItem *item) {
    if (item) {
        openFile(item->text(0), QString(), item->text(1).toUInt(),
                 item->data(0, Qt::UserRole).toUInt());
    }
}

void MainWindow::gotoLine() {
    FernyEditor *editor = currentEditor();
    if (!editor) {
        return;
    }
    const int lines = static_cast<int>(editor->send(SCI_GETLINECOUNT));
    bool ok = false;
    const int line = QInputDialog::getInt(this, tr("Go to Line"), tr("Line:"),
                                          static_cast<int>(editor->cursorLine()), 1, lines, 1, &ok);
    if (ok) {
        jumpTo(editor->documentId(), static_cast<quint32>(line), 1);
    }
}

}  // namespace ferny
