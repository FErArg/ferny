//! Interface themes: the colour tokens the Qt UI paints its chrome with.
//!
//! The light and dark token sets live in `data/themes/*.toml` and are
//! compiled in, with their accent presets (`[accents]`) and high-contrast
//! overlay (`[high_contrast]`). The user may override any token in
//! `<config>/themes/<variant>.toml` (T25): a `[colors]` table of known token
//! names to `#RRGGBB` values and nothing else; any other content rejects the
//! whole file and the built-in theme is used. A theme can only change
//! colours, never load resources or restyle by other means. The editor's
//! own colours come from the colour scheme, not from here.

use std::collections::BTreeMap;
use std::path::Path;

/// Largest theme file accepted, in bytes.
pub const MAX_THEME_BYTES: usize = 64 * 1024;

/// Every token a theme defines, in a stable order.
pub const TOKENS: &[&str] = &[
    "window",
    "chrome",
    "sidebar",
    "raised",
    "field",
    "hover",
    "border",
    "border_soft",
    "text",
    "text_muted",
    "text_subtle",
    "selection",
    "accent",
    "accent_text",
    "on_accent",
    "info",
    "warning",
    "danger",
];

/// The accent presets (`ui.accent`), in display order; `fern` is the
/// default and keeps the theme's own `accent` / `accent_text`.
pub const ACCENTS: &[&str] = &["fern", "teal", "blue", "violet", "orange", "graphite"];

/// A built-in theme variant.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Variant {
    /// The default theme.
    Light,
    /// The dark theme.
    Dark,
}

impl Variant {
    /// The variant named `name` (`light` or `dark`).
    pub fn from_name(name: &str) -> Option<Self> {
        match name {
            "light" => Some(Self::Light),
            "dark" => Some(Self::Dark),
            _ => None,
        }
    }

    /// `light` or `dark`.
    pub fn name(self) -> &'static str {
        match self {
            Self::Light => "light",
            Self::Dark => "dark",
        }
    }

    fn source(self) -> &'static str {
        match self {
            Self::Light => include_str!("../../../data/themes/light.toml"),
            Self::Dark => include_str!("../../../data/themes/dark.toml"),
        }
    }
}

/// Why a theme file was rejected. Messages name keys, never values.
#[derive(Debug, thiserror::Error, PartialEq, Eq)]
pub enum ThemeError {
    /// The file is larger than [`MAX_THEME_BYTES`].
    #[error("theme file too large")]
    TooLarge,
    /// The file is not valid TOML or has no `[colors]` table.
    #[error("theme file is not a valid [colors] table")]
    Malformed,
    /// A key that is not a token.
    #[error("unknown theme token {0}")]
    UnknownToken(String),
    /// A top-level table other than `[colors]` in a user file.
    #[error("unexpected table {0} in theme file")]
    UnknownTable(String),
    /// The file could not be read (missing files are not an error).
    #[error("theme file unreadable")]
    Unreadable,
    /// A value that is not `#RRGGBB`.
    #[error("invalid colour for theme token {0}")]
    InvalidColor(String),
    /// A token the theme does not define.
    #[error("missing theme token {0}")]
    MissingToken(&'static str),
}

/// A complete set of tokens: every name in [`TOKENS`] has a `#RRGGBB` value.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Theme {
    colors: BTreeMap<&'static str, String>,
}

impl Theme {
    /// The theme compiled into Ferny.
    pub fn builtin(variant: Variant) -> Self {
        // The built-in files are checked by this module's tests.
        Self::from_toml(variant.source()).expect("built-in theme is valid")
    }

