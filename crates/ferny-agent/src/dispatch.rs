//! Interprets one message from the agent (F5 loop, T2.2, T3.1). Pure logic:
//! given a JSON message it says what to do next, so the connection loop stays
//! thin and every rule here is unit-tested without a process.
//!
//! - `fs/read_text_file` is served inside the session root (R6, R5).
//! - `fs/write_text_file` is refused: Ferny announces no write capability.
//! - `session/request_permission` becomes a pending request for the user (R3).
//! - Responses to our own prompt end the turn; notifications are ignored.

use std::path::{Path, PathBuf};

use serde_json::{Value, json};

use crate::controller::PendingPermission;
use crate::permission::{OfferedOption, Outcome, outcome_result};
use crate::read::read_text_file;

/// JSON-RPC error codes used in replies.
const METHOD_NOT_FOUND: i64 = -32601;
const INVALID_PARAMS: i64 = -32602;
const READ_REFUSED: i64 = -32000;

/// What the connection loop must do with a message.
#[derive(Debug, PartialEq)]
pub enum Action {
    /// Send this JSON-RPC message back to the agent.
    Reply(Value),
    /// A permission request arrived; show it and keep `id` to answer later.
    Ask {
        /// The request to show the user.
        request: PendingPermission,
        /// JSON-RPC id of the agent's request, needed for the answer.
        id: Value,
    },
    /// Our prompt finished with this stop reason.
    TurnDone(String),
    /// A chunk of the agent's reply text (bounded, plain text).
    Text(String),
    /// Nothing to do.
    Ignore,
}

/// Interprets messages for one session.
#[derive(Debug)]
pub struct Dispatcher {
    root: PathBuf,
    prompt_id: Option<i64>,
}

impl Dispatcher {
    /// New dispatcher for a session rooted at `root`.
    pub fn new(root: &Path) -> Self {
        Self {
            root: root.to_path_buf(),
            prompt_id: None,
        }
    }

    /// Records the id of the `session/prompt` request we sent.
    pub fn expect_prompt(&mut self, id: i64) {
        self.prompt_id = Some(id);
    }

    /// The reply for the user's answer to a pending request.
    pub fn answer(id: &Value, outcome: &Outcome) -> Value {
        json!({"jsonrpc": "2.0", "id": id, "result": outcome_result(outcome)})
    }

    /// Decides what to do with `message`.
    pub fn handle(&self, message: &Value) -> Action {
        let method = message.get("method").and_then(Value::as_str);
        let id = message.get("id");
        match (method, id) {
            (Some(method), Some(id)) => self.request(method, id, message.get("params")),
            (None, Some(id)) => self.response(id, message),
            (Some("session/update"), None) => text_chunk(message.get("params")),
            _ => Action::Ignore,
        }
    }

    fn request(&self, method: &str, id: &Value, params: Option<&Value>) -> Action {
        match method {
            "fs/read_text_file" => Action::Reply(self.read(id, params)),
            "fs/write_text_file" => Action::Reply(error(id, METHOD_NOT_FOUND, "not advertised")),
            "session/request_permission" => match permission_request(params) {
                Some(request) => Action::Ask {
                    request,
                    id: id.clone(),
                },
                None => Action::Reply(error(id, INVALID_PARAMS, "invalid permission request")),
            },
            _ => Action::Reply(error(id, METHOD_NOT_FOUND, "method not handled")),
        }
    }

    fn read(&self, id: &Value, params: Option<&Value>) -> Value {
        let Some(path) = params.and_then(|p| p.get("path")).and_then(Value::as_str) else {
            return error(id, INVALID_PARAMS, "missing path");
        };
        let line = params
            .and_then(|p| p.get("line"))
            .and_then(Value::as_u64)
            .and_then(|n| u32::try_from(n).ok());
        let limit = params
            .and_then(|p| p.get("limit"))
            .and_then(Value::as_u64)
            .and_then(|n| u32::try_from(n).ok());
        match read_text_file(&self.root, Path::new(path), line, limit) {
            Ok(content) => json!({"jsonrpc": "2.0", "id": id, "result": {"content": content}}),
            Err(_) => error(id, READ_REFUSED, "read refused"),
        }
    }

    fn response(&self, id: &Value, message: &Value) -> Action {
        let is_prompt = match (id.as_i64(), self.prompt_id) {
            (Some(got), Some(want)) => got == want,
            _ => false,
        };
        if !is_prompt {
            return Action::Ignore;
        }
        let stop = message
            .get("result")
            .and_then(|r| r.get("stopReason"))
            .and_then(Value::as_str)
            .unwrap_or("error")
            .to_string();
        Action::TurnDone(stop)
    }
}

