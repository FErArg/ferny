//! Own bounded transport for ACP (T1.4, R2, R5): one JSON message per line
//! over the agent's stdin/stdout. The agent is started with an explicit
//! program and argument list (no shell) and inherits the environment as is.
//!
//! Limits: a line over [`MAX_LINE_BYTES`] is an error and the connection is
//! closed by dropping the [`Transport`]. Reads have a timeout. The SDK's own
//! stdio reader is not used because it has no size limit (see DEPENDENCIES.md).

use std::io::{BufRead, BufReader, Write};
use std::path::Path;
use std::process::{Child, ChildStdin, Command, Stdio};
use std::sync::mpsc::{self, Receiver, RecvTimeoutError};
use std::thread::{self, JoinHandle};
use std::time::Duration;

use thiserror::Error;

/// Largest message accepted or sent, in bytes, without the newline (R5).
pub const MAX_LINE_BYTES: usize = 1024 * 1024;

/// Why a transport operation failed. Messages never include message contents.
#[derive(Debug, Error)]
pub enum TransportError {
    /// The agent process could not be started.
    #[error("agent could not be started")]
    Spawn,
    /// The agent closed the connection or an I/O error occurred.
    #[error("agent connection closed")]
    Closed,
    /// A message is over [`MAX_LINE_BYTES`].
    #[error("agent message too large")]
    TooLarge,
    /// A message is not valid UTF-8.
    #[error("agent message is not valid")]
    Malformed,
    /// No message arrived before the timeout.
    #[error("request timed out")]
    Timeout,
    /// An outgoing message contains a newline or is too large.
    #[error("outgoing message rejected")]
    BadOutgoing,
}

/// A running agent connection. Dropping it kills the agent and joins the reader.
pub struct Transport {
    child: Child,
    stdin: Option<ChildStdin>,
    lines: Receiver<Result<String, TransportError>>,
    reader: Option<JoinHandle<()>>,
}

impl Transport {
    /// Starts `program` with `args`. No shell, no extra environment.
    pub fn spawn(program: &Path, args: &[String]) -> Result<Self, TransportError> {
        let mut child = Command::new(program)
            .args(args)
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::null())
            .spawn()
            .map_err(|_| TransportError::Spawn)?;
        let stdin = child.stdin.take().ok_or(TransportError::Spawn)?;
        let stdout = child.stdout.take().ok_or(TransportError::Spawn)?;
        let (tx, rx) = mpsc::channel();
        let reader = thread::spawn(move || {
            let mut input = BufReader::new(stdout);
            loop {
                match read_bounded_line(&mut input, MAX_LINE_BYTES) {
                    Ok(Some(bytes)) => match String::from_utf8(bytes) {
                        Ok(text) => {
                            if tx.send(Ok(text)).is_err() {
                                break;
                            }
                        }
                        Err(_) => {
                            let _ = tx.send(Err(TransportError::Malformed));
                            break;
                        }
                    },
                    Ok(None) => {
                        let _ = tx.send(Err(TransportError::Closed));
                        break;
                    }
                    Err(err) => {
                        let _ = tx.send(Err(err));
                        break;
                    }
                }
            }
        });
        Ok(Self {
            child,
            stdin: Some(stdin),
            lines: rx,
            reader: Some(reader),
        })
    }

    /// Sends one message followed by a newline.
    pub fn send(&mut self, line: &str) -> Result<(), TransportError> {
        if line.len() > MAX_LINE_BYTES || line.contains('\n') {
            return Err(TransportError::BadOutgoing);
        }
        let stdin = self.stdin.as_mut().ok_or(TransportError::Closed)?;
        stdin
            .write_all(line.as_bytes())
            .and_then(|()| stdin.write_all(b"\n"))
            .and_then(|()| stdin.flush())
            .map_err(|_| TransportError::Closed)
    }

    /// Waits up to `timeout` for the next message.
    pub fn recv(&mut self, timeout: Duration) -> Result<String, TransportError> {
        match self.lines.recv_timeout(timeout) {
            Ok(result) => result,
            Err(RecvTimeoutError::Timeout) => Err(TransportError::Timeout),
            Err(RecvTimeoutError::Disconnected) => Err(TransportError::Closed),
        }
    }
}

