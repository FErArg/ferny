//! User colour schemes written from Preferences › Appearance (v0.6.52):
//! duplicate a scheme to edit it as a file, or import one (T25).
//!
//! Files are only written as `<config>/colorschemes/<id>.toml`, with `id`
//! matching `[a-z0-9_]{1,64}`, atomically, after the same validation that
//! loads user schemes ([`ferny_syntax::user::valid_scheme`]). Imported files
//! are read bounded and never executed; errors never carry file contents.

use std::fs;
use std::path::{Path, PathBuf};

use ferny_core::fsio;
use ferny_syntax::user::{MAX_FILE_BYTES, valid_id, valid_scheme};
use ferny_syntax::{Catalog, ColorScheme};

/// Why a scheme could not be written. Messages never carry contents.
#[derive(Debug, thiserror::Error, PartialEq, Eq)]
pub enum SchemeError {
    /// No scheme with that id.
    #[error("unknown colour scheme")]
    Unknown,
    /// The file is unreadable, too large or not UTF-8.
    #[error("colour scheme file unreadable or too large")]
    Unreadable,
    /// Not a `.conf` (Geany) or `.toml` (Ferny) file.
    #[error("unsupported colour scheme file type")]
    Unsupported,
    /// The content or the id did not pass validation.
    #[error("invalid colour scheme")]
    Invalid,
    /// No free id for the copy.
    #[error("no free name for the copy")]
    NoFreeId,
    /// Writing the file failed.
    #[error("colour scheme could not be written")]
    Write,
}

/// Copies scheme `id` to a new user scheme `<id>_copy` (or `_copy2`…) and
/// returns the new id and the file written.
pub fn duplicate(
    catalog: &Catalog,
    id: &str,
    config_dir: &Path,
) -> Result<(String, PathBuf), SchemeError> {
    let source = catalog.scheme(id).ok_or(SchemeError::Unknown)?;
    let base: String = id
        .chars()
        .map(|c| if c == '-' { '_' } else { c })
        .take(56)
        .collect();
    let new_id = (1..100)
        .map(|n| {
            if n == 1 {
                format!("{base}_copy")
            } else {
                format!("{base}_copy{n}")
            }
        })
        .find(|candidate| {
            catalog.scheme(candidate).is_none() && !scheme_path(config_dir, candidate).exists()
        })
        .ok_or(SchemeError::NoFreeId)?;
    let mut copy = source.clone();
    copy.id = new_id.clone();
    copy.name = format!("{} (copy)", source.name);
    let path = write(&copy, config_dir)?;
    Ok((new_id, path))
}

/// Imports a Geany `.conf` or a Ferny `.toml` colour scheme into the user
/// schemes; returns its id. An existing user scheme with that id is
/// replaced (the user chose the file).
pub fn import(path: &Path, config_dir: &Path) -> Result<String, SchemeError> {
    let file = fsio::read_limited(path, MAX_FILE_BYTES).map_err(|_| SchemeError::Unreadable)?;
    let text = String::from_utf8(file.bytes).map_err(|_| SchemeError::Unreadable)?;
    let scheme = match path.extension().and_then(|e| e.to_str()) {
        Some("conf") => {
            let stem = path
                .file_stem()
                .and_then(|s| s.to_str())
                .ok_or(SchemeError::Invalid)?;
            crate::geany::scheme_from_conf(stem, &text)
        }
        Some("toml") => toml::from_str::<ColorScheme>(&text).map_err(|_| SchemeError::Invalid)?,
        _ => return Err(SchemeError::Unsupported),
    };
    write(&scheme, config_dir)?;
    Ok(scheme.id)
}

fn scheme_path(config_dir: &Path, id: &str) -> PathBuf {
    config_dir.join("colorschemes").join(format!("{id}.toml"))
}

fn write(scheme: &ColorScheme, config_dir: &Path) -> Result<PathBuf, SchemeError> {
    // The id becomes the file name: validated before any path is built.
    if !valid_id(&scheme.id) || !valid_scheme(scheme) {
        return Err(SchemeError::Invalid);
    }
    let text = toml::to_string(scheme).map_err(|_| SchemeError::Invalid)?;
    if text.len() as u64 > MAX_FILE_BYTES {
        return Err(SchemeError::Invalid);
    }
    let path = scheme_path(config_dir, &scheme.id);
    fs::create_dir_all(config_dir.join("colorschemes")).map_err(|_| SchemeError::Write)?;
    fsio::write_atomic(&path, text.as_bytes(), None).map_err(|_| SchemeError::Write)?;
    Ok(path)
}
