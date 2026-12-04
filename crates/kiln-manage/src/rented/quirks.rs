//! What the launcher learned about a host, kept per server on this PC (`<server>/host.json`), so the next change starts
//! the way the last one ended (32.18, a G-Portal server):
//! - **Direct uploads**: the host refused a file under its temporary `.kiln-up-` name (STOR, or the RNTO into place).
//!   That file went up under its own name instead, and from then on every file of this server does (as FileZilla
//!   uploads: no temporary names). The journal still puts every step back when a later one fails.
//! - **Pace**: the gap the session kept between data connections after the host let one fail ([`Session::pace`]); the
//!   next session starts at half of it, so a host that stopped limiting is soon full speed again.

use super::mirror::Layout;
use super::transport::{Session, PACE_MIN};
use crate::Result;
use serde::{Deserialize, Serialize};
use std::time::Duration;

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Quirks {
    /// Upload under the final names (the host refused a temporary one).
    #[serde(default)]
    pub direct_upload: bool,
    /// The file whose temporary name the host refused first (for the log and the plan's note).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub refused: Option<String>,
    /// The gap between data connections the last session ended with, in milliseconds.
    #[serde(default)]
    pub pace_ms: u64,
}

impl Quirks {
    fn file(layout: &Layout) -> std::path::PathBuf {
        layout.root.join("host.json")
    }

    /// What is known about the server (nothing yet: the defaults).
    pub fn load(layout: &Layout) -> Quirks {
        crate::util::read_json::<Quirks>(&Self::file(layout)).ok().flatten().unwrap_or_default()
    }

    pub fn save(&self, layout: &Layout) -> Result<()> {
        crate::util::write_json_atomic(&Self::file(layout), self)
    }

    /// The pace a new session starts with: half the last one's, none below [`PACE_MIN`].
    pub fn start_pace(&self) -> Duration {
        let half = Duration::from_millis(self.pace_ms / 2);
        if half < PACE_MIN { Duration::ZERO } else { half }
    }

    /// Starts `s` at the remembered pace.
    pub fn apply(&self, s: &mut Session) {
        s.set_pace(self.start_pace());
    }

    /// The host refused `file` under its temporary name: it and every later file go up under their own names.
    pub fn refused_temp(&mut self, file: &str) {
        self.direct_upload = true;
        if self.refused.is_none() {
            self.refused = Some(file.to_string());
        }
    }

    /// Keeps what `s` ended with (written when it changed; a failure to write it changes nothing on the server).
    pub fn keep(&mut self, layout: &Layout, s: &Session, before: &Quirks) {
        self.pace_ms = s.pace().as_millis() as u64;
        if self != before {
            let _ = self.save(layout);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_remembered_pace_halves_at_each_new_session_and_goes_below_the_minimum_to_none() {
        let q = Quirks { pace_ms: 4000, ..Default::default() };
        assert_eq!(q.start_pace(), Duration::from_secs(2));
        assert_eq!(Quirks { pace_ms: 999, ..Default::default() }.start_pace(), Duration::ZERO);
        assert_eq!(Quirks::default().start_pace(), Duration::ZERO);
        let mut r = Quirks::default();
        r.refused_temp("kiln/a.txt");
        r.refused_temp("kiln/b.txt");
        assert!(r.direct_upload);
        assert_eq!(r.refused.as_deref(), Some("kiln/a.txt"));
    }
}
