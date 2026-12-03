//! The connection loop (F5): a started session, the prompts sent to it, and the
//! messages from it, dispatched by [`Dispatcher`]. One permission request is
//! pending at a time; its answer is sent back as the protocol requires. The
//! caller (the bridge's worker thread) decides when to poll and when to answer;
//! UI state lives in the [`crate::controller::Controller`] on the Qt side.

use std::path::Path;
use std::time::Duration;

use serde_json::{Value, json};

use crate::controller::PendingPermission;
use crate::dispatch::{Action, Dispatcher};
use crate::permission::{OfferedOption, Outcome, choose};
use crate::session::{Session, SessionError};
use crate::transport::TransportError;

/// What one [`Connection::poll`] produced.
#[derive(Debug, PartialEq, Eq)]
pub enum Step {
    /// Nothing arrived within the wait.
    Idle,
    /// A message was handled (reply sent or ignored).
    Progress,
    /// The agent asks for permission; answer with [`Connection::answer_pending`].
    Asked(PendingPermission),
    /// The prompt turn ended with this stop reason.
    TurnDone(String),
    /// A chunk of the agent's reply text.
    Text(String),
}

/// A started agent connection.
pub struct Connection {
    session: Session,
    dispatcher: Dispatcher,
    next_id: i64,
    pending: Option<(Value, Vec<OfferedOption>)>,
}

impl Connection {
    /// Starts the agent and opens a session in `root` (see [`Session::start_with_timeout`]).
    pub fn start(
        program: &Path,
        args: &[String],
        root: &Path,
        timeout: Duration,
    ) -> Result<Self, SessionError> {
        let session = Session::start_with_timeout(program, args, root, timeout)?;
        Ok(Self {
            session,
            dispatcher: Dispatcher::new(root),
            next_id: 3,
            pending: None,
        })
    }

    /// Identifier of the session the agent opened.
    pub fn session_id(&self) -> &str {
        self.session.session_id()
    }

    /// Sends a user prompt. The turn ends when [`Connection::poll`] returns [`Step::TurnDone`].
    pub fn prompt(&mut self, text: &str) -> Result<(), SessionError> {
        let id = self.next_id;
        self.next_id += 1;
        self.dispatcher.expect_prompt(id);
        let session_id = self.session.session_id().to_string();
        let message = json!({
            "jsonrpc": "2.0",
            "id": id,
            "method": "session/prompt",
            "params": {
                "sessionId": session_id,
                "prompt": [{"type": "text", "text": text}]
            }
        });
        self.send(&message)
    }

    /// Waits up to `wait` for one message and acts on it. Returns [`Step::Idle`]
    /// when nothing arrived in time, so the caller can also check its commands.
    pub fn poll(&mut self, wait: Duration) -> Result<Step, SessionError> {
        let line = match self.session.transport_mut().recv(wait) {
            Ok(line) => line,
            Err(TransportError::Timeout) => return Ok(Step::Idle),
            Err(err) => return Err(SessionError::Transport(err)),
        };
        let message: Value = serde_json::from_str(&line).map_err(|_| SessionError::Protocol)?;
        match self.dispatcher.handle(&message) {
            Action::Reply(reply) => {
                self.send(&reply)?;
                Ok(Step::Progress)
            }
            Action::Ask { request, id } => {
                if self.pending.is_some() {
                    // One request at a time: refuse the new one at once.
                    self.send(&Dispatcher::answer(&id, &Outcome::Cancelled))?;
                    Ok(Step::Progress)
                } else {
                    self.pending = Some((id, request.options.clone()));
                    Ok(Step::Asked(request))
                }
            }
            Action::TurnDone(stop) => Ok(Step::TurnDone(stop)),
            Action::Text(text) => Ok(Step::Text(text)),
            Action::Ignore => Ok(Step::Progress),
        }
    }

