#include "mainwindow.h"

#include "quickpicker.h"
#include "toasts.h"

#include "agentpanel.h"
#include "fernyeditor.h"
#include "filebrowser.h"
#include "findbar.h"
#include "mainwindow_helpers.h"
#include "messagewindow.h"
#include "preferences.h"
#include "theme.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QBuffer>
#include <QByteArray>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QIcon>
#include <QInputDialog>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QPixmap>
#include <QPrintDialog>
#include <QPrinter>
#include <QProcess>
#include <QPushButton>
#include <QSplitter>
#include <QStatusBar>
#include <QStyleHints>
#include <QTabBar>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>

#include <Scintilla.h>

namespace ferny {

namespace {

// Titles come from the core as English source strings (the core never
// produces translated prose); the UI translates them in this context.
QString translatedTitle(const QString &source) {
    const QByteArray utf8 = source.toUtf8();
    return QCoreApplication::translate("ferny::commands", utf8.constData());
}

// A slim dock header (v0.6.53): small title and a close button. The dock
// stays movable: mouse presses on the title fall through to QDockWidget.
void slimDockHeader(QDockWidget *dock) {
    auto *header = new QWidget(dock);
    header->setObjectName(QStringLiteral("dockHeader"));
    header->setAttribute(Qt::WA_StyledBackground);
    auto *row = new QHBoxLayout(header);
    row->setContentsMargins(10, 3, 4, 3);
    auto *title = new QLabel(dock->windowTitle(), header);
    QFont font = title->font();
    font.setBold(true);
    font.setCapitalization(QFont::AllUppercase);
    font.setPointSizeF(font.pointSizeF() * 0.85);
    title->setFont(font);
    row->addWidget(title, 1);
    auto *close = new QToolButton(header);
    close->setIcon(themedIcon(QStringLiteral(":/lucide/x.svg")));
    close->setIconSize(QSize(14, 14));
    close->setAutoRaise(true);
    close->setToolTip(QCoreApplication::translate("ferny::MainWindow", "Close"));
    close->setAccessibleName(
        QCoreApplication::translate("ferny::MainWindow", "Close %1").arg(dock->windowTitle()));
    row->addWidget(close);
    QObject::connect(close, &QToolButton::clicked, dock, &QDockWidget::close);
    QObject::connect(dock, &QDockWidget::windowTitleChanged, title, &QLabel::setText);
    dock->setTitleBarWidget(header);
}

// A titled section of the Explorer that folds to its header.
QWidget *explorerSection(const QString &title, QWidget *content, QVBoxLayout *column) {
    auto *section = new QWidget(column->parentWidget());
    auto *layout = new QVBoxLayout(section);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *header = new QToolButton(section);
    header->setObjectName(QStringLiteral("sectionHeader"));
    header->setText(title);
    header->setCheckable(true);
    header->setChecked(true);
    header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    header->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    header->setIconSize(QSize(14, 14));
    header->setIcon(themedIcon(QStringLiteral(":/lucide/chevron-down.svg")));
    content->setParent(section);
    layout->addWidget(header);
    layout->addWidget(content, 1);
    column->addWidget(section, 1);
    QObject::connect(
        header, &QToolButton::toggled, section, [header, content, column, section](bool open) {
            content->setVisible(open);
            column->setStretchFactor(section, open ? 1 : 0);
            header->setIcon(themedIcon(open ? QStringLiteral(":/lucide/chevron-down.svg")
                                            : QStringLiteral(":/lucide/chevron-right.svg")));
        });
    return section;
}

}  // namespace

// Defined here, declared in mainwindow_helpers.h (shared with
// mainwindow_project.cpp).
QString eolName(EolMode mode) {
    switch (mode) {
        case EolMode::CrLf:
            return QStringLiteral("CRLF");
        case EolMode::Cr:
            return QStringLiteral("CR");
        case EolMode::Lf:
            return QStringLiteral("LF");
    }
    return QStringLiteral("LF");
}

MainWindow::MainWindow(FernyCore &core, QWidget *parent)
    : QMainWindow(parent),
      m_core(core),
      m_tabs(new QTabWidget(this)),
      m_findBar(new FindBar(this)),
      m_results(new QTreeWidget(this)),
      m_position(new QLabel(this)),
      m_selection(new QLabel(this)),
      m_indentation(new QLabel(this)),
      m_encoding(new QLabel(this)),
      m_eol(new QLabel(this)),
      m_filetype(new QLabel(this)),
      m_documentState(new QLabel(this)),
      m_trust(new QLabel(this)) {
    m_scheme = m_core.settingValue(QStringLiteral("editor.color_scheme"));
    m_showInvisible =
        m_core.settingValue(QStringLiteral("editor.show_invisible")) == QStringLiteral("true");
    m_autoClose =
        m_core.settingValue(QStringLiteral("editor.auto_close")) == QStringLiteral("true");
    m_tabs->setDocumentMode(true);
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_tabs->tabBar()->installEventFilter(this);
    m_tabs->tabBar()->setMouseTracking(true);
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, [this](int index) { closeTab(index); });
    connect(m_tabs, &QTabWidget::currentChanged, this, [this]() {
        updateTitle();
        updateStatus();
        refreshDocuments();
        emitPluginEvent(QStringLiteral("document.activated"), currentEditor());
        refreshPreview();
        if (m_spellTimer) {
            m_spellTimer->start();
        }
        if (m_searchTimer && m_findBar->isVisible()) {
            placeFindBar();
            m_searchTimer->start();
        }
        refreshToolbarActions();
        updateTabCloseButtons();
    });
    connect(m_tabs->tabBar(), &QTabBar::tabMoved, this, [this]() { refreshDocuments(); });
    // Tabs with the find bar under them.
    auto *central = new QWidget(this);
    auto *layout = new QVBoxLayout(central);
    m_centralLayout = layout;
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    // Restricted-mode banner (R1), shown after the first blocked action.
    m_banner = new QWidget(central);
    m_banner->setObjectName(QStringLiteral("restrictedBanner"));
    m_banner->setAttribute(Qt::WA_StyledBackground);
    auto *bannerLayout = new QHBoxLayout(m_banner);
    bannerLayout->setContentsMargins(12, 6, 8, 6);
    m_bannerIcon = new QLabel(m_banner);
    m_bannerIcon->setObjectName(QStringLiteral("bannerIcon"));
    bannerLayout->addWidget(m_bannerIcon);
    auto *bannerText =
        new QLabel(tr("Restricted mode: this folder is not trusted, so Make, project commands and "
                      "programs from the folder are blocked."),
                   m_banner);
    bannerText->setWordWrap(true);
    auto *bannerTrust = new QPushButton(tr("Trust Folder…"), m_banner);
    auto *bannerClose = new QToolButton(m_banner);
    bannerClose->setIcon(themedIcon(QStringLiteral(":/lucide/x.svg")));
    bannerClose->setIconSize(QSize(14, 14));
    bannerClose->setAutoRaise(true);
    bannerClose->setToolTip(tr("Dismiss for this window"));
    bannerClose->setAccessibleName(tr("Dismiss for this window"));
    bannerLayout->addWidget(bannerText, 1);
    bannerLayout->addWidget(bannerTrust);
    bannerLayout->addWidget(bannerClose);
    m_banner->hide();
    connect(bannerTrust, &QPushButton::clicked, this, &MainWindow::trustFolder);
    // Dismissed for this window only; the trust chip keeps showing the state.
    connect(bannerClose, &QToolButton::clicked, this, [this]() {
        m_bannerDismissed = true;
        m_banner->hide();
    });
    layout->addWidget(m_banner);
    // Breadcrumb (v0.6.54): folder › file › symbol; a click lists symbols.
    m_breadcrumb = new QPushButton(central);
    m_breadcrumb->setObjectName(QStringLiteral("breadcrumb"));
    m_breadcrumb->setFlat(true);
    m_breadcrumb->setFocusPolicy(Qt::NoFocus);
    m_breadcrumb->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_breadcrumb->setToolTip(tr("Go to Symbol"));
    connect(m_breadcrumb, &QPushButton::clicked, this,
            [this]() { m_core.invokeCommand(QStringLiteral("search.goto_symbol")); });
    layout->addWidget(m_breadcrumb);
    m_splitter = new QSplitter(central);
    m_splitter->addWidget(m_tabs);
    layout->addWidget(m_splitter, 1);
    layout->addWidget(m_findBar);
    setCentralWidget(central);
    m_picker = new QuickPicker(this);
    m_toasts = new ToastStack(m_splitter);
    connect(m_findBar, &FindBar::findNext, this, [this]() { findInEditor(true); });
    connect(m_findBar, &FindBar::findPrevious, this, [this]() { findInEditor(false); });
    connect(m_findBar, &FindBar::replaceOne, this, &MainWindow::replaceOne);
    connect(m_findBar, &FindBar::replaceAll, this, &MainWindow::replaceAllInEditor);
    connect(m_findBar, &FindBar::closed, this, [this]() {
        hideCornerPicker();
        m_searchTimer->stop();
        clearSearchMarks();
        if (FernyEditor *editor = currentEditor()) {
            editor->setFocus();
        }
    });
    m_searchTimer = new QTimer(this);
    m_searchTimer->setSingleShot(true);
    m_searchTimer->setInterval(150);
    connect(m_searchTimer, &QTimer::timeout, this, &MainWindow::refreshSearch);
    m_findBar->installEventFilter(this);
    connect(m_findBar, &FindBar::floatingRequested, this, [this](bool floating) {
        m_core.setSetting(QStringLiteral("ui.find_bar_position"),
                          floating ? QStringLiteral("floating") : QStringLiteral("bottom"));
        placeFindBar();
    });
    connect(m_findBar, &FindBar::cornerDragStarted, this, [this]() { showCornerPicker(false); });
    connect(m_findBar, &FindBar::cornerPickRequested, this, [this]() { showCornerPicker(true); });
    connect(m_findBar, &FindBar::cornerDragFinished, this, [this](const QPoint &globalPos) {
        QWidget *zone = m_cornerPicker && m_cornerPicker->isVisible()
                            ? m_cornerPicker->childAt(m_cornerPicker->mapFromGlobal(globalPos))
                            : nullptr;
        const QString corner = zone ? zone->property("corner").toString() : QString();
        if (corner.isEmpty()) {
            hideCornerPicker();
        } else {
            chooseCorner(corner);
        }
    });
    connect(m_findBar, &FindBar::queryChanged, this, [this]() {
        m_searchJump = true;
        m_searchTimer->start();
    });
    updateFindBarHints();

    // Find in files results, a tab of the message window.
    m_results->setColumnCount(3);
    m_results->setHeaderLabels({tr("File"), tr("Line"), tr("Text")});
    m_results->setRootIsDecorated(false);
    m_results->header()->setStretchLastSection(true);
    connect(m_results, &QTreeWidget::itemActivated, this, &MainWindow::openFileHit);
    connect(&m_core, &FernyCore::findInFilesFinished, this, &MainWindow::showFindInFilesResults);
    resize(1100, 760);
    // Status bar fields, as in Geany: position, selection, indentation,
    // encoding, line ending, filetype, state.
    // v0.6.53: document state (read-only, modified, errors, warnings) on the
    // left; position and format on the right, then the trust chip, which is
    // never hidden.
    m_documentState->setTextFormat(Qt::PlainText);
    statusBar()->addWidget(m_documentState);
    for (QLabel *field :
         {m_position, m_selection, m_indentation, m_encoding, m_eol, m_filetype, m_trust}) {
        field->setTextFormat(Qt::PlainText);
        statusBar()->addPermanentWidget(field);
    }
    m_trust->setObjectName(QStringLiteral("trustChip"));
    createDocks();
    createMenus();
    createToolbar();
    setupUnifiedTitleBar();
    applyInterfaceTheme();
    // "Theme from System" follows the system appearance while Ferny runs.
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this]() {
        if (m_core.settingValue(QStringLiteral("ui.theme")) == QStringLiteral("system")) {
            applyInterfaceTheme();
        }
    });
    addTab(m_core.newDocument());
}

void MainWindow::applyInterfaceTheme() {
    const QString setting = m_core.settingValue(QStringLiteral("ui.theme"));
    if (!ferny::applyTheme(
            m_core, ferny::themeVariant(setting), m_core.settingValue(QStringLiteral("ui.accent")),
            m_core.settingValue(QStringLiteral("ui.high_contrast")) == QStringLiteral("true"),
            m_configDir)) {
        // Fail closed: the previous look stays.
        statusBar()->showMessage(tr("The interface theme could not be applied."));
    }
    const QString checkedId = QStringLiteral("view.theme_") + setting;
    for (QAction *action : findChildren<QAction *>()) {
        if (action->objectName().startsWith(QStringLiteral("view.theme_"))) {
            action->setChecked(action->objectName() == checkedId);
        }
    }
    // The banner's icon takes the theme's warning colour.
    if (m_bannerIcon) {
        m_bannerIcon->setPixmap(tintedPixmap(QStringLiteral(":/lucide/info.svg"), QSize(16, 16),
                                             themeColor(QStringLiteral("warning")),
                                             devicePixelRatioF()));
    }
    // The automatic scheme follows the theme.
    setColorScheme(m_scheme);
}

void MainWindow::setInterfaceTheme(const QString &setting) {
    if (m_core.setSetting(QStringLiteral("ui.theme"), setting)) {
        applyInterfaceTheme();
        saveSettings();
    }
}

