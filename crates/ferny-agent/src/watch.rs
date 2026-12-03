//! Change detection for files the agent may touch (T4.1, R10). Ferny tracks
//! the files of a session with a stamp each. Before an approved request the
//! path is marked as expected. A poll reports every tracked file that changed:
//! expected changes are reconciled (reload or conflict), unexpected ones are
//! reported once as unapproved. Polling is explicit (no threads, no timers).

use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};

use ferny_core::fsio::{ExternalState, FileStamp, external_state};
use thiserror::Error;

use crate::confine::confine;
use crate::review::{Reconcile, reconcile};

/// Most files tracked in one session.
pub const MAX_TRACKED: usize = 256;

/// Why a file could not be tracked.
#[derive(Debug, Error, PartialEq, Eq)]
pub enum WatchError {
    /// The path failed confinement.
    #[error("path not allowed")]
    NotAllowed,
    /// The file cannot be stamped (missing or not a regular file).
    #[error("file cannot be tracked")]
    NotTrackable,
    /// The session already tracks [`MAX_TRACKED`] files.
    #[error("too many tracked files")]
    Full,
}

/// Tracked files and the changes the user has approved.
#[derive(Debug, Default)]
pub struct ChangeWatch {
    stamps: HashMap<PathBuf, FileStamp>,
    expected: HashSet<PathBuf>,
}

impl ChangeWatch {
    /// Empty watch.
    pub fn new() -> Self {
        Self::default()
    }

    /// Starts tracking `path` (inside `root`) with its current stamp.
    pub fn track(&mut self, root: &Path, path: &Path) -> Result<(), WatchError> {
        let resolved = confine(root, path).map_err(|_| WatchError::NotAllowed)?;
        if !self.stamps.contains_key(&resolved) && self.stamps.len() >= MAX_TRACKED {
            return Err(WatchError::Full);
        }
        let meta = std::fs::metadata(&resolved).map_err(|_| WatchError::NotTrackable)?;
        if !meta.is_file() {
            return Err(WatchError::NotTrackable);
        }
        self.stamps
            .insert(resolved.clone(), FileStamp::from_metadata(&meta));
        Ok(())
    }

    /// Marks `path` as allowed to change (an approved request is in progress).
    pub fn expect(&mut self, path: &Path) {
        self.expected.insert(path.to_path_buf());
    }

    /// Reports the changes since the last poll. `dirty` says whether the buffer
    /// of a path has unsaved edits. Each change is reported once: the stamp is
    /// updated after reporting.
    // shortcut: a same-size rewrite within the filesystem's mtime resolution may be missed (FileStamp is size, mtime and inode); upgrade with a content hash when a change is missed in practice.
    pub fn poll(&mut self, dirty: &dyn Fn(&Path) -> bool) -> Vec<(PathBuf, Reconcile)> {
        let mut changes = Vec::new();
        let paths: Vec<PathBuf> = self.stamps.keys().cloned().collect();
        for path in paths {
            let Some(stamp) = self.stamps.get(&path).copied() else {
                continue;
            };
            let state = external_state(&path, &stamp);
            if state == ExternalState::Unchanged {
                continue;
            }
            let approved = self.expected.remove(&path);
            let action = reconcile(state, approved, dirty(&path));
            match std::fs::metadata(&path) {
                Ok(meta) if meta.is_file() => {
                    self.stamps
                        .insert(path.clone(), FileStamp::from_metadata(&meta));
                }
                _ => {
                    self.stamps.remove(&path);
                }
            }
            changes.push((path, action));
        }
        changes
    }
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
                "watch-{name}-{}-{}",
                std::process::id(),
                NEXT.fetch_add(1, Ordering::Relaxed)
            ));
        fs::create_dir_all(&dir).expect("fixture dir");
        dir
    }

    #[test]
    fn unchanged_file_reports_nothing() {
        let root = fixture("still");
        let file = root.join("a.txt");
        fs::write(&file, "one").expect("write");
        let mut watch = ChangeWatch::new();
        watch.track(&root, &file).expect("track");
        assert!(watch.poll(&|_| false).is_empty());
    }

    #[test]
    fn unexpected_change_is_reported_once() {
        let root = fixture("unexpected");
        let file = root.join("a.txt");
        fs::write(&file, "one").expect("write");
        let mut watch = ChangeWatch::new();
        watch.track(&root, &file).expect("track");
        fs::write(&file, "one, changed by the agent without asking").expect("rewrite");
        let first = watch.poll(&|_| false);
        assert_eq!(first.len(), 1);
        assert_eq!(first[0].1, Reconcile::UnapprovedChange);
        assert!(watch.poll(&|_| false).is_empty());
    }

    #[test]
    fn expected_change_reloads_when_buffer_is_clean() {
        let root = fixture("expected");
        let file = root.join("a.txt");
        fs::write(&file, "one").expect("write");
        let mut watch = ChangeWatch::new();
        watch.track(&root, &file).expect("track");
        watch.expect(&file);
        fs::write(&file, "two, approved").expect("rewrite");
        let changes = watch.poll(&|_| false);
        assert_eq!(changes[0].1, Reconcile::Reload);
    }

    #[test]
    fn expected_change_with_unsaved_buffer_conflicts() {
        let root = fixture("dirty");
        let file = root.join("a.txt");
        fs::write(&file, "one").expect("write");
        let mut watch = ChangeWatch::new();
        watch.track(&root, &file).expect("track");
        watch.expect(&file);
        fs::write(&file, "two, approved").expect("rewrite");
        let changes = watch.poll(&|_| true);
        assert_eq!(changes[0].1, Reconcile::Conflict);
    }

    #[test]
    fn file_outside_root_cannot_be_tracked() {
        let root = fixture("outside-root");
        let other = fixture("outside-other");
        let file = other.join("b.txt");
        fs::write(&file, "x").expect("write");
        let mut watch = ChangeWatch::new();
        assert_eq!(watch.track(&root, &file), Err(WatchError::NotAllowed));
    }
}
