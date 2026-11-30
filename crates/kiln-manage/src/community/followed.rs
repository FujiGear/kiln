//! Reports sent without a Discord sign-in, followed on this PC (docs/kiln/launcher/discord.md, "Sending without
//! Discord"): each one's key from the relay (the only way to its replies, and to deleting it), the post as the relay
//! last described it with the Kiln team's replies, which replies the player has seen, and whether a new one shows a
//! desktop notification. In `community-reports.json` in the launcher's data folder, readable by this user only.
//!
//! - The relay is asked about a report while it is open, and for a week after it was solved or closed ([`due`]); a
//!   report the relay no longer knows (deleted, or gone after its time) is kept as last seen, without its key, and no
//!   longer asked about.
//! - The newest [`KEEP_MAX`] reports are kept.
//! - Nothing here names the player: the key is random and the relay keeps only its SHA-256.

use super::session::write_private;
use super::{AnonPost, PostStatus, TeamReply};
use crate::paths::DataDirs;
use crate::{Error, Result};
use serde::{Deserialize, Serialize};
use std::path::{Path, PathBuf};

/// The newest reports kept.
pub const KEEP_MAX: usize = 20;
/// A solved or closed report is asked about this long after it changed (a late reply still reaches the launcher).
pub const AFTER_CLOSED_DAYS: i64 = 7;
/// The relay keeps a report 30 days after the launcher last asked: one older than this is not asked about again.
pub const ASK_MAX_DAYS: i64 = 90;
/// Minimum time between reply reads, including page opens, background wakes and failed attempts.
pub const POLL_EVERY_SECS: i64 = 5 * 60;

/// One followed report.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Followed {
    /// The relay's key for it; empty once the relay no longer knows it.
    #[serde(default)]
    pub key: String,
    pub post: AnonPost,
    /// The replies the player has seen (their ids).
    #[serde(default)]
    pub seen: Vec<String>,
    /// A new reply shows a desktop notification.
    #[serde(default = "yes")]
    pub notify: bool,
    /// The relay no longer knows it (deleted on Discord or by the team, or gone after its time).
    #[serde(default)]
    pub gone: bool,
    /// When the relay last answered for it (RFC 3339).
    #[serde(default)]
    pub checked: Option<String>,
    /// When a reply read last started, including one that failed (RFC 3339).
    #[serde(default)]
    pub asked: Option<String>,
    /// When its status last changed (RFC 3339): a week after Solved or Closed it is no longer asked about.
    #[serde(default)]
    pub status_at: Option<String>,
}

fn yes() -> bool {
    true
}

impl Followed {
    /// Replies the player has not seen.
    pub fn unread(&self) -> u32 {
        self.post.replies.iter().filter(|r| !self.seen.contains(&r.id)).count() as u32
    }
}

#[derive(Debug, Default, Serialize, Deserialize)]
struct File {
    format: u32,
    #[serde(default)]
    reports: Vec<Followed>,
}

/// A reply the launcher had not heard of before: its report and the reply.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct NewReply {
    pub post: String,
    pub title: String,
    pub url: String,
    pub notify: bool,
    pub reply: TeamReply,
}

pub struct FollowedStore {
    path: PathBuf,
}

impl FollowedStore {
    pub fn new(d: &DataDirs) -> FollowedStore {
        FollowedStore { path: d.root.join("community-reports.json") }
    }

    pub fn path(&self) -> &Path {
        &self.path
    }

    /// Newest first. A missing or broken file is an empty list (the reports are on Discord either way).
    pub fn load(&self) -> Vec<Followed> {
        let Ok(bytes) = std::fs::read(&self.path) else { return Vec::new() };
        serde_json::from_slice::<File>(&bytes).map(|f| f.reports).unwrap_or_default()
    }

    pub fn save(&self, list: &[Followed]) -> Result<()> {
        let f = File { format: 1, reports: list.iter().take(KEEP_MAX).cloned().collect() };
        write_private(&self.path, &serde_json::to_vec_pretty(&f)?)
    }