QString MainWindow::effectiveScheme() const {
    if (m_scheme != QStringLiteral("auto")) {
        return m_scheme;
    }
    return ferny::activeThemeVariant() == QStringLiteral("dark") ? QStringLiteral("ferny-dark")
                                                                 : QStringLiteral("ferny-light");
}

void MainWindow::setAgentTrustFile(const QString &path) {
    m_agentTrustFile = path;
    m_agent->setTrustFile(path);
}

void MainWindow::trustAgentFolder() {
    const QString root = m_files->root();
    if (root.isEmpty()) {
        showMessage(tr("Open a folder in the Files sidebar first."));
        return;
    }
    if (QMessageBox::question(this, tr("Trust Folder"),
                              tr("Trust this folder so the agent can work in it? Trusted folders "
                                 "may run build commands and tools.")) != QMessageBox::Yes) {
        return;
    }
    if (m_core.trustFolder(root) != TrustStatus::Trusted) {
        showMessage(tr("The folder could not be trusted."));
        return;
    }
    // Reload the saved trust file so the panel sees the new folder.
    m_agent->setTrustFile(m_agentTrustFile);
    showMessage(tr("Folder trusted. Start the agent again."));
}

void MainWindow::createDocks() {
    // Sidebar: Documents and Files.
    m_sidebarDock = new QDockWidget(tr("Sidebar"), this);
    m_sidebarDock->setObjectName(QStringLiteral("sidebarDock"));
    m_sidebarDock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetClosable);
    m_sidebar = new QTabWidget(m_sidebarDock);
    m_sidebar->setDocumentMode(true);
    // Explorer (v0.6.53): open documents and the folder, each folding to
    // its header, on one page.
    auto *explorer = new QWidget(m_sidebar);
    auto *explorerColumn = new QVBoxLayout(explorer);
    explorerColumn->setContentsMargins(0, 0, 0, 0);
    explorerColumn->setSpacing(0);
    m_documents = new QListWidget(explorer);
    m_documents->setUniformItemSizes(true);
    m_documents->setFrameShape(QFrame::NoFrame);
    explorerSection(tr("Open Documents"), m_documents, explorerColumn);
    m_files = new FileBrowser(m_core, explorer);
    m_files->setShowHidden(m_core.settingValue(QStringLiteral("files.browser_show_hidden")) ==
                           QStringLiteral("true"));
    m_files->setRoot(QString());
    explorerSection(tr("Folder"), m_files, explorerColumn);
    m_sidebar->addTab(explorer, tr("Explorer"));
    // Symbols (H2.2): grouped by kind, rebuilt after edits settle.
    m_symbols = new QTreeWidget(m_sidebar);
    m_symbols->setHeaderHidden(true);
    m_symbols->setUniformRowHeights(true);
    m_sidebar->insertTab(1, m_symbols, tr("Symbols"));
    // Spell checking (H4.2c): half a second after typing.
    m_spellTimer = new QTimer(this);
    m_spellTimer->setSingleShot(true);
    m_spellTimer->setInterval(500);
    connect(m_spellTimer, &QTimer::timeout, this, &MainWindow::refreshSpelling);
    // Save Actions (H4.2a): autosave once a minute when enabled.
    auto *autosave = new QTimer(this);
    connect(autosave, &QTimer::timeout, this, &MainWindow::autosaveNow);
    autosave->start(60 * 1000);
    m_symbolsTimer = new QTimer(this);
    m_symbolsTimer->setSingleShot(true);
    m_symbolsTimer->setInterval(800);
    connect(m_symbolsTimer, &QTimer::timeout, this, &MainWindow::refreshSymbols);
    connect(m_symbolsTimer, &QTimer::timeout, this, [this]() {
        if (const FernyEditor *editor = currentEditor()) {
            m_core.lspChange(editor->documentId(), editor->utf8Text());
        }
    });
    // Language servers (H3.1a).
    connect(&m_core, &FernyCore::lspDiagnosticsChanged, this, &MainWindow::applyDiagnostics);
    connect(&m_core, &FernyCore::lspAnswer, this, &MainWindow::onLspAnswer);
    connect(&m_core, &FernyCore::lspServerStopped, this, [this](const QString &name, bool crashed) {
        if (crashed) {
            showMessage(tr("The language server %1 stopped.").arg(m_core.displayName(name)),
                        Severity::Error);
        }
    });
    connect(m_symbols, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
        const quint32 line = item->data(0, Qt::UserRole).toUInt();
        if (line > 0) {
            jumpTo(documentId(), line, 0);
        }
    });
    m_sidebarDock->setWidget(m_sidebar);
    slimDockHeader(m_sidebarDock);
    addDockWidget(Qt::LeftDockWidgetArea, m_sidebarDock);
    resizeDocks({m_sidebarDock}, {220}, Qt::Horizontal);
    connect(m_documents, &QListWidget::currentRowChanged, this, [this](int row) {
        const quint64 id = row >= 0 ? m_documents->item(row)->data(Qt::UserRole).toULongLong() : 0;
        for (int index = 0; index < m_tabs->count(); ++index) {
            if (id != 0 && editorAt(index)->documentId() == id) {
                m_tabs->setCurrentIndex(index);
            }
        }
    });
    // Git status of the shown folder (H4.2d): trusted folders only.
    connect(m_files, &FileBrowser::rootChanged, this,
            [this](const QString &root) { m_core.gitStatus(root); });
    connect(&m_core, &FernyCore::gitStatusReady, this,
            [this](const QString &, const QStringList &entries) {
                QHash<QString, QString> status;
                for (const QString &entry : entries) {
                    status.insert(entry.mid(2), entry.left(1));
                }
                m_files->setGitStatus(status);
            });
    connect(&m_core, &FernyCore::gitBlameReady, this,
            [this](const QString &path, const QStringList &lines) {
                if (lines.isEmpty()) {
                    statusBar()->showMessage(tr("Git has no history for this file."), 5000);
                    return;
                }
                m_results->clear();
                QList<QTreeWidgetItem *> items;
                for (const QString &line : lines) {
                    items.append(new QTreeWidgetItem({path, line.section(QLatin1Char('\t'), 0, 0),
                                                      line.section(QLatin1Char('\t'), 1)}));
                }
                m_results->addTopLevelItems(items);
                m_messageDock->show();
                m_messageWindow->showResults(
                    tr("Blame of %1").arg(m_core.displayName(QFileInfo(path).fileName())));
            });
    connect(m_files, &FileBrowser::fileActivated, this,
            [this](const QString &path) { openFile(path); });
    connect(m_files, &FileBrowser::currentFolderRequested, this, [this]() {
        const QString path = m_core.documentPath(documentId());
        m_files->setRoot(path.isEmpty() ? QString() : QFileInfo(path).absolutePath());
    });

    // Message window: Status, Messages, Find in Files, Scribble.
    m_messageDock = new QDockWidget(tr("Message Window"), this);
    m_messageDock->setObjectName(QStringLiteral("messageDock"));
    m_messageDock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetClosable);
    m_messageWindow = new MessageWindow(m_results, m_core.maxScribbleBytes(), m_messageDock);
    m_messageDock->setWidget(m_messageWindow);
    slimDockHeader(m_messageDock);
    addDockWidget(Qt::BottomDockWidgetArea, m_messageDock);
    resizeDocks({m_messageDock}, {160}, Qt::Vertical);
    connect(statusBar(), &QStatusBar::messageChanged, m_messageWindow,
            &MessageWindow::appendStatus);

    // Markdown preview (H4.2b): no scripts, no images, links opened only
    // when clicked and only for safe schemes.
    m_previewDock = new QDockWidget(tr("Markdown Preview"), this);
    m_previewDock->setObjectName(QStringLiteral("previewDock"));
    m_previewDock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetClosable);
    m_preview = new QTextBrowser(m_previewDock);
    m_preview->setOpenLinks(false);
    m_preview->setOpenExternalLinks(false);
    connect(m_preview, &QTextBrowser::anchorClicked, this, [](const QUrl &url) {
        const QString scheme = url.scheme().toLower();
        if (scheme == QStringLiteral("http") || scheme == QStringLiteral("https") ||
            scheme == QStringLiteral("mailto")) {
            QDesktopServices::openUrl(url);
        }
    });
    m_previewDock->setWidget(m_preview);
    slimDockHeader(m_previewDock);
    addDockWidget(Qt::RightDockWidgetArea, m_previewDock);
    m_previewDock->hide();

    m_agentDock = new QDockWidget(tr("Agent"), this);
    m_agentDock->setObjectName(QStringLiteral("agentDock"));
    m_agentDock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetClosable);
    m_agent = new AgentPanelWidget(m_agentDock);
    m_agentDock->setWidget(m_agent);
    slimDockHeader(m_agentDock);
    connect(m_agent, &ferny::AgentPanelWidget::trustRequested, this, &MainWindow::trustAgentFolder);
    addDockWidget(Qt::RightDockWidgetArea, m_agentDock);
    m_agentDock->hide();
    // The agent's session root is the Files root: the workspace it may touch.
    connect(m_files, &FileBrowser::rootChanged, m_agent, &AgentPanelWidget::setWorkspaceRoot);
    if (!m_files->root().isEmpty()) {
        m_agent->setWorkspaceRoot(m_files->root());
    }
    m_previewTimer = new QTimer(this);
    m_previewTimer->setSingleShot(true);
    m_previewTimer->setInterval(300);
    connect(m_previewTimer, &QTimer::timeout, this, &MainWindow::refreshPreview);
    // Only when shown: hiding also happens while the window is destroyed.
    connect(m_previewDock, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (visible) {
            refreshPreview();
        }
    });
}

void MainWindow::refreshPreview() {
    if (!m_previewDock || m_previewDock->isHidden()) {
        return;
    }
    const FernyEditor *editor = currentEditor();
    if (!editor || editor->filetypeId() != QStringLiteral("markdown")) {
        m_preview->setPlainText(tr("The preview shows Markdown documents."));
        return;
    }
    const QString html = m_core.markdownHtml(editor->utf8Text());
    if (html.isEmpty() && editor->length() > 0) {
        m_preview->setPlainText(tr("This document is too large to preview."));
    } else {
        m_preview->setHtml(html);
    }
}

QString MainWindow::previewText() const {
    return m_previewDock->isHidden() ? QString() : m_preview->toPlainText();
}

void MainWindow::showMessage(const QString &text, Severity severity) {
    m_messageWindow->appendMessage(text);
    statusBar()->showMessage(text);
    if (severity != Severity::Info && m_toasts) {
        m_toasts->push(text, severity == Severity::Error);
    }
}

QString MainWindow::smokeToast(const QString &text) {
    showMessage(text, Severity::Error);
    const bool mirrored = m_messageWindow->messagesText().contains(text);
    return QStringLiteral("count=%1 mirrored=%2")
        .arg(m_toasts->count())
        .arg(mirrored ? QStringLiteral("yes") : QStringLiteral("no"));
}

void MainWindow::refreshDocuments() {
    if (!m_documents) {
        return;
    }
    const QSignalBlocker blocker(m_documents);
    m_documents->clear();
    for (int index = 0; index < m_tabs->count(); ++index) {
        const FernyEditor *editor = editorAt(index);
        const QString path = m_core.documentPath(editor->documentId());
        const QString name =
            path.isEmpty() ? tr("Untitled") : m_core.displayName(QFileInfo(path).fileName());
        auto *item = new QListWidgetItem(editor->isModified() ? name + QStringLiteral(" ●") : name);
        item->setToolTip(path.isEmpty() ? QString() : m_core.displayName(path));
        item->setData(Qt::UserRole, QVariant::fromValue(editor->documentId()));
        m_documents->addItem(item);
    }
    m_documents->setCurrentRow(m_tabs->currentIndex());
}

void MainWindow::refreshSymbols() {
    if (!m_symbols) {
        return;
    }
    // The language server first (H4.2a); tree-sitter without one.
    FernyEditor *editor = currentEditor();
    m_symbolsToken = editor ? m_core.lspRequest(editor->documentId(), 8, editor->utf8Text(), 0) : 0;
    if (m_symbolsToken == 0) {
        showTreeSitterSymbols();
    }
}

void MainWindow::addSymbol(QHash<QString, QTreeWidgetItem *> &groups, const QString &kind,
                           const QString &name, int line) {
    QTreeWidgetItem *group = groups.value(kind);
    if (!group) {
        group = new QTreeWidgetItem(
            m_symbols, {QCoreApplication::translate("ferny::symbols", kind.toUtf8().constData())});
        group->setData(0, Qt::UserRole + 1, kind);
        group->setExpanded(true);
        groups.insert(kind, group);
    }
    auto *item = new QTreeWidgetItem(group, {name});
    item->setData(0, Qt::UserRole, line);
    item->setToolTip(0, tr("Line %1").arg(line));
}

void MainWindow::showTreeSitterSymbols() {
    m_symbols->clear();
    m_symbolsSource = QStringLiteral("tree-sitter");
    const FernyEditor *editor = currentEditor();
    const int count = editor ? m_core.extractSymbols(editor->filetypeId(), editor->utf8Text()) : -1;
    QHash<QString, QTreeWidgetItem *> groups;
    for (int i = 0; i < count; ++i) {
        addSymbol(groups, m_core.symbolKind(i), m_core.symbolName(i),
                  static_cast<int>(m_core.symbolLine(i)));
    }
}

