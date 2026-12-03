//! Handshake and session (T1.5): `initialize` then `session/new`, over the
//! bounded [`Transport`]. Types come from the pinned ACP SDK (protocol v1).
//!
//! Ferny announces no filesystem and no terminal capability: the SDK's
//! default `ClientCapabilities` leaves them unsupported, so the agent must not
//! call `fs/*` or `terminal/*`. Messages with a `method` (notifications and
//! agent requests) are ignored here, up to [`MAX_IGNORED`] per request.

use std::path::Path;
use std::time::Duration;

use agent_client_protocol::schema::ProtocolVersion;
use agent_client_protocol::v1::schema::{InitializeRequest, NewSessionRequest};
use serde::Serialize;
use serde_json::{Value, json};
use thiserror::Error;

use crate::transport::{Transport, TransportError};

/// Time allowed for each request, except permission requests (R5).
pub const REQUEST_TIMEOUT: Duration = Duration::from_secs(60);
/// Unrelated messages tolerated while waiting for one response.
pub const MAX_IGNORED: usize = 64;

/// Why the handshake or session setup failed. Generic; details stay local.
#[derive(Debug, Error)]
pub enum SessionError {
    /// The transport failed (spawn, timeout, closed, too large).
    #[error("agent transport failed")]
    Transport(#[from] TransportError),
    /// A message is not the expected JSON-RPC shape or protocol version.
    #[error("agent protocol error")]
    Protocol,
    /// The agent answered a request with an error.
    #[error("agent rejected a request")]
    Rejected,
    /// Too many unrelated messages before the response.
    #[error("agent sent too many unrelated messages")]
    TooManyIgnored,
}

/// A started and initialised agent session.
pub struct Session {
    transport: Transport,
    session_id: String,
}

impl Session {
    /// Starts the agent, negotiates protocol v1 and opens a session in `cwd`.
    /// The caller must have passed the launch gate first.
    pub fn start(program: &Path, args: &[String], cwd: &Path) -> Result<Self, SessionError> {
        Self::start_with_timeout(program, args, cwd, REQUEST_TIMEOUT)
    }

    pub(crate) fn start_with_timeout(
        program: &Path,
        args: &[String],
        cwd: &Path,
        timeout: Duration,
    ) -> Result<Self, SessionError> {
        let mut transport = Transport::spawn(program, args)?;

        let init = request(
            &mut transport,
            1,
            "initialize",
            &InitializeRequest::new(ProtocolVersion::V1),
            timeout,
        )?;
        if init.get("protocolVersion").and_then(Value::as_u64) != Some(1) {
            return Err(SessionError::Protocol);
        }

        let created = request(
            &mut transport,
            2,
            "session/new",
            &NewSessionRequest::new(cwd),
            timeout,
        )?;
        let session_id = created
            .get("sessionId")
            .and_then(Value::as_str)
            .filter(|id| !id.is_empty())
            .ok_or(SessionError::Protocol)?
            .to_string();

        Ok(Self {
            transport,
            session_id,
        })
    }

    /// Identifier the agent gave to the session.
    pub fn session_id(&self) -> &str {
        &self.session_id
    }

    /// Mutable access to the transport for the next steps (prompts, T2 and later).
    pub fn transport_mut(&mut self) -> &mut Transport {
        &mut self.transport
    }
}

fn request<P: Serialize>(
    transport: &mut Transport,
    id: u64,
    method: &str,
    params: &P,
    timeout: Duration,
) -> Result<Value, SessionError> {
    let params = serde_json::to_value(params).map_err(|_| SessionError::Protocol)?;
    let message = json!({"jsonrpc": "2.0", "id": id, "method": method, "params": params});
    transport.send(&message.to_string())?;

    let mut ignored = 0usize;
    loop {
        let line = transport_recv(transport, timeout)?;
        let value: Value = serde_json::from_str(&line).map_err(|_| SessionError::Protocol)?;
        let is_response =
            value.get("method").is_none() && value.get("id").and_then(Value::as_u64) == Some(id);
        if !is_response {
            ignored += 1;
            if ignored > MAX_IGNORED {
                return Err(SessionError::TooManyIgnored);
            }
            continue;
        }
        if value.get("error").is_some() {
            return Err(SessionError::Rejected);
        }
        return value.get("result").cloned().ok_or(SessionError::Protocol);
    }
}

fn transport_recv(transport: &mut Transport, timeout: Duration) -> Result<String, SessionError> {
    transport.recv(timeout).map_err(SessionError::from)
}

#[cfg(all(test, unix))]
mod tests {
    use super::*;
    use std::io::Write;
    use std::path::PathBuf;

    /// Fixtures live under the crate's `target/` folder (never the shared temp dir).
    fn fixtures_root() -> PathBuf {
        Path::new(env!("CARGO_MANIFEST_DIR"))
            .join("target")
            .join("test-fixtures")
    }

    /// Writes an executable fixture script with a unique name.
    fn fixture(body: &str) -> PathBuf {
        use std::sync::atomic::{AtomicUsize, Ordering};
        static NEXT: AtomicUsize = AtomicUsize::new(0);
        let dir = fixtures_root().join(format!(
            "session-{}-{}",
            std::process::id(),
            NEXT.fetch_add(1, Ordering::Relaxed)
        ));
        std::fs::create_dir_all(&dir).expect("fixture dir");
        let path = dir.join("fake-agent");
        let mut file = std::fs::File::create(&path).expect("fixture file");
        file.write_all(body.as_bytes()).expect("write fixture");
        drop(file);
        use std::os::unix::fs::PermissionsExt;
        std::fs::set_permissions(&path, std::fs::Permissions::from_mode(0o755))
            .expect("chmod fixture");
        path
    }

    fn cwd() -> PathBuf {
        Path::new(env!("CARGO_MANIFEST_DIR")).to_path_buf()
    }

    #[test]
    fn handshake_and_session_id() {
        let script = fixture(
            "#!/bin/sh\nread a\necho '{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1}}'\nread b\necho '{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"s-test\"}}'\nsleep 2\n",
        );
        let session = Session::start(&script, &[], &cwd()).expect("handshake");
        assert_eq!(session.session_id(), "s-test");
    }

    #[test]
    fn wrong_protocol_version_is_refused() {
        let script = fixture(
            "#!/bin/sh\nread a\necho '{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":2}}'\nsleep 2\n",
        );
        let result = Session::start(&script, &[], &cwd());
        assert!(matches!(result, Err(SessionError::Protocol)));
    }

    #[test]
    fn agent_error_is_rejected() {
        let script = fixture(
            "#!/bin/sh\nread a\necho '{\"jsonrpc\":\"2.0\",\"id\":1,\"error\":{\"code\":-32000,\"message\":\"no\"}}'\nsleep 2\n",
        );
        let result = Session::start(&script, &[], &cwd());
        assert!(matches!(result, Err(SessionError::Rejected)));
    }

    #[test]
    fn silent_agent_times_out() {
        let script = fixture("#!/bin/sh\nsleep 5\n");
        let result = Session::start_with_timeout(&script, &[], &cwd(), Duration::from_millis(200));
        assert!(matches!(
            result,
            Err(SessionError::Transport(TransportError::Timeout))
        ));
    }

    #[test]
    fn echoing_agent_is_not_a_session() {
        // cat echoes our requests; they carry a method, so they are ignored and the wait times out.
        let result = Session::start_with_timeout(
            Path::new("/bin/cat"),
            &[],
            &cwd(),
            Duration::from_millis(200),
        );
        assert!(matches!(
            result,
            Err(SessionError::Transport(TransportError::Timeout))
        ));
    }
}
