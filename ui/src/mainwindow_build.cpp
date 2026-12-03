#include "mainwindow.h"

#include "toasts.h"

#include "fernyeditor.h"
#include "messagewindow.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QProcess>
#include <QStatusBar>

#include <Scintilla.h>

namespace ferny {

// --- Build (H2.4) ---------------------------------------------------------------

namespace {

// Output kept in the Compiler tab (maintainer decision, H2.4).
constexpr qint64 kMaxBuildOutputBytes = 4 * 1024 * 1024;
constexpr int kMaxBuildOutputLines = 10000;
// Item data of Compiler lines that point to a file.
constexpr int kFileRole = Qt::UserRole;
constexpr int kLineRole = Qt::UserRole + 1;
constexpr int kColumnRole = Qt::UserRole + 2;

QString quotedArgument(const QString &argument) {
    return argument.isEmpty() || argument.contains(QLatin1Char(' ')) ||
                   argument.contains(QLatin1Char('"'))
               ? QLatin1Char('"') +
                     QString(argument).replace(QLatin1Char('"'), QStringLiteral("\\\"")) +
                     QLatin1Char('"')
               : argument;
}

}  // namespace

bool MainWindow::buildRunning() const {
    return m_process && m_process->state() != QProcess::NotRunning;
}

QStringList MainWindow::compilerLines() const {
    QStringList lines;
    const QListWidget *list = m_messageWindow->compiler();
    for (int row = 0; row < list->count(); ++row) {
        lines.append(list->item(row)->text());
    }
    return lines;
}

void MainWindow::runBuild(const QString &command) {
    if (buildRunning()) {
        statusBar()->showMessage(tr("A command is already running; stop it first."), 3000);
        return;
    }
    FernyEditor *editor = currentEditor();
    if (!editor) {
        return;
    }
    // As Geany: the file is saved before it is built or run.
    const quint64 id = editor->documentId();
    if ((editor->isModified() || !m_core.documentInfo(id).has_path) && !save(editor)) {
        return;
    }
    QString program;
    QStringList arguments;
    QString dir;
    const BuildStatus status =
        m_core.prepareBuild(editor->filetypeId(), command, m_core.documentPath(id),
                            editor->cursorLine(), program, arguments, dir);
    switch (status) {
        case BuildStatus::Ready:
            break;
        case BuildStatus::Untrusted:
            if (!m_bannerDismissed) {
                m_banner->show();
            }
            showMessage(
                tr("This folder is not trusted: this command would run the folder's "
                   "own content (a Makefile, a project command or a program in it)."));
            if (!m_smoke &&
                QMessageBox::question(this, tr("Folder Not Trusted"),
                                      tr("This command would run content from this folder, "
                                         "which could do anything. Trust the folder?"),
                                      QMessageBox::Yes | QMessageBox::Cancel,
                                      QMessageBox::Cancel) == QMessageBox::Yes) {
                trustFolder();
            }
            return;
        case BuildStatus::NoCommand:
            showMessage(
                tr("This filetype has no such command; set one in Build → Set Build "
                   "Commands…"));
            return;
        case BuildStatus::Invalid:
            showMessage(tr("The command is not valid; fix it in Build → Set Build Commands…"));
            return;
        case BuildStatus::NotFound:
        default:
            showMessage(tr("The program of this command was not found."));
            return;
    }
    QListWidget *list = m_messageWindow->compiler();
    list->clear();
    QStringList shown{quotedArgument(program)};
    for (const QString &argument : arguments) {
        shown.append(quotedArgument(argument));
    }
    // Every run shows exactly what is executed, and where (decision H2.4).
    list->addItem(QStringLiteral("$ ") +
                  m_core.neutraliseOutput(shown.join(QLatin1Char(' ')).toUtf8()));
    list->addItem(tr("in %1").arg(m_core.neutraliseOutput(dir.toUtf8())));
    m_messageDock->show();
    m_messageWindow->showCompiler();
    m_pendingOutput.clear();
    m_outputBytes = 0;
    m_outputTruncated = false;
    m_buildDir = dir;
    if (!m_process) {
        m_process = new QProcess(this);
        m_process->setProcessChannelMode(QProcess::MergedChannels);
#ifdef Q_OS_WIN
        // Build tools are console programs: they run without a window of their own.
        m_process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
            constexpr quint32 createNoWindow = 0x0800'0000;  // CREATE_NO_WINDOW (winbase.h)
            args->flags |= createNoWindow;
        });
#endif
        connect(m_process, &QProcess::readyReadStandardOutput, this,
                [this]() { appendBuildOutput(m_process->readAllStandardOutput(), false); });
        connect(m_process, &QProcess::finished, this,
                [this](int exitCode, QProcess::ExitStatus exitStatus) {
                    appendBuildOutput(m_process->readAllStandardOutput(), true);
                    const bool crashed = exitStatus != QProcess::NormalExit;
                    m_messageWindow->compiler()->addItem(
                        crashed ? tr("Stopped.") : tr("Finished with exit code %1.").arg(exitCode));
                    // The result of an action the user started: a toast (the
                    // Compiler tab already has the line; Messages stays put).
                    if (!crashed && m_toasts) {
                        m_toasts->push(tr("Finished with exit code %1.").arg(exitCode),
                                       exitCode != 0);
                    }
                    emit buildFinished(crashed ? -1 : exitCode);
                });
        connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                m_messageWindow->compiler()->addItem(tr("The program could not be started."));
                emit buildFinished(-1);
            }
        });
        connect(m_messageWindow->compiler(), &QListWidget::itemActivated, this,
                [this](QListWidgetItem *item) {
                    openCompilerLine(m_messageWindow->compiler()->row(item));
                });
    }
    m_process->setWorkingDirectory(dir);
    // Program and arguments only: no shell ever sees the file name (T3).
    // The log keeps the program, never its arguments (they hold names).
    m_core.logWrite(QStringLiteral("build"), QStringLiteral("run ") + program);
    m_process->start(program, arguments, QIODevice::ReadOnly);
}

