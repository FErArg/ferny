//! Permission answers (T3.1, R3, R4). The user decides in Ferny; Ferny picks
//! the matching option the agent offered. Ferny never offers or chooses an
//! "always" option, and when the agent offers no matching option the answer is
//! `cancelled`, which the protocol allows and which refuses the action.

use serde_json::{Value, json};

/// One option the agent offered in `session/request_permission`.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct OfferedOption {
    /// Identifier the agent gave the option.
    pub option_id: String,
    /// Protocol kind: `allow_once`, `allow_always`, `reject_once` or `reject_always`.
    pub kind: String,
}

/// The answer Ferny sends back.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Outcome {
    /// The user chose one of the agent's options.
    Selected(String),
    /// No matching option, or the request was cancelled.
    Cancelled,
}

/// Maps the user's decision to one offered option. `approve` is the user's
/// explicit choice; the default in the UI is rejection.
pub fn choose(options: &[OfferedOption], approve: bool) -> Outcome {
    let wanted = if approve { "allow_once" } else { "reject_once" };
    options
        .iter()
        .find(|option| option.kind == wanted)
        .map_or(Outcome::Cancelled, |option| {
            Outcome::Selected(option.option_id.clone())
        })
}

/// JSON result for `session/request_permission`.
pub fn outcome_result(outcome: &Outcome) -> Value {
    match outcome {
        Outcome::Selected(option_id) => {
            json!({"outcome": {"outcome": "selected", "optionId": option_id}})
        }
        Outcome::Cancelled => json!({"outcome": {"outcome": "cancelled"}}),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn opt(id: &str, kind: &str) -> OfferedOption {
        OfferedOption {
            option_id: id.into(),
            kind: kind.into(),
        }
    }

    #[test]
    fn approve_selects_allow_once_only() {
        let options = [opt("always", "allow_always"), opt("once", "allow_once")];
        assert_eq!(choose(&options, true), Outcome::Selected("once".into()));
    }

    #[test]
    fn reject_selects_reject_once() {
        let options = [opt("all", "reject_always"), opt("no", "reject_once")];
        assert_eq!(choose(&options, false), Outcome::Selected("no".into()));
    }

    #[test]
    fn always_options_alone_are_not_chosen() {
        let options = [opt("always", "allow_always")];
        assert_eq!(choose(&options, true), Outcome::Cancelled);
        let options = [opt("forever", "reject_always")];
        assert_eq!(choose(&options, false), Outcome::Cancelled);
    }

    #[test]
    fn results_have_protocol_shape() {
        assert_eq!(
            outcome_result(&Outcome::Selected("once".into())),
            json!({"outcome": {"outcome": "selected", "optionId": "once"}})
        );
        assert_eq!(
            outcome_result(&Outcome::Cancelled),
            json!({"outcome": {"outcome": "cancelled"}})
        );
    }
}
