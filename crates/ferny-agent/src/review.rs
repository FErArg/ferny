//! What Ferny does with a file after the agent may have written it (T3.3, T4.1,
//! R10, R11). The agent writes on disk itself (see DEPENDENCIES and the plan),
//! so Ferny compares the file with the stamp taken before the request and
//! decides. The buffer is never overwritten silently.

use std::path::Path;

use ferny_core::fsio::{ExternalState, FileStamp, external_state};

/// The action Ferny takes.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Reconcile {
    /// Nothing changed on disk.
    Nothing,
    /// Changed after an approved request, buffer clean: reload it.
    Reload,
    /// Changed or deleted after an approved request while the buffer has unsaved
    /// changes, or the file was deleted: the user must choose.
    Conflict,
    /// Changed without an approved request: show the warning badge and log it.
    UnapprovedChange,
}

/// Decides from the current state of the file.
pub fn reconcile(state: ExternalState, approved: bool, buffer_dirty: bool) -> Reconcile {
    match (state, approved) {
        (ExternalState::Unchanged, _) => Reconcile::Nothing,
        (ExternalState::Modified, false) => Reconcile::UnapprovedChange,
        (ExternalState::Deleted, false) => Reconcile::UnapprovedChange,
        (ExternalState::Deleted, true) => Reconcile::Conflict,
        (ExternalState::Modified, true) => {
            if buffer_dirty {
                Reconcile::Conflict
            } else {
                Reconcile::Reload
            }
        }
    }
}

/// Compares `path` with `before` (taken when the request arrived) and reconciles.
pub fn after_agent_write(
    path: &Path,
    before: &FileStamp,
    approved: bool,
    buffer_dirty: bool,
) -> Reconcile {
    reconcile(external_state(path, before), approved, buffer_dirty)
}

#[cfg(all(test, unix))]
mod tests {
    use super::*;
    use std::fs;

    #[test]
    fn decision_table() {
        use ExternalState::{Deleted, Modified, Unchanged};
        assert_eq!(reconcile(Unchanged, true, true), Reconcile::Nothing);
        assert_eq!(reconcile(Modified, true, false), Reconcile::Reload);
        assert_eq!(reconcile(Modified, true, true), Reconcile::Conflict);
        assert_eq!(
            reconcile(Modified, false, false),
            Reconcile::UnapprovedChange
        );
        assert_eq!(reconcile(Deleted, true, false), Reconcile::Conflict);
        assert_eq!(
            reconcile(Deleted, false, false),
            Reconcile::UnapprovedChange
        );
    }

    #[test]
    fn real_change_after_stamp_is_detected() {
        let dir = Path::new(env!("CARGO_MANIFEST_DIR"))
            .join("target")
            .join("test-fixtures")
            .join(format!("review-{}", std::process::id()));
        fs::create_dir_all(&dir).expect("fixture dir");
        let file = dir.join("a.txt");
        fs::write(&file, "before").expect("write");
        let before = FileStamp::from_metadata(&fs::metadata(&file).expect("meta"));
        fs::write(&file, "after, longer contents").expect("rewrite");
        assert_eq!(
            after_agent_write(&file, &before, true, false),
            Reconcile::Reload
        );
        assert_eq!(
            after_agent_write(&file, &before, false, false),
            Reconcile::UnapprovedChange
        );
    }
}
