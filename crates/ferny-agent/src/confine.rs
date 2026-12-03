//! Path confinement for agent file requests (T2.2, R6). An agent may read only
//! files inside the session root. Requests must be absolute, must not contain
//! `..`, must not pass through a symbolic link, and must resolve inside the root.
//! Errors are generic; the offending path is never shown to the user.

use std::fs;
use std::path::{Component, Path, PathBuf};

use thiserror::Error;

/// Why a requested path was refused.
#[derive(Debug, Error, PartialEq, Eq)]
pub enum ConfineError {
    /// The request is not an absolute path (ACP requires absolute paths).
    #[error("path must be absolute")]
    NotAbsolute,
    /// The path contains a `..` component.
    #[error("path traversal refused")]
    Traversal,
    /// The path is not under the session root.
    #[error("path is outside the session root")]
    Outside,
    /// A component of the path is a symbolic link (refused by default).
    #[error("symbolic links are refused")]
    Symlink,
    /// The file does not exist or cannot be resolved.
    #[error("file not found")]
    NotFound,
}

/// Returns the resolved path of `requested` if it is a file or folder inside `root`.
pub fn confine(root: &Path, requested: &Path) -> Result<PathBuf, ConfineError> {
    if !requested.is_absolute() {
        return Err(ConfineError::NotAbsolute);
    }
    if requested
        .components()
        .any(|component| matches!(component, Component::ParentDir))
    {
        return Err(ConfineError::Traversal);
    }
    if !requested.starts_with(root) {
        return Err(ConfineError::Outside);
    }
    // Walk from the request up to the root; any symbolic link on the way is refused.
    let mut current = requested;
    while current != root {
        if fs::symlink_metadata(current).is_ok_and(|meta| meta.file_type().is_symlink()) {
            return Err(ConfineError::Symlink);
        }
        match current.parent() {
            Some(parent) => current = parent,
            None => break,
        }
    }
    let resolved = fs::canonicalize(requested).map_err(|_| ConfineError::NotFound)?;
    let canonical_root = fs::canonicalize(root).map_err(|_| ConfineError::NotFound)?;
    if !resolved.starts_with(&canonical_root) {
        return Err(ConfineError::Outside);
    }
    Ok(resolved)
}

#[cfg(all(test, unix))]
mod tests {
    use super::*;
    use std::os::unix::fs::symlink;

    /// Fresh fixture folder under the crate's `target/` (never the shared temp dir).
    fn fixture(name: &str) -> PathBuf {
        use std::sync::atomic::{AtomicUsize, Ordering};
        static NEXT: AtomicUsize = AtomicUsize::new(0);
        let dir = Path::new(env!("CARGO_MANIFEST_DIR"))
            .join("target")
            .join("test-fixtures")
            .join(format!(
                "confine-{name}-{}-{}",
                std::process::id(),
                NEXT.fetch_add(1, Ordering::Relaxed)
            ));
        fs::create_dir_all(&dir).expect("fixture dir");
        dir
    }

    #[test]
    fn file_inside_root_is_accepted() {
        let root = fixture("inside");
        let file = root.join("a.txt");
        fs::write(&file, b"x").expect("write");
        assert_eq!(
            confine(&root, &file),
            Ok(fs::canonicalize(&file).expect("canon"))
        );
    }

    #[test]
    fn relative_path_is_refused() {
        let root = fixture("relative");
        assert_eq!(
            confine(&root, Path::new("a.txt")),
            Err(ConfineError::NotAbsolute)
        );
    }

    #[test]
    fn parent_component_is_refused() {
        let root = fixture("traversal");
        let sneaky = root.join("..").join("x");
        assert_eq!(confine(&root, &sneaky), Err(ConfineError::Traversal));
    }

    #[test]
    fn path_outside_root_is_refused() {
        let root = fixture("outside-root");
        let other = fixture("outside-other");
        let file = other.join("b.txt");
        fs::write(&file, b"x").expect("write");
        assert_eq!(confine(&root, &file), Err(ConfineError::Outside));
    }

    #[test]
    fn symlink_inside_root_pointing_outside_is_refused() {
        let root = fixture("symlink");
        let outside = fixture("symlink-target");
        fs::write(outside.join("secret.txt"), b"x").expect("write");
        let link = root.join("link");
        symlink(&outside, &link).expect("symlink");
        assert_eq!(
            confine(&root, &link.join("secret.txt")),
            Err(ConfineError::Symlink)
        );
    }

    #[test]
    fn missing_file_is_not_found() {
        let root = fixture("missing");
        assert_eq!(
            confine(&root, &root.join("nope.txt")),
            Err(ConfineError::NotFound)
        );
    }
}
