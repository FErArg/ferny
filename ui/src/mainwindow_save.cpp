#include "mainwindow.h"

#include "fernyeditor.h"
#include "filebrowser.h"
#include "mainwindow_helpers.h"
#include "messagewindow.h"

#include <QBuffer>
#include <QCloseEvent>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QIODevice>
#include <QInputDialog>
#include <QMarginsF>
#include <QMessageBox>
#include <QPageLayout>
#include <QPageSize>
#include <QPagedPaintDevice>
#include <QPainter>
#include <QPdfWriter>
#include <QRect>
#include <QStatusBar>

#include <Scintilla.h>

namespace ferny {

// --- Saving and reloading --------------------------------------------------------

bool MainWindow::save(FernyEditor *editor) {
    if (!editor) {
        return false;
    }
    const quint64 id = editor->documentId();
    if (!m_core.documentInfo(id).has_path) {
        return saveAs(editor);
    }
    applySaveTransforms(editor);
    runBeforeSave(editor);
    SaveStatus status = m_core.saveDocument(id, editor->utf8Text(), false);
    if (status == SaveStatus::ModifiedExternally) {
        const auto answer =
            QMessageBox::warning(this, tr("File Changed on Disk"),
                                 tr("Another program changed or deleted %1 since it was opened. "
                                    "Overwrite it with the text in the editor?")
                                     .arg(QFileInfo(m_core.documentPath(id)).fileName()),
                                 QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Save) {
            return false;
        }
        status = m_core.saveDocument(id, editor->utf8Text(), true);
    }
    return reportSave(editor, status);
}

bool MainWindow::saveAs(FernyEditor *editor) {
    if (!editor) {
        return false;
    }
    const quint64 id = editor->documentId();
    const QString path = QFileDialog::getSaveFileName(this, tr("Save As"), m_core.documentPath(id));
    if (path.isEmpty()) {
        return false;
    }
    const bool saved = reportSave(editor, m_core.saveDocumentAs(id, path, editor->utf8Text()));
    if (saved) {
        const DocumentInfo info = m_core.documentInfo(id);
        editor->setReadOnly(info.read_only != ReadOnlyState::Writable);
        detectFiletype(editor, editor->utf8Text().left(256));
        m_core.addRecentFile(path);
    }
    return saved;
}

bool MainWindow::saveAll() {
    bool allSaved = true;
    for (int i = 0; i < m_tabs->count(); ++i) {
        FernyEditor *editor = editorAt(i);
        if (editor &&
            (editor->isModified() || !m_core.documentInfo(editor->documentId()).has_path)) {
            if (!save(editor)) {
                allSaved = false;
            }
        }
    }
    return allSaved;
}

namespace {

// Scintilla colours are 0xBBGGRR; exports use 0xRRGGBB.
quint32 rgb(sptr_t bgr) {
    const auto c = static_cast<quint32>(bgr);
    return ((c & 0xffU) << 16) | (c & 0xff00U) | ((c >> 16) & 0xffU);
}

}  // namespace

QString MainWindow::documentTitle(FernyEditor *editor) const {
    const QString path = m_core.documentPath(editor->documentId());
    return path.isEmpty() ? tr("untitled") : QFileInfo(path).fileName();
}

void MainWindow::printDocument(FernyEditor *editor, QPagedPaintDevice *device,
                               const QString &title) {
    // One painter for the whole job: Scintilla draws with it because the
    // device is already painting (ending a painter would end the job).
    editor->send(SCI_SETPRINTCOLOURMODE, SC_PRINT_COLOURONWHITE);
    editor->send(SCI_SETPRINTWRAPMODE, SC_WRAP_WORD);
    // The long-line marker is an editing aid, not part of the document.
    const sptr_t edge = editor->send(SCI_GETEDGEMODE);
    editor->send(SCI_SETEDGEMODE, EDGE_NONE);
    QPainter painter(device);
    QFont headerFont = painter.font();
    headerFont.setPointSize(9);
    painter.setFont(headerFont);
    const int header = painter.fontMetrics().height() * 2;
    const int width = device->width();
    const int height = device->height() - header;
    const auto length = static_cast<Sci_Position>(editor->length());
    Sci_Position pos = 0;
    int pageNumber = 1;
    do {
        if (pageNumber > 1) {
            device->newPage();
        }
        painter.save();
        painter.setFont(headerFont);
        const QRect line(0, 0, width, header / 2);
        painter.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, title);
        painter.drawText(line, Qt::AlignRight | Qt::AlignVCenter, tr("Page %1").arg(pageNumber));
        painter.drawLine(0, header * 3 / 4, width, header * 3 / 4);
        painter.translate(0, header);
        Sci_RangeToFormatFull range{};
        range.hdc = device;
        range.hdcTarget = device;
        range.rc = {0, 0, width, height};
        range.rcPage = range.rc;
        range.chrg = {pos, length};
        const auto next = static_cast<Sci_Position>(
            editor->send(SCI_FORMATRANGEFULL, 1, reinterpret_cast<sptr_t>(&range)));
        painter.restore();
        if (next <= pos) {
            break;  // nothing fits: never loop
        }
        pos = next;
        ++pageNumber;
    } while (pos < length);
    editor->send(SCI_SETEDGEMODE, static_cast<uptr_t>(edge));
}