    /// A report just sent: first in the list (the oldest beyond [`KEEP_MAX`] go).
    pub fn add(&self, key: String, post: AnonPost, notify: bool, now: i64) -> Result<Followed> {
        super::relay::check_session(&key).map_err(|_| Error::new(crate::ErrorCode::Parse, "Kiln support sent a key the launcher cannot keep."))?;
        let f = Followed { key, post, seen: Vec::new(), notify, gone: false, checked: Some(crate::util::rfc3339(now)), asked: None, status_at: Some(crate::util::rfc3339(now)) };
        let mut list = self.load();
        list.retain(|x| x.post.id != f.post.id);
        list.insert(0, f.clone());
        list.truncate(KEEP_MAX);
        self.save(&list)?;
        Ok(f)
    }

    /// Changes the list and keeps it; returns the list as kept.
    pub fn update<T>(&self, f: impl FnOnce(&mut Vec<Followed>) -> T) -> Result<(Vec<Followed>, T)> {
        let mut list = self.load();
        let out = f(&mut list);
        self.save(&list)?;
        Ok((list, out))
    }
}

/// The keys to ask the relay about now: reports it still knows, open, or solved or closed within
/// [`AFTER_CLOSED_DAYS`], sent within [`ASK_MAX_DAYS`], not asked about within [`POLL_EVERY_SECS`]. At most the relay's
/// 20 at once. A recent successful send or read also starts the wait (including files written before `asked` existed).
pub fn due(list: &[Followed], now: i64) -> Vec<String> {
    let day = 86_400;
    let at = |s: &Option<String>| s.as_deref().and_then(crate::util::parse_rfc3339);
    list.iter()
        .filter(|f| !f.gone && !f.key.is_empty())
        .filter(|f| at(&f.asked).into_iter().chain(at(&f.checked)).max().is_none_or(|t| now - t >= POLL_EVERY_SECS))
        .filter(|f| crate::util::parse_rfc3339(&f.post.created).is_none_or(|c| now - c <= ASK_MAX_DAYS * day))
        .filter(|f| match f.post.status {
            PostStatus::Waiting | PostStatus::Replied => true,
            PostStatus::Solved | PostStatus::Closed => at(&f.status_at).is_none_or(|t| now - t <= AFTER_CLOSED_DAYS * day),
        })
        .map(|f| f.key.clone())
        .take(20)
        .collect()
}

/// Starts one reply read. Save the list before making the request, so a failed read or a restart cannot bypass the
/// five-minute wait. `checked` still means the last successful answer, not the attempt.
pub fn begin_poll(list: &mut [Followed], now: i64) -> Vec<String> {
    let keys = due(list, now);
    for f in list.iter_mut().filter(|f| keys.contains(&f.key)) {
        f.asked = Some(crate::util::rfc3339(now));
    }
    keys
}

/// The relay's answer for `keys` (in their order) into the list: the posts as they are now, `None` as gone (its key
/// dropped). Returns the replies the launcher had not heard of (new ids; an edit is not new), oldest first.
pub fn merge(list: &mut [Followed], keys: &[String], answer: Vec<Option<AnonPost>>, now: i64) -> Vec<NewReply> {
    let mut fresh = Vec::new();
    for (key, got) in keys.iter().zip(answer) {
        let Some(f) = list.iter_mut().find(|f| !f.key.is_empty() && f.key == *key) else { continue };
        f.checked = Some(crate::util::rfc3339(now));
        match got {
            None => {
                f.gone = true;
                f.key.clear();
            }
            Some(p) => {
                for r in p.replies.iter().filter(|r| !f.post.replies.iter().any(|o| o.id == r.id) && !f.seen.contains(&r.id)) {
                    fresh.push(NewReply { post: p.id.clone(), title: p.title.clone(), url: p.url.clone(), notify: f.notify, reply: r.clone() });
                }
                if p.status != f.post.status {
                    f.status_at = Some(crate::util::rfc3339(now));
                }
                // replies that left the post (deleted on Discord) leave the seen list too
                f.seen.retain(|id| p.replies.iter().any(|r| r.id == *id));
                f.post = p;
            }
        }
    }
    fresh
}