    /// The built-in theme with the accent preset `accent` (unknown names
    /// keep the default), the high-contrast overlay if asked, and then the
    /// user's override `text` if any. A rejected override is returned as
    /// the error next to the theme without it (fail closed).
    pub fn resolve(
        variant: Variant,
        accent: &str,
        high_contrast: bool,
        user: Option<&str>,
    ) -> (Self, Option<ThemeError>) {
        let mut theme = Self::builtin(variant);
        if accent != ACCENTS[0]
            && let Some(value) = builtin_table(variant, "accents").remove(accent)
        {
            theme.colors.insert("accent", value.clone());
            theme.colors.insert("accent_text", value);
        }
        if high_contrast {
            for (token, value) in builtin_table(variant, "high_contrast") {
                if let Some(token) = TOKENS.iter().find(|t| **t == token) {
                    theme.colors.insert(token, value);
                }
            }
        }
        let Some(text) = user else {
            return (theme, None);
        };
        match parse_override(text) {
            Ok(colors) => {
                theme.colors.extend(colors);
                (theme, None)
            }
            Err(err) => (theme, Some(err)),
        }
    }

    /// Parses a theme file that must define every token.
    pub fn from_toml(text: &str) -> Result<Self, ThemeError> {
        let colors = parse_colors(text)?;
        for token in TOKENS {
            if !colors.contains_key(token) {
                return Err(ThemeError::MissingToken(token));
            }
        }
        Ok(Self { colors })
    }

    /// The `#RRGGBB` value of `token` (empty for an unknown name).
    pub fn color(&self, token: &str) -> &str {
        self.colors.get(token).map_or("", String::as_str)
    }

    /// Every token and its value, in [`TOKENS`] order.
    pub fn pairs(&self) -> Vec<(&'static str, &str)> {
        TOKENS.iter().map(|t| (*t, self.color(t))).collect()
    }
}

/// The user's override text for `variant` from `<config_dir>/themes/`:
/// `Ok(None)` when there is none. Read through the bounded regular-file
/// reader; the content is never logged.
pub fn read_override(config_dir: &Path, variant: Variant) -> Result<Option<String>, ThemeError> {
    let path = config_dir
        .join("themes")
        .join(format!("{}.toml", variant.name()));
    if !path.exists() {
        return Ok(None);
    }
    let file =
        ferny_core::fsio::read_limited(&path, MAX_THEME_BYTES as u64).map_err(|err| match err {
            ferny_core::fsio::ReadError::TooLarge => ThemeError::TooLarge,
            _ => ThemeError::Unreadable,
        })?;
    String::from_utf8(file.bytes)
        .map(Some)
        .map_err(|_| ThemeError::Malformed)
}

/// A user override: only a `[colors]` table, possibly partial.
fn parse_override(text: &str) -> Result<BTreeMap<&'static str, String>, ThemeError> {
    let table = parse_table(text)?;
    if let Some(other) = table.keys().find(|k| *k != "colors") {
        return Err(ThemeError::UnknownTable(other.clone()));
    }
    parse_colors(text)
}

fn parse_table(text: &str) -> Result<toml::Table, ThemeError> {
    if text.len() > MAX_THEME_BYTES {
        return Err(ThemeError::TooLarge);
    }
    text.parse().map_err(|_| ThemeError::Malformed)
}

/// A string table of a built-in file (`accents`, `high_contrast`).
fn builtin_table(variant: Variant, name: &str) -> BTreeMap<String, String> {
    let Ok(table) = parse_table(variant.source()) else {
        return BTreeMap::new();
    };
    let Some(toml::Value::Table(entries)) = table.get(name) else {
        return BTreeMap::new();
    };
    entries
        .iter()
        .filter_map(|(k, v)| match v {
            toml::Value::String(s) if is_hex_color(s) => Some((k.clone(), s.to_ascii_uppercase())),
            _ => None,
        })
        .collect()
}

fn parse_colors(text: &str) -> Result<BTreeMap<&'static str, String>, ThemeError> {
    let table = parse_table(text)?;
    let Some(toml::Value::Table(colors)) = table.get("colors") else {
        return Err(ThemeError::Malformed);
    };
    let mut out = BTreeMap::new();
    for (key, value) in colors {
        let Some(token) = TOKENS.iter().find(|t| **t == key) else {
            return Err(ThemeError::UnknownToken(key.clone()));
        };
        match value {
            toml::Value::String(s) if is_hex_color(s) => {
                out.insert(*token, s.to_ascii_uppercase());
            }
            _ => return Err(ThemeError::InvalidColor(key.clone())),
        }
    }
    Ok(out)
}

