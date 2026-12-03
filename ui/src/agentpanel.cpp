#include "agentpanel.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextCursor>
#include <QVBoxLayout>

namespace ferny {

namespace {
// Codes from crates/ferny-bridge/src/agent_object.rs.
constexpr int kStateIdle = 0;
constexpr int kStateStarting = 1;
constexpr int kStateReady = 2;
constexpr int kStateFailed = 3;
}  // namespace

AgentPanelWidget::AgentPanelWidget(QWidget *parent) : QWidget(parent) {
    m_state = new QLabel(this);
    m_state->setTextFormat(Qt::PlainText);

    m_program = new QLineEdit(this);
    m_program->setPlaceholderText(tr("Absolute path to the agent program"));
    m_start = new QPushButton(tr("Start agent"), this);
    m_stop = new QPushButton(tr("Stop agent"), this);
    m_browse = new QPushButton(tr("Browse…"), this);
    m_trust = new QPushButton(tr("Trust this folder"), this);
    m_trust->hide();
    // Start from a detected agent when one is installed in a usual place.
    m_args = new QLineEdit(this);
    m_args->setPlaceholderText(tr("Arguments, separated by spaces (OpenCode: acp)"));
    const QString detected = detectProgram();
    m_program->setText(detected);
    // OpenCode only speaks ACP when started with the acp argument.
    if (QFileInfo(detected).fileName() == QLatin1String("opencode")) {
        m_args->setText(QStringLiteral("acp"));
    }

    m_status = new QLabel(this);
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);

    m_prompt = new QLineEdit(this);
    m_prompt->setPlaceholderText(tr("Ask the agent about this workspace"));
    m_send = new QPushButton(tr("Send"), this);

    m_transcript = new QPlainTextEdit(this);
    m_transcript->setReadOnly(true);
    m_transcript->setPlaceholderText(tr("The agent's replies appear here."));
    // Bounded: the oldest lines go first.
    m_transcript->setMaximumBlockCount(2000);

    m_context = new QLabel(this);
    m_context->setTextFormat(Qt::PlainText);
    m_addFile = new QPushButton(tr("Add file…"), this);
    m_clearContext = new QPushButton(tr("Clear context"), this);

    m_badge = new QLabel(this);
    m_badge->setTextFormat(Qt::PlainText);
    m_badge->setWordWrap(true);
    m_badge->hide();

    m_diff = new QPlainTextEdit(this);
    m_diff->setReadOnly(true);
    m_diff->setMaximumHeight(160);

    m_request = new QLabel(this);
    m_request->setTextFormat(Qt::PlainText);
    m_request->setWordWrap(true);

    m_allow = new QPushButton(tr("Allow once"), this);
    m_reject = new QPushButton(tr("Reject"), this);
    m_reject->setDefault(true);
    m_reject->setAutoDefault(true);

    auto *agentRow = new QHBoxLayout;
    agentRow->addWidget(m_program, 1);
    agentRow->addWidget(m_args, 1);
    agentRow->addWidget(m_start);
    agentRow->addWidget(m_browse);
    agentRow->addWidget(m_stop);
    agentRow->addWidget(m_trust);

    auto *promptRow = new QHBoxLayout;
    promptRow->addWidget(m_prompt, 1);
    promptRow->addWidget(m_send);

    auto *decision = new QHBoxLayout;
    decision->addStretch(1);
    decision->addWidget(m_allow);
    decision->addWidget(m_reject);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_state);
    layout->addLayout(agentRow);
    layout->addWidget(m_status);
    layout->addLayout(promptRow);
    auto *contextRow = new QHBoxLayout;
    contextRow->addWidget(m_context, 1);
    contextRow->addWidget(m_addFile);
    contextRow->addWidget(m_clearContext);

    layout->addWidget(m_transcript, 1);
    layout->addLayout(contextRow);
    layout->addWidget(m_badge);
    layout->addWidget(m_request);
    layout->addWidget(m_diff);
    layout->addLayout(decision);
    layout->addStretch(1);

    connect(m_start, &QPushButton::clicked, this, &AgentPanelWidget::startAgent);
    connect(m_stop, &QPushButton::clicked, this, &AgentPanelWidget::stopAgent);
    connect(m_send, &QPushButton::clicked, this, &AgentPanelWidget::sendPrompt);
    connect(m_browse, &QPushButton::clicked, this, &AgentPanelWidget::browseProgram);
    connect(m_trust, &QPushButton::clicked, this, &AgentPanelWidget::trustRequested);
    connect(m_addFile, &QPushButton::clicked, this, &AgentPanelWidget::addFile);
    connect(m_clearContext, &QPushButton::clicked, this, [this]() {
        m_panel.clearContext();
        refresh();
    });
    connect(m_prompt, &QLineEdit::returnPressed, this, &AgentPanelWidget::sendPrompt);
    connect(m_allow, &QPushButton::clicked, this, [this]() {
        m_panel.answerPermission(true);
        refresh();
    });
    connect(m_reject, &QPushButton::clicked, this, [this]() {
        m_panel.answerPermission(false);
        refresh();
    });
    connect(&m_panel, &AgentPanel::stateChanged, this, [this](int) { refresh(); });
    connect(&m_panel, &AgentPanel::permissionAsked, this, [this](const QString &) { refresh(); });
    connect(&m_panel, &AgentPanel::agentText, this, [this](const QString &text) {
        m_transcript->moveCursor(QTextCursor::End);
        m_transcript->insertPlainText(text);
    });
    connect(&m_panel, &AgentPanel::unapprovedChange, this, [this](const QString &path) {
        m_badge->setText(tr("Changed without your approval: %1").arg(path));
        m_badge->show();
    });

    refresh();
}

