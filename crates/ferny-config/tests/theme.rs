//! Theme override and colour scheme files on disk (T25).

use std::fs;
use std::path::PathBuf;

use ferny_config::schemes::{self, SchemeError};
use ferny_config::theme::{MAX_THEME_BYTES, ThemeError, Variant, read_override};
use ferny_syntax::Catalog;
use ferny_syntax::user::MAX_FILE_BYTES;

struct TempDir(PathBuf);

impl TempDir {
    fn new(name: &str) -> Self {
        let dir = PathBuf::from(env!("CARGO_TARGET_TMPDIR")).join(format!("ferny-theme-{name}"));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).expect("mkdir");
        Self(dir)
    }
}

impl Drop for TempDir {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

#[test]
fn theme_file_is_read_bounded_from_the_config_dir_t25() {
    let dir = TempDir::new("override");
    let themes = dir.0.join("themes");
    fs::create_dir_all(&themes).expect("mkdir");
    assert_eq!(read_override(&dir.0, Variant::Light), Ok(None));
    fs::write(
        themes.join("light.toml"),
        "[colors]\nwindow = \"#FFFFFF\"\n",
    )
    .expect("write");
    assert!(matches!(read_override(&dir.0, Variant::Light), Ok(Some(_))));
    fs::write(themes.join("dark.toml"), "#".repeat(MAX_THEME_BYTES + 1)).expect("write");
    assert_eq!(
        read_override(&dir.0, Variant::Dark),
        Err(ThemeError::TooLarge)
    );
    fs::remove_file(themes.join("dark.toml")).expect("remove");
    fs::create_dir(themes.join("dark.toml")).expect("mkdir");
    assert_eq!(
        read_override(&dir.0, Variant::Dark),
        Err(ThemeError::Unreadable)
    );
}

#[test]
fn duplicate_writes_a_loadable_copy_t25() {
    let dir = TempDir::new("duplicate");
    let catalog = Catalog::builtin();
    let (id, path) = schemes::duplicate(catalog, "ferny-light", &dir.0).expect("copy");
    assert_eq!(id, "ferny_light_copy");
    assert_eq!(path, dir.0.join("colorschemes/ferny_light_copy.toml"));
    let (loaded, warnings) = Catalog::with_user_dir(&dir.0);
    assert!(warnings.is_empty());
    assert!(loaded.scheme("ferny_light_copy").is_some());
    let (second, _) = schemes::duplicate(catalog, "ferny-light", &dir.0).expect("second copy");
    assert_eq!(second, "ferny_light_copy2");
    assert_eq!(
        schemes::duplicate(catalog, "no-such", &dir.0),
        Err(SchemeError::Unknown)
    );
}

#[test]
fn theme_file_import_validates_before_writing_t25() {
    let dir = TempDir::new("import");
    let src = dir.0.join("src");
    fs::create_dir_all(&src).expect("mkdir");
    let geany = src.join("synthetic-night.conf");
    fs::write(
        &geany,
        "[theme_info]\nname=Synthetic Night\n[named_colors]\nbg=#101010\n[named_styles]\ndefault=#e0e0e0;bg\n",
    )
    .expect("write");
    assert_eq!(
        schemes::import(&geany, &dir.0),
        Ok("synthetic_night".to_owned())
    );
    assert!(dir.0.join("colorschemes/synthetic_night.toml").is_file());

    // An id that would leave the folder never becomes a path.
    let escape = src.join("escape.toml");
    fs::write(
        &escape,
        "id = \"../escape\"\nname = \"x\"\ndescription = \"\"\nauthor = \"\"\nlicense = \"\"\n[colors]\n",
    )
    .expect("write");
    assert_eq!(schemes::import(&escape, &dir.0), Err(SchemeError::Invalid));
    assert!(!dir.0.join("escape.toml").exists());

    // Control characters, oversize files, wrong types, directories.
    let control = src.join("control.toml");
    fs::write(
        &control,
        "id = \"ok\"\nname = \"a\\u001b[31m\"\ndescription = \"\"\nauthor = \"\"\nlicense = \"\"\n[colors]\n",
    )
    .expect("write");
    assert_eq!(schemes::import(&control, &dir.0), Err(SchemeError::Invalid));
    let big = src.join("big.toml");
    fs::write(&big, "#".repeat(MAX_FILE_BYTES as usize + 1)).expect("write");
    assert_eq!(schemes::import(&big, &dir.0), Err(SchemeError::Unreadable));
    let other = src.join("scheme.qss");
    fs::write(&other, "QWidget {}").expect("write");
    assert_eq!(
        schemes::import(&other, &dir.0),
        Err(SchemeError::Unsupported)
    );
    assert_eq!(schemes::import(&src, &dir.0), Err(SchemeError::Unreadable));
}