/// `#RRGGBB`, nothing else.
fn is_hex_color(s: &str) -> bool {
    s.len() == 7 && s.starts_with('#') && s[1..].bytes().all(|b| b.is_ascii_hexdigit())
}

/// WCAG 2 contrast ratio between two `#RRGGBB` colours (1.0 if either is
/// invalid).
pub fn contrast(a: &str, b: &str) -> f64 {
    match (luminance(a), luminance(b)) {
        (Some(la), Some(lb)) => (la.max(lb) + 0.05) / (la.min(lb) + 0.05),
        _ => 1.0,
    }
}

fn luminance(hex: &str) -> Option<f64> {
    if !is_hex_color(hex) {
        return None;
    }
    let channel = |i: usize| -> Option<f64> {
        let c = f64::from(u8::from_str_radix(&hex[i..i + 2], 16).ok()?) / 255.0;
        Some(if c <= 0.039_28 {
            c / 12.92
        } else {
            ((c + 0.055) / 1.055).powf(2.4)
        })
    };
    Some(0.2126 * channel(1)? + 0.7152 * channel(3)? + 0.0722 * channel(5)?)
}

#[cfg(test)]
mod tests {
    use super::*;

    const SURFACES: &[&str] = &["window", "chrome", "sidebar", "raised", "field"];
    const INKS: &[&str] = &[
        "text",
        "text_muted",
        "text_subtle",
        "accent_text",
        "info",
        "warning",
        "danger",
    ];

    #[test]
    fn builtin_themes_define_every_token() {
        for variant in [Variant::Light, Variant::Dark] {
            let theme = Theme::builtin(variant);
            assert_eq!(theme.pairs().len(), TOKENS.len());
            assert!(theme.pairs().iter().all(|(_, v)| is_hex_color(v)));
        }
    }

    #[test]
    fn builtin_themes_are_readable() {
        for variant in [Variant::Light, Variant::Dark] {
            let t = Theme::builtin(variant);
            for ink in INKS {
                for surface in SURFACES {
                    let ratio = contrast(t.color(ink), t.color(surface));
                    assert!(ratio >= 4.5, "{variant:?} {ink} on {surface}: {ratio:.2}");
                }
            }
            for (ink, back) in [
                ("text", "hover"),
                ("text", "selection"),
                ("on_accent", "accent"),
            ] {
                let ratio = contrast(t.color(ink), t.color(back));
                assert!(ratio >= 4.5, "{variant:?} {ink} on {back}: {ratio:.2}");
            }
        }
    }

    fn assert_readable(t: &Theme, what: &str) {
        for ink in INKS {
            for surface in SURFACES {
                let ratio = contrast(t.color(ink), t.color(surface));
                assert!(ratio >= 4.5, "{what} {ink} on {surface}: {ratio:.2}");
            }
        }
        // The trust chip: on_accent on the accent (trusted) or the warning
        // colour (restricted).
        for back in ["accent", "warning"] {
            let ratio = contrast(t.color("on_accent"), t.color(back));
            assert!(ratio >= 4.5, "{what} on_accent on {back}: {ratio:.2}");
        }
    }

    #[test]
    fn every_accent_and_high_contrast_is_readable() {
        for variant in [Variant::Light, Variant::Dark] {
            let presets = builtin_table(variant, "accents");
            assert_eq!(presets.len(), ACCENTS.len(), "{variant:?}");
            for accent in ACCENTS {
                assert!(presets.contains_key(*accent), "{variant:?} {accent}");
                for high in [false, true] {
                    let (t, err) = Theme::resolve(variant, accent, high, None);
                    assert!(err.is_none());
                    assert_readable(&t, &format!("{variant:?} {accent} hc={high}"));
                }
            }
            let (high, _) = Theme::resolve(variant, "fern", true, None);
            for ink in ["text_muted", "text_subtle"] {
                let ratio = contrast(high.color(ink), high.color("window"));
                assert!(ratio >= 7.0, "{variant:?} high contrast {ink}: {ratio:.2}");
            }
            let (teal, _) = Theme::resolve(variant, "teal", false, None);
            assert_ne!(
                teal.color("accent"),
                Theme::builtin(variant).color("accent")
            );
            let (unknown, _) = Theme::resolve(variant, "pink", false, None);
            assert_eq!(unknown, Theme::builtin(variant));
        }
    }