/// The agent's reply text in a `session/update` notification, if it is one.
fn text_chunk(params: Option<&Value>) -> Action {
    let update = params.and_then(|p| p.get("update"));
    let is_text = update
        .and_then(|u| u.get("sessionUpdate"))
        .and_then(Value::as_str)
        == Some("agent_message_chunk");
    let text = update
        .and_then(|u| u.get("content"))
        .filter(|c| c.get("type").and_then(Value::as_str) == Some("text"))
        .and_then(|c| c.get("text"))
        .and_then(Value::as_str);
    match (is_text, text) {
        (true, Some(text)) => Action::Text(bounded(text, MAX_CHUNK_BYTES)),
        _ => Action::Ignore,
    }
}

fn error(id: &Value, code: i64, message: &str) -> Value {
    json!({"jsonrpc": "2.0", "id": id, "error": {"code": code, "message": message}})
}

fn permission_request(params: Option<&Value>) -> Option<PendingPermission> {
    let params = params?;
    let options = params
        .get("options")?
        .as_array()?
        .iter()
        .map(|o| {
            Some(OfferedOption {
                option_id: o.get("optionId")?.as_str()?.to_string(),
                kind: o.get("kind")?.as_str()?.to_string(),
            })
        })
        .collect::<Option<Vec<_>>>()?;
    let diff = diff_preview(params);
    let path = params
        .get("toolCall")
        .and_then(|t| t.get("locations"))
        .and_then(Value::as_array)
        .and_then(|l| l.first())
        .and_then(|l| l.get("path"))
        .and_then(Value::as_str)
        .unwrap_or("")
        .to_string();
    Some(PendingPermission {
        path,
        options,
        diff,
    })
}

/// Largest text chunk shown from the agent, in bytes.
pub const MAX_CHUNK_BYTES: usize = 16 * 1024;
/// Largest diff preview kept, in bytes.
pub const MAX_DIFF_BYTES: usize = 8 * 1024;

/// Cuts `text` to at most `max` bytes at a character boundary.
fn bounded(text: &str, max: usize) -> String {
    let mut end = text.len().min(max);
    while !text.is_char_boundary(end) {
        end -= 1;
    }
    text[..end].to_string()
}

/// Removed and added lines of the first diff in a permission request.
// shortcut: every old line is shown as removed and every new line as added, without an LCS, so a large edit previews as a full replacement; upgrade with a line diff.
fn diff_preview(params: &Value) -> String {
    let diff = params
        .get("toolCall")
        .and_then(|t| t.get("content"))
        .and_then(Value::as_array)
        .and_then(|items| {
            items
                .iter()
                .find(|i| i.get("type").and_then(Value::as_str) == Some("diff"))
        });
    let Some(diff) = diff else {
        return String::new();
    };
    let old = diff.get("oldText").and_then(Value::as_str).unwrap_or("");
    let new = diff.get("newText").and_then(Value::as_str).unwrap_or("");
    let mut out = String::new();
    for line in old.lines() {
        out.push_str("- ");
        out.push_str(line);
        out.push('\n');
    }
    for line in new.lines() {
        out.push_str("+ ");
        out.push_str(line);
        out.push('\n');
    }
    bounded(&out, MAX_DIFF_BYTES)
}

#[cfg(all(test, unix))]
mod tests {
    use super::*;
    use std::fs;

    fn fixture(name: &str) -> PathBuf {
        use std::sync::atomic::{AtomicUsize, Ordering};
        static NEXT: AtomicUsize = AtomicUsize::new(0);
        let dir = Path::new(env!("CARGO_MANIFEST_DIR"))
            .join("target")
            .join("test-fixtures")
            .join(format!(
                "dispatch-{name}-{}-{}",
                std::process::id(),
                NEXT.fetch_add(1, Ordering::Relaxed)
            ));
        fs::create_dir_all(&dir).expect("fixture dir");
        dir
    }

    #[test]
    fn read_inside_root_is_answered_with_content() {
        let root = fixture("read");
        let file = root.join("a.txt");
        fs::write(&file, "one\ntwo").expect("write");
        let d = Dispatcher::new(&root);
        let msg = json!({"jsonrpc": "2.0", "id": 7, "method": "fs/read_text_file",
            "params": {"sessionId": "s", "path": file.to_string_lossy()}});
        assert_eq!(
            d.handle(&msg),
            Action::Reply(json!({"jsonrpc": "2.0", "id": 7, "result": {"content": "one\ntwo"}}))
        );
    }

    #[test]
    fn read_outside_root_is_refused_generically() {
        let root = fixture("read-out");
        let other = fixture("read-out-other");
        let file = other.join("b.txt");
        fs::write(&file, "x").expect("write");
        let d = Dispatcher::new(&root);
        let msg = json!({"jsonrpc": "2.0", "id": 8, "method": "fs/read_text_file",
            "params": {"sessionId": "s", "path": file.to_string_lossy()}});
        match d.handle(&msg) {
            Action::Reply(reply) => assert_eq!(reply["error"]["code"], json!(READ_REFUSED)),
            other => panic!("expected a reply, got {other:?}"),
        }
    }