QStringList MainWindow::symbolEntries() const {
    QStringList entries;
    for (int g = 0; g < m_symbols->topLevelItemCount(); ++g) {
        const QTreeWidgetItem *group = m_symbols->topLevelItem(g);
        for (int i = 0; i < group->childCount(); ++i) {
            entries.append(QStringLiteral("%1:%2:%3")
                               .arg(group->data(0, Qt::UserRole + 1).toString(),
                                    group->child(i)->text(0),
                                    group->child(i)->data(0, Qt::UserRole).toString()));
        }
    }
    return entries;
}

QStringList MainWindow::documentNames() const {
    QStringList names;
    for (int row = 0; row < m_documents->count(); ++row) {
        names.append(m_documents->item(row)->text());
    }
    return names;
}

QString MainWindow::trustChipState() const {
    return QStringLiteral("%1 visible=%2")
        .arg(m_trust->property("trusted").toBool() ? QStringLiteral("trusted")
                                                   : QStringLiteral("restricted"),
             m_trust->isHidden() ? QStringLiteral("no") : QStringLiteral("yes"));
}

QStringList MainWindow::statusFields() const {
    QStringList fields;
    for (const QLabel *field : {m_position, m_selection, m_indentation, m_encoding, m_eol,
                                m_filetype, m_documentState, m_trust}) {
        fields.append(field->text());
    }
    return fields;
}

// --- Menus and commands ----------------------------------------------------

void MainWindow::createMenus() {
    // Menus are data in the core's command registry; every action invokes
    // its command through the core. The recent-files submenu is dynamic and
    // built by the UI after "file.open".
    connect(&m_core, &FernyCore::commandRequested, this, &MainWindow::runUiCommand);
    const QStringList menuIds = m_core.menuIds();
    for (const QString &menuId : menuIds) {
        QMenu *menu = menuBar()->addMenu(translatedTitle(m_core.menuTitle(menuId)));
        const QStringList items = m_core.menuItems(menuId);
        for (const QString &commandId : items) {
            if (commandId.isEmpty()) {
                menu->addSeparator();
                continue;
            }
            QAction *action = menu->addAction(translatedTitle(m_core.commandTitle(commandId)));
            action->setObjectName(commandId);
            QList<QKeySequence> shortcuts;
            const QStringList keys = m_core.commandShortcuts(commandId);
            for (const QString &key : keys) {
                shortcuts.append(QKeySequence::fromString(key, QKeySequence::PortableText));
            }
            action->setShortcuts(shortcuts);
            // On macOS these roles move the entries to the application menu.
            if (commandId == QStringLiteral("app.quit")) {
                action->setMenuRole(QAction::QuitRole);
            } else if (commandId == QStringLiteral("help.about")) {
                action->setMenuRole(QAction::AboutRole);
            } else {
                action->setMenuRole(QAction::NoRole);
            }
            if (commandId == QStringLiteral("view.word_wrap") ||
                commandId == QStringLiteral("view.indent_guides")) {
                action->setCheckable(true);
                const QString key = commandId == QStringLiteral("view.word_wrap")
                                        ? QStringLiteral("editor.word_wrap")
                                        : QStringLiteral("editor.indent_guides");
                action->setChecked(m_core.settingValue(key) == QStringLiteral("true"));
            } else if (commandId == QStringLiteral("view.show_invisible") ||
                       commandId == QStringLiteral("view.auto_close")) {
                action->setCheckable(true);
                action->setChecked(commandId == QStringLiteral("view.show_invisible")
                                       ? m_showInvisible
                                       : m_autoClose);
            } else if (commandId == QStringLiteral("view.sidebar") ||
                       commandId == QStringLiteral("view.message_window")) {
                // Checked state follows the dock (closed with its button,
                // restored from the session).
                QDockWidget *dock =
                    commandId == QStringLiteral("view.sidebar") ? m_sidebarDock : m_messageDock;
                action->setCheckable(true);
                action->setChecked(true);
                connect(dock, &QDockWidget::visibilityChanged, action,
                        [action, dock]() { action->setChecked(!dock->isHidden()); });
            } else if (commandId == QStringLiteral("view.spell_check")) {
                action->setCheckable(true);
                action->setChecked(m_spellCheck);
            } else if (commandId == QStringLiteral("view.markdown_preview")) {
                action->setCheckable(true);
                connect(
                    m_previewDock, &QDockWidget::visibilityChanged, action,
                    [action, dock = m_previewDock]() { action->setChecked(!dock->isHidden()); });
            } else if (commandId == QStringLiteral("view.agent_panel")) {
                action->setCheckable(true);
                connect(m_agentDock, &QDockWidget::visibilityChanged, action,
                        [action, dock = m_agentDock]() { action->setChecked(!dock->isHidden()); });
            } else if (commandId.startsWith(QStringLiteral("view.theme_"))) {
                action->setCheckable(true);
                if (!m_themeGroup) {
                    m_themeGroup = new QActionGroup(this);
                }
                m_themeGroup->addAction(action);
            } else if (commandId == QStringLiteral("app.preferences")) {
                action->setMenuRole(QAction::PreferencesRole);
            }
            connect(action, &QAction::triggered, this, [this, commandId]() {
                if (!m_core.invokeCommand(commandId)) {
                    statusBar()->showMessage(tr("This command is not available."));
                }
            });
            m_commandIds.append(commandId);
            if (commandId == QStringLiteral("file.open")) {
                m_recentMenu = menu->addMenu(tr("Open &Recent"));
                connect(m_recentMenu, &QMenu::aboutToShow, this, &MainWindow::rebuildRecentMenu);
            }
        }
        // Dynamic submenus built by the UI from the core's catalog.
        if (menuId == QStringLiteral("view")) {
            menu->addSeparator();
            m_schemeMenu = menu->addMenu(tr("&Color Scheme"));
            auto *group = new QActionGroup(m_schemeMenu);
            QAction *automatic = m_schemeMenu->addAction(tr("Automatic (Follows the Theme)"));
            automatic->setCheckable(true);
            automatic->setData(QStringLiteral("auto"));
            group->addAction(automatic);
            connect(automatic, &QAction::triggered, this,
                    [this]() { setColorScheme(QStringLiteral("auto")); });
            m_schemeMenu->addSeparator();
            const QStringList schemes = m_core.colorSchemeIds();
            for (const QString &id : schemes) {
                QAction *action = m_schemeMenu->addAction(m_core.colorSchemeName(id));
                action->setCheckable(true);
                action->setData(id);
                group->addAction(action);
                connect(action, &QAction::triggered, this, [this, id]() { setColorScheme(id); });
            }
        } else if (menuId == QStringLiteral("document")) {
            m_filetypeMenu = menu->addMenu(tr("Set &Filetype"));
            QAction *plain = m_filetypeMenu->addAction(tr("Plain Text"));
            connect(plain, &QAction::triggered, this,
                    [this]() { setFiletype(currentEditor(), QString()); });
            m_filetypeMenu->addSeparator();
            const QStringList filetypes = m_core.filetypeIds();
            for (const QString &id : filetypes) {
                QAction *action = m_filetypeMenu->addAction(m_core.filetypeName(id));
                connect(action, &QAction::triggered, this,
                        [this, id]() { setFiletype(currentEditor(), id); });
            }
        }
    }
}

bool MainWindow::runCommand(const QString &commandId) {
    if (commandId.startsWith(QStringLiteral("plugin."))) {
        if (m_core.pluginCommandTitle(commandId).isEmpty()) {
            return false;
        }
        runPluginCommand(commandId);
        return true;
    }
    return m_core.invokeCommand(commandId);
}

void MainWindow::createToolbar() {
    m_toolbar = addToolBar(tr("Main Toolbar"));
    m_toolbar->setObjectName(QStringLiteral("mainToolbar"));
    m_toolbar->setMovable(false);
    m_toolbar->setFloatable(false);
    m_toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_toolbar->setIconSize(QSize(20, 20));
    m_toolbar->setAccessibleName(tr("Main Toolbar"));

    // These common, built-in actions are deliberately a fixed starter set.
    // Each must also be present in the core's command registry; unknown or
    // unavailable commands fail closed and are not exposed in the toolbar.
    const QList<QPair<QString, QString>> defaults = {
        // File group
        {QStringLiteral("file.new"), QStringLiteral(":/lucide/file-plus.svg")},
        {QStringLiteral("file.open"), QStringLiteral(":/lucide/folder-open.svg")},
        {QStringLiteral("file.save"), QStringLiteral(":/lucide/save.svg")},
        {QStringLiteral("file.save_all"), QStringLiteral(":/lucide/save-all.svg")},
        {},
        {QStringLiteral("file.print"), QStringLiteral(":/lucide/printer.svg")},
        {},
        // Edit group
        {QStringLiteral("edit.undo"), QStringLiteral(":/lucide/undo-2.svg")},
        {QStringLiteral("edit.redo"), QStringLiteral(":/lucide/redo-2.svg")},
        {QStringLiteral("edit.cut"), QStringLiteral(":/lucide/scissors.svg")},
        {QStringLiteral("edit.copy"), QStringLiteral(":/lucide/copy.svg")},
        {QStringLiteral("edit.paste"), QStringLiteral(":/lucide/clipboard.svg")},
        {},
        // Search group
        {QStringLiteral("search.find"), QStringLiteral(":/lucide/search.svg")},
        {QStringLiteral("search.find_next"), QStringLiteral(":/lucide/chevron-down.svg")},
        {QStringLiteral("search.find_previous"), QStringLiteral(":/lucide/chevron-up.svg")},
        {},
        // Build group
        {QStringLiteral("build.compile"), QStringLiteral(":/lucide/code.svg")},
        {QStringLiteral("build.build"), QStringLiteral(":/lucide/hammer.svg")},
        {QStringLiteral("build.execute"), QStringLiteral(":/lucide/play.svg")},
        {QStringLiteral("build.stop"), QStringLiteral(":/lucide/square.svg")},
        {},
        // Navigation group
        {QStringLiteral("view.navigate_back"), QStringLiteral(":/lucide/arrow-left.svg")},
        {QStringLiteral("view.navigate_forward"), QStringLiteral(":/lucide/arrow-right.svg")},
    };
    for (const auto &pair : defaults) {
        const QString commandId = pair.first;
        const QString iconPath = pair.second;
        if (commandId.isEmpty()) {
            m_toolbar->addSeparator();
            continue;
        }
        const QString title = m_core.commandTitle(commandId);
        if (title.isEmpty()) {
            continue;
        }
        QAction *action = m_toolbar->addAction(ferny::themedIcon(iconPath), QString());
        action->setObjectName(commandId);
        action->setToolTip(translatedTitle(title).remove(QLatin1Char('&')));
        action->setStatusTip(translatedTitle(title).remove(QLatin1Char('&')));
        action->setData(commandId);
        connect(action, &QAction::triggered, this, [this, commandId]() {
            if (!m_core.invokeCommand(commandId)) {
                statusBar()->showMessage(tr("This command is not available."));
            }
        });
        m_toolbarCommandIds.append(commandId);
    }
    // v0.6.55: a Quick Open field centred in the free space.
    const auto spacer = [this]() {
        auto *space = new QWidget(m_toolbar);
        space->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        space->setAttribute(Qt::WA_TransparentForMouseEvents);  // drags reach the toolbar
        m_toolbar->addWidget(space);
    };
    spacer();
    auto *quick = new QPushButton(ferny::themedIcon(QStringLiteral(":/lucide/search.svg")),
                                  QString(), m_toolbar);
    quick->setObjectName(QStringLiteral("quickOpenField"));
    const QStringList keys = m_core.commandShortcuts(QStringLiteral("app.quick_open"));
    const QString hint = keys.isEmpty()
                             ? QString()
                             : QKeySequence(keys.constFirst()).toString(QKeySequence::NativeText);
    quick->setText(tr("Quick Open") + (hint.isEmpty() ? QString() : QStringLiteral("   ") + hint));
    quick->setAccessibleName(tr("Quick Open"));
    quick->setToolTip(tr("Open documents, symbols, lines and commands"));
    quick->setFocusPolicy(Qt::NoFocus);
    quick->setMinimumWidth(240);
    connect(quick, &QPushButton::clicked, this, [this]() { quickOpen(QString()); });
    m_toolbar->addWidget(quick);
    spacer();
}

QString MainWindow::titleBarState() const {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    const bool unified = windowFlags().testFlag(Qt::ExpandedClientAreaHint);
#else
    const bool unified = false;
#endif
    // The toolbar must start below the title strip (the safe area).
    const int top = m_toolbar->mapTo(this, QPoint(0, 0)).y();
    return QStringLiteral("unified=%1 clear=%2")
        .arg(unified ? QStringLiteral("yes") : QStringLiteral("no"))
        .arg(top >= contentsMargins().top() ? QStringLiteral("yes") : QStringLiteral("no"));
}

void MainWindow::setupUnifiedTitleBar() {
    // v0.6.55, macOS only: the title bar loses its own background, so it
    // takes the theme's window colour and reads as one surface with the
    // toolbar. The contents stay below it (Qt keeps the safe area), so
    // nothing sits under the window buttons or the title. Other systems
    // and older Qt keep the native title bar.
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    if (m_core.settingValue(QStringLiteral("ui.unified_title_bar")) != QStringLiteral("true")) {
        return;
    }
    setWindowFlag(Qt::ExpandedClientAreaHint);
    setWindowFlag(Qt::NoTitleBarBackgroundHint);
    installEventFilter(this);  // the title strip is now ours: it moves the window
#endif
}

