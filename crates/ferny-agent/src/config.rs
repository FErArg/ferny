//! Agent definitions, read only from the user's `agents.toml` (R-config-proyecto).
//!
//! ```toml
//! [agents.opencode]
//! command = ["/usr/local/bin/opencode", "acp"]
//! enabled = true
//! ```
//!
//! Project files never define agents. Every value is bounded: file size,
//! number of agents, name and argument lengths. Any doubt is an error.

use std::collections::BTreeMap;

use serde::Deserialize;
use thiserror::Error;

/// Largest `agents.toml` accepted, in bytes.
pub const MAX_CONFIG_BYTES: usize = 16 * 1024;
/// Most agents kept.
pub const MAX_AGENTS: usize = 8;
/// Longest agent name, in bytes.
pub const MAX_NAME_BYTES: usize = 32;
/// Longest single program argument, in bytes.
pub const MAX_ARG_BYTES: usize = 1024;
/// Most program arguments (program included).
pub const MAX_ARGS: usize = 16;

/// One agent the user configured.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct AgentConfig {
    /// Identifier chosen by the user (`[a-z0-9-]`, 1..=32 bytes).
    pub name: String,
    /// Program and arguments. The program must be an absolute path (checked at launch).
    pub command: Vec<String>,
    /// Whether Ferny may start it.
    pub enabled: bool,
}

/// Why an `agents.toml` was rejected. Messages never include file contents.
#[derive(Debug, Error, PartialEq, Eq)]
pub enum ConfigError {
    /// The file is larger than [`MAX_CONFIG_BYTES`].
    #[error("agents file too large")]
    TooLarge,
    /// The file is not valid UTF-8 or not valid TOML of the expected shape.
    #[error("agents file is not valid")]
    Malformed,
    /// More than [`MAX_AGENTS`] agents.
    #[error("too many agents")]
    TooMany,
    /// A name breaks the naming rule.
    #[error("invalid agent name")]
    BadName,
    /// The command is empty, too long, or contains a NUL byte.
    #[error("invalid agent command")]
    BadCommand,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Root {
    #[serde(default)]
    agents: BTreeMap<String, Entry>,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Entry {
    command: Vec<String>,
    #[serde(default = "enabled_default")]
    enabled: bool,
}

fn enabled_default() -> bool {
    true
}

fn valid_name(name: &str) -> bool {
    !name.is_empty()
        && name.len() <= MAX_NAME_BYTES
        && name
            .bytes()
            .all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'-')
}

fn valid_command(command: &[String]) -> bool {
    !command.is_empty()
        && command.len() <= MAX_ARGS
        && command
            .iter()
            .all(|arg| arg.len() <= MAX_ARG_BYTES && !arg.contains('\0'))
}

/// Parse an `agents.toml` text. Entries come back sorted by name.
pub fn parse(text: &[u8]) -> Result<Vec<AgentConfig>, ConfigError> {
    if text.len() > MAX_CONFIG_BYTES {
        return Err(ConfigError::TooLarge);
    }
    let text = std::str::from_utf8(text).map_err(|_| ConfigError::Malformed)?;
    let root: Root = toml::from_str(text).map_err(|_| ConfigError::Malformed)?;
    if root.agents.len() > MAX_AGENTS {
        return Err(ConfigError::TooMany);
    }
    let mut out = Vec::with_capacity(root.agents.len());
    for (name, entry) in root.agents {
        if !valid_name(&name) {
            return Err(ConfigError::BadName);
        }
        if !valid_command(&entry.command) {
            return Err(ConfigError::BadCommand);
        }
        out.push(AgentConfig {
            name,
            command: entry.command,
            enabled: entry.enabled,
        });
    }
    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_one_agent() {
        let text = b"[agents.opencode]\ncommand = [\"/usr/local/bin/opencode\", \"acp\"]\n";
        let agents = parse(text).expect("valid");
        assert_eq!(agents.len(), 1);
        assert_eq!(agents[0].name, "opencode");
        assert!(agents[0].enabled);
    }

    #[test]
    fn rejects_unknown_keys() {
        let text = b"[agents.x]\ncommand = [\"/bin/x\"]\nshell = \"sh -c\"\n";
        assert_eq!(parse(text), Err(ConfigError::Malformed));
    }

    #[test]
    fn rejects_bad_names_and_empty_commands() {
        assert_eq!(
            parse(b"[agents.\"Bad Name\"]\ncommand = [\"/bin/x\"]\n"),
            Err(ConfigError::BadName)
        );
        assert_eq!(
            parse(b"[agents.x]\ncommand = []\n"),
            Err(ConfigError::BadCommand)
        );
    }

    #[test]
    fn rejects_oversized_file_and_too_many_agents() {
        let big = vec![b'#'; MAX_CONFIG_BYTES + 1];
        assert_eq!(parse(&big), Err(ConfigError::TooLarge));
        let mut text = String::new();
        for i in 0..=MAX_AGENTS {
            text.push_str(&format!("[agents.a{i}]\ncommand = [\"/bin/x\"]\n"));
        }
        assert_eq!(parse(text.as_bytes()), Err(ConfigError::TooMany));
    }
}
