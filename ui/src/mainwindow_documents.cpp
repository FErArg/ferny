#include "mainwindow.h"

#include "fernyeditor.h"
#include "findbar.h"
#include "mainwindow_helpers.h"
#include "messagewindow.h"

#include <QFileDialog>
#include <QMouseEvent>
#include <QSet>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolTip>
#include <QTreeWidget>
#include <QUrl>
#include <QWindow>

#include <Scintilla.h>

namespace ferny {

// --- Tabs --------------------------------------------------------------------

FernyEditor *MainWindow::currentEditor() const {
    return qobject_cast<FernyEditor *>(m_tabs->currentWidget());
}

int MainWindow::tabCount() const {
    return m_tabs->count();
}

FernyEditor *MainWindow::editorAt(int index) const {
    return qobject_cast<FernyEditor *>(m_tabs->widget(index));
}

quint64 MainWindow::documentId() const {
    const FernyEditor *editor = currentEditor();
    return editor ? editor->documentId() : 0;
}

FernyEditor *MainWindow::addTab(quint64 documentId) {
    auto *editor = new FernyEditor(m_tabs);
    editor->setDocumentId(documentId);
    connect(editor, &ScintillaEditBase::uriDropped, this, [this](const QString &uri) {
        const QUrl url(uri);
        if (url.isLocalFile()) {
            openFile(url.toLocalFile());
        }
    });
    connect(editor, &ScintillaEditBase::savePointChanged, this, [this, editor](bool) {
        updateTabLabel(editor);
        updateTitle();
        updateStatus();
        if (editor == currentEditor()) {
            refreshToolbarActions();
        }
    });
    connect(editor, &ScintillaEditBase::notifyChange, this, [this, editor]() {
        if (editor == currentEditor()) {
            refreshToolbarActions();
            m_symbolsTimer->start();
            m_previewTimer->start();
            m_spellTimer->start();
            if (m_findBar->isVisible()) {
                m_searchTimer->start();
            }
        }
    });
    connect(editor, &ScintillaEditBase::updateUi, this, [this, editor](Scintilla::Update) {
        if (editor == currentEditor()) {
            updateCursorStatus();
            refreshToolbarActions();
        }
    });
    applyEditingOptions(editor);
    refreshToolbarActions();
    editor->setTabHandler([this, editor]() { return expandSnippet(editor); });
    // Diagnostic squiggles: errors, warnings, information/hints (BGR).
    const int colours[3] = {0x2020E0, 0x0090F0, 0xD08020};
    for (int i = 0; i < 3; ++i) {
        editor->send(SCI_INDICSETSTYLE, static_cast<uptr_t>(8 + i), INDIC_SQUIGGLE);
        editor->send(SCI_INDICSETFORE, static_cast<uptr_t>(8 + i), colours[i]);
    }
    editor->send(SCI_SETMOUSEDWELLTIME, 500);
    connect(editor, &ScintillaEditBase::dwellStart, this,
            [this, editor](int x, int y) { showDiagnosticAt(editor, x, y); });
    connect(editor, &ScintillaEditBase::dwellEnd, this, []() { QToolTip::hideText(); });
    // Misspelled words (H4.2c) and Ferny's own context menu with suggestions.
    editor->send(SCI_INDICSETSTYLE, kSpellIndicator, INDIC_SQUIGGLE);
    editor->send(SCI_INDICSETFORE, kSpellIndicator, 0x3030D0);
    // Find bar matches: translucent yellow box (BGR), drawn under the text.
    editor->send(SCI_INDICSETSTYLE, kSearchIndicator, INDIC_STRAIGHTBOX);
    editor->send(SCI_INDICSETFORE, kSearchIndicator, 0x00D8FF);
    editor->send(SCI_INDICSETALPHA, kSearchIndicator, 90);
    editor->send(SCI_INDICSETOUTLINEALPHA, kSearchIndicator, 160);
    editor->send(SCI_INDICSETUNDER, kSearchIndicator, 1);
    editor->send(SCI_USEPOPUP, SC_POPUP_NEVER);
    editor->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(editor, &QWidget::customContextMenuRequested, this,
            [this, editor](const QPoint &pos) { showEditorMenu(editor, pos); });
    // Mark word (H4.2a): a double-click marks the word everywhere, the next
    // click clears the marks.
    connect(editor, &ScintillaEditBase::buttonPressed, editor, &FernyEditor::clearMarks);
    connect(editor, &ScintillaEditBase::doubleClick, this, [this, editor]() {
        statusBar()->showMessage(tr("%n occurrence(s) marked.", nullptr, editor->markOccurrences()),
                                 5000);
    });
    // Signature help as Geany's calltips: on ( and , ; ) closes it (H3.1b).
    connect(editor, &ScintillaEditBase::charAdded, this, [this, editor](int ch) {
        if (ch == '(' || ch == ',') {
            requestSignature(editor);
        } else if (ch == ')') {
            editor->send(SCI_CALLTIPCANCEL);
        }
    });
    const int index = m_tabs->addTab(editor, QString());
    applyDocument(editor, QByteArray());
    m_tabs->setCurrentIndex(index);
    updateTabCloseButtons();
    return editor;
}

bool MainWindow::isPristine(const FernyEditor *editor) const {
    return editor && !m_core.documentInfo(editor->documentId()).has_path && !editor->isModified() &&
           editor->length() == 0;
}

bool MainWindow::closeTab(int index) {
    FernyEditor *editor = editorAt(index);
    if (!editor) {
        return false;
    }
    m_tabs->setCurrentIndex(index);
    if (!maybeSaveChanges(editor)) {
        return false;
    }
    const QString path = m_core.documentPath(editor->documentId());
    if (!path.isEmpty()) {
        m_core.pushClosedTab(path, CursorPos{editor->cursorLine(), editor->cursorColumn()});
    }
    emitPluginEvent(QStringLiteral("document.closed"), editor);
    const bool shownInSplit = m_splitEditor && m_splitEditor->documentId() == editor->documentId();
    m_core.lspClose(editor->documentId());
    m_diagnostics.remove(editor->documentId());
    m_core.closeDocument(editor->documentId());
    m_tabs->removeTab(index);
    editor->deleteLater();
    if (m_tabs->count() == 0) {
        addTab(m_core.newDocument());
    }
    // The second view leaves a closed document (H4.1b).
    if (shownInSplit) {
        showInSplit(currentEditor());
    }
    return true;
}

void MainWindow::closeAllTabs(FernyEditor *keep) {
    for (int index = m_tabs->count() - 1; index >= 0; --index) {
        if (editorAt(index) != keep && !closeTab(index)) {
            return;  // cancelled by the user
        }
    }
}

void MainWindow::reopenClosedTab() {
    QString path;
    CursorPos cursor{0, 0};
    if (m_core.popClosedTab(path, cursor)) {
        openFile(path, QString(), cursor.line, cursor.column);
    }
}

void MainWindow::cycleTab(int step) {
    const int count = m_tabs->count();
    if (count > 1) {
        m_tabs->setCurrentIndex((m_tabs->currentIndex() + step + count) % count);
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
    // Keep the floating find bar over the editor's top-right corner.
    if ((watched == m_findHost &&
         (event->type() == QEvent::Resize || event->type() == QEvent::Move)) ||
        (watched == m_findBar && event->type() == QEvent::LayoutRequest)) {
        positionFindBar();
    }
    // Unified title bar (macOS): the title strip moves the window.
    if (watched == this && event->type() == QEvent::MouseButtonPress &&
        static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton &&
        static_cast<QMouseEvent *>(event)->position().y() < contentsMargins().top() &&
        windowHandle() != nullptr) {
        return windowHandle()->startSystemMove();
    }
    if (watched == m_tabs->tabBar()) {
        if (event->type() == QEvent::MouseMove) {
            updateTabCloseButtons(
                m_tabs->tabBar()->tabAt(static_cast<QMouseEvent *>(event)->position().toPoint()));
        } else if (event->type() == QEvent::Leave) {
            updateTabCloseButtons();
        }
    }
    // Middle click on a tab closes it, as in Geany.
    if (watched == m_tabs->tabBar() && event->type() == QEvent::MouseButtonRelease) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::MiddleButton) {
            const int index = m_tabs->tabBar()->tabAt(mouse->position().toPoint());
            if (index >= 0) {
                closeTab(index);
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

// --- Opening -------------------------------------------------------------------

void MainWindow::newDocument() {
    addTab(m_core.newDocument());
}

void MainWindow::openWithDialog() {
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Open File"));
    for (const QString &path : paths) {
        openFile(path);
    }
}

LoadStatus MainWindow::openFile(const QString &path, const QString &encoding, quint32 line,
                                quint32 column) {
    const quint64 existing = m_core.findDocument(path);
    if (existing != 0) {
        for (int index = 0; index < m_tabs->count(); ++index) {
            if (editorAt(index)->documentId() == existing) {
                m_tabs->setCurrentIndex(index);
                if (line > 0) {
                    editorAt(index)->gotoPosition(line, column);
                }
                return LoadStatus::Ok;
            }
        }
    }
    std::uint64_t id = 0;
    QByteArray contents;
    const LoadStatus status = m_core.openDocument(path, encoding, id, contents);
    if (status != LoadStatus::Ok) {
        showMessage(
            tr("%1: %2").arg(m_core.displayName(QFileInfo(path).fileName()), loadMessage(status)));
        return status;
    }
    FernyEditor *editor = currentEditor();
    if (isPristine(editor)) {
        m_core.closeDocument(editor->documentId());
        editor->setDocumentId(id);
    } else {
        editor = addTab(id);
    }
    applyDocument(editor, contents);
    if (line > 0) {
        editor->gotoPosition(line, column);
    }
    m_core.addRecentFile(m_core.documentPath(id));
    emitPluginEvent(QStringLiteral("document.opened"), editor);
    return status;
}

int MainWindow::openPending() {
    const QStringList paths = m_core.pendingPaths();
    int failures = 0;
    for (int i = 0; i < paths.size(); ++i) {
        const CursorPos cursor = m_core.pendingCursor(i);
        if (openFile(paths.at(i), QString(), cursor.line, cursor.column) != LoadStatus::Ok) {
            ++failures;
        }
    }
    m_core.clearPending();
    return failures;
}

bool MainWindow::loadSession() {
    setColorScheme(m_scheme);
    if (m_sessionPath.isEmpty() || !m_core.loadSession(m_sessionPath)) {
        return false;
    }
    const QByteArray geometry = m_core.sessionGeometry();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    }
    const QByteArray layout = m_core.sessionLayout();
    if (!layout.isEmpty()) {
        restoreState(layout);
    }
    m_messageWindow->setScribble(m_core.sessionScribble());
    return true;
}

void MainWindow::restoreSessionFiles() {
    m_core.queueSessionFiles();
    openPendingWithActive(m_core.sessionActiveIndex());
}

void MainWindow::openPendingWithActive(int active) {
    const QStringList paths = m_core.pendingPaths();
    openPending();
    // Missing files were skipped, so look the active one up by path.
    if (active >= 0 && active < paths.size()) {
        const quint64 id = m_core.findDocument(paths.at(active));
        for (int index = 0; index < m_tabs->count(); ++index) {
            if (id != 0 && editorAt(index)->documentId() == id) {
                m_tabs->setCurrentIndex(index);
            }
        }
    }
}

int MainWindow::collectSessionFiles() {
    m_core.clearSessionFiles();
    int active = 0;
    int saved = 0;
    for (int index = 0; index < m_tabs->count(); ++index) {
        const FernyEditor *editor = editorAt(index);
        const QString path = m_core.documentPath(editor->documentId());
        if (path.isEmpty()) {
            continue;  // untitled documents are not part of the session
        }
        if (index == m_tabs->currentIndex()) {
            active = saved;
        }
        m_core.addSessionFile(path, CursorPos{editor->cursorLine(), editor->cursorColumn()});
        ++saved;
    }
    return active;
}

bool MainWindow::saveSession() {
    const int active = collectSessionFiles();
    // A project keeps its open files in its own session (H2.5a).
    const QString projectSession =
        m_configDir.isEmpty() ? QString() : m_core.projectSessionFile(m_configDir);
    if (!projectSession.isEmpty()) {
        m_core.saveProjectSession(projectSession, active);
    }
    if (m_sessionPath.isEmpty()) {
        return false;
    }
    return m_core.saveSession(m_sessionPath, active, saveGeometry(), saveState(),
                              m_messageWindow->scribble(), m_core.projectRoot());
}

}  // namespace ferny