    /// Answers the waiting permission request. False when none waits.
    pub fn answer_pending(&mut self, approve: bool) -> Result<bool, SessionError> {
        let Some((id, options)) = self.pending.take() else {
            return Ok(false);
        };
        let outcome = choose(&options, approve);
        self.send(&Dispatcher::answer(&id, &outcome))?;
        Ok(true)
    }

    fn send(&mut self, message: &Value) -> Result<(), SessionError> {
        self.session
            .transport_mut()
            .send(&message.to_string())
            .map_err(SessionError::from)
    }
}

#[cfg(all(test, unix))]
mod tests {
    use super::*;
    use std::io::Write;
    use std::path::PathBuf;

    /// Fixture agent: handshake, then a permission request, then the turn ends
    /// after the user's answer. It reads each line before answering.
    fn fixture_agent() -> PathBuf {
        use std::os::unix::fs::PermissionsExt;
        use std::sync::atomic::{AtomicUsize, Ordering};
        static NEXT: AtomicUsize = AtomicUsize::new(0);
        let dir = Path::new(env!("CARGO_MANIFEST_DIR"))
            .join("target")
            .join("test-fixtures")
            .join(format!(
                "connection-{}-{}",
                std::process::id(),
                NEXT.fetch_add(1, Ordering::Relaxed)
            ));
        std::fs::create_dir_all(&dir).expect("fixture dir");
        let path = dir.join("fake-agent");
        let body = concat!(
            "#!/bin/sh\n",
            "read a\n",
            "echo '{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1}}'\n",
            "read b\n",
            "echo '{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"s-1\"}}'\n",
            "read c\n",
            "echo '{\"jsonrpc\":\"2.0\",\"id\":50,\"method\":\"session/request_permission\",\"params\":{\"sessionId\":\"s-1\",\"toolCall\":{\"toolCallId\":\"t\",\"locations\":[{\"path\":\"/p/a.rs\"}]},\"options\":[{\"optionId\":\"once\",\"kind\":\"allow_once\",\"name\":\"Allow once\"},{\"optionId\":\"no\",\"kind\":\"reject_once\",\"name\":\"Reject\"}]}}'\n",
            "read d\n",
            "echo '{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"end_turn\"}}'\n",
            "sleep 1\n",
        );
        let mut file = std::fs::File::create(&path).expect("fixture file");
        file.write_all(body.as_bytes()).expect("write fixture");
        drop(file);
        std::fs::set_permissions(&path, std::fs::Permissions::from_mode(0o755)).expect("chmod");
        path
    }

    #[test]
    fn prompt_permission_answer_and_turn_end() {
        let agent = fixture_agent();
        let root = Path::new(env!("CARGO_MANIFEST_DIR"));
        let mut conn = Connection::start(&agent, &[], root, Duration::from_secs(5)).expect("start");
        conn.prompt("hello").expect("prompt");
        let mut asked = None;
        let mut stop = None;
        for _ in 0..10 {
            match conn.poll(Duration::from_secs(2)).expect("poll") {
                Step::Asked(request) => {
                    asked = Some(request.path.clone());
                    assert!(conn.answer_pending(true).expect("answer"));
                }
                Step::TurnDone(reason) => {
                    stop = Some(reason);
                    break;
                }
                Step::Idle | Step::Progress | Step::Text(_) => {}
            }
        }
        assert_eq!(asked.as_deref(), Some("/p/a.rs"));
        assert_eq!(stop.as_deref(), Some("end_turn"));
    }

    #[test]
    fn nothing_arrives_before_the_prompt() {
        let agent = fixture_agent();
        let root = Path::new(env!("CARGO_MANIFEST_DIR"));
        let mut conn = Connection::start(&agent, &[], root, Duration::from_secs(5)).expect("start");
        assert_eq!(
            conn.poll(Duration::from_millis(100)).expect("poll"),
            Step::Idle
        );
        assert!(!conn.answer_pending(true).expect("answer"));
    }
}
