//! Settings schema, TOML layering and the Geany importer.
//!
//! Settings (`settings`) and keybindings (`keybindings`) since H1.5a; the
//! Geany importer (`geany`) since H1.5b; projects and the `.geany`
//! project importer (`project`) since H2.5a; templates and snippets
//! (`templates`) since H2.5b; interface themes (`theme`) since v0.6.51;
//! user colour schemes written from Preferences (`schemes`) since v0.6.52.
#![forbid(unsafe_code)]

pub mod geany;
pub mod keybindings;
pub mod project;
pub mod schemes;
pub mod settings;
pub mod templates;
pub mod theme;