bool MainWindow::exportCurrent(const QString &kind, const QString &path) {
    FernyEditor *editor = currentEditor();
    if (!editor) {
        return false;
    }
    const QString title = documentTitle(editor);
    if (kind == QStringLiteral("pdf")) {
        // Into memory, then written atomically like a save (T9).
        QBuffer buffer;
        buffer.open(QIODevice::WriteOnly);
        {
            QPdfWriter writer(&buffer);
            writer.setPageSize(QPageSize(QPageSize::A4));
            writer.setPageMargins(QMarginsF(15, 15, 15, 15), QPageLayout::Millimeter);
            writer.setResolution(300);
            writer.setTitle(title);
            writer.setCreator(QStringLiteral("Ferny"));
            printDocument(editor, &writer, title);
        }
        return m_core.writeExport(path, buffer.data());
    }
    // Styles of every byte and the look of each style used.
    editor->send(SCI_COLOURISE, 0, -1);
    const QByteArray text = editor->utf8Text();
    QByteArray styles(text.size(), '\0');
    QSet<int> used;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto style = static_cast<int>(editor->send(SCI_GETSTYLEAT, static_cast<uptr_t>(i)));
        styles[i] = static_cast<char>(style);
        used.insert(style);
    }
    QStringList looks;
    for (const int style : used) {
        const auto s = static_cast<uptr_t>(style);
        looks.append(QStringLiteral("%1 %2 %3 %4 %5")
                         .arg(style)
                         .arg(rgb(editor->send(SCI_STYLEGETFORE, s)))
                         .arg(rgb(editor->send(SCI_STYLEGETBACK, s)))
                         .arg(editor->send(SCI_STYLEGETBOLD, s) ? 1 : 0)
                         .arg(editor->send(SCI_STYLEGETITALIC, s) ? 1 : 0));
    }
    const auto background = static_cast<int>(rgb(editor->send(SCI_STYLEGETBACK, STYLE_DEFAULT)));
    return m_core.exportDocument(kind, path, text, styles, looks, background, title,
                                 static_cast<int>(editor->send(SCI_GETTABWIDTH)));
}

