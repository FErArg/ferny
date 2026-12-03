//! Context the user attaches to a request (T2.1, R7). Nothing is added
//! automatically: each item comes from an explicit user action and can be
//! removed. Paths are confined to the session root when added.

use std::path::{Path, PathBuf};

use thiserror::Error;

use crate::confine::{ConfineError, confine};

/// Most items attached to one request.
pub const MAX_ITEMS: usize = 8;
/// Largest selection text attached, in bytes.
pub const MAX_SELECTION_BYTES: usize = 64 * 1024;

/// One piece of context the user attached.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum ContextItem {
    /// The active file, by its confined path.
    File(PathBuf),
    /// A selection of text from a file, with the path it came from.
    Selection {
        /// Confined path the text was taken from.
        path: PathBuf,
        /// The selected text, at most [`MAX_SELECTION_BYTES`].
        text: String,
    },
}

/// Why an item could not be attached. Generic messages.
#[derive(Debug, Error, PartialEq, Eq)]
pub enum ContextError {
    /// The path failed confinement.
    #[error("path not allowed")]
    Confine(#[from] ConfineError),
    /// The set already has [`MAX_ITEMS`] items.
    #[error("too many context items")]
    Full,
    /// The selection is larger than [`MAX_SELECTION_BYTES`].
    #[error("selection too large")]
    SelectionTooLarge,
    /// The removal index is out of range.
    #[error("no such context item")]
    NoSuchItem,
}

/// The items attached to the next request, in the order the user added them.
#[derive(Debug, Default, Clone, PartialEq, Eq)]
pub struct ContextSet {
    items: Vec<ContextItem>,
}

impl ContextSet {
    /// Empty set.
    pub fn new() -> Self {
        Self::default()
    }

    /// Attaches a file. The path must lie inside `root`.
    pub fn add_file(&mut self, root: &Path, path: &Path) -> Result<(), ContextError> {
        self.ensure_room()?;
        let resolved = confine(root, path)?;
        self.items.push(ContextItem::File(resolved));
        Ok(())
    }

    /// Attaches a text selection taken from `path` (inside `root`).
    pub fn add_selection(
        &mut self,
        root: &Path,
        path: &Path,
        text: &str,
    ) -> Result<(), ContextError> {
        self.ensure_room()?;
        if text.len() > MAX_SELECTION_BYTES {
            return Err(ContextError::SelectionTooLarge);
        }
        let resolved = confine(root, path)?;
        self.items.push(ContextItem::Selection {
            path: resolved,
            text: text.to_string(),
        });
        Ok(())
    }

    /// Removes the item at `index`.
    pub fn remove(&mut self, index: usize) -> Result<ContextItem, ContextError> {
        if index >= self.items.len() {
            return Err(ContextError::NoSuchItem);
        }
        Ok(self.items.remove(index))
    }

    /// Items in the order they were added.
    pub fn items(&self) -> &[ContextItem] {
        &self.items
    }

    fn ensure_room(&self) -> Result<(), ContextError> {
        if self.items.len() >= MAX_ITEMS {
            Err(ContextError::Full)
        } else {
            Ok(())
        }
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
                "context-{name}-{}-{}",
                std::process::id(),
                NEXT.fetch_add(1, Ordering::Relaxed)
            ));
        fs::create_dir_all(&dir).expect("fixture dir");
        dir
    }

    #[test]
    fn adds_and_removes_items_in_order() {
        let root = fixture("order");
        let file = root.join("a.rs");
        fs::write(&file, "x").expect("write");
        let mut set = ContextSet::new();
        set.add_file(&root, &file).expect("file");
        set.add_selection(&root, &file, "fn main() {}")
            .expect("selection");
        assert_eq!(set.items().len(), 2);
        assert!(matches!(set.items()[0], ContextItem::File(_)));
        let removed = set.remove(0).expect("remove");
        assert!(matches!(removed, ContextItem::File(_)));
        assert_eq!(set.items().len(), 1);
        assert_eq!(set.remove(5), Err(ContextError::NoSuchItem));
    }

    #[test]
    fn file_outside_root_is_refused() {
        let root = fixture("out-root");
        let other = fixture("out-other");
        let file = other.join("b.rs");
        fs::write(&file, "x").expect("write");
        let mut set = ContextSet::new();
        assert_eq!(
            set.add_file(&root, &file),
            Err(ContextError::Confine(ConfineError::Outside))
        );
        assert!(set.items().is_empty());
    }

    #[test]
    fn set_is_bounded() {
        let root = fixture("bounded");
        let file = root.join("c.rs");
        fs::write(&file, "x").expect("write");
        let mut set = ContextSet::new();
        for _ in 0..MAX_ITEMS {
            set.add_file(&root, &file).expect("room");
        }
        assert_eq!(set.add_file(&root, &file), Err(ContextError::Full));
    }

    #[test]
    fn oversized_selection_is_refused() {
        let root = fixture("selection");
        let file = root.join("d.rs");
        fs::write(&file, "x").expect("write");
        let mut set = ContextSet::new();
        let big = "a".repeat(MAX_SELECTION_BYTES + 1);
        assert_eq!(
            set.add_selection(&root, &file, &big),
            Err(ContextError::SelectionTooLarge)
        );
    }
}
