#include "mainwindow.h"

#include "theme.h"

#include "mainwindow_helpers.h"

#include "fernyeditor.h"
#include "messagewindow.h"

#include <QDockWidget>
#include <QHash>
#include <QInputDialog>
#include <QMessageBox>
#include <QStatusBar>
#include <QTimer>
#include <QToolTip>
#include <QTreeWidget>
#include <QTreeWidgetItem>

#include <Scintilla.h>

namespace ferny {

// --- Language servers (H3.1a) ------------------------------------------------------

void MainWindow::lspSync(FernyEditor *editor) {
    const quint64 id = editor->documentId();
    const QString path = m_core.documentPath(id);
    if (path.isEmpty() || editor->filetypeId().isEmpty()) {
        return;
    }
    m_core.lspClose(id);  // a reload or a new filetype starts again
    const int status = m_core.lspOpen(id, path, editor->filetypeId(), editor->utf8Text());
    m_lspStatus.insert(id, status);
    // A missing or failing server is reported once per server.
    const QString server = m_core.lspServerName(editor->filetypeId());
    if (status >= 4 && !m_lspReported.contains(server)) {
        m_lspReported.insert(server);
        showMessage(
            status == 4
                ? tr("Language server %1 not found; install it or set it in "
                     "lsp.toml.")
                      .arg(m_core.displayName(server))
                : tr("Language server %1 could not be started.").arg(m_core.displayName(server)));
    }
}

int MainWindow::lspStatus() const {
    const FernyEditor *editor = currentEditor();
    return editor ? m_lspStatus.value(editor->documentId(), -1) : -1;
}

QStringList MainWindow::diagnosticEntries() const {
    QStringList entries;
    const FernyEditor *editor = currentEditor();
    if (!editor) {
        return entries;
    }
    for (const DiagnosticMark &mark : m_diagnostics.value(editor->documentId())) {
        const auto line = editor->send(SCI_LINEFROMPOSITION, static_cast<uptr_t>(mark.start)) + 1;
        // ":inline" when the line shows an end-of-line annotation (v0.6.54).
        const bool inline_ =
            editor->send(SCI_EOLANNOTATIONGETTEXT, static_cast<uptr_t>(line - 1), 0) > 0;
        entries.append(QStringLiteral("%1:%2%3")
                           .arg(mark.severity)
                           .arg(line)
                           .arg(inline_ ? QStringLiteral(":inline") : QString()));
    }
    return entries;
}

void MainWindow::applyDiagnostics(quint64 documentId) {
    FernyEditor *editor = nullptr;
    for (int index = 0; index < m_tabs->count(); ++index) {
        if (editorAt(index)->documentId() == documentId) {
            editor = editorAt(index);
        }
    }
    if (!editor) {
        return;
    }
    const int count = m_core.lspDiagnostics(documentId, editor->utf8Text());
    QList<DiagnosticMark> marks;
    const auto length = static_cast<sptr_t>(editor->length());
    for (int i = 8; i <= 10; ++i) {
        editor->send(SCI_SETINDICATORCURRENT, static_cast<uptr_t>(i));
        editor->send(SCI_INDICATORCLEARRANGE, 0, length);
    }
    for (int i = 0; i < count; ++i) {
        const CursorPos range = m_core.lspDiagnosticRange(i);
        const int severity = m_core.lspDiagnosticSeverity(i);
        const int start = static_cast<int>(range.line);
        // A zero-width range still marks one character.
        const int end = std::max(static_cast<int>(range.column), start + 1);
        editor->send(SCI_SETINDICATORCURRENT, static_cast<uptr_t>(severity == 1   ? 8
                                                                  : severity == 2 ? 9
                                                                                  : 10));
        editor->send(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(start), end - start);
        marks.append({start, end, severity, m_core.lspDiagnosticMessage(i)});
    }
    m_diagnostics.insert(documentId, marks);
    showInlineDiagnostics(editor, count);
    if (editor == currentEditor()) {
        updateStatus();
    }
}

// LSP diagnostics as end-of-line annotations (v0.6.54, editor.inline_diagnostics):
// one per line, the most severe first; plain text from the core, one line of at
// most 200 characters with control and bidi characters neutralised (T7).
void MainWindow::showInlineDiagnostics(FernyEditor *editor, int count) {
    editor->send(SCI_EOLANNOTATIONCLEARALL);
    const QString mode = m_core.settingValue(QStringLiteral("editor.inline_diagnostics"));
    if (mode == QStringLiteral("off") || count <= 0) {
        return;
    }
    // Two styles after the lexer's, coloured with the theme's danger/warning.
    sptr_t base = editor->property("eolStyleBase").toLongLong();
    if (base == 0) {
        base = editor->send(SCI_ALLOCATEEXTENDEDSTYLES, 2);
        editor->setProperty("eolStyleBase", static_cast<qlonglong>(base));
        editor->send(SCI_EOLANNOTATIONSETSTYLEOFFSET, static_cast<uptr_t>(base));
    }
    const auto bgr = [](const QColor &c) {
        return static_cast<sptr_t>(c.red() | (c.green() << 8) | (c.blue() << 16));
    };
    const sptr_t back = editor->send(SCI_STYLEGETBACK, STYLE_DEFAULT);
    for (const auto &[offset, token] :
         {std::pair<int, const char *>{0, "danger"}, std::pair<int, const char *>{1, "warning"}}) {
        const auto style = static_cast<uptr_t>(base + offset);
        editor->send(SCI_STYLESETFORE, style, bgr(themeColor(QLatin1String(token))));
        editor->send(SCI_STYLESETBACK, style, back);
        editor->send(SCI_STYLESETITALIC, style, 1);
    }
    editor->send(SCI_EOLANNOTATIONSETVISIBLE, EOLANNOTATION_STADIUM);
    QHash<sptr_t, int> shown;  // line -> severity already shown
    for (int i = 0; i < count; ++i) {
        const int severity = m_core.lspDiagnosticSeverity(i);
        if (severity != 1 && (mode != QStringLiteral("all") || severity != 2)) {
            continue;
        }
        const CursorPos range = m_core.lspDiagnosticRange(i);
        const sptr_t line = editor->send(SCI_LINEFROMPOSITION, static_cast<uptr_t>(range.line));
        if (shown.contains(line) && shown.value(line) <= severity) {
            continue;
        }
        shown.insert(line, severity);
        const QByteArray text = m_core.lspDiagnosticInline(i).toUtf8();
        editor->send(SCI_EOLANNOTATIONSETTEXT, static_cast<uptr_t>(line),
                     reinterpret_cast<sptr_t>(text.constData()));
        editor->send(SCI_EOLANNOTATIONSETSTYLE, static_cast<uptr_t>(line), severity == 1 ? 0 : 1);
    }
}

void MainWindow::showDiagnosticAt(FernyEditor *editor, int x, int y) {
    const auto pos = static_cast<int>(
        editor->send(SCI_POSITIONFROMPOINTCLOSE, static_cast<uptr_t>(x), static_cast<sptr_t>(y)));
    if (pos < 0) {
        return;
    }
    QStringList messages;
    for (const DiagnosticMark &mark : m_diagnostics.value(editor->documentId())) {
        if (pos >= mark.start && pos < mark.end) {
            messages.append(mark.message);
        }
    }
    if (messages.isEmpty() &&
        m_core.pluginHasProvider(QStringLiteral("hover"), editor->filetypeId())) {
        const auto upos = static_cast<uptr_t>(pos);
        const QStringList hover =
            askPluginProvider(QStringLiteral("hover"), editor, pos,
                              editor->textRange(editor->send(SCI_WORDSTARTPOSITION, upos, 1),
                                                editor->send(SCI_WORDENDPOSITION, upos, 1)));
        messages = hover;
    }
    if (messages.isEmpty()) {
        // Nothing to report there: ask the server what is under the mouse.
        m_hoverToken = m_core.lspRequest(editor->documentId(), 2, editor->utf8Text(), pos);
        m_requestEditor = editor;
        m_hoverPoint = editor->mapToGlobal(QPoint(x, y));
        return;
    }
    {
        // Plain text: the server's message is not interpreted as markup.
        QToolTip::showText(editor->mapToGlobal(QPoint(x, y)),
                           messages.join(QLatin1Char('\n'))
                               .toHtmlEscaped()
                               .replace(QLatin1Char('\n'), QStringLiteral("<br>")),
                           editor);
    }
}

void MainWindow::requestHoverAtCursor() {
    if (FernyEditor *editor = currentEditor()) {
        if (m_core.pluginHasProvider(QStringLiteral("hover"), editor->filetypeId())) {
            const QStringList hover = askPluginProvider(
                QStringLiteral("hover"), editor, static_cast<int>(editor->send(SCI_GETCURRENTPOS)),
                editor->wordAtCursor(false));
            if (!hover.isEmpty()) {
                m_lastHover = hover.first();
                return;
            }
        }
        m_requestEditor = editor;
        m_hoverPoint = editor->mapToGlobal(QPoint(0, 0));
        m_hoverToken = m_core.lspRequest(editor->documentId(), 2, editor->utf8Text(),
                                         static_cast<int>(editor->send(SCI_GETCURRENTPOS)));
    }
}

void MainWindow::requestSignature(FernyEditor *editor) {
    m_requestEditor = editor;
    m_requestPosition = static_cast<int>(editor->send(SCI_GETCURRENTPOS));
    m_signatureToken =
        m_core.lspRequest(editor->documentId(), 3, editor->utf8Text(), m_requestPosition);
}

void MainWindow::findUsages() {
    FernyEditor *editor = currentEditor();
    m_usagesToken = editor ? m_core.lspRequest(editor->documentId(), 5, editor->utf8Text(),
                                               static_cast<int>(editor->send(SCI_GETCURRENTPOS)))
                           : 0;
    if (m_usagesToken == 0) {
        statusBar()->showMessage(tr("No language server for this document."), 3000);
    }
}

void MainWindow::renameSymbol() {
    FernyEditor *editor = currentEditor();
    const QString word = editor ? editor->wordAtCursor(false) : QString();
    if (word.isEmpty()) {
        return;
    }
    QString name = m_smokeInput;
    if (!m_smoke) {
        bool ok = false;
        name = QInputDialog::getText(this, tr("Rename Symbol"), tr("New name:"), QLineEdit::Normal,
                                     word, &ok);
        if (!ok) {
            return;
        }
    }
    name = name.trimmed();
    if (name.isEmpty() || name == word) {
        return;
    }
    m_requestEditor = editor;
    m_renameToken = m_core.lspRequestWith(editor->documentId(), 6, editor->utf8Text(),
                                          static_cast<int>(editor->send(SCI_GETCURRENTPOS)), name);
    if (m_renameToken == 0) {
        statusBar()->showMessage(tr("No language server for this document."), 3000);
    }
}

void MainWindow::formatDocument() {
    FernyEditor *editor = currentEditor();
    if (!editor) {
        return;
    }
    // A plugin formatter first (H3.3c): one undo action, unsaved.
    if (!editor->isReadOnly() &&
        m_core.pluginHasProvider(QStringLiteral("format"), editor->filetypeId())) {
        const QStringList text =
            askPluginProvider(QStringLiteral("format"), editor,
                              static_cast<int>(editor->send(SCI_GETCURRENTPOS)), QString());
        if (!text.isEmpty()) {
            if (text.first().toUtf8() != editor->utf8Text()) {
                replaceWholeText(editor, text.first().toUtf8());
            }
            return;
        }
    }
    const int width = editor->indentWidth();
    m_requestEditor = editor;
    m_formatToken =
        m_core.lspRequestWith(editor->documentId(), 7, editor->utf8Text(), 0,
                              QString::number(editor->indentUsesTabs() ? -width : width));
    if (m_formatToken == 0) {
        statusBar()->showMessage(tr("No language server for this document."), 3000);
    }
}

void MainWindow::applyRename() {
    const QString refusal = m_core.lspEditRefusal();
    if (!refusal.isEmpty()) {
        showMessage(tr("The language server's rename was not applied (%1).").arg(refusal));
        return;
    }
    const QStringList files = m_core.lspEditFiles();
    if (files.isEmpty()) {
        statusBar()->showMessage(tr("Nothing to rename here."), 3000);
        return;
    }
    // Preview first; files open in tabs with the changes, not saved.
    int changes = 0;
    QStringList listed;
    for (int i = 0; i < files.size(); ++i) {
        changes += m_core.lspEditCount(i);
        listed.append(tr("%1: %n change(s)", nullptr, m_core.lspEditCount(i))
                          .arg(m_core.displayName(files.at(i))));
    }
    QMessageBox box(this);
    box.setWindowTitle(tr("Rename Symbol"));
    box.setText(tr("Change %1 place(s) in %n file(s)? The files open with the changes, unsaved, "
                   "so you can review them.",
                   nullptr, static_cast<int>(files.size()))
                    .arg(changes));
    box.setDetailedText(listed.join(QLatin1Char('\n')));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
    if (!m_smoke && box.exec() != QMessageBox::Yes) {
        return;
    }
    FernyEditor *origin = currentEditor();
    for (int i = 0; i < files.size(); ++i) {
        if (openFile(files.at(i)) != LoadStatus::Ok) {
            continue;
        }
        FernyEditor *editor = currentEditor();
        bool ok = false;
        const QByteArray text = m_core.lspApplyEdits(i, editor->utf8Text(), ok);
        if (!ok) {
            showMessage(tr("%1: the changes overlap and were not applied.")
                            .arg(m_core.displayName(files.at(i))));
            continue;
        }
        editor->replaceAllText(text);
    }
    if (origin) {
        m_tabs->setCurrentWidget(origin);
    }
}

int MainWindow::usageCount() const {
    return m_results->topLevelItemCount();
}

void MainWindow::onLspAnswer(qint64 token, int kind) {
    const int count = m_core.lspAnswerCount();
    // An answer for an editor that was closed meanwhile is dropped.
    bool editorOpen = false;
    for (int index = 0; index < m_tabs->count(); ++index) {
        editorOpen = editorOpen || editorAt(index) == m_requestEditor;
    }
    if (kind == 1 && token == m_completionToken) {
        m_completionToken = 0;
        FernyEditor *editor = currentEditor();
        // Only if the cursor did not move while waiting.
        if (!editorOpen || editor != m_requestEditor ||
            editor->send(SCI_GETCURRENTPOS) != m_requestPosition) {
            return;
        }
        // Only what continues the word typed (servers also send others),
        // after the plugins' items.
        QStringList items = m_pluginCompletions;
        for (int i = 0; i < count; ++i) {
            const QString item = m_core.lspAnswerText(i);
            if (item.startsWith(m_completionPrefix) && !items.contains(item)) {
                items.append(item);
            }
        }
        if (items.isEmpty()) {
            completeWordFromDocument();
            return;
        }
        editor->showCompletions(items, static_cast<int>(m_completionPrefix.toUtf8().size()));
    } else if (kind == 2 && token == m_hoverToken) {
        m_hoverToken = 0;
        m_lastHover = count > 0 ? m_core.lspAnswerText(0) : QString();
        if (editorOpen && !m_lastHover.isEmpty()) {
            QToolTip::showText(
                m_hoverPoint,
                m_lastHover.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")),
                m_requestEditor);
        }
    } else if (kind == 3 && token == m_signatureToken) {
        m_signatureToken = 0;
        if (!editorOpen || count == 0) {
            return;
        }
        const QByteArray label = m_core.lspAnswerText(0).toUtf8();
        m_requestEditor->sends(SCI_CALLTIPSHOW, static_cast<uptr_t>(m_requestPosition),
                               label.constData());
        const CursorPos parameter = m_core.lspAnswerParameter();
        m_requestEditor->send(SCI_CALLTIPSETHLT, parameter.line, parameter.column);
    } else if (kind == 4 && token == m_definitionToken) {
        m_definitionToken = 0;
        if (count == 0) {
            gotoDefinitionLocal();
            return;
        }
        const QString path = m_core.lspAnswerPath(0);
        pushNavigation();
        if (openFile(path) != LoadStatus::Ok) {
            return;
        }
        FernyEditor *target = currentEditor();
        const int offset = m_core.lspAnswerOffset(0, target->utf8Text());
        target->send(SCI_GOTOPOS, static_cast<uptr_t>(offset));
        target->send(SCI_SCROLLCARET);
        target->setFocus();
    } else if (kind == 6 && token == m_renameToken) {
        m_renameToken = 0;
        applyRename();
    } else if (kind == 7 && token == m_formatToken) {
        m_formatToken = 0;
        if (!editorOpen) {
            return;
        }
        bool ok = false;
        const QByteArray text = m_core.lspApplyEdits(0, m_requestEditor->utf8Text(), ok);
        if (!m_core.lspEditRefusal().isEmpty() || !ok) {
            showMessage(tr("The language server's formatting was not applied."));
        } else if (text != m_requestEditor->utf8Text()) {
            m_requestEditor->replaceAllText(text);
        }
    } else if (kind == 8 && token == m_symbolsToken) {
        m_symbolsToken = 0;
        if (count == 0) {
            showTreeSitterSymbols();
            return;
        }
        m_symbols->clear();
        m_symbolsSource = QStringLiteral("lsp");
        QHash<QString, QTreeWidgetItem *> groups;
        for (int i = 0; i < count; ++i) {
            const QString text = m_core.lspAnswerText(i);
            addSymbol(groups, text.section(QLatin1Char(' '), 0, 0),
                      text.section(QLatin1Char(' '), 1), static_cast<int>(m_core.lspAnswerLine(i)));
        }
    } else if (kind == 9 && token == m_workspaceSymbolsToken) {
        m_workspaceSymbolsToken = 0;
        m_results->clear();
        QList<QTreeWidgetItem *> items;
        for (int i = 0; i < count; ++i) {
            items.append(new QTreeWidgetItem({m_core.lspAnswerPath(i),
                                              QString::number(m_core.lspAnswerLine(i)),
                                              m_core.lspAnswerText(i)}));
        }
        m_results->addTopLevelItems(items);
        m_messageDock->show();
        m_messageWindow->showResults(tr("%n symbol(s)", nullptr, count));
    } else if (kind == 5 && token == m_usagesToken) {
        m_usagesToken = 0;
        m_results->clear();
        QList<QTreeWidgetItem *> items;
        for (int i = 0; i < count; ++i) {
            items.append(new QTreeWidgetItem({m_core.lspAnswerPath(i),
                                              QString::number(m_core.lspAnswerLine(i)),
                                              m_core.lspAnswerText(i)}));
        }
        m_results->addTopLevelItems(items);
        m_messageDock->show();
        m_messageWindow->showResults(tr("%n usage(s)", nullptr, count));
    }
}

}  // namespace ferny