int MainWindow::autosaveNow() {
    if (m_core.settingValue(QStringLiteral("files.autosave")) != QStringLiteral("true")) {
        return 0;
    }
    int saved = 0;
    for (int index = 0; index < m_tabs->count(); ++index) {
        FernyEditor *editor = editorAt(index);
        const quint64 id = editor->documentId();
        // Never untitled or read-only documents; never asks (a file changed
        // on disk waits for the user's own save).
        if (!editor->isModified() || editor->isReadOnly() || !m_core.documentInfo(id).has_path) {
            continue;
        }
        if (m_core.saveDocument(id, editor->utf8Text(), false) == SaveStatus::Ok) {
            reportSave(editor, SaveStatus::Ok);
            ++saved;
        }
    }
    return saved;
}

SaveStatus MainWindow::saveCurrentAs(const QString &path) {
    FernyEditor *editor = currentEditor();
    return m_core.saveDocumentAs(editor->documentId(), path, editor->utf8Text());
}

bool MainWindow::reportSave(FernyEditor *editor, SaveStatus status) {
    if (status != SaveStatus::Ok) {
        const QString path = m_core.documentPath(editor->documentId());
        showMessage(path.isEmpty()
                        ? saveMessage(status)
                        : tr("%1: %2").arg(m_core.displayName(QFileInfo(path).fileName()),
                                           saveMessage(status)),
                    Severity::Error);
        return false;
    }
    editor->setSavePoint();
    m_core.lspSave(editor->documentId());
    if (!m_files->root().isEmpty()) {
        m_core.gitStatus(m_files->root());  // marks follow the save (H4.2d)
    }
    statusBar()->showMessage(tr("Saved."), 3000);
    reloadAppearanceFile(m_core.documentPath(editor->documentId()));
    updateTabLabel(editor);
    updateTitle();
    updateStatus();
    emitPluginEvent(QStringLiteral("document.saved"), editor);
    return true;
}

void MainWindow::reload(FernyEditor *editor, const QString &encoding) {
    if (!editor || !m_core.documentInfo(editor->documentId()).has_path) {
        return;
    }
    if (editor->isModified()) {
        const auto answer = QMessageBox::question(
            this, tr("Reload"), tr("Discard the unsaved changes and reload the file?"),
            QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Discard) {
            return;
        }
    }
    QByteArray contents;
    const LoadStatus status = m_core.reloadDocument(editor->documentId(), encoding, contents);
    if (status != LoadStatus::Ok) {
        statusBar()->showMessage(loadMessage(status));
        return;
    }
    applyDocument(editor, contents);
}

void MainWindow::reloadWithEncoding() {
    FernyEditor *editor = currentEditor();
    if (!editor || !m_core.documentInfo(editor->documentId()).has_path) {
        return;
    }
    const QString encoding = chooseEncoding(tr("Reload With Encoding"));
    if (!encoding.isEmpty()) {
        reload(editor, encoding);
    }
}

void MainWindow::setEncoding() {
    FernyEditor *editor = currentEditor();
    const QString encoding = chooseEncoding(tr("Set Encoding"));
    if (!editor || encoding.isEmpty()) {
        return;
    }
    if (!m_core.setDocumentEncoding(editor->documentId(), encoding)) {
        statusBar()->showMessage(loadMessage(LoadStatus::UnknownEncoding));
        return;
    }
    const DocumentInfo info = m_core.documentInfo(editor->documentId());
    editor->setReadOnly(info.read_only != ReadOnlyState::Writable);
    statusBar()->showMessage(tr("The file will be saved as %1.").arg(encoding));
    updateStatus();
}

QString MainWindow::chooseEncoding(const QString &title) {
    const QStringList encodings = m_core.supportedEncodings();
    const int current = encodings.indexOf(m_core.documentEncoding(documentId()));
    bool ok = false;
    const QString choice = QInputDialog::getItem(this, title, tr("Encoding:"), encodings,
                                                 current < 0 ? 0 : current, false, &ok);
    return ok ? choice : QString();
}

