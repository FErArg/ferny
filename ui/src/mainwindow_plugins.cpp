#include "mainwindow.h"

#include "fernyeditor.h"
#include "messagewindow.h"

#include <QCheckBox>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QGuiApplication>
#include <QHash>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QUrl>
#include <QVBoxLayout>

#include <Scintilla.h>

namespace ferny {

// --- Plugins (H3.2) -------------------------------------------------------------------

namespace {

QString permissionText(const QString &permission) {
    if (permission == QStringLiteral("fs.read.project")) {
        return MainWindow::tr("Read the files of the project");
    }
    if (permission == QStringLiteral("fs.read.any")) {
        return MainWindow::tr("Read any file you can read");
    }
    if (permission == QStringLiteral("fs.write.project")) {
        return MainWindow::tr("Write the files of the project");
    }
    if (permission == QStringLiteral("process.spawn")) {
        return MainWindow::tr("Run programs");
    }
    if (permission == QStringLiteral("net")) {
        return MainWindow::tr("Use the network");
    }
    if (permission == QStringLiteral("clipboard")) {
        return MainWindow::tr("Use the clipboard");
    }
    if (permission == QStringLiteral("config")) {
        return MainWindow::tr("Store private settings for this plugin");
    }
    return permission;
}

}  // namespace

void MainWindow::startPlugins(bool safeMode, bool grantAll, const QString &language) {
    if (m_configDir.isEmpty()) {
        return;
    }
    m_pluginIds = m_core.loadPlugins(m_configDir, safeMode);
    for (const QString &id : m_pluginIds) {
        const QStringList asked = m_core.pluginPermissions(id);
        // Smoke tests only: normal startup keeps every plugin disabled until
        // the user decides explicitly.
        if (grantAll && !m_core.pluginDecided(id)) {
            m_core.decidePlugin(id, true, asked);
            for (const QString &permission : asked) {
                m_core.pluginConfirm(id, permission, true);  // sensitive ones only
            }
            continue;
        }
        if (!m_core.pluginNeedsDecision(id)) {
            continue;
        }
        // A smoke run has nobody to answer the dialog: the plugin stays
        // undecided, so it stays disabled, and nothing is written to grants.
        if (m_smoke) {
            continue;
        }
        // First load (or a changed manifest): the user decides (R2).
        QDialog dialog(this);
        dialog.setWindowTitle(tr("New Plugin"));
        auto *layout = new QVBoxLayout(&dialog);
        auto *intro = new QLabel(
            asked.isEmpty()
                ? tr("Enable the plugin %1? It asks for no permission.")
                      .arg(m_core.displayName(m_core.pluginName(id)))
                : tr("Enable the plugin %1? It asks for these permissions; untick those you do "
                     "not want to grant.")
                      .arg(m_core.displayName(m_core.pluginName(id))),
            &dialog);
        intro->setWordWrap(true);
        intro->setTextFormat(Qt::PlainText);
        layout->addWidget(intro);
        QList<QCheckBox *> boxes;
        for (const QString &permission : asked) {
            auto *box = new QCheckBox(permissionText(permission), &dialog);
            box->setChecked(true);
            box->setProperty("permission", permission);
            layout->addWidget(box);
            boxes.append(box);
        }
        auto *buttons = new QDialogButtonBox(&dialog);
        buttons->addButton(tr("Enable"), QDialogButtonBox::AcceptRole);
        buttons->addButton(tr("Keep Disabled"), QDialogButtonBox::RejectRole);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        const bool enabled = dialog.exec() == QDialog::Accepted;
        QStringList granted;
        for (const QCheckBox *box : boxes) {
            if (box->isChecked()) {
                granted.append(box->property("permission").toString());
            }
        }
        m_core.decidePlugin(id, enabled, granted);
    }
    m_core.startPlugins(language);
    // Plugin processes never outlive Ferny (audit F2).
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this]() { m_core.stopPluginProcesses(); });
    connect(&m_core, &FernyCore::pluginActions, this,
            [this](const QStringList &actions) { applyPluginActions(actions, nullptr); });
    for (const QString &warning : m_core.pluginWarnings()) {
        m_messageWindow->appendMessage(m_core.displayName(warning));
    }
    buildToolsMenu();
    // Once the event loop runs: the files of the command line are open.
    QTimer::singleShot(0, this, [this]() {
        emitPluginEvent(QStringLiteral("app.startup_complete"), currentEditor());
    });
}