#[cfg(test)]
mod tests {
    use super::super::testing::tmp;
    use super::super::ZipAudience;
    use super::*;

    const KEY: &str = "YW5vbi1yZXBvcnQta2V5LW9mLWZvcnR5LXRocmVlLWNo";
    const NOW: i64 = 1_763_467_200; // 2025-11-18T12:00:00Z

    fn reply(id: &str, text: &str) -> TeamReply {
        TeamReply { id: id.into(), name: "Rowan".into(), at: "2025-11-18T12:05:00Z".into(), edited: None, text: Some(text.into()), attachments: 0 }
    }
    fn post(id: &str, status: PostStatus, replies: Vec<TeamReply>) -> AnonPost {
        AnonPost { id: id.into(), title: "Mods don't load".into(), url: format!("https://discord.com/channels/1/{id}"), created: "2025-11-18T12:00:00Z".into(),
            status, report_id: "KR-7F3Q".into(), zip: ZipAudience::Team, replies, others: 0 }
    }
    fn key(n: u8) -> String {
        format!("{}{}", &KEY[..42], (b'a' + n) as char)
    }

    #[test]
    fn a_sent_report_is_kept_first_only_for_this_user_and_the_newest_twenty_stay() {
        let t = tmp("followed");
        let s = FollowedStore::new(&DataDirs::at(t.path()));
        assert!(s.load().is_empty());
        for n in 0..22u8 {
            s.add(key(n), post(&format!("15739908842100000{n:02}"), PostStatus::Waiting, vec![]), n % 2 == 0, NOW).unwrap();
        }
        let list = s.load();
        assert_eq!(list.len(), KEEP_MAX);
        assert_eq!((list[0].post.id.as_str(), list[0].key.as_str(), list[0].notify), ("1573990884210000021", key(21).as_str(), false));
        #[cfg(unix)]
        {
            use std::os::unix::fs::PermissionsExt;
            assert_eq!(std::fs::metadata(s.path()).unwrap().permissions().mode() & 0o777, 0o600);
        }
        // a key that is not one is not kept
        assert!(s.add("short".into(), post("1573990884210000099", PostStatus::Waiting, vec![]), true, NOW).is_err());
        // a broken file is an empty list, not an error
        std::fs::write(s.path(), b"{ not json").unwrap();
        assert!(s.load().is_empty());
    }

    #[test]
    fn new_replies_are_the_ones_not_heard_of_before_an_edit_is_not_new_and_a_report_the_relay_forgot_is_gone() {
        let mut list = vec![
            Followed { key: key(1), post: post("1", PostStatus::Waiting, vec![]), seen: vec![], notify: true, gone: false, checked: None, asked: None, status_at: None },
            Followed { key: key(2), post: post("2", PostStatus::Replied, vec![reply("10", "first")]), seen: vec!["10".into()], notify: false, gone: false, checked: None, asked: None, status_at: None },
        ];
        let keys = due(&list, NOW);
        assert_eq!(keys, [key(1), key(2)]);
        let fresh = merge(&mut list, &keys, vec![Some(post("1", PostStatus::Replied, vec![reply("11", "Try this.")])), None], NOW);
        assert_eq!(fresh.len(), 1);
        assert_eq!((fresh[0].post.as_str(), fresh[0].reply.text.as_deref(), fresh[0].notify), ("1", Some("Try this."), true));
        assert_eq!((list[0].unread(), list[0].post.status), (1, PostStatus::Replied));
        assert!(list[1].gone && list[1].key.is_empty(), "the relay no longer knows it: no key kept, not asked again");
        assert_eq!(list[1].post.replies.len(), 1, "what it said last stays to read");
        assert_eq!(due(&list, NOW + POLL_EVERY_SECS), [key(1)]);
        // the same reply edited: not new; the words change
        let mut edited = reply("11", "Try this first.");
        edited.edited = Some("2025-11-18T12:30:00Z".into());
        assert!(merge(&mut list, &[key(1)], vec![Some(post("1", PostStatus::Replied, vec![edited]))], NOW).is_empty());
        assert_eq!(list[0].post.replies[0].text.as_deref(), Some("Try this first."));
        // seen, then the reply is deleted on Discord: it leaves the seen list too
        list[0].seen = vec!["11".into()];
        assert_eq!(list[0].unread(), 0);
        merge(&mut list, &[key(1)], vec![Some(post("1", PostStatus::Replied, vec![]))], NOW);
        assert!(list[0].seen.is_empty());
    }