void MainWindow::appendBuildOutput(const QByteArray &bytes, bool flush) {
    m_outputBytes += bytes.size();
    if (m_outputTruncated) {
        return;  // keep draining the pipe, show nothing more
    }
    m_pendingOutput += bytes;
    // Whole lines only, so escape sequences and characters are not cut.
    const qsizetype end = flush ? m_pendingOutput.size() : m_pendingOutput.lastIndexOf('\n') + 1;
    if (end <= 0) {
        return;
    }
    const QString text = m_core.neutraliseOutput(m_pendingOutput.left(end));
    m_pendingOutput.remove(0, end);
    QListWidget *list = m_messageWindow->compiler();
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (i == lines.size() - 1 && lines.at(i).isEmpty()) {
            break;  // after the final newline
        }
        if (list->count() >= kMaxBuildOutputLines || m_outputBytes > kMaxBuildOutputBytes) {
            m_outputTruncated = true;
            list->addItem(tr("(output truncated: the program keeps running; use Build → Stop)"));
            m_pendingOutput.clear();
            return;
        }
        auto *item = new QListWidgetItem(lines.at(i), list);
        QString file;
        CursorPos cursor{0, 0};
        if (m_core.outputLocation(lines.at(i), file, cursor)) {
            item->setData(kFileRole, file);
            item->setData(kLineRole, cursor.line);
            item->setData(kColumnRole, cursor.column);
            item->setForeground(palette().link());
        }
    }
}

void MainWindow::openCompilerLine(int row) {
    const QListWidgetItem *item = m_messageWindow->compiler()->item(row);
    const QString file = item ? item->data(kFileRole).toString() : QString();
    if (file.isEmpty()) {
        return;
    }
    pushNavigation();
    openFile(QDir(m_buildDir).absoluteFilePath(file), QString(), item->data(kLineRole).toUInt(),
             item->data(kColumnRole).toUInt());
}

void MainWindow::setBuildCommands() {
    const FernyEditor *editor = currentEditor();
    const QString filetype = editor ? editor->filetypeId() : QString();
    if (filetype.isEmpty()) {
        showMessage(tr("Set a filetype for this document first (Document → Set Filetype)."));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Build Commands: %1").arg(m_core.filetypeName(filetype)));
    dialog.resize(560, 0);
    auto *form = new QFormLayout(&dialog);
    form->addRow(new QLabel(tr("Placeholders: %f file, %e file without extension, %d folder, "
                               "%l line. There is no shell: use sh -c \"…\" explicitly."),
                            &dialog));
    const QStringList commands{QStringLiteral("compile"), QStringLiteral("build"),
                               QStringLiteral("lint"), QStringLiteral("execute")};
    const QStringList labels{tr("Compile:"), tr("Build:"), tr("Lint:"), tr("Execute:")};
    QList<QLineEdit *> fields;
    for (qsizetype i = 0; i < commands.size(); ++i) {
        auto *field = new QLineEdit(m_core.buildTemplate(filetype, commands.at(i)), &dialog);
        form->addRow(labels.at(i), field);
        fields.append(field);
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    QStringList rejected;
    for (qsizetype i = 0; i < commands.size(); ++i) {
        const QString text = fields.at(i)->text().trimmed();
        if (text != m_core.buildTemplate(filetype, commands.at(i)) &&
            !m_core.setBuildTemplate(filetype, commands.at(i), text)) {
            rejected.append(labels.at(i));
        }
    }
    if (!rejected.isEmpty()) {
        showMessage(tr("Not valid and not changed: %1").arg(rejected.join(QStringLiteral(", "))));
    }
    if (!m_buildPath.isEmpty() && !m_core.saveBuildCommands(m_buildPath)) {
        showMessage(tr("The build commands could not be saved."), Severity::Error);
    }
}

// --- Navigation, completion, palette (H2.3) ----------------------------------

void MainWindow::pushNavigation() {
    if (const FernyEditor *editor = currentEditor()) {
        m_back.append({editor->documentId(), editor->cursorLine(), editor->cursorColumn()});
        if (m_back.size() > 100) {
            m_back.removeFirst();
        }
        m_forward.clear();
    }
}

}  // namespace ferny