void MainWindow::buildToolsMenu() {
    const QStringList ids = m_core.pluginCommandIds();
    // Tools, before Help: the plugin manager, then a submenu per plugin, in
    // plain text (T7).
    m_toolsMenu = new QMenu(tr("&Tools"), this);
    const QList<QAction *> menus = menuBar()->actions();
    menuBar()->insertMenu(menus.isEmpty() ? nullptr : menus.last(), m_toolsMenu);
    QAction *manager = m_toolsMenu->addAction(tr("&Plugins…"));
    manager->setObjectName(QStringLiteral("tools.plugins"));
    manager->setMenuRole(QAction::NoRole);
    connect(manager, &QAction::triggered, this, &MainWindow::showPluginManager);
    if (!ids.isEmpty()) {
        m_toolsMenu->addSeparator();
    }
    QHash<QString, QMenu *> submenus;
    for (const QString &id : ids) {
        const QString pluginId = id.section(QLatin1Char('.'), 1, 1);
        QMenu *&submenu = submenus[pluginId];
        if (!submenu) {
            submenu = m_toolsMenu->addMenu(m_core.displayName(m_core.pluginName(pluginId))
                                               .replace(QLatin1Char('&'), QStringLiteral("&&")));
        }
        QAction *action = submenu->addAction(
            m_core.pluginCommandTitle(id).replace(QLatin1Char('&'), QStringLiteral("&&")));
        action->setObjectName(id);
        // Keys only from the user's keybindings.toml (H3.3c).
        QList<QKeySequence> shortcuts;
        for (const QString &key : m_core.pluginCommandShortcuts(id)) {
            shortcuts.append(QKeySequence::fromString(key, QKeySequence::PortableText));
        }
        action->setShortcuts(shortcuts);
        connect(action, &QAction::triggered, this, [this, id]() { runPluginCommand(id); });
    }
}

void MainWindow::emitPluginEvent(const QString &event, FernyEditor *editor) {
    if (m_pluginIds.isEmpty()) {
        return;
    }
    const QString path = editor ? m_core.documentPath(editor->documentId()) : QString();
    const QString filetype = editor ? editor->filetypeId() : QString();
    applyPluginActions(m_core.pluginEmit(event, editor != nullptr, path, filetype), nullptr);
}

void MainWindow::runPluginCommand(const QString &id) {
    FernyEditor *editor = currentEditor();
    if (!editor) {
        return;
    }
    // Once more if the user just allowed a permission it asked for (H3.3b).
    for (int attempt = 0; attempt < 2; ++attempt) {
        const QStringList actions = m_core.pluginRunCommand(
            id, m_core.documentPath(editor->documentId()), editor->filetypeId(),
            static_cast<int>(editor->cursorLine()), static_cast<int>(editor->cursorColumn()),
            QString::fromUtf8(editor->utf8Text()), editor->selectedText(),
            QGuiApplication::clipboard()->text());
        if (!applyPluginActions(actions, editor)) {
            break;
        }
    }
}

bool MainWindow::applyPluginActions(const QStringList &actions, FernyEditor *editor) {
    QStringList edits;
    QStringList confirms;
    for (qsizetype i = 0; i + 1 < actions.size(); i += 2) {
        const QString &kind = actions.at(i);
        const QString &text = actions.at(i + 1);
        if (kind == QStringLiteral("status")) {
            statusBar()->showMessage(text, 5000);
        } else if (kind == QStringLiteral("message") || kind == QStringLiteral("error")) {
            m_messageWindow->appendMessage(text);
        } else if (kind == QStringLiteral("clipboard")) {
            QGuiApplication::clipboard()->setText(text);
        } else if (kind == QStringLiteral("confirm")) {
            confirms.append(text);
        } else if (editor) {
            edits << kind << text;
        }
    }
    // Edits land on the document the command ran on, never saved (T9).
    if (editor && !edits.isEmpty() && !editor->isReadOnly()) {
        editor->applyPluginEdits(edits);
    }
    // First use of a sensitive permission (R2): ask once, remember.
    bool allowed = false;
    for (const QString &confirm : confirms) {
        const QString pluginId = confirm.section(QLatin1Char(' '), 0, 0);
        const QString permission = confirm.section(QLatin1Char(' '), 1);
        QMessageBox box(
            QMessageBox::Question, tr("Plugin Permission"),
            tr("The plugin %1 wants to use this permission for the first time: %2. "
               "Allow it? Ferny remembers the answer until the plugin's permissions "
               "change.")
                .arg(m_core.displayName(m_core.pluginName(pluginId)), permissionText(permission)),
            QMessageBox::NoButton, this);
        box.setTextFormat(Qt::PlainText);
        QPushButton *allow = box.addButton(tr("Allow"), QMessageBox::AcceptRole);
        box.addButton(tr("Deny"), QMessageBox::RejectRole);
        box.exec();
        const bool yes = box.clickedButton() == allow;
        m_core.pluginConfirm(pluginId, permission, yes);
        allowed = allowed || yes;
    }
    return allowed;
}