    #[test]
    fn write_request_is_refused() {
        let root = fixture("write");
        let d = Dispatcher::new(&root);
        let msg = json!({"jsonrpc": "2.0", "id": 9, "method": "fs/write_text_file",
            "params": {"sessionId": "s", "path": "/x", "content": "y"}});
        match d.handle(&msg) {
            Action::Reply(reply) => assert_eq!(reply["error"]["code"], json!(METHOD_NOT_FOUND)),
            other => panic!("expected a reply, got {other:?}"),
        }
    }

    #[test]
    fn permission_request_becomes_a_pending_ask() {
        let root = fixture("perm");
        let d = Dispatcher::new(&root);
        let msg = json!({"jsonrpc": "2.0", "id": 3, "method": "session/request_permission",
            "params": {"sessionId": "s",
                "toolCall": {"toolCallId": "t", "locations": [{"path": "/p/a.rs"}]},
                "options": [{"optionId": "once", "kind": "allow_once", "name": "Allow once"},
                            {"optionId": "no", "kind": "reject_once", "name": "Reject"}]}});
        match d.handle(&msg) {
            Action::Ask { request, id } => {
                assert_eq!(request.path, "/p/a.rs");
                assert_eq!(request.options.len(), 2);
                assert_eq!(id, json!(3));
            }
            other => panic!("expected Ask, got {other:?}"),
        }
    }

    #[test]
    fn answer_has_the_protocol_shape() {
        let reply = Dispatcher::answer(&json!(3), &Outcome::Selected("once".into()));
        assert_eq!(
            reply,
            json!({"jsonrpc": "2.0", "id": 3,
                "result": {"outcome": {"outcome": "selected", "optionId": "once"}}})
        );
    }

    #[test]
    fn prompt_response_ends_the_turn_and_notifications_are_ignored() {
        let root = fixture("turn");
        let mut d = Dispatcher::new(&root);
        d.expect_prompt(4);
        let done = json!({"jsonrpc": "2.0", "id": 4, "result": {"stopReason": "end_turn"}});
        assert_eq!(d.handle(&done), Action::TurnDone("end_turn".into()));
        let note = json!({"jsonrpc": "2.0", "method": "session/update", "params": {}});
        assert_eq!(d.handle(&note), Action::Ignore);
        let other = json!({"jsonrpc": "2.0", "id": 99, "result": {}});
        assert_eq!(d.handle(&other), Action::Ignore);
    }

    #[test]
    fn agent_text_chunk_becomes_text() {
        let root = fixture("text");
        let d = Dispatcher::new(&root);
        let msg = json!({"jsonrpc": "2.0", "method": "session/update", "params": {
            "sessionId": "s", "update": {"sessionUpdate": "agent_message_chunk",
                "content": {"type": "text", "text": "Hola"}}}});
        assert_eq!(d.handle(&msg), Action::Text("Hola".into()));
        let other = json!({"jsonrpc": "2.0", "method": "session/update", "params": {
            "sessionId": "s", "update": {"sessionUpdate": "plan"}}});
        assert_eq!(d.handle(&other), Action::Ignore);
    }

    #[test]
    fn text_chunk_is_bounded_at_a_character_boundary() {
        let long = "é".repeat(MAX_CHUNK_BYTES);
        let out = bounded(&long, MAX_CHUNK_BYTES);
        assert!(out.len() <= MAX_CHUNK_BYTES);
        assert!(out.chars().all(|c| c == 'é'));
    }

    #[test]
    fn permission_request_carries_a_diff_preview() {
        let root = fixture("diff");
        let d = Dispatcher::new(&root);
        let msg = json!({"jsonrpc": "2.0", "id": 4, "method": "session/request_permission",
            "params": {"sessionId": "s",
                "toolCall": {"toolCallId": "t", "locations": [{"path": "/p/a.rs"}],
                    "content": [{"type": "diff", "path": "/p/a.rs", "oldText": "a\nb", "newText": "c"}]},
                "options": [{"optionId": "once", "kind": "allow_once"}]}});
        match d.handle(&msg) {
            Action::Ask { request, .. } => assert_eq!(request.diff, "- a\n- b\n+ c\n"),
            other => panic!("expected Ask, got {other:?}"),
        }
    }
    #[test]
    fn unknown_request_gets_method_not_found() {
        let root = fixture("unknown");
        let d = Dispatcher::new(&root);
        let msg = json!({"jsonrpc": "2.0", "id": 5, "method": "terminal/create", "params": {}});
        match d.handle(&msg) {
            Action::Reply(reply) => assert_eq!(reply["error"]["code"], json!(METHOD_NOT_FOUND)),
            other => panic!("expected a reply, got {other:?}"),
        }
    }
}