void MainWindow::refreshToolbarActions() {
    if (!m_toolbar) {
        return;
    }
    for (QAction *action : m_toolbar->actions()) {
        const QString commandId = action->data().toString();
        if (commandId == QStringLiteral("edit.undo") || commandId == QStringLiteral("edit.redo")) {
            const FernyEditor *editor = currentEditor();
            action->setEnabled(editor != nullptr && (commandId == QStringLiteral("edit.undo")
                                                         ? editor->send(SCI_CANUNDO) != 0
                                                         : editor->send(SCI_CANREDO) != 0));
        }
    }
}

bool MainWindow::toolbarIconOnly() const {
    return m_toolbar && m_toolbar->toolButtonStyle() == Qt::ToolButtonIconOnly;
}

bool MainWindow::toolbarIconsAvailable() const {
    if (!m_toolbar || m_toolbar->actions().isEmpty()) {
        return false;
    }
    // Command actions carry their id; widgets (spacers, Quick Open) do not.
    return std::all_of(
        m_toolbar->actions().cbegin(), m_toolbar->actions().cend(), [](const QAction *action) {
            return action->isSeparator() || action->data().isNull() || !action->icon().isNull();
        });
}

void MainWindow::applyEditingOptions(FernyEditor *editor) {
    editor->setAutoClose(m_autoClose);
    editor->setControlCharacterLabels(m_showInvisible ? m_core.controlCharacterLabels()
                                                      : QStringList());
    editor->applyDisplay(displayOptions());
    editor->setEditingOptions(editingOptions());
}

EditingOptions MainWindow::editingOptions() const {
    const auto flag = [this](const char *key, bool fallback) {
        const QString value = m_core.settingValue(QString::fromLatin1(key));
        return value.isEmpty() ? fallback : value == QStringLiteral("true");
    };
    EditingOptions options;
    options.autoIndent = flag("editor.auto_indent", true);
    options.tabIndents = flag("editor.tab_indents", true);
    options.backspaceUnindents = flag("editor.backspace_unindents", false);
    options.smartHome = flag("editor.smart_home", true);
    options.newlineStripsTrailing = flag("editor.newline_strips_trailing", false);
    options.autoCloseQuotes = flag("editor.auto_close_quotes", false);
    return options;
}

DisplayOptions MainWindow::displayOptions() const {
    const auto flag = [this](const char *key, bool fallback) {
        const QString value = m_core.settingValue(QString::fromLatin1(key));
        return value.isEmpty() ? fallback : value == QStringLiteral("true");
    };
    const QString virtualSpace = m_core.settingValue(QStringLiteral("editor.virtual_space"));
    const QString history = m_core.settingValue(QStringLiteral("editor.change_history"));
    DisplayOptions options;
    options.wordWrap = flag("editor.word_wrap", false);
    options.indentGuides = flag("editor.indent_guides", false);
    options.showEol = flag("editor.show_eol", false);
    options.markersMargin = flag("editor.markers_margin", true);
    options.folding = flag("editor.folding", true);
    options.scrollPastEnd = flag("editor.scroll_past_end", false);
    options.caretMarginLines =
        m_core.settingValue(QStringLiteral("editor.caret_margin_lines")).toInt();
    options.longLineBackground = m_core.settingValue(QStringLiteral("editor.long_line_style")) ==
                                 QStringLiteral("background");
    options.virtualSpace = virtualSpace == QStringLiteral("rectangular") ? VirtualSpace::Rectangular
                           : virtualSpace == QStringLiteral("everywhere") ? VirtualSpace::Always
                                                                          : VirtualSpace::Off;
    options.changeHistory = history == QStringLiteral("margin")      ? ChangeHistory::Margin
                            : history == QStringLiteral("indicator") ? ChangeHistory::Indicator
                                                                     : ChangeHistory::Off;
    return options;
}

void MainWindow::toggleDisplaySetting(const QString &key, const QString &commandId) {
    const bool on = m_core.settingValue(key) != QStringLiteral("true");
    m_core.setSetting(key, on ? QStringLiteral("true") : QStringLiteral("false"));
    if (QAction *action = findChild<QAction *>(commandId)) {
        action->setChecked(on);
    }
    for (int index = 0; index < m_tabs->count(); ++index) {
        applyEditingOptions(editorAt(index));
    }
    if (m_splitEditor) {
        applyEditingOptions(m_splitEditor);
    }
    saveSettings();
}

void MainWindow::saveSettings() {
    if (!m_settingsPath.isEmpty() && !m_core.saveSettings(m_settingsPath)) {
        statusBar()->showMessage(tr("The settings could not be saved."));
    }
}

void MainWindow::setConfigDir(const QString &dir) {
    m_configDir = dir;
    applyInterfaceTheme();  // the user's theme overrides live there (T25)
    m_spellCheck = m_core.settingValue(QStringLiteral("spell.enabled")) == QStringLiteral("true");
    if (m_spellCheck) {
        loadSpeller();
    }
}

void MainWindow::loadSpeller() {
    // The user's dictionaries first, then the system's read-only ones.
    QStringList folders;
    if (!m_configDir.isEmpty()) {
        folders << m_configDir + QStringLiteral("/dictionaries");
    }
    folders << QStringLiteral("/usr/share/hunspell") << QStringLiteral("/usr/share/myspell")
            << QDir::homePath() + QStringLiteral("/Library/Spelling");
    const QString language = m_core.settingValue(QStringLiteral("spell.language"));
    const QString personal = m_configDir.isEmpty()
                                 ? QString()
                                 : m_configDir + QStringLiteral("/dictionaries/personal.txt");
    if (m_core.spellLoad(language, folders, personal) != 0) {
        statusBar()->showMessage(
            tr("No usable spelling dictionary for %1.").arg(m_core.displayName(language)), 5000);
    }
}

QByteArray MainWindow::spellText(FernyEditor *editor) const {
    // Plain text and Markdown whole; code only in comments and strings
    // (Lexilla's style tags). Other bytes become spaces: offsets stay.
    QByteArray text = editor->utf8Text();
    const QString filetype = editor->filetypeId();
    if (filetype.isEmpty() || filetype == QStringLiteral("markdown")) {
        return text;
    }
    editor->send(SCI_COLOURISE, 0, -1);
    QHash<int, bool> checkable;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto style = static_cast<int>(editor->send(SCI_GETSTYLEAT, static_cast<uptr_t>(i)));
        auto it = checkable.find(style);
        if (it == checkable.end()) {
            const auto s = static_cast<uptr_t>(style);
            QByteArray tags(static_cast<qsizetype>(editor->send(SCI_TAGSOFSTYLE, s, 0)) + 1, '\0');
            editor->send(SCI_TAGSOFSTYLE, s, reinterpret_cast<sptr_t>(tags.data()));
            it = checkable.insert(style, tags.contains("comment") || tags.contains("string"));
        }
        if (!it.value()) {
            text[i] = ' ';
        }
    }
    return text;
}

void MainWindow::refreshSpelling() {
    FernyEditor *editor = currentEditor();
    if (!editor) {
        return;
    }
    editor->send(SCI_SETINDICATORCURRENT, kSpellIndicator);
    editor->send(SCI_INDICATORCLEARRANGE, 0, editor->length());
    m_misspelled = 0;
    if (!m_spellCheck) {
        return;
    }
    const QStringList ranges = m_core.spellMisspelled(spellText(editor));
    for (const QString &range : ranges) {
        const qint64 start = range.section(QLatin1Char(' '), 0, 0).toLongLong();
        const qint64 end = range.section(QLatin1Char(' '), 1, 1).toLongLong();
        editor->send(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(start), end - start);
    }
    m_misspelled = static_cast<int>(ranges.size());
}

int MainWindow::spellingCount() {
    refreshSpelling();
    return m_misspelled;
}

void MainWindow::showEditorMenu(FernyEditor *editor, const QPoint &pos) {
    QMenu menu(this);
    const auto at = editor->send(SCI_POSITIONFROMPOINTCLOSE, static_cast<uptr_t>(pos.x()), pos.y());
    if (m_spellCheck && at >= 0 &&
        editor->send(SCI_INDICATORVALUEAT, kSpellIndicator, static_cast<sptr_t>(at)) != 0) {
        const sptr_t start = editor->send(SCI_INDICATORSTART, kSpellIndicator, at);
        const sptr_t end = editor->send(SCI_INDICATOREND, kSpellIndicator, at);
        const QString word = editor->textRange(start, end);
        const QStringList suggestions = m_core.spellSuggest(word);
        for (const QString &suggestion : suggestions) {
            connect(menu.addAction(suggestion), &QAction::triggered, this,
                    [this, editor, start, end, suggestion]() {
                        const QByteArray utf8 = suggestion.toUtf8();
                        editor->send(SCI_SETTARGETRANGE, static_cast<uptr_t>(start), end);
                        editor->send(SCI_REPLACETARGET, static_cast<uptr_t>(utf8.size()),
                                     reinterpret_cast<sptr_t>(utf8.constData()));
                        refreshSpelling();
                    });
        }
        if (suggestions.isEmpty()) {
            menu.addAction(tr("(no suggestions)"))->setEnabled(false);
        }
        connect(menu.addAction(tr("Add to Dictionary")), &QAction::triggered, this, [this, word]() {
            if (!m_core.spellAdd(word)) {
                statusBar()->showMessage(tr("This word cannot be added."), 3000);
            }
            refreshSpelling();
        });
        menu.addSeparator();
    }
    // Scintilla's own menu is off: the same editing commands, translated.
    for (const QString &id :
         {QStringLiteral("edit.undo"), QStringLiteral("edit.redo"), QString(),
          QStringLiteral("edit.cut"), QStringLiteral("edit.copy"), QStringLiteral("edit.paste"),
          QString(), QStringLiteral("edit.select_all")}) {
        if (id.isEmpty()) {
            menu.addSeparator();
            continue;
        }
        QString title = translatedTitle(m_core.commandTitle(id));
        connect(menu.addAction(title), &QAction::triggered, this, [this, id]() { runCommand(id); });
    }
    menu.exec(editor->mapToGlobal(pos));
}

void MainWindow::applySettings() {
    if (m_findBar->isVisible()) {
        placeFindBar();
    }
    applyInterfaceTheme();
    m_scheme = m_core.settingValue(QStringLiteral("editor.color_scheme"));
    setShowInvisible(m_core.settingValue(QStringLiteral("editor.show_invisible")) ==
                     QStringLiteral("true"));
    setAutoClose(m_core.settingValue(QStringLiteral("editor.auto_close")) ==
                 QStringLiteral("true"));
    setColorScheme(m_scheme);
    for (int index = 0; index < m_tabs->count(); ++index) {
        applyEditingOptions(editorAt(index));
    }
    if (m_splitEditor) {
        applyEditingOptions(m_splitEditor);
    }
    m_files->setShowHidden(m_core.settingValue(QStringLiteral("files.browser_show_hidden")) ==
                           QStringLiteral("true"));
    // Preferences may have changed the dictionary or turned checking on.
    m_spellCheck = m_core.settingValue(QStringLiteral("spell.enabled")) == QStringLiteral("true");
    if (m_spellCheck) {
        loadSpeller();
    }
    refreshSpelling();
}

void MainWindow::showPreferences() {
    // Changes apply immediately (v0.6.52): every edit is saved and applied.
    PreferencesDialog dialog(m_core, this, m_configDir);
    connect(&dialog, &PreferencesDialog::editShortcutsRequested, this, &MainWindow::showShortcuts);
    connect(&dialog, &PreferencesDialog::settingChanged, this, [this]() {
        saveSettings();
        applySettings();
        refreshToolbarActions();
    });
    connect(&dialog, &PreferencesDialog::settingRejected, this, [this]() {
        statusBar()->showMessage(tr("Some values were not valid and were not changed."));
    });
    connect(&dialog, &PreferencesDialog::openFileRequested, this,
            [this](const QString &path) { openFile(path); });
    dialog.exec();
    updateStatus();  // a folder may have been revoked
}

void MainWindow::trustFolder() {
    const QString path = m_core.documentPath(documentId());
    QString folder = m_smokeTrustFolder;
    if (folder.isEmpty()) {
        if (path.isEmpty()) {
            showMessage(tr("Save the document first: only folders can be trusted."));
            return;
        }
        // The document's folder and its parents; the root is never offered.
        QStringList choices;
        for (QDir dir(QFileInfo(path).absolutePath()); !dir.isRoot(); dir.cdUp()) {
            choices.append(QDir::toNativeSeparators(dir.absolutePath()));
        }
        if (choices.isEmpty()) {
            showMessage(tr("The root folder cannot be trusted."));
            return;
        }
        bool ok = false;
        folder = QInputDialog::getItem(
            this, tr("Trust Folder"),
            tr("Trust this folder and everything in it? Trusted folders may run their build "
               "commands and tools."),
            choices, 0, false, &ok);
        if (!ok) {
            return;
        }
        if (QFileInfo(folder).canonicalFilePath() ==
                QFileInfo(QDir::homePath()).canonicalFilePath() &&
            QMessageBox::warning(this, tr("Trust Folder"),
                                 tr("Trusting your home folder trusts everything in it, including "
                                    "downloads. Trust it anyway?"),
                                 QMessageBox::Yes | QMessageBox::Cancel,
                                 QMessageBox::Cancel) != QMessageBox::Yes) {
            return;
        }
    }
    switch (m_core.trustFolder(folder)) {
        case TrustStatus::Trusted:
            statusBar()->showMessage(tr("Folder trusted."));
            m_banner->hide();
            updateStatus();
            for (int index = 0; index < m_tabs->count(); ++index) {
                lspSync(editorAt(index));
            }
            break;
        case TrustStatus::Root:
            showMessage(tr("The root folder cannot be trusted."));
            break;
        case TrustStatus::Full:
            showMessage(tr("Too many trusted folders; revoke some in Preferences."));
            break;
        case TrustStatus::NotAFolder:
        case TrustStatus::Failed:
        default:
            showMessage(tr("The folder could not be trusted."));
            break;
    }
    updateStatus();
}