bool MainWindow::maybeSaveChanges(FernyEditor *editor) {
    if (!editor || !editor->isModified()) {
        return true;
    }
    const QString path = m_core.documentPath(editor->documentId());
    const QString name = path.isEmpty() ? tr("Untitled") : QFileInfo(path).fileName();
    const auto answer = QMessageBox::warning(
        this, tr("Unsaved Changes"), tr("%1 has unsaved changes. Save them?").arg(name),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save) {
        return save(editor);
    }
    return answer == QMessageBox::Discard;
}

void MainWindow::closeEvent(QCloseEvent *event) {
    for (int index = 0; index < m_tabs->count(); ++index) {
        if (editorAt(index)->isModified()) {
            m_tabs->setCurrentIndex(index);
            if (!maybeSaveChanges(editorAt(index))) {
                event->ignore();
                return;
            }
        }
    }
    saveSession();
    saveSettings();
    m_core.lspShutdownAll();
    for (int index = 0; index < m_tabs->count(); ++index) {
        m_core.closeDocument(editorAt(index)->documentId());
    }
    event->accept();
}

// --- External changes ------------------------------------------------------------

void MainWindow::changeEvent(QEvent *event) {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::ActivationChange && isActiveWindow()) {
        checkExternalChanges();
    }
}

void MainWindow::checkExternalChanges() {
    // A dialog shown here changes the activation again: do not re-enter.
    if (m_checkingExternal) {
        return;
    }
    m_checkingExternal = true;
    for (int index = 0; index < m_tabs->count(); ++index) {
        FernyEditor *editor = editorAt(index);
        const quint64 id = editor->documentId();
        const ExternalStatus state = m_core.externalState(id);
        const QString name = QFileInfo(m_core.documentPath(id)).fileName();
        const QString policy =
            m_core.settingValue(QStringLiteral("files.reload_on_external_change"));
        if (state == ExternalStatus::Modified && policy == QStringLiteral("never")) {
            // Keep the editor's text; the next save asks before overwriting.
            statusBar()->showMessage(tr("%1 was changed by another program.").arg(name));
        } else if (state == ExternalStatus::Modified && policy == QStringLiteral("always") &&
                   !editor->isModified()) {
            QByteArray contents;
            if (m_core.reloadDocument(id, QString(), contents) == LoadStatus::Ok) {
                applyDocument(editor, contents);
            }
        } else if (state == ExternalStatus::Modified) {
            m_tabs->setCurrentIndex(index);
            const auto answer = QMessageBox::question(
                this, tr("File Changed on Disk"),
                editor->isModified()
                    ? tr("Another program changed %1. Reload it and lose your unsaved changes?")
                          .arg(name)
                    : tr("Another program changed %1. Reload it?").arg(name),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
            if (answer == QMessageBox::Yes) {
                QByteArray contents;
                const LoadStatus status = m_core.reloadDocument(id, QString(), contents);
                if (status == LoadStatus::Ok) {
                    applyDocument(editor, contents);
                } else {
                    statusBar()->showMessage(loadMessage(status));
                }
            } else {
                // Keep the editor's text; the next save overwrites the file.
                m_core.acceptExternalState(id);
            }
        } else if (state == ExternalStatus::Deleted) {
            statusBar()->showMessage(
                tr("%1 was deleted by another program. Saving creates it again.").arg(name));
        }
    }
    m_checkingExternal = false;
}

// A saved user colour scheme or theme override (Preferences › Duplicate,
// or edited by hand) takes effect at once; both are validated again (T25).
void MainWindow::reloadAppearanceFile(const QString &path) {
    if (m_configDir.isEmpty() || path.isEmpty()) {
        return;
    }
    const QDir config(m_configDir);
    const QString folder = QFileInfo(path).absolutePath();
    if (folder == config.absoluteFilePath(QStringLiteral("colorschemes"))) {
        m_core.loadUserCatalog(m_configDir);
        setColorScheme(m_scheme);
    } else if (folder == config.absoluteFilePath(QStringLiteral("themes"))) {
        applyInterfaceTheme();
    }
}

}  // namespace ferny