    #[test]
    fn a_recent_send_or_refresh_waits_five_minutes_even_after_restart() {
        let t = tmp("followed-poll-spacing");
        let s = FollowedStore::new(&DataDirs::at(t.path()));
        s.add(key(1), post("1", PostStatus::Waiting, vec![]), true, NOW).unwrap();
        assert!(due(&s.load(), NOW + 20).is_empty(), "the first background wake must not repeat a recent send or page refresh");
        assert!(due(&s.load(), NOW + 299).is_empty());
        let keys = due(&s.load(), NOW + 300);
        assert_eq!(keys, [key(1)]);
        let answer = post("1", PostStatus::Replied, vec![reply("11", "Try this.")]);
        let (list, fresh) = s.update(|l| merge(l, &keys, vec![Some(answer.clone())], NOW + 300)).unwrap();
        assert_eq!(fresh.len(), 1);
        assert_eq!(list[0].unread(), 1);
        // Reloading the persisted list is the restart path; neither a page open nor the background wake can poll early.
        let s = FollowedStore::new(&DataDirs::at(t.path()));
        assert!(due(&s.load(), NOW + 301).is_empty());
        let keys = due(&s.load(), NOW + 600);
        let (_, fresh) = s.update(|l| merge(l, &keys, vec![Some(answer)], NOW + 600)).unwrap();
        assert!(fresh.is_empty(), "an unread reply already notified before restart is not new again");
    }

    #[test]
    fn failed_attempts_wait_five_minutes_and_removed_reports_stay_out_after_restart() {
        let t = tmp("followed-poll-failure");
        let s = FollowedStore::new(&DataDirs::at(t.path()));
        s.add(key(1), post("1", PostStatus::Waiting, vec![]), true, NOW).unwrap();
        let mut list = s.load();
        assert_eq!(begin_poll(&mut list, NOW + 300), [key(1)]);
        s.save(&list).unwrap();
        // The request fails: no merge. Page remounts and the next wake still have to wait.
        let mut list = s.load();
        assert_eq!(list[0].checked.as_deref(), Some(crate::util::rfc3339(NOW).as_str()));
        assert!(begin_poll(&mut list, NOW + 599).is_empty());
        assert_eq!(begin_poll(&mut list, NOW + 600), [key(1)]);
        merge(&mut list, &[key(1)], vec![None], NOW + 600);
        s.save(&list).unwrap();
        assert!(due(&s.load(), NOW + 900).is_empty(), "gone reports are not asked about");
        s.save(&[]).unwrap();
        assert!(due(&s.load(), NOW + 1200).is_empty(), "forgotten or deleted reports are not asked about");
    }

    #[test]
    fn solved_or_closed_is_asked_about_for_a_week_and_an_old_report_not_at_all() {
        let day = 86_400;
        let mut list = vec![Followed { key: key(1), post: post("1", PostStatus::Replied, vec![]), seen: vec![], notify: true, gone: false, checked: None, asked: None, status_at: None }];
        merge(&mut list, &[key(1)], vec![Some(post("1", PostStatus::Solved, vec![]))], NOW);
        assert_eq!(due(&list, NOW + 6 * day), [key(1)]);
        assert!(due(&list, NOW + 8 * day).is_empty());
        let open = vec![Followed { key: key(2), post: post("2", PostStatus::Waiting, vec![]), seen: vec![], notify: true, gone: false, checked: None, asked: None, status_at: None }];
        assert_eq!(due(&open, NOW + 80 * day).len(), 1);
        assert!(due(&open, NOW + 91 * day).is_empty(), "the relay forgets a report 30 days after the last ask; 90 days is the most");
    }
}