void MainWindow::importGeany() {
    if (m_settingsPath.isEmpty()) {
        return;
    }
    const bool smoke = !m_smokeImportDirectory.isEmpty();
#ifdef Q_OS_WIN
    const QString start = QDir(qEnvironmentVariable("APPDATA")).filePath(QStringLiteral("geany"));
#else
    const QString start = QDir::home().filePath(QStringLiteral(".config/geany"));
#endif
    const QString dir = smoke ? m_smokeImportDirectory
                              : QFileDialog::getExistingDirectory(
                                    this, tr("Geany Configuration Folder"),
                                    QFileInfo::exists(start) ? start : QDir::homePath());
    if (dir.isEmpty()) {
        return;
    }
    const GeanyImportSummary summary = m_core.previewGeanyImport(dir);
    if (summary.settings + summary.keybindings + summary.files == 0 && !smoke) {
        QMessageBox::information(this, tr("Import Geany Settings"),
                                 tr("No Geany settings were found in that folder."));
        return;
    }
    // Preview first: nothing is written until the user agrees (T11).
    QMessageBox box(this);
    box.setWindowTitle(tr("Import Geany Settings"));
    box.setText(tr("Import %1 settings, %2 keyboard shortcuts and %3 filetype or colour "
                   "scheme files? Build commands are never imported.")
                    .arg(summary.settings)
                    .arg(summary.keybindings)
                    .arg(summary.files));
    if (summary.not_imported > 0) {
        box.setInformativeText(
            tr("%n item(s) cannot be imported (see details).", nullptr, summary.not_imported));
        box.setDetailedText(m_core.geanyImportNotImported().join(QLatin1Char('\n')));
    }
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Yes);
    if (!smoke && box.exec() != QMessageBox::Yes) {
        return;
    }
    const QStringList rejected = m_core.applyGeanyImport(QFileInfo(m_settingsPath).absolutePath());
    m_core.loadTemplates(QFileInfo(m_settingsPath).absolutePath());  // imported snippets
    const bool saved = m_core.saveSettings(m_settingsPath) &&
                       (m_keybindingsPath.isEmpty() || m_core.saveKeybindings(m_keybindingsPath));
    if (!saved) {
        statusBar()->showMessage(tr("The settings could not be saved."));
    }
    m_lastImportReport = QStringLiteral(
                             "settings=%1 keybindings=%2 files=%3 not_imported=%4 "
                             "rejected=%5 saved=%6")
                             .arg(summary.settings)
                             .arg(summary.keybindings)
                             .arg(summary.files)
                             .arg(summary.not_imported)
                             .arg(rejected.size())
                             .arg(saved ? QStringLiteral("yes") : QStringLiteral("no"));
    for (const QString &item : m_core.geanyImportNotImported()) {
        m_messageWindow->appendMessage(tr("Not imported from Geany: %1").arg(item));
    }
    applySettings();
    refreshShortcuts();
    for (int index = 0; index < m_tabs->count(); ++index) {
        applyHighlighting(editorAt(index));
    }
    statusBar()->showMessage(rejected.isEmpty()
                                 ? tr("Geany settings imported.")
                                 : tr("Geany settings imported; %n value(s) were not valid.",
                                      nullptr, static_cast<int>(rejected.size())));
}

void MainWindow::refreshShortcuts() {
    const auto actions = findChildren<QAction *>();
    for (QAction *action : actions) {
        if (!m_commandIds.contains(action->objectName())) {
            continue;
        }
        QList<QKeySequence> shortcuts;
        const QStringList keys = m_core.commandShortcuts(action->objectName());
        for (const QString &key : keys) {
            shortcuts.append(QKeySequence::fromString(key, QKeySequence::PortableText));
        }
        action->setShortcuts(shortcuts);
    }
    for (QAction *action : m_toolbar ? m_toolbar->actions() : QList<QAction *>()) {
        const QString commandId = action->data().toString();
        const QStringList keys = m_core.commandShortcuts(commandId);
        action->setShortcut(keys.isEmpty() ? QKeySequence()
                                           : QKeySequence::fromString(keys.constFirst(),
                                                                      QKeySequence::PortableText));
    }
    updateFindBarHints();
}

void MainWindow::showShortcuts() {
    ShortcutsDialog dialog(m_core, this);
    if (dialog.exec() == QDialog::Accepted) {
        if (!m_keybindingsPath.isEmpty() && !m_core.saveKeybindings(m_keybindingsPath)) {
            statusBar()->showMessage(tr("The keyboard shortcuts could not be saved."));
        }
    } else {
        // Cancelled: back to what is on disk.
        m_core.loadKeybindings(m_keybindingsPath);
    }
    refreshShortcuts();
}

void MainWindow::setShowInvisible(bool show) {
    m_showInvisible = show;
    m_core.setSetting(QStringLiteral("editor.show_invisible"),
                      show ? QStringLiteral("true") : QStringLiteral("false"));
    if (QAction *action = findChild<QAction *>(QStringLiteral("view.show_invisible"))) {
        action->setChecked(show);
    }
    for (int index = 0; index < m_tabs->count(); ++index) {
        applyEditingOptions(editorAt(index));
    }
    if (m_splitEditor) {
        applyEditingOptions(m_splitEditor);
    }
}

void MainWindow::setAutoClose(bool enabled) {
    m_autoClose = enabled;
    m_core.setSetting(QStringLiteral("editor.auto_close"),
                      enabled ? QStringLiteral("true") : QStringLiteral("false"));
    if (QAction *action = findChild<QAction *>(QStringLiteral("view.auto_close"))) {
        action->setChecked(enabled);
    }
    for (int index = 0; index < m_tabs->count(); ++index) {
        applyEditingOptions(editorAt(index));
    }
    if (m_splitEditor) {
        applyEditingOptions(m_splitEditor);
    }
}

void MainWindow::splitView(Qt::Orientation orientation) {
    if (!m_splitEditor) {
        m_splitEditor = new FernyEditor(m_splitter);
        m_splitter->addWidget(m_splitEditor);
        showInSplit(currentEditor());
    }
    m_splitter->setOrientation(orientation);
    const int half =
        (orientation == Qt::Horizontal ? m_splitter->width() : m_splitter->height()) / 2;
    m_splitter->setSizes({half, half});
}

void MainWindow::showInSplit(FernyEditor *source) {
    if (!m_splitEditor || !source) {
        return;
    }
    // One shared document: same text, undo and save point; own cursor.
    m_splitEditor->send(SCI_SETDOCPOINTER, 0, source->send(SCI_GETDOCPOINTER));
    m_splitEditor->setDocumentId(source->documentId());
    m_splitEditor->setFiletypeId(source->filetypeId());
    applyEditingOptions(m_splitEditor);
    applyHighlighting(m_splitEditor);
}

QString MainWindow::splitSummary() const {
    if (!m_splitEditor) {
        return QStringLiteral("none");
    }
    const FernyEditor *editor = currentEditor();
    const bool shared =
        editor && editor->send(SCI_GETDOCPOINTER) == m_splitEditor->send(SCI_GETDOCPOINTER);
    return QStringLiteral("%1 %2 shared=%3")
        .arg(m_splitter->orientation() == Qt::Horizontal ? QStringLiteral("side")
                                                         : QStringLiteral("stacked"),
             QFileInfo(m_core.documentPath(m_splitEditor->documentId())).fileName(),
             shared ? QStringLiteral("yes") : QStringLiteral("no"));
}

// Replaces the whole text as one undoable change, keeping the cursor.
// Declared in mainwindow_helpers.h (shared with mainwindow_lsp.cpp).
void replaceWholeText(FernyEditor *editor, const QByteArray &text) {
    const quint32 line = editor->cursorLine();
    const quint32 column = editor->cursorColumn();
    editor->send(SCI_BEGINUNDOACTION);
    editor->send(SCI_TARGETWHOLEDOCUMENT);
    editor->send(SCI_REPLACETARGET, static_cast<uptr_t>(text.size()),
                 reinterpret_cast<sptr_t>(text.constData()));
    editor->send(SCI_ENDUNDOACTION);
    editor->gotoPosition(line, column);
}

void MainWindow::applySaveTransforms(FernyEditor *editor) {
    // .editorconfig trim_trailing_whitespace / insert_final_newline, applied
    // in the editor as one undoable change so the buffer matches the disk.
    QByteArray changed;
    if (editor->send(SCI_GETREADONLY) ||
        !m_core.applySaveTransforms(editor->documentId(), editor->utf8Text(), changed)) {
        return;
    }
    replaceWholeText(editor, changed);
}

void MainWindow::runBeforeSave(FernyEditor *editor) {
    // Plugins' document.before_save (H3.3c): their text replaces the
    // buffer as one undo action; on failure the document saves unchanged.
    if (editor->isReadOnly() || !m_core.pluginHasProvider(QStringLiteral("before_save"), {})) {
        return;
    }
    const QStringList text =
        askPluginProvider(QStringLiteral("before_save"), editor,
                          static_cast<int>(editor->send(SCI_GETCURRENTPOS)), QString());
    if (!text.isEmpty() && text.first().toUtf8() != editor->utf8Text()) {
        replaceWholeText(editor, text.first().toUtf8());
    }
}

QStringList MainWindow::askPluginProvider(const QString &kind, FernyEditor *editor, int pos,
                                          const QString &word) {
    const auto upos = static_cast<uptr_t>(pos);
    const int line = static_cast<int>(editor->send(SCI_LINEFROMPOSITION, upos)) + 1;
    const int column = static_cast<int>(editor->send(SCI_GETCOLUMN, upos)) + 1;
    const QStringList actions =
        m_core.pluginProvide(kind, m_core.documentPath(editor->documentId()), editor->filetypeId(),
                             line, column, QString::fromUtf8(editor->utf8Text()), word);
    QStringList answers;
    for (qsizetype i = 0; i + 1 < actions.size(); i += 2) {
        if (actions.at(i) == QStringLiteral("item") || actions.at(i) == QStringLiteral("text")) {
            answers.append(actions.at(i + 1));
        }
    }
    applyPluginActions(actions, nullptr);
    return answers;
}

void MainWindow::toggleComment(FernyEditor *editor) {
    if (!editor || editor->send(SCI_GETREADONLY)) {
        return;
    }
    const QString filetype = editor->filetypeId();
    const bool done = editor->transformSelectedLines([&](const QString &text, QString &out) {
        return m_core.toggleComment(filetype, text, out);
    });
    if (!done) {
        statusBar()->showMessage(tr("This filetype has no comment characters."), 3000);
    }
}

bool MainWindow::jumpTo(quint64 id, quint32 line, quint32 column) {
    for (int index = 0; index < m_tabs->count(); ++index) {
        if (editorAt(index)->documentId() == id) {
            pushNavigation();
            m_tabs->setCurrentIndex(index);
            editorAt(index)->gotoPosition(line, column);
            editorAt(index)->setFocus();
            return true;
        }
    }
    return false;
}

void MainWindow::navigate(bool back) {
    QList<NavPosition> &from = back ? m_back : m_forward;
    QList<NavPosition> &to = back ? m_forward : m_back;
    const FernyEditor *current = currentEditor();
    while (!from.isEmpty() && current) {
        const NavPosition target = from.takeLast();
        for (int index = 0; index < m_tabs->count(); ++index) {
            if (editorAt(index)->documentId() == target.documentId) {
                to.append({current->documentId(), current->cursorLine(), current->cursorColumn()});
                m_tabs->setCurrentIndex(index);
                editorAt(index)->gotoPosition(target.line, target.column);
                editorAt(index)->setFocus();
                return;
            }
        }
        // That document was closed: try the next position.
    }
    statusBar()->showMessage(back ? tr("No earlier position.") : tr("No later position."), 3000);
}

int MainWindow::pickItem(const QString &title, const QStringList &items) {
    if (!m_smokeInput.isEmpty()) {
        for (int i = 0; i < items.size(); ++i) {
            if (items.at(i).contains(m_smokeInput, Qt::CaseInsensitive)) {
                return i;
            }
        }
        return -1;
    }
    // The quick picker over the editor (v0.6.54), filtering this list.
    int chosen = -1;
    m_picker->exec(m_tabs, QString(), title, [&items, &chosen](const QString &text) {
        QList<QuickItem> rows;
        for (int i = 0; i < items.size(); ++i) {
            if (items.at(i).contains(text, Qt::CaseInsensitive)) {
                rows.append({items.at(i), QString(), QString(), [&chosen, i]() { chosen = i; }});
            }
        }
        return rows;
    });
    return chosen;
}