void MainWindow::showPluginManager() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Plugins"));
    dialog.resize(560, 420);
    auto *layout = new QVBoxLayout(&dialog);
    auto *tree = new QTreeWidget(&dialog);
    tree->setHeaderLabels({tr("Plugin"), tr("Origin"), tr("Status")});
    const auto statusText = [](const QString &status) {
        if (status == QStringLiteral("running")) {
            return tr("Running");
        }
        if (status == QStringLiteral("failed")) {
            return tr("Failed");
        }
        if (status == QStringLiteral("undecided")) {
            return tr("Not decided");
        }
        if (status == QStringLiteral("safe-mode")) {
            return tr("Safe mode");
        }
        return tr("Disabled — enable and restart");
    };
    for (const QString &id : m_pluginIds) {
        auto *item = new QTreeWidgetItem(
            tree,
            {m_core.displayName(m_core.pluginName(id)),
             m_core.pluginOrigin(id) == QStringLiteral("bundled") ? tr("Bundled") : tr("User"),
             statusText(m_core.pluginStatus(id))});
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(0, m_core.pluginEnabled(id) ? Qt::Checked : Qt::Unchecked);
        item->setData(0, Qt::UserRole, id);
        const bool decided = m_core.pluginDecided(id);
        const QStringList granted = m_core.pluginGranted(id);
        for (const QString &permission : m_core.pluginPermissions(id)) {
            auto *child = new QTreeWidgetItem(item, {permissionText(permission)});
            child->setFlags(child->flags() | Qt::ItemIsUserCheckable);
            // Not decided yet: ticked, as in the first-load dialog.
            child->setCheckState(
                0, !decided || granted.contains(permission) ? Qt::Checked : Qt::Unchecked);
            child->setData(0, Qt::UserRole, permission);
        }
    }
    for (const QString &id : m_core.pluginQuarantinedIds()) {
        auto *item =
            new QTreeWidgetItem(tree, {id, tr("External"), tr("Excluded — review pending")});
        item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
        item->setToolTip(2, tr("This plugin is disabled until provenance, licence, API and "
                               "resource checks pass."));
    }
    tree->expandAll();
    tree->resizeColumnToContents(0);
    layout->addWidget(tree);
    auto *note = new QLabel(tr("Plugins are disabled until you enable them. They run in a "
                               "sandbox and use only the permissions ticked here. Changes apply "
                               "when Ferny restarts."),
                            &dialog);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QPushButton *reset =
        buttons->addButton(tr("Ask Again Before First Use"), QDialogButtonBox::ActionRole);
    QPushButton *folder =
        buttons->addButton(tr("Open Plugins Folder"), QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(reset, &QPushButton::clicked, this, [this, tree]() {
        QTreeWidgetItem *item = tree->currentItem();
        while (item && item->parent()) {
            item = item->parent();
        }
        if (item && m_core.pluginResetConfirmations(item->data(0, Qt::UserRole).toString())) {
            statusBar()->showMessage(
                tr("The plugin will ask again before running programs or reading outside the "
                   "project."),
                5000);
        }
    });
    connect(folder, &QPushButton::clicked, this, [this]() {
        const QDir configDir(m_configDir);
        const QString path = configDir.filePath(QStringLiteral("plugins"));
        if (!QDir().mkpath(path)) {
            statusBar()->showMessage(tr("Could not create the plugins folder."), 5000);
            QMessageBox::warning(this, tr("Plugins"), tr("Could not create the plugins folder."));
            return;
        }
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(path))) {
            statusBar()->showMessage(tr("Could not open the plugins folder."), 5000);
            QMessageBox::warning(this, tr("Plugins"), tr("Could not open the plugins folder."));
            return;
        }
        statusBar()->showMessage(tr("Plugins folder opened."), 5000);
    });
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    bool changed = false;
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        const QTreeWidgetItem *item = tree->topLevelItem(i);
        const QString id = item->data(0, Qt::UserRole).toString();
        const bool enabled = item->checkState(0) == Qt::Checked;
        QStringList granted;
        for (int c = 0; c < item->childCount(); ++c) {
            if (item->child(c)->checkState(0) == Qt::Checked) {
                granted.append(item->child(c)->data(0, Qt::UserRole).toString());
            }
        }
        // Only what the user changed becomes a decision.
        const bool same = m_core.pluginDecided(id) && enabled == m_core.pluginEnabled(id) &&
                          (!enabled || granted == m_core.pluginGranted(id));
        if (!same) {
            m_core.decidePlugin(id, enabled, granted);
            changed = true;
        }
    }
    if (changed) {
        statusBar()->showMessage(tr("Plugin changes apply when Ferny restarts."), 5000);
    }
}

QStringList MainWindow::pluginSummary() const {
    QStringList summary;
    for (const QString &id : m_pluginIds) {
        summary.append(id + QLatin1Char('=') + m_core.pluginStatus(id));
    }
    return summary;
}

}  // namespace ferny
