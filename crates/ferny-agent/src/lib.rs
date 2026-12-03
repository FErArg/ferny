//! External AI agent client over the Agent Client Protocol (ACP), phase A.
//!
//! Ferny never calls a model API and never reads agent keys. An agent is a
//! separate program the user installs; Ferny starts it only in a trusted
//! workspace and talks to it over stdin/stdout.

pub mod config;
pub mod confine;
pub mod connection;
pub mod context;
pub mod controller;
pub mod dispatch;
pub mod launch;
pub mod permission;
pub mod read;
pub mod review;
pub mod session;
pub mod transport;
pub mod watch;