impl Drop for Transport {
    fn drop(&mut self) {
        self.stdin.take();
        let _ = self.child.kill();
        let _ = self.child.wait();
        if let Some(reader) = self.reader.take() {
            let _ = reader.join();
        }
    }
}

/// Reads one newline-terminated line of at most `max` bytes (newline excluded).
/// `Ok(None)` means end of input with nothing read. A line over `max` is
/// [`TransportError::TooLarge`]; the rest of the input is not read.
pub fn read_bounded_line<R: BufRead>(
    input: &mut R,
    max: usize,
) -> Result<Option<Vec<u8>>, TransportError> {
    let mut out = Vec::new();
    loop {
        let (done, used) = {
            let buf = input.fill_buf().map_err(|_| TransportError::Closed)?;
            if buf.is_empty() {
                return if out.is_empty() {
                    Ok(None)
                } else {
                    Ok(Some(out))
                };
            }
            match buf.iter().position(|&b| b == b'\n') {
                Some(pos) => {
                    if out.len() + pos > max {
                        return Err(TransportError::TooLarge);
                    }
                    out.extend_from_slice(&buf[..pos]);
                    (true, pos + 1)
                }
                None => {
                    if out.len() + buf.len() > max {
                        return Err(TransportError::TooLarge);
                    }
                    out.extend_from_slice(buf);
                    (false, buf.len())
                }
            }
        };
        input.consume(used);
        if done {
            return Ok(Some(out));
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Cursor;

    #[test]
    fn reads_lines_then_end() {
        let mut input = Cursor::new(b"a\nbb\n".to_vec());
        assert_eq!(
            read_bounded_line(&mut input, 8).expect("read line"),
            Some(b"a".to_vec())
        );
        assert_eq!(
            read_bounded_line(&mut input, 8).expect("read line"),
            Some(b"bb".to_vec())
        );
        assert_eq!(read_bounded_line(&mut input, 8).expect("read line"), None);
    }

    #[test]
    fn line_at_limit_is_accepted() {
        let mut input = Cursor::new(b"123\n".to_vec());
        assert_eq!(
            read_bounded_line(&mut input, 3).expect("read line"),
            Some(b"123".to_vec())
        );
    }

    #[test]
    fn line_over_limit_is_refused() {
        let mut input = Cursor::new(b"12345\n".to_vec());
        assert!(matches!(
            read_bounded_line(&mut input, 4),
            Err(TransportError::TooLarge)
        ));
    }

    #[test]
    fn unterminated_line_over_limit_is_refused() {
        let mut input = Cursor::new(vec![b'x'; 40]);
        assert!(matches!(
            read_bounded_line(&mut input, 16),
            Err(TransportError::TooLarge)
        ));
    }

    #[test]
    fn missing_program_is_spawn_error() {
        let result = Transport::spawn(Path::new("/no/such/ferny-agent-program"), &[]);
        assert!(matches!(result, Err(TransportError::Spawn)));
    }

    #[cfg(unix)]
    #[test]
    fn echo_round_trip_through_cat() {
        let mut t = Transport::spawn(Path::new("/bin/cat"), &[]).expect("spawn cat");
        t.send("{\"x\":1}").expect("send");
        let got = t.recv(Duration::from_secs(5)).expect("recv");
        assert_eq!(got, "{\"x\":1}");
    }

    #[cfg(unix)]
    #[test]
    fn newline_in_outgoing_message_is_refused() {
        let mut t = Transport::spawn(Path::new("/bin/cat"), &[]).expect("spawn cat");
        assert!(matches!(t.send("a\nb"), Err(TransportError::BadOutgoing)));
    }

    #[cfg(unix)]
    #[test]
    fn silent_agent_times_out() {
        let args = vec!["5".to_string()];
        let mut t = Transport::spawn(Path::new("/bin/sleep"), &args).expect("spawn sleep");
        assert!(matches!(
            t.recv(Duration::from_millis(100)),
            Err(TransportError::Timeout)
        ));
    }
}
