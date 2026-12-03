//! State the agent panel shows (F5 start, T5.1). Pure Rust, no Qt: the bridge
//! reads this state and forwards the user's actions. One permission request is
//! shown at a time; a second one while the first is pending is refused, so
//! requests never stack. The event queue is bounded.

use std::collections::VecDeque;

use crate::permission::{OfferedOption, Outcome, choose};

/// Most events kept for the panel; the oldest are dropped first.
pub const MAX_EVENTS: usize = 256;

/// Connection state the panel shows.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum State {
    /// No agent started.
    Idle,
    /// Handshake in progress.
    Starting,
    /// Session open; the agent accepts prompts.
    Ready {
        /// Identifier of the open session.
        session_id: String,
    },
    /// Failed; the message is generic and never includes file contents.
    Failed {
        /// Generic message for the user.
        message: &'static str,
    },
}

/// A permission request waiting for the user.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PendingPermission {
    /// Path of the file the agent wants to change.
    pub path: String,
    /// Options offered by the agent, as received.
    pub options: Vec<OfferedOption>,
    /// Preview of the change (removed and added lines), bounded; empty when none.
    pub diff: String,
}

/// Something the panel should show, in order.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Event {
    /// The connection state changed.
    StateChanged(State),
    /// A permission request arrived and is waiting.
    PermissionAsked {
        /// File the agent wants to change.
        path: String,
    },
    /// A permission request was answered.
    PermissionAnswered {
        /// Whether the user approved.
        approved: bool,
    },
    /// A second request arrived while one was pending; it was refused.
    PermissionRefused,
    /// Events were dropped because the queue was full.
    Dropped {
        /// Events dropped since the last drain.
        count: usize,
    },
}

/// Panel controller.
#[derive(Debug)]
pub struct Controller {
    state: State,
    pending: Option<PendingPermission>,
    events: VecDeque<Event>,
    dropped: usize,
}

impl Default for Controller {
    fn default() -> Self {
        Self {
            state: State::Idle,
            pending: None,
            events: VecDeque::new(),
            dropped: 0,
        }
    }
}

impl Controller {
    /// New controller in [`State::Idle`].
    pub fn new() -> Self {
        Self::default()
    }

    /// Current connection state.
    pub fn state(&self) -> &State {
        &self.state
    }

    /// The permission request waiting for the user, if any.
    pub fn pending(&self) -> Option<&PendingPermission> {
        self.pending.as_ref()
    }

    /// Moves to `state` and records the change.
    pub fn set_state(&mut self, state: State) {
        self.state = state.clone();
        self.push(Event::StateChanged(state));
    }

    /// A permission request arrived. Returns `false` (and records a refusal) when
    /// another request is already waiting.
    pub fn permission_asked(&mut self, request: PendingPermission) -> bool {
        if self.pending.is_some() {
            self.push(Event::PermissionRefused);
            return false;
        }
        let path = request.path.clone();
        self.pending = Some(request);
        self.push(Event::PermissionAsked { path });
        true
    }

    /// The user answered the waiting request. Returns the outcome to send, or
    /// `None` when nothing is waiting.
    pub fn answer_permission(&mut self, approve: bool) -> Option<Outcome> {
        let request = self.pending.take()?;
        self.push(Event::PermissionAnswered { approved: approve });
        Some(choose(&request.options, approve))
    }

    /// Takes the queued events, oldest first.
    pub fn drain_events(&mut self) -> Vec<Event> {
        let mut out: Vec<Event> = self.events.drain(..).collect();
        if self.dropped > 0 {
            out.insert(
                0,
                Event::Dropped {
                    count: self.dropped,
                },
            );
            self.dropped = 0;
        }
        out
    }

    fn push(&mut self, event: Event) {
        if self.events.len() >= MAX_EVENTS {
            self.events.pop_front();
            self.dropped += 1;
        }
        self.events.push_back(event);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn request(path: &str) -> PendingPermission {
        PendingPermission {
            path: path.into(),
            diff: String::new(),
            options: vec![
                OfferedOption {
                    option_id: "once".into(),
                    kind: "allow_once".into(),
                },
                OfferedOption {
                    option_id: "no".into(),
                    kind: "reject_once".into(),
                },
            ],
        }
    }

    #[test]
    fn starts_idle_and_tracks_state() {
        let mut c = Controller::new();
        assert_eq!(c.state(), &State::Idle);
        c.set_state(State::Ready {
            session_id: "s1".into(),
        });
        assert!(matches!(c.state(), State::Ready { .. }));
    }

    #[test]
    fn approve_sends_the_allow_once_option() {
        let mut c = Controller::new();
        assert!(c.permission_asked(request("/p/a.rs")));
        assert_eq!(c.pending().map(|p| p.path.as_str()), Some("/p/a.rs"));
        assert_eq!(
            c.answer_permission(true),
            Some(Outcome::Selected("once".into()))
        );
        assert!(c.pending().is_none());
    }

    #[test]
    fn second_request_while_pending_is_refused() {
        let mut c = Controller::new();
        assert!(c.permission_asked(request("/p/a.rs")));
        assert!(!c.permission_asked(request("/p/b.rs")));
        assert_eq!(c.pending().map(|p| p.path.as_str()), Some("/p/a.rs"));
        let events = c.drain_events();
        assert!(events.contains(&Event::PermissionRefused));
    }

    #[test]
    fn answer_without_pending_is_none() {
        let mut c = Controller::new();
        assert_eq!(c.answer_permission(true), None);
    }

    #[test]
    fn queue_is_bounded_and_reports_drops() {
        let mut c = Controller::new();
        for _ in 0..(MAX_EVENTS + 10) {
            c.set_state(State::Starting);
        }
        let events = c.drain_events();
        assert_eq!(events.len(), MAX_EVENTS + 1);
        assert_eq!(events[0], Event::Dropped { count: 10 });
    }
}