    #[test]
    fn accent_setting_lists_the_presets() {
        let descriptor = crate::settings::descriptor("ui.accent").expect("ui.accent");
        assert_eq!(descriptor.kind, crate::settings::Kind::Choice(ACCENTS));
    }

    #[test]
    fn contrast_matches_wcag_reference() {
        assert!((contrast("#000000", "#FFFFFF") - 21.0).abs() < 1e-9);
        assert!((contrast("#FFFFFF", "#FFFFFF") - 1.0).abs() < 1e-9);
        assert_eq!(contrast("red", "#FFFFFF"), 1.0);
    }

    #[test]
    fn rejects_anything_but_known_tokens_with_hex_colours() {
        let ok = "[colors]\nwindow = \"#ffffff\"\n";
        assert!(parse_colors(ok).is_ok());
        assert_eq!(
            parse_colors("[colors]\nbackground_image = \"#ffffff\"\n"),
            Err(ThemeError::UnknownToken("background_image".into()))
        );
        for bad in [
            "\"url(file:///etc/passwd)\"",
            "\"#fff\"",
            "\"#ffffff80\"",
            "\"rgb(0,0,0)\"",
            "\"#gggggg\"",
            "12",
        ] {
            assert_eq!(
                parse_colors(&format!("[colors]\nwindow = {bad}\n")),
                Err(ThemeError::InvalidColor("window".into())),
                "{bad}"
            );
        }
        assert_eq!(parse_colors("window = 1"), Err(ThemeError::Malformed));
        assert_eq!(parse_colors("[colors"), Err(ThemeError::Malformed));
    }

    #[test]
    fn rejects_oversize_and_incomplete_files() {
        let big = format!("# {}\n[colors]\n", "x".repeat(MAX_THEME_BYTES));
        assert_eq!(Theme::from_toml(&big), Err(ThemeError::TooLarge));
        assert_eq!(
            Theme::from_toml("[colors]\nwindow = \"#FFFFFF\"\n"),
            Err(ThemeError::MissingToken("chrome"))
        );
    }

    #[test]
    fn theme_file_override_merges_known_tokens_t25() {
        let (t, err) = Theme::resolve(
            Variant::Light,
            "fern",
            false,
            Some("[colors]\naccent = \"#123456\"\n"),
        );
        assert!(err.is_none());
        assert_eq!(t.color("accent"), "#123456");
        assert_eq!(
            t.color("window"),
            Theme::builtin(Variant::Light).color("window")
        );
    }

    #[test]
    fn theme_file_invalid_override_falls_back_t25() {
        let builtin = Theme::builtin(Variant::Dark);
        for (text, expected) in [
            (
                "[colors]\naccent = \"url(x)\"\n",
                ThemeError::InvalidColor("accent".into()),
            ),
            (
                "[colors]\nqss = \"#123456\"\n",
                ThemeError::UnknownToken("qss".into()),
            ),
            (
                "[accents]\nfern = \"#123456\"\n",
                ThemeError::UnknownTable("accents".into()),
            ),
            (
                "[colors]\naccent = \"#123456\"\n[style]\n",
                ThemeError::UnknownTable("style".into()),
            ),
            ("not toml [", ThemeError::Malformed),
        ] {
            let (t, err) = Theme::resolve(Variant::Dark, "fern", false, Some(text));
            assert_eq!(err, Some(expected), "{text}");
            assert_eq!(t, builtin, "{text}");
        }
    }

    #[test]
    fn errors_never_echo_values() {
        let message = match parse_colors("[colors]\nwindow = \"secret-value\"\n") {
            Err(err) => err.to_string(),
            Ok(_) => String::new(),
        };
        assert!(!message.is_empty() && !message.contains("secret-value"));
    }
}
