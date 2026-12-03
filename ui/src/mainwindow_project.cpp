#include "mainwindow.h"

#include "fernyeditor.h"
#include "filebrowser.h"
#include "mainwindow_helpers.h"
#include "messagewindow.h"

#include <QFileDialog>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QStatusBar>

#include <Scintilla.h>

namespace ferny {

// --- Projects (H2.5a) ------------------------------------------------------------

bool MainWindow::closeEveryTab() {
    for (int index = m_tabs->count() - 1; index >= 0; --index) {
        if (!closeTab(index)) {
            return false;
        }
    }
    return true;
}

bool MainWindow::openProject(const QString &folder, bool atStart) {
    if (!atStart) {
        if (!m_core.projectRoot().isEmpty() && !closeProject()) {
            return false;
        }
        saveSession();  // the global session, before its files are closed
        if (!closeEveryTab()) {
            return false;
        }
    }
    switch (m_core.openProject(folder)) {
        case 0:
            break;
        case 1:
            showMessage(tr("There is no project in that folder (.ferny/project.toml)."));
            return false;
        default:
            showMessage(tr("The project file is not valid."));
            return false;
    }
    for (const QString &warning : m_core.projectWarnings()) {
        m_messageWindow->appendMessage(tr("Project: %1").arg(warning));
    }
    const QString session =
        m_configDir.isEmpty() ? QString() : m_core.projectSessionFile(m_configDir);
    const int active = session.isEmpty() ? -1 : m_core.queueProjectSession(session);
    if (active >= 0) {
        openPendingWithActive(active);
    }
    m_files->setRoot(m_core.projectBase());
    statusBar()->showMessage(tr("Project %1 opened.").arg(m_core.displayName(m_core.projectName())),
                             3000);
    for (int index = 0; index < m_tabs->count(); ++index) {
        applyHighlighting(editorAt(index));
    }
    updateTitle();
    updateStatus();
    return true;
}

bool MainWindow::closeProject() {
    if (m_core.projectRoot().isEmpty()) {
        return true;
    }
    const int active = collectSessionFiles();
    if (!m_configDir.isEmpty()) {
        m_core.saveProjectSession(m_core.projectSessionFile(m_configDir), active);
    }
    if (!closeEveryTab()) {
        return false;
    }
    m_core.closeProject();  // brings the global session's files back
    m_core.queueSessionFiles();
    openPendingWithActive(m_core.sessionActiveIndex());
    updateTitle();
    updateStatus();
    return true;
}

void MainWindow::chooseProject() {
    const QString folder =
        m_smoke ? m_smokeInput
                : QFileDialog::getExistingDirectory(this, tr("Open Project (folder with .ferny)"));
    if (!folder.isEmpty()) {
        openProject(folder);
    }
}

void MainWindow::newProject() {
    const QString folder =
        m_smoke ? m_smokeInput : QFileDialog::getExistingDirectory(this, tr("New Project Folder"));
    if (folder.isEmpty()) {
        return;
    }
    QString name = QFileInfo(folder).fileName();
    if (!m_smoke) {
        bool ok = false;
        name = QInputDialog::getText(this, tr("New Project"), tr("Name:"), QLineEdit::Normal, name,
                                     &ok);
        if (!ok) {
            return;
        }
    }
    switch (m_core.createProject(folder, name)) {
        case 0:
            openProject(folder);
            break;
        case 1:
            showMessage(tr("That folder already has a project; open it instead."));
            break;
        default:
            showMessage(tr("The project could not be created."), Severity::Error);
            break;
    }
}

void MainWindow::importGeanyProject() {
    const QString file =
        m_smoke ? m_smokeInput
                : QFileDialog::getOpenFileName(this, tr("Import Geany Project"), QString(),
                                               tr("Geany projects (*.geany)"));
    if (file.isEmpty()) {
        return;
    }
    const QString target = m_core.previewGeanyProject(file);
    if (target.isEmpty()) {
        showMessage(tr("That Geany project cannot be imported."));
        return;
    }
    // Preview first: nothing is written until the user agrees (T11).
    QMessageBox box(this);
    box.setWindowTitle(tr("Import Geany Project"));
    box.setText(tr("Create a Ferny project in %1? Imported build commands run only once the "
                   "folder is trusted.")
                    .arg(m_core.displayName(target)));
    box.setInformativeText(m_core.geanyProjectImported().join(QLatin1Char('\n')));
    const QStringList left = m_core.geanyProjectNotImported();
    if (!left.isEmpty()) {
        box.setDetailedText(tr("Not imported:") + QLatin1Char('\n') + left.join(QLatin1Char('\n')));
    }
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
    if (!m_smoke && box.exec() != QMessageBox::Yes) {
        return;
    }
    if (!m_core.applyGeanyProject()) {
        showMessage(tr("The project could not be written (a project may already exist there)."),
                    Severity::Error);
        return;
    }
    for (const QString &item : left) {
        m_messageWindow->appendMessage(tr("Not imported from the Geany project: %1").arg(item));
    }
    openProject(target);
}

void MainWindow::applyDocument(FernyEditor *editor, const QByteArray &utf8) {
    const quint64 id = editor->documentId();
    const DocumentInfo info = m_core.documentInfo(id);
    editor->setReadOnly(false);
    detectFiletype(editor, utf8);
    editor->setUtf8Text(utf8);
    editor->setEolMode(static_cast<int>(info.eol));
    editor->setReadOnly(info.read_only != ReadOnlyState::Writable);

    QString message;
    if (info.read_only == ReadOnlyState::MalformedEncoding) {
        message = tr("Some bytes are not valid %1; the document is read-only. "
                     "Reload it with the right encoding or set an encoding to edit it.")
                      .arg(m_core.documentEncoding(id));
    } else if (info.read_only == ReadOnlyState::Permissions) {
        message = tr("The file is read-only.");
    } else if (info.large) {
        message = tr("Large file: syntax highlighting is off.");
    } else if (const int bidi = m_core.countBidiControls(utf8); bidi > 0) {
        // Trojan Source (T7): the controls are drawn as labels, not applied.
        message =
            tr("Warning: the file contains %n bidirectional control character(s); "
               "they are shown as labels.",
               nullptr, bidi);
    } else if (info.mixed_eol) {
        message = tr("The file mixes line endings; new lines use %1.").arg(eolName(info.eol));
    }
    statusBar()->showMessage(message);
    updateTabLabel(editor);
    updateTitle();
    updateStatus();
    lspSync(editor);
}

}  // namespace ferny
