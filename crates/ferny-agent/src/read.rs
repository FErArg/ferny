//! Serving `fs/read_text_file` requests (T2.2, R5, R6): the path is confined to
//! the session root, the file is size-bounded, must be UTF-8, and `line`/`limit`
//! select a window (1-based line, number of lines), as ACP defines them.

use std::fs;
use std::io::Read;
use std::path::Path;

use thiserror::Error;

use crate::confine::{ConfineError, confine};

/// Largest file the agent may read, in bytes (R5).
pub const MAX_READ_BYTES: u64 = 2 * 1024 * 1024;

/// Why a read request was refused. Generic; the path is never echoed.
#[derive(Debug, Error, PartialEq, Eq)]
pub enum ReadError {
    /// The path failed confinement.
    #[error("read refused")]
    Confine(#[from] ConfineError),
    /// The path is not a regular file.
    #[error("not a regular file")]
    NotAFile,
    /// The file is larger than [`MAX_READ_BYTES`].
    #[error("file too large")]
    TooLarge,
    /// The file is not valid UTF-8.
    #[error("file is not UTF-8 text")]
    NotText,
    /// `line` is 0 or outside the file.
    #[error("line out of range")]
    BadRange,
    /// The file could not be read.
    #[error("read failed")]
    Io,
}

/// Reads `requested` (inside `root`) and returns the selected lines joined by `\n`.
/// `line` is 1-based; `limit` is the number of lines. Both `None` returns the whole file.
pub fn read_text_file(
    root: &Path,
    requested: &Path,
    line: Option<u32>,
    limit: Option<u32>,
) -> Result<String, ReadError> {
    let path = confine(root, requested)?;
    let meta = fs::metadata(&path).map_err(|_| ReadError::Io)?;
    if !meta.is_file() {
        return Err(ReadError::NotAFile);
    }
    if meta.len() > MAX_READ_BYTES {
        return Err(ReadError::TooLarge);
    }
    let mut bytes = Vec::with_capacity(usize::try_from(meta.len()).unwrap_or(0));
    fs::File::open(&path)
        .map_err(|_| ReadError::Io)?
        .take(MAX_READ_BYTES + 1)
        .read_to_end(&mut bytes)
        .map_err(|_| ReadError::Io)?;
    if bytes.len() as u64 > MAX_READ_BYTES {
        return Err(ReadError::TooLarge);
    }
    let text = String::from_utf8(bytes).map_err(|_| ReadError::NotText)?;

    if line.is_none() && limit.is_none() {
        return Ok(text);
    }
    let start = match line {
        Some(0) => return Err(ReadError::BadRange),
        Some(n) => usize::try_from(n - 1).map_err(|_| ReadError::BadRange)?,
        None => 0,
    };
    let lines: Vec<&str> = text.split('\n').collect();
    if start > lines.len() {
        return Err(ReadError::BadRange);
    }
    let end = match limit {
        Some(k) => start.saturating_add(usize::try_from(k).unwrap_or(usize::MAX)),
        None => lines.len(),
    }
    .min(lines.len());
    Ok(lines[start..end].join("\n"))
}

#[cfg(all(test, unix))]
mod tests {
    use super::*;
    use std::path::PathBuf;

    fn fixture(name: &str) -> PathBuf {
        use std::sync::atomic::{AtomicUsize, Ordering};
        static NEXT: AtomicUsize = AtomicUsize::new(0);
        let dir = Path::new(env!("CARGO_MANIFEST_DIR"))
            .join("target")
            .join("test-fixtures")
            .join(format!(
                "read-{name}-{}-{}",
                std::process::id(),
                NEXT.fetch_add(1, Ordering::Relaxed)
            ));
        fs::create_dir_all(&dir).expect("fixture dir");
        dir
    }

    #[test]
    fn reads_whole_file() {
        let root = fixture("whole");
        let file = root.join("a.txt");
        fs::write(&file, "one\ntwo\nthree").expect("write");
        assert_eq!(
            read_text_file(&root, &file, None, None).expect("read"),
            "one\ntwo\nthree"
        );
    }

    #[test]
    fn reads_a_window_of_lines() {
        let root = fixture("window");
        let file = root.join("a.txt");
        fs::write(&file, "one\ntwo\nthree\nfour").expect("write");
        assert_eq!(
            read_text_file(&root, &file, Some(2), Some(2)).expect("read"),
            "two\nthree"
        );
        assert_eq!(
            read_text_file(&root, &file, Some(4), None).expect("read"),
            "four"
        );
    }

    #[test]
    fn line_zero_and_past_end_are_refused() {
        let root = fixture("range");
        let file = root.join("a.txt");
        fs::write(&file, "one\ntwo").expect("write");
        assert_eq!(
            read_text_file(&root, &file, Some(0), None),
            Err(ReadError::BadRange)
        );
        assert_eq!(
            read_text_file(&root, &file, Some(9), None),
            Err(ReadError::BadRange)
        );
    }

    #[test]
    fn outside_root_is_refused_by_confinement() {
        let root = fixture("outside");
        let other = fixture("outside-other");
        let file = other.join("b.txt");
        fs::write(&file, "x").expect("write");
        assert_eq!(
            read_text_file(&root, &file, None, None),
            Err(ReadError::Confine(ConfineError::Outside))
        );
    }

    #[test]
    fn oversized_file_is_refused() {
        let root = fixture("big");
        let file = root.join("big.txt");
        fs::write(&file, vec![b'a'; (MAX_READ_BYTES + 1) as usize]).expect("write");
        assert_eq!(
            read_text_file(&root, &file, None, None),
            Err(ReadError::TooLarge)
        );
    }

    #[test]
    fn binary_file_is_refused() {
        let root = fixture("binary");
        let file = root.join("b.bin");
        fs::write(&file, [0xff, 0xfe, 0x00]).expect("write");
        assert_eq!(
            read_text_file(&root, &file, None, None),
            Err(ReadError::NotText)
        );
    }
}