QList<QuickItem> MainWindow::quickItems(const QString &text) {
    QList<QuickItem> rows;
    const QChar prefix = text.isEmpty() ? QChar() : text.at(0);
    const bool prefixed =
        prefix == QLatin1Char('>') || prefix == QLatin1Char('@') || prefix == QLatin1Char(':');
    const QString query = (prefixed ? text.mid(1) : text).trimmed();
    const auto matches = [&query](const QString &title) {
        return title.contains(query, Qt::CaseInsensitive);
    };
    FernyEditor *editor = currentEditor();
    if (prefix == QLatin1Char('>')) {
        for (const QString &id : m_core.commandIds()) {
            if (id == QStringLiteral("app.command_palette") ||
                id == QStringLiteral("app.quick_open")) {
                continue;
            }
            QString title = translatedTitle(m_core.commandTitle(id));
            title.remove(QLatin1Char('&'));
            if (!matches(title)) {
                continue;
            }
            const QStringList keys = m_core.commandShortcuts(id);
            const QString shortcut =
                keys.isEmpty() ? QString()
                               : QKeySequence::fromString(keys.first(), QKeySequence::PortableText)
                                     .toString(QKeySequence::NativeText);
            rows.append({title, QString(), shortcut, [this, id]() {
                             if (!m_core.invokeCommand(id)) {
                                 statusBar()->showMessage(tr("This command is not available."));
                             }
                         }});
        }
    } else if (prefix == QLatin1Char('@')) {
        const int count =
            editor ? m_core.extractSymbols(editor->filetypeId(), editor->utf8Text()) : -1;
        for (int i = 0; i < count; ++i) {
            const QString name = m_core.symbolName(i);
            const quint32 line = m_core.symbolLine(i);
            if (matches(name)) {
                const quint64 id = editor->documentId();
                rows.append({name, tr("line %1").arg(line), QString(),
                             [this, id, line]() { jumpTo(id, line, 0); }});
            }
        }
    } else if (prefix == QLatin1Char(':')) {
        bool ok = false;
        const quint32 line = query.toUInt(&ok);
        if (editor && ok && line > 0) {
            const quint64 id = editor->documentId();
            rows.append({tr("Go to line %1").arg(line), QString(), QString(),
                         [this, id, line]() { jumpTo(id, line, 0); }});
        }
    } else {
        for (int index = 0; index < m_tabs->count(); ++index) {
            const FernyEditor *tab = editorAt(index);
            const QString path = m_core.documentPath(tab->documentId());
            const QString name =
                path.isEmpty() ? tr("Untitled") : m_core.displayName(QFileInfo(path).fileName());
            if (matches(name)) {
                rows.append({name, path.isEmpty() ? QString() : m_core.displayName(path), QString(),
                             [this, index]() { m_tabs->setCurrentIndex(index); }});
            }
        }
    }
    return rows;
}

void MainWindow::quickOpen(const QString &prefix) {
    if (!m_smokeInput.isEmpty()) {
        // Smoke tests: the first row for the given input, as if Enter.
        const QList<QuickItem> rows = quickItems(prefix + m_smokeInput);
        if (!rows.isEmpty()) {
            rows.first().run();
        }
        return;
    }
    m_picker->exec(m_tabs, prefix, tr("Documents; > commands, @ symbols, : line"),
                   [this](const QString &text) { return quickItems(text); });
}

void MainWindow::gotoSymbol() {
    FernyEditor *editor = currentEditor();
    if (!editor || m_core.extractSymbols(editor->filetypeId(), editor->utf8Text()) <= 0) {
        statusBar()->showMessage(tr("No symbols in this document."), 3000);
        return;
    }
    quickOpen(QStringLiteral("@"));
}

void MainWindow::gotoDefinition() {
    FernyEditor *editor = currentEditor();
    if (editor) {
        // The language server first; tree-sitter if there is none or it
        // has no answer within 3 s.
        m_definitionToken = m_core.lspRequest(editor->documentId(), 4, editor->utf8Text(),
                                              static_cast<int>(editor->send(SCI_GETCURRENTPOS)));
        if (m_definitionToken != 0) {
            const qint64 token = m_definitionToken;
            QTimer::singleShot(3000, this, [this, token]() {
                if (m_definitionToken == token) {
                    m_definitionToken = 0;
                    gotoDefinitionLocal();
                }
            });
            return;
        }
    }
    gotoDefinitionLocal();
}

void MainWindow::gotoDefinitionLocal() {
    FernyEditor *current = currentEditor();
    const QString word = current ? current->wordAtCursor(false) : QString();
    if (word.isEmpty()) {
        return;
    }
    // The current document first, then the other open ones, in tab order.
    QList<FernyEditor *> editors{current};
    for (int index = 0; index < m_tabs->count(); ++index) {
        if (editorAt(index) != current) {
            editors.append(editorAt(index));
        }
    }
    for (FernyEditor *editor : editors) {
        const int count = m_core.extractSymbols(editor->filetypeId(), editor->utf8Text());
        for (int i = 0; i < count; ++i) {
            if (m_core.symbolName(i) == word) {
                jumpTo(editor->documentId(), m_core.symbolLine(i), 0);
                refreshSymbols();
                return;
            }
        }
    }
    refreshSymbols();
    statusBar()->showMessage(tr("No definition of %1 found.").arg(m_core.displayName(word)), 3000);
}

void MainWindow::completeWord() {
    FernyEditor *editor = currentEditor();
    m_pluginCompletions.clear();
    if (editor && m_completionToken == 0 &&
        m_core.pluginHasProvider(QStringLiteral("completion"), editor->filetypeId())) {
        m_pluginCompletions = askPluginProvider(QStringLiteral("completion"), editor,
                                                static_cast<int>(editor->send(SCI_GETCURRENTPOS)),
                                                editor->wordAtCursor(true));
    }
    if (editor && m_completionToken == 0) {
        // The language server first (H3.1b); the document's words if there
        // is none or no answer within 3 s.
        m_completionToken = m_core.lspRequest(editor->documentId(), 1, editor->utf8Text(),
                                              static_cast<int>(editor->send(SCI_GETCURRENTPOS)));
        if (m_completionToken != 0) {
            m_requestEditor = editor;
            m_requestPosition = static_cast<int>(editor->send(SCI_GETCURRENTPOS));
            m_completionPrefix = editor->wordAtCursor(true);
            const qint64 token = m_completionToken;
            QTimer::singleShot(3000, this, [this, token]() {
                if (m_completionToken == token) {
                    m_completionToken = 0;
                    completeWordFromDocument();
                }
            });
            return;
        }
    }
    completeWordFromDocument();
}

void MainWindow::completeWordFromDocument() {
    FernyEditor *editor = currentEditor();
    const QString prefix = editor ? editor->wordAtCursor(true) : QString();
    QStringList words = m_pluginCompletions;
    if (!prefix.isEmpty()) {
        for (const QString &word : m_core.completeWords(editor->utf8Text(), prefix)) {
            if (!words.contains(word)) {
                words.append(word);
            }
        }
    }
    if (words.isEmpty()) {
        statusBar()->showMessage(tr("No completions."), 3000);
        return;
    }
    editor->showCompletions(words, static_cast<int>(prefix.toUtf8().size()));
}

void MainWindow::showCommandPalette() {
    quickOpen(QStringLiteral(">"));
}

void MainWindow::setColorScheme(const QString &id) {
    // `auto` (the default) picks ferny-light or ferny-dark with the theme;
    // unknown ids fall back to it.
    const bool known = id == QStringLiteral("auto") || !m_core.colorSchemeName(id).isEmpty();
    m_scheme = known ? id : QStringLiteral("auto");
    m_core.setSetting(QStringLiteral("editor.color_scheme"), m_scheme);
    if (m_schemeMenu) {
        const auto actions = m_schemeMenu->actions();
        for (QAction *action : actions) {
            action->setChecked(action->data().toString() == m_scheme);
        }
    }
    for (int index = 0; index < m_tabs->count(); ++index) {
        applyHighlighting(editorAt(index));
        // Inline diagnostics take the new colours (and the inline setting).
        applyDiagnostics(editorAt(index)->documentId());
    }
    applyHighlighting(m_splitEditor);
}

void MainWindow::setFiletype(FernyEditor *editor, const QString &id) {
    if (editor) {
        editor->setFiletypeId(id);
        applyHighlighting(editor);
    }
}

void MainWindow::detectFiletype(FernyEditor *editor, const QByteArray &utf8) {
    // The first two lines (bounded) carry the shebang and Geany's
    // `-*- name -*-` modeline.
    const QByteArray head = utf8.left(512);
    const qsizetype first = head.indexOf('\n');
    const qsizetype second = first < 0 ? -1 : head.indexOf('\n', first + 1);
    const QString header = QString::fromUtf8(second < 0 ? head : head.left(second));
    const QString path = m_core.documentPath(editor->documentId());
    editor->setFiletypeId(m_core.detectFiletype(path, header));
    applyHighlighting(editor);
}

void MainWindow::applyHighlighting(FernyEditor *editor) {
    if (!editor) {
        return;
    }
    const bool large = m_core.documentInfo(editor->documentId()).large;
    const QString filetype = large ? QString() : editor->filetypeId();
    auto look = [](const StyleSpec &spec) {
        StyleLook style;
        style.style = static_cast<int>(spec.style);
        style.fore = spec.fore;
        style.back = spec.back;
        style.bold = spec.bold;
        style.italic = spec.italic;
        style.fillEol = spec.fill_eol;
        return style;
    };
    auto named = [&](const char *name) -> std::optional<StyleLook> {
        const StyleSpec spec = m_core.namedStyle(effectiveScheme(), QString::fromLatin1(name));
        return spec.found ? std::optional<StyleLook>(look(spec)) : std::nullopt;
    };

    editor->setFontSettings(m_core.settingValue(QStringLiteral("editor.font_family")),
                            m_core.settingValue(QStringLiteral("editor.font_size")).toInt());
    Highlighting h;
    h.lexer = m_core.filetypeLexer(filetype).toUtf8();
    const QStringList keywords = m_core.filetypeKeywords(filetype);
    for (const QString &words : keywords) {
        h.keywords.append(words.toUtf8());
    }
    const QStringList properties = m_core.filetypeProperties(filetype);
    for (qsizetype i = 0; i + 1 < properties.size(); i += 2) {
        h.properties.append({properties.at(i).toUtf8(), properties.at(i + 1).toUtf8()});
    }
    const int count = m_core.prepareStyles(filetype, effectiveScheme());
    h.defaults = look(m_core.preparedStyle(-1));
    for (int i = 0; i < count; ++i) {
        h.styles.append(look(m_core.preparedStyle(i)));
    }
    h.caret = named("caret");
    h.selection = named("selection");
    h.currentLine = named("current_line");
    h.lineNumbers = named("margin_line_number");
    h.foldMargin = named("margin_folding");
    h.braceGood = named("brace_good");
    h.braceBad = named("brace_bad");
    h.indentGuide = named("indent_guide");
    h.whiteSpace = named("white_space");
    editor->applyHighlighting(h);
    // Filetype defaults, then the project's .editorconfig (H1.3c).
    // .editorconfig, then the filetype, then the user's settings.
    const IndentSpec indent = m_core.filetypeIndent(filetype);
    const bool numbers =
        m_core.settingValue(QStringLiteral("editor.line_numbers")) == QStringLiteral("true");
    editor->send(SCI_SETMARGINWIDTHN, 0, numbers ? 48 : 0);
    const int edge = m_core.settingValue(QStringLiteral("editor.long_line_marker")).toInt();
    editor->send(SCI_SETEDGEMODE, edge > 0 ? EDGE_LINE : EDGE_NONE);
    editor->send(SCI_SETEDGECOLUMN, static_cast<uptr_t>(edge));
    const EditorConfigSpec config = m_core.editorConfig(editor->documentId());
    const int settingWidth = m_core.settingValue(QStringLiteral("editor.indent_width")).toInt();
    const bool settingTabs =
        m_core.settingValue(QStringLiteral("editor.indent_use_tabs")) == QStringLiteral("true");
    // .editorconfig, then the project (H2.5a), then the filetype, then
    // the user's settings.
    const IndentSpec project = m_core.projectIndent(m_core.documentPath(editor->documentId()));
    // Detection (M2) comes after the files and before the user's settings.
    const bool detect =
        m_core.settingValue(QStringLiteral("editor.detect_indent")) == QStringLiteral("true");
    const IndentSpec found = detect ? m_core.detectIndent(editor->utf8Text()) : IndentSpec{-1, -1};
    const int width = config.indent_size > 0 ? config.indent_size
                      : project.width > 0    ? project.width
                      : indent.width > 0     ? indent.width
                      : found.width > 0      ? found.width
                                             : settingWidth;
    const bool tabs = config.indent_style >= 0 ? config.indent_style == 1
                      : project.use_tabs >= 0  ? project.use_tabs == 1
                      : indent.use_tabs >= 0   ? indent.use_tabs == 1
                      : found.use_tabs >= 0    ? found.use_tabs == 1
                                               : settingTabs;
    editor->setIndentation(width, tabs);
    // Tab width: .editorconfig, then the setting (0 = the indentation width).
    const int settingTabWidth = m_core.settingValue(QStringLiteral("editor.tab_width")).toInt();
    const int tabWidth = config.tab_width > 0 ? config.tab_width : settingTabWidth;
    if (tabWidth > 0) {
        editor->send(SCI_SETTABWIDTH, static_cast<uptr_t>(tabWidth));
    }
}

