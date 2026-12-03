//! Launch gate (T1.2, T1.3): an agent starts only if it is enabled, the
//! workspace is trusted, and its program is an absolute, existing executable.
//! The check order is fixed: enabled, then trust, then program. Errors are
//! generic; details stay out of the UI.

use std::path::{Path, PathBuf};

use ferny_core::trust::TrustStore;
use thiserror::Error;

use crate::config::AgentConfig;

/// Why an agent was not started.
#[derive(Debug, Error, PartialEq, Eq)]
pub enum LaunchError {
    /// The user disabled this agent.
    #[error("agent is disabled")]
    Disabled,
    /// The workspace is not trusted (R1).
    #[error("workspace is not trusted")]
    NotTrusted,
    /// The program is not an absolute path (R2).
    #[error("agent program must be an absolute path")]
    NotAbsolute,
    /// The program does not exist, or is not a regular file.
    #[error("agent program not found")]
    NotFound,
    /// The program is not executable by the user.
    #[error("agent program is not executable")]
    NotExecutable,
}

/// Checks the program path alone. Returns its canonical path.
pub fn check_program(agent: &AgentConfig) -> Result<PathBuf, LaunchError> {
    let program = agent.command.first().ok_or(LaunchError::NotFound)?;
    let path = Path::new(program);
    if !path.is_absolute() {
        return Err(LaunchError::NotAbsolute);
    }
    let canonical = std::fs::canonicalize(path).map_err(|_| LaunchError::NotFound)?;
    let meta = std::fs::metadata(&canonical).map_err(|_| LaunchError::NotFound)?;
    if !meta.is_file() {
        return Err(LaunchError::NotFound);
    }
    if !is_executable(&meta) {
        return Err(LaunchError::NotExecutable);
    }
    Ok(canonical)
}

#[cfg(unix)]
fn is_executable(meta: &std::fs::Metadata) -> bool {
    use std::os::unix::fs::PermissionsExt;
    meta.permissions().mode() & 0o111 != 0
}

#[cfg(not(unix))]
fn is_executable(_meta: &std::fs::Metadata) -> bool {
    true
}

/// Full gate: enabled, workspace trusted, program valid. Returns the canonical program path.
pub fn check_launch(
    workspace: &Path,
    trust: &TrustStore,
    agent: &AgentConfig,
) -> Result<PathBuf, LaunchError> {
    if !agent.enabled {
        return Err(LaunchError::Disabled);
    }
    if !trust.is_trusted(workspace) {
        return Err(LaunchError::NotTrusted);
    }
    check_program(agent)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn agent(command: &[&str], enabled: bool) -> AgentConfig {
        AgentConfig {
            name: "test".into(),
            command: command.iter().map(|s| s.to_string()).collect(),
            enabled,
        }
    }

    #[test]
    fn disabled_is_checked_first() {
        let a = agent(&["/no/such/program"], false);
        assert_eq!(
            check_launch(Path::new("/tmp"), &TrustStore::default(), &a),
            Err(LaunchError::Disabled)
        );
    }

    #[test]
    fn untrusted_workspace_is_refused_before_program_check() {
        let a = agent(&["relative-name"], true);
        assert_eq!(
            check_launch(Path::new("/tmp"), &TrustStore::default(), &a),
            Err(LaunchError::NotTrusted)
        );
    }

    #[test]
    fn relative_program_is_refused() {
        let a = agent(&["opencode", "acp"], true);
        assert_eq!(check_program(&a), Err(LaunchError::NotAbsolute));
    }

    #[test]
    fn missing_program_is_not_found() {
        let a = agent(&["/no/such/ferny-agent-program"], true);
        assert_eq!(check_program(&a), Err(LaunchError::NotFound));
    }

    #[test]
    fn directory_is_not_a_program() {
        let a = agent(&["/"], true);
        assert_eq!(check_program(&a), Err(LaunchError::NotFound));
    }

    #[cfg(unix)]
    #[test]
    fn existing_executable_is_accepted() {
        let a = agent(&["/bin/sh"], true);
        assert!(check_program(&a).is_ok());
    }
}