void AgentPanelWidget::setWorkspaceRoot(const QString &root) {
    m_root = root;
    m_panel.setRoot(root);
}

void AgentPanelWidget::setTrustFile(const QString &path) {
    if (!m_panel.loadTrust(path)) {
        m_status->setText(tr("The trust file is invalid; no workspace is trusted."));
    }
}

void AgentPanelWidget::startAgent() {
    const QString program = m_program->text().trimmed();
    if (program.isEmpty()) {
        m_status->setText(tr("Enter the agent program path."));
        return;
    }
    // The launch gate runs in the core: trust, absolute path, executable.
    if (!m_panel.start(program, m_args->text().trimmed())) {
        showStartError(m_panel.startError());
    } else {
        m_status->clear();
    }
    refresh();
}

void AgentPanelWidget::showStartError(int code) {
    // Codes from agent_object.rs (startError).
    switch (code) {
        case 1:
            m_status->setText(tr("This agent is disabled."));
            break;
        case 2:
            m_status->setText(
                tr("This folder is not trusted yet. Trust it so the agent can work here."));
            break;
        case 3:
        case 4:
            m_status->setText(tr("Choose the agent program with Browse…"));
            break;
        case 5:
            m_status->setText(tr("That file is not an executable program."));
            break;
        case 6:
            m_status->setText(tr("Open a folder in the Files sidebar first."));
            break;
        default:
            m_status->setText(tr("The agent cannot start in this workspace."));
            break;
    }
}

void AgentPanelWidget::browseProgram() {
    const QString path =
        QFileDialog::getOpenFileName(this, tr("Choose the agent program"), QDir::homePath());
    if (!path.isEmpty()) {
        m_program->setText(path);
    }
}

QString AgentPanelWidget::detectProgram() const {
    // Usual install places of the agents Ferny knows; the first one that exists wins.
    const QString home = QDir::homePath();
    const QStringList names = {QStringLiteral("claude-agent-acp"), QStringLiteral("codex-acp"),
                               QStringLiteral("opencode")};
    const QStringList dirs = {
        home + QStringLiteral("/.local/bin"), home + QStringLiteral("/.opencode/bin"),
        QStringLiteral("/opt/homebrew/bin"), QStringLiteral("/usr/local/bin")};
    for (const QString &dir : dirs) {
        for (const QString &name : names) {
            const QString candidate = dir + QLatin1Char('/') + name;
            if (QFileInfo(candidate).isExecutable() && !QFileInfo(candidate).isDir()) {
                return candidate;
            }
        }
    }
    return QString();
}

void AgentPanelWidget::sendPrompt() {
    const QString text = m_prompt->text().trimmed();
    if (text.isEmpty()) {
        return;
    }
    if (m_panel.sendPrompt(text)) {
        m_prompt->clear();
        m_status->clear();
    } else {
        m_status->setText(tr("No agent is running."));
    }
    refresh();
}

void AgentPanelWidget::addFile() {
    const QString path =
        QFileDialog::getOpenFileName(this, tr("Add file to the agent context"), m_root);
    if (path.isEmpty()) {
        return;
    }
    // Only files inside the workspace are attached (the core confines them).
    if (!m_panel.attachFile(path)) {
        m_status->setText(tr("That file cannot be added: it must be inside the workspace."));
    }
    refresh();
}

void AgentPanelWidget::stopAgent() {
    m_panel.stop();
    refresh();
}

void AgentPanelWidget::refresh() {
    const int state = m_panel.state();
    switch (state) {
        case kStateStarting:
            m_state->setText(tr("Starting the agent…"));
            break;
        case kStateReady:
            m_state->setText(tr("Agent ready"));
            break;
        case kStateFailed:
            m_state->setText(tr("The agent is not available"));
            break;
        case kStateIdle:
        default:
            m_state->setText(tr("No agent running"));
            break;
    }

    m_context->setText(tr("Context items: %1").arg(m_panel.contextCount()));
    m_addFile->setEnabled(!m_root.isEmpty());
    m_clearContext->setEnabled(m_panel.contextCount() > 0);
    const bool ready = state == kStateReady;
    const bool running = state == kStateStarting || ready;
    m_start->setEnabled(!running);
    m_stop->setEnabled(running);
    m_send->setEnabled(ready);
    m_prompt->setEnabled(ready);

    const bool pending = m_panel.hasPending();
    m_request->setVisible(pending);
    if (pending) {
        m_request->setText(tr("The agent asks to change: %1").arg(m_panel.pendingPath()));
    }
    const QString diff = pending ? m_panel.pendingDiff() : QString();
    m_diff->setPlainText(diff);
    m_diff->setVisible(!diff.isEmpty());
    m_trust->setVisible(!running && m_panel.startError() == 2);
    m_allow->setEnabled(pending);
    m_reject->setEnabled(pending);
}

}  // namespace ferny