void MainWindow::rebuildRecentMenu() {
    m_recentMenu->clear();
    const QStringList recent = m_core.recentFiles();
    for (const QString &path : recent) {
        QAction *action = m_recentMenu->addAction(QFileInfo(path).fileName());
        action->setToolTip(path);
        action->setStatusTip(path);
        connect(action, &QAction::triggered, this, [this, path]() { openFile(path); });
    }
    m_recentMenu->setEnabled(!recent.isEmpty());
}

void MainWindow::runUiCommand(const QString &commandId) {
    FernyEditor *editor = currentEditor();
    if (commandId == QStringLiteral("file.new")) {
        newDocument();
    } else if (commandId == QStringLiteral("file.open")) {
        openWithDialog();
    } else if (commandId == QStringLiteral("file.save")) {
        save(editor);
    } else if (commandId == QStringLiteral("file.save_all")) {
        saveAll();
    } else if (commandId == QStringLiteral("file.save_as")) {
        saveAs(editor);
    } else if (commandId == QStringLiteral("view.split_side")) {
        splitView(Qt::Horizontal);
    } else if (commandId == QStringLiteral("view.split_stacked")) {
        splitView(Qt::Vertical);
    } else if (commandId == QStringLiteral("view.split_current")) {
        showInSplit(editor);
    } else if (commandId == QStringLiteral("view.unsplit")) {
        delete m_splitEditor;
        m_splitEditor = nullptr;
    } else if (commandId == QStringLiteral("file.print") && editor) {
        QPrinter printer(QPrinter::HighResolution);
        printer.setDocName(documentTitle(editor));
        QPrintDialog dialog(&printer, this);
        if (dialog.exec() == QDialog::Accepted) {
            printDocument(editor, &printer, documentTitle(editor));
        }
    } else if (commandId.startsWith(QStringLiteral("file.export_")) && editor) {
        const QString kind = commandId.mid(12);
        const QString filter = kind == QStringLiteral("pdf")    ? tr("PDF files (*.pdf)")
                               : kind == QStringLiteral("html") ? tr("HTML files (*.html *.htm)")
                                                                : tr("LaTeX files (*.tex)");
        const QString suffix =
            kind == QStringLiteral("latex") ? QStringLiteral(".tex") : QLatin1Char('.') + kind;
        const QString path = m_core.documentPath(editor->documentId());
        const QString proposed = path.isEmpty() ? documentTitle(editor) + suffix
                                                : QFileInfo(path).path() + QLatin1Char('/') +
                                                      QFileInfo(path).completeBaseName() + suffix;
        // The dialog asks before replacing a file (T9).
        const QString target = QFileDialog::getSaveFileName(this, tr("Export"), proposed, filter);
        if (!target.isEmpty() && !exportCurrent(kind, target)) {
            showMessage(
                tr("Could not export to %1.").arg(m_core.displayName(QFileInfo(target).fileName())),
                Severity::Error);
        }
    } else if (commandId == QStringLiteral("file.reload")) {
        reload(editor, QString());
    } else if (commandId == QStringLiteral("file.reload_with_encoding")) {
        reloadWithEncoding();
    } else if (commandId == QStringLiteral("file.close")) {
        closeTab(m_tabs->currentIndex());
    } else if (commandId == QStringLiteral("file.close_others")) {
        closeAllTabs(editor);
    } else if (commandId == QStringLiteral("file.close_all")) {
        closeAllTabs(nullptr);
    } else if (commandId == QStringLiteral("file.reopen_closed")) {
        reopenClosedTab();
    } else if (commandId == QStringLiteral("edit.undo")) {
        editor->send(SCI_UNDO);
    } else if (commandId == QStringLiteral("edit.redo")) {
        editor->send(SCI_REDO);
    } else if (commandId == QStringLiteral("edit.cut")) {
        editor->send(SCI_CUT);
    } else if (commandId == QStringLiteral("edit.copy")) {
        editor->send(SCI_COPY);
    } else if (commandId == QStringLiteral("edit.paste")) {
        editor->send(SCI_PASTE);
    } else if (commandId == QStringLiteral("edit.select_all")) {
        editor->send(SCI_SELECTALL);
    } else if (commandId == QStringLiteral("edit.duplicate_line")) {
        editor->send(SCI_SELECTIONDUPLICATE);
    } else if (commandId == QStringLiteral("edit.delete_line")) {
        editor->send(SCI_LINEDELETE);
    } else if (commandId == QStringLiteral("edit.move_line_up")) {
        editor->send(SCI_MOVESELECTEDLINESUP);
    } else if (commandId == QStringLiteral("edit.move_line_down")) {
        editor->send(SCI_MOVESELECTEDLINESDOWN);
    } else if (commandId == QStringLiteral("edit.toggle_comment")) {
        toggleComment(editor);
    } else if (commandId == QStringLiteral("edit.toggle_marker")) {
        editor->toggleMarker();
    } else if (commandId == QStringLiteral("edit.next_marker")) {
        editor->gotoMarker(true);
    } else if (commandId == QStringLiteral("edit.previous_marker")) {
        editor->gotoMarker(false);
    } else if (commandId == QStringLiteral("view.show_invisible")) {
        setShowInvisible(!m_showInvisible);
    } else if (commandId == QStringLiteral("view.auto_close")) {
        setAutoClose(!m_autoClose);
    } else if (commandId == QStringLiteral("view.word_wrap")) {
        toggleDisplaySetting(QStringLiteral("editor.word_wrap"), commandId);
    } else if (commandId == QStringLiteral("view.indent_guides")) {
        toggleDisplaySetting(QStringLiteral("editor.indent_guides"), commandId);
    } else if (commandId == QStringLiteral("view.zoom_in")) {
        editor->zoomIn();
    } else if (commandId == QStringLiteral("view.zoom_out")) {
        editor->zoomOut();
    } else if (commandId == QStringLiteral("view.zoom_reset")) {
        editor->resetZoom();
    } else if (commandId.startsWith(QStringLiteral("view.theme_"))) {
        setInterfaceTheme(commandId.mid(11));
    } else if (commandId == QStringLiteral("search.goto_symbol")) {
        gotoSymbol();
    } else if (commandId == QStringLiteral("search.rename_symbol")) {
        renameSymbol();
    } else if (commandId == QStringLiteral("document.format")) {
        formatDocument();
    } else if (commandId == QStringLiteral("edit.mark_occurrences") && editor) {
        statusBar()->showMessage(tr("%n occurrence(s) marked.", nullptr, editor->markOccurrences()),
                                 5000);
    } else if (commandId == QStringLiteral("search.goto_workspace_symbol") && editor) {
        QString query = m_smokeInput;
        if (!m_smoke) {
            bool ok = false;
            query = QInputDialog::getText(this, tr("Go to Workspace Symbol"), tr("Symbol:"),
                                          QLineEdit::Normal, editor->wordAtCursor(false), &ok);
            if (!ok) {
                return;
            }
        }
        m_workspaceSymbolsToken =
            m_core.lspRequestWith(editor->documentId(), 9, editor->utf8Text(), 0, query.trimmed());
        if (m_workspaceSymbolsToken == 0) {
            statusBar()->showMessage(tr("No language server for this document."), 3000);
        }
    } else if (commandId == QStringLiteral("search.find_usages")) {
        findUsages();
    } else if (commandId == QStringLiteral("search.goto_definition")) {
        gotoDefinition();
    } else if (commandId == QStringLiteral("view.navigate_back")) {
        navigate(true);
    } else if (commandId == QStringLiteral("view.navigate_forward")) {
        navigate(false);
    } else if (commandId == QStringLiteral("edit.complete_word")) {
        completeWord();
    } else if (commandId == QStringLiteral("app.command_palette")) {
        showCommandPalette();
    } else if (commandId == QStringLiteral("app.quick_open")) {
        quickOpen(QString());
    } else if (commandId.startsWith(QStringLiteral("build.")) &&
               commandId != QStringLiteral("build.stop") &&
               commandId != QStringLiteral("build.set_commands")) {
        runBuild(commandId.mid(6));
    } else if (commandId == QStringLiteral("build.stop")) {
        if (buildRunning()) {
            m_process->kill();
        }
    } else if (commandId == QStringLiteral("build.set_commands")) {
        setBuildCommands();
    } else if (commandId == QStringLiteral("file.new_from_template")) {
        newFromTemplate();
    } else if (commandId == QStringLiteral("project.new")) {
        newProject();
    } else if (commandId == QStringLiteral("project.open")) {
        chooseProject();
    } else if (commandId == QStringLiteral("project.close")) {
        closeProject();
    } else if (commandId == QStringLiteral("project.edit")) {
        if (!m_core.projectRoot().isEmpty()) {
            openFile(QDir(m_core.projectRoot()).filePath(QStringLiteral(".ferny/project.toml")));
        }
    } else if (commandId == QStringLiteral("project.import_geany")) {
        importGeanyProject();
    } else if (commandId == QStringLiteral("document.trust_folder")) {
        trustFolder();
    } else if (commandId == QStringLiteral("file.import_geany")) {
        importGeany();
    } else if (commandId == QStringLiteral("view.sidebar")) {
        m_sidebarDock->setVisible(m_sidebarDock->isHidden());
    } else if (commandId == QStringLiteral("view.message_window")) {
        m_messageDock->setVisible(m_messageDock->isHidden());
    } else if (commandId == QStringLiteral("document.git_blame") && editor) {
        const QString path = m_core.documentPath(editor->documentId());
        if (path.isEmpty()) {
            statusBar()->showMessage(tr("Save the document first."), 3000);
        } else if (!m_core.gitBlame(path)) {
            statusBar()->showMessage(tr("Git needs a trusted folder and the git program."), 5000);
        }
    } else if (commandId == QStringLiteral("view.spell_check")) {
        m_spellCheck = !m_spellCheck;
        if (m_spellCheck) {
            loadSpeller();
        }
        if (QAction *action = findChild<QAction *>(QStringLiteral("view.spell_check"))) {
            action->setChecked(m_spellCheck);
        }
        refreshSpelling();
    } else if (commandId == QStringLiteral("view.markdown_preview")) {
        m_previewDock->setVisible(m_previewDock->isHidden());
        refreshPreview();
    } else if (commandId == QStringLiteral("view.agent_panel")) {
        m_agentDock->setVisible(m_agentDock->isHidden());
    } else if (commandId == QStringLiteral("app.preferences")) {
        showPreferences();
    } else if (commandId == QStringLiteral("app.keybindings")) {
        showShortcuts();
    } else if (commandId == QStringLiteral("search.find")) {
        openFindBar(false);
    } else if (commandId == QStringLiteral("search.replace")) {
        openFindBar(true);
    } else if (commandId == QStringLiteral("search.find_next")) {
        findInEditor(true);
    } else if (commandId == QStringLiteral("search.find_previous")) {
        findInEditor(false);
    } else if (commandId == QStringLiteral("search.replace_all")) {
        replaceAllInEditor();
    } else if (commandId == QStringLiteral("search.find_in_files")) {
        showFindInFilesDialog();
    } else if (commandId == QStringLiteral("search.goto_line")) {
        gotoLine();
    } else if (commandId == QStringLiteral("view.next_tab")) {
        cycleTab(1);
    } else if (commandId == QStringLiteral("view.previous_tab")) {
        cycleTab(-1);
    } else if (commandId == QStringLiteral("document.set_encoding")) {
        setEncoding();
    } else if (commandId == QStringLiteral("app.quit")) {
        close();
    } else if (commandId == QStringLiteral("help.about")) {
        showAbout();
    } else {
        statusBar()->showMessage(tr("This command is not available."));
    }
}

// --- Templates and snippets (H2.5b) --------------------------------------------

void MainWindow::newFromTemplate() {
    const QStringList names = m_core.fileTemplateNames();
    const int chosen = pickItem(tr("New from Template"), names);
    if (chosen < 0) {
        return;
    }
    const QDateTime now = QDateTime::currentDateTime();
    const QStringList dates{now.toString(QStringLiteral("yyyy")),
                            now.toString(QStringLiteral("yyyy-MM-dd")),
                            now.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))};
    QString filetype;
    const QString text = m_core.expandFileTemplate(names.at(chosen), dates, filetype);
    newDocument();
    FernyEditor *editor = currentEditor();
    if (!editor) {
        return;
    }
    editor->setUtf8Text(text.toUtf8());
    if (!filetype.isEmpty()) {
        setFiletype(editor, filetype);
    }
    updateTabLabel(editor);
}

bool MainWindow::expandSnippet(FernyEditor *editor) {
    const QString keyword = editor->wordAtCursor(true);
    if (keyword.isEmpty()) {
        return false;
    }
    const int eol = static_cast<int>(editor->send(SCI_GETEOLMODE));
    const QString eolText = eol == SC_EOL_CRLF ? QStringLiteral("\r\n")
                            : eol == SC_EOL_CR ? QStringLiteral("\r")
                                               : QStringLiteral("\n");
    const QString unit = editor->indentUsesTabs()
                             ? QStringLiteral("\t")
                             : QString(editor->indentWidth(), QLatin1Char(' '));
    QString text;
    int cursor = -1;
    if (!m_core.expandSnippet(editor->filetypeId(), keyword,
                              {editor->lineIndentation(), unit, eolText}, text, cursor)) {
        return false;
    }
    editor->replaceBeforeCursor(static_cast<int>(keyword.toUtf8().size()), text, cursor);
    return true;
}

