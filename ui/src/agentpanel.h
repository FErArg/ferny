// The agent panel (F5): start an agent, send prompts, show its state and the
// permission request waiting for the user. State and decisions come from the
// Rust `AgentPanel` object (crates/ferny-bridge/src/agent_object.rs). Text from
// the agent is shown as plain text only; rejection is the default action.
#pragma once

#include <QWidget>

#include "ferny_bridge/src/agent_object.cxxqt.h"

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;

namespace ferny {

class AgentPanelWidget : public QWidget {
    Q_OBJECT

public:
    explicit AgentPanelWidget(QWidget *parent = nullptr);

    // The session root: the workspace the agent may read and write in.
    void setWorkspaceRoot(const QString &root);
    // The workspace trust file the core uses (see MainWindow).
    void setTrustFile(const QString &path);

    // The bridge object behind the panel (owned here).
    AgentPanel &panel() { return m_panel; }

signals:
    // The user asked to trust the workspace so the agent can start.
    void trustRequested();

private:
    void refresh();
    void startAgent();
    void sendPrompt();
    void stopAgent();
    void addFile();
    void browseProgram();
    void showStartError(int code);
    QString detectProgram() const;

    AgentPanel m_panel;
    QLabel *m_state = nullptr;
    QLabel *m_request = nullptr;
    QLabel *m_badge = nullptr;
    QLabel *m_context = nullptr;
    QPushButton *m_addFile = nullptr;
    QPushButton *m_clearContext = nullptr;
    QPushButton *m_browse = nullptr;
    QPushButton *m_trust = nullptr;
    QString m_root;
    QPlainTextEdit *m_transcript = nullptr;
    QPlainTextEdit *m_diff = nullptr;
    QLabel *m_status = nullptr;
    QLineEdit *m_program = nullptr;
    QLineEdit *m_args = nullptr;
    QLineEdit *m_prompt = nullptr;
    QPushButton *m_start = nullptr;
    QPushButton *m_send = nullptr;
    QPushButton *m_stop = nullptr;
    QPushButton *m_allow = nullptr;
    QPushButton *m_reject = nullptr;
};

}  // namespace ferny