// --- Labels ---------------------------------------------------------------------

void MainWindow::updateTabLabel(FernyEditor *editor) {
    const int index = m_tabs->indexOf(editor);
    if (index < 0) {
        return;
    }
    const QString path = m_core.documentPath(editor->documentId());
    const QString name = path.isEmpty() ? tr("Untitled") : QFileInfo(path).fileName();
    // A dot marks unsaved changes (v0.6.53); screen readers hear "modified".
    m_tabs->setTabText(index, editor->isModified() ? name + QStringLiteral(" ●") : name);
    m_tabs->tabBar()->setAccessibleTabName(
        index, editor->isModified() ? tr("%1, modified").arg(name) : name);
    m_tabs->setTabToolTip(index, path);
    refreshDocuments();
}

// The close button shows on the current tab and the one under the mouse.
// Qt's own button is replaced once by a holder widget with a right margin, so
// the red cancel icon does not touch the tab edge. The icon is not styled
// through QSS: a QSS rule on QTabBar::close-button without an image hides it.
void MainWindow::updateTabCloseButtons(int hovered) {
    constexpr int kEdgeMargin = 6;
    QTabBar *bar = m_tabs->tabBar();
    const auto side = static_cast<QTabBar::ButtonPosition>(
        bar->style()->styleHint(QStyle::SH_TabBar_CloseButtonPosition, nullptr, bar));
    for (int index = 0; index < bar->count(); ++index) {
        QWidget *holder = bar->tabButton(index, side);
        if (!holder || !holder->property("fernyClose").toBool()) {
            auto *box = new QWidget(bar);
            auto *layout = new QHBoxLayout(box);
            layout->setContentsMargins(0, 0, kEdgeMargin, 0);
            layout->setSpacing(0);
            auto *button = new QToolButton(box);
            button->setIcon(QIcon(QStringLiteral(":/material-symbols/cancel.svg")));
            button->setIconSize(QSize(14, 14));
            button->setAutoRaise(true);
            button->setFocusPolicy(Qt::NoFocus);
            button->setToolTip(tr("Close"));
            button->setAccessibleName(tr("Close tab"));
            layout->addWidget(button);
            box->setProperty("fernyClose", true);
            // Qt no longer closes the tab for us once its button is replaced.
            connect(button, &QToolButton::clicked, this, [this, bar, box, side]() {
                for (int i = 0; i < bar->count(); ++i) {
                    if (bar->tabButton(i, side) == box) {
                        closeTab(i);
                        return;
                    }
                }
            });
            bar->setTabButton(index, side, box);
            holder = box;
        }
        holder->setVisible(index == bar->currentIndex() || index == hovered);
    }
}

void MainWindow::updateTitle() {
    const FernyEditor *editor = currentEditor();
    if (!editor) {
        setWindowTitle(tr("Ferny"));
        return;
    }
    const QString path = m_core.documentPath(editor->documentId());
    const QString name = path.isEmpty() ? tr("Untitled") : QFileInfo(path).fileName();
    const QString marker = editor->isModified() ? QStringLiteral("*") : QString();
    const QString project = m_core.projectName();
    setWindowTitle(project.isEmpty()
                       ? tr("%1%2 — Ferny").arg(marker, name)
                       : tr("%1%2 — %3 — Ferny").arg(marker, name, m_core.displayName(project)));
}

void MainWindow::updateStatus() {
    const quint64 id = documentId();
    const DocumentInfo info = m_core.documentInfo(id);
    QString encoding = m_core.documentEncoding(id);
    if (info.bom) {
        encoding += tr(" (BOM)");
    }
    m_encoding->setText(encoding);
    m_eol->setText(eolName(info.eol));
    const FernyEditor *editor = currentEditor();
    if (editor) {
        const QString filetype = editor->filetypeId();
        m_filetype->setText(filetype.isEmpty() ? tr("Plain Text") : m_core.filetypeName(filetype));
        m_indentation->setText(editor->indentUsesTabs()
                                   ? tr("Tabs: %1").arg(editor->indentWidth())
                                   : tr("Spaces: %1").arg(editor->indentWidth()));
    }
    QStringList state;
    if (info.read_only != ReadOnlyState::Writable) {
        state.append(tr("Read-only"));
    }
    if (editor && editor->isModified()) {
        state.append(tr("Modified"));
    }
    if (editor) {
        int errors = 0;
        int warnings = 0;
        for (const DiagnosticMark &mark : m_diagnostics.value(editor->documentId())) {
            (mark.severity == 1 ? errors : warnings) += mark.severity <= 2 ? 1 : 0;
        }
        if (errors > 0) {
            state.append(tr("%n error(s)", nullptr, errors));
        }
        if (warnings > 0) {
            state.append(tr("%n warning(s)", nullptr, warnings));
        }
    }
    m_documentState->setText(state.join(QStringLiteral(" · ")));
    m_documentState->setVisible(!state.isEmpty());
    refreshSymbols();
    // Workspace trust (H2.1): the folder of the document decides.
    const QString path = m_core.documentPath(id);
    const bool trusted = !path.isEmpty() && m_core.isTrusted(QFileInfo(path).absolutePath());
    m_trust->setText(trusted ? tr("Trusted") : tr("Restricted"));
    if (m_trust->property("trusted").toBool() != trusted ||
        !m_trust->property("trusted").isValid()) {
        m_trust->setProperty("trusted", trusted);
        m_trust->style()->unpolish(m_trust);  // the chip's colour follows the property
        m_trust->style()->polish(m_trust);
    }
    m_trust->setToolTip(trusted ? tr("This folder is trusted.")
                                : tr("Restricted mode: nothing from this folder is run. "
                                     "Document → Trust Folder… to trust it."));
    updateCursorStatus();
}

void MainWindow::updateCursorStatus() {
    const FernyEditor *editor = currentEditor();
    if (!editor) {
        return;
    }
    m_position->setText(tr("Line %1/%2, Col %3")
                            .arg(editor->cursorLine())
                            .arg(editor->lineCount())
                            .arg(editor->cursorColumn()));
    m_selection->setText(tr("Sel %1").arg(editor->selectedCharacters()));
    updateBreadcrumb();
}

void MainWindow::updateBreadcrumb() {
    const FernyEditor *editor = currentEditor();
    if (!editor || !m_breadcrumb) {
        return;
    }
    const QString path = m_core.documentPath(editor->documentId());
    QStringList parts;
    if (path.isEmpty()) {
        parts.append(tr("Untitled"));
    } else {
        const QFileInfo info(path);
        parts.append(m_core.displayName(info.dir().dirName()));
        parts.append(m_core.displayName(info.fileName()));
    }
    // The innermost symbol that starts at or above the cursor.
    const int cursorLine = editor->cursorLine();
    int best = 0;
    QString symbol;
    for (int g = 0; g < m_symbols->topLevelItemCount(); ++g) {
        const QTreeWidgetItem *group = m_symbols->topLevelItem(g);
        for (int i = 0; i < group->childCount(); ++i) {
            const int line = group->child(i)->data(0, Qt::UserRole).toInt();
            if (line <= cursorLine && line >= best) {
                best = line;
                symbol = group->child(i)->text(0);
            }
        }
    }
    if (!symbol.isEmpty()) {
        parts.append(symbol);
    }
    m_breadcrumb->setText(parts.join(QStringLiteral("  ›  ")));
}

void MainWindow::showAbout() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("About Ferny"));

    auto *layout = new QVBoxLayout(&dialog);
    auto *header = new QHBoxLayout();
    auto *logo = new QLabel(&dialog);
    logo->setPixmap(QPixmap(QStringLiteral(":/ferny-logo-removebg-preview.png"))
                        .scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    header->addWidget(logo, 0, Qt::AlignTop);

    auto *title = new QLabel(&dialog);
    title->setTextFormat(Qt::PlainText);
    title->setText(tr("Ferny %1\nQt %2 · Commit %3")
                       .arg(m_core.version(), QString::fromLatin1(qVersion()),
                            QStringLiteral(FERNY_GIT_COMMIT)));
    header->addWidget(title, 1, Qt::AlignVCenter);
    layout->addLayout(header);

    // Links are whitelisted: only the project's own web and mail addresses,
    // plus the Geany and Lucide references, are handed to the desktop.
    auto *aboutText = new QTextBrowser(&dialog);
    aboutText->setOpenLinks(false);
    aboutText->setOpenExternalLinks(false);
    aboutText->setMinimumWidth(460);
    aboutText->setHtml(
        tr("A programmer's editor based on the Geany project.<br>"
           "<a href='https://www.geany.org/'>Geany</a><br><br>"
           "Author: <a href='https://www.FErArg.com/'>www.FErArg.com</a><br>"
           "Contact: <a href='mailto:Info@FErArg.com'>Info@FErArg.com</a><br><br>"
           "Toolbar icons by <a href='https://lucide.dev/'>Lucide</a> "
           "(ISC License).<br><br>"
           "Licensed under the GNU General Public License, version 2 or later."));
    connect(aboutText, &QTextBrowser::anchorClicked, this, [](const QUrl &url) {
        const bool isWeb = url.scheme() == QStringLiteral("https") && url.userInfo().isEmpty() &&
                           url.port(-1) == -1 &&
                           (url.path().isEmpty() || url.path() == QStringLiteral("/")) &&
                           url.query().isEmpty() && url.fragment().isEmpty() &&
                           (url.host() == QStringLiteral("www.geany.org") ||
                            url.host() == QStringLiteral("geany.org") ||
                            url.host() == QStringLiteral("www.ferarg.com") ||
                            url.host() == QStringLiteral("ferarg.com") ||
                            url.host() == QStringLiteral("lucide.dev"));
        const bool isContact =
            url.scheme() == QStringLiteral("mailto") && url.query().isEmpty() &&
            url.path().compare(QStringLiteral("Info@FErArg.com"), Qt::CaseInsensitive) == 0;
        if (isWeb || isContact) {
            QDesktopServices::openUrl(url);
        }
    });
    layout->addWidget(aboutText);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    dialog.exec();
}

// --- Messages --------------------------------------------------------------------

const char *MainWindow::statusName(LoadStatus status) {
    switch (status) {
        case LoadStatus::Ok:
            return "ok";
        case LoadStatus::NotFound:
            return "not-found";
        case LoadStatus::PermissionDenied:
            return "permission-denied";
        case LoadStatus::NotAFile:
            return "not-a-file";
        case LoadStatus::TooLarge:
            return "too-large";
        case LoadStatus::Binary:
            return "binary";
        case LoadStatus::UnknownEncoding:
            return "unknown-encoding";
        case LoadStatus::UnknownDocument:
            return "unknown-document";
        case LoadStatus::IoError:
            return "io-error";
    }
    return "unknown";
}

const char *MainWindow::statusName(SaveStatus status) {
    switch (status) {
        case SaveStatus::Ok:
            return "ok";
        case SaveStatus::NoPath:
            return "no-path";
        case SaveStatus::ReadOnly:
            return "read-only";
        case SaveStatus::Unencodable:
            return "unencodable";
        case SaveStatus::ModifiedExternally:
            return "modified-externally";
        case SaveStatus::NotFound:
            return "not-found";
        case SaveStatus::PermissionDenied:
            return "permission-denied";
        case SaveStatus::NotAFile:
            return "not-a-file";
        case SaveStatus::UnknownDocument:
            return "unknown-document";
        case SaveStatus::IoError:
            return "io-error";
    }
    return "unknown";
}

QString MainWindow::loadMessage(LoadStatus status) {
    switch (status) {
        case LoadStatus::Ok:
            return {};
        case LoadStatus::NotFound:
            return tr("The file does not exist.");
        case LoadStatus::PermissionDenied:
            return tr("You do not have permission to read the file.");
        case LoadStatus::NotAFile:
            return tr("Only regular files can be opened.");
        case LoadStatus::TooLarge:
            return tr("The file is too large to open.");
        case LoadStatus::Binary:
            return tr("The file looks binary and was not opened.");
        case LoadStatus::UnknownEncoding:
            return tr("That encoding is not supported.");
        case LoadStatus::UnknownDocument:
        case LoadStatus::IoError:
            return tr("The file could not be read.");
    }
    return tr("The file could not be read.");
}

QString MainWindow::saveMessage(SaveStatus status) {
    switch (status) {
        case SaveStatus::Ok:
            return {};
        case SaveStatus::NoPath:
            return tr("Choose where to save the document.");
        case SaveStatus::ReadOnly:
            return tr("The document is read-only. Use Save As to write a copy.");
        case SaveStatus::Unencodable:
            return tr(
                "The text contains characters the encoding cannot represent. "
                "Set another encoding (for example UTF-8) and save again.");
        case SaveStatus::ModifiedExternally:
            return tr("The file was changed by another program and was not overwritten.");
        case SaveStatus::NotFound:
            return tr("The folder or link target does not exist.");
        case SaveStatus::PermissionDenied:
            return tr("You do not have permission to write the file.");
        case SaveStatus::NotAFile:
            return tr("Only regular files can be written.");
        case SaveStatus::UnknownDocument:
        case SaveStatus::IoError:
            return tr("The file could not be saved.");
    }
    return tr("The file could not be saved.");
}

}  // namespace ferny
