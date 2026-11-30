//! Reports sent without a Discord sign-in (docs/kiln/launcher/discord.md, "Sending without Discord"): the owner's
//! "anonymous reporting with responses in the launcher, with desktop notifications when replied to in discord. No back
//! and forth. For additional support, they need to join the discord."
//!
//! A report is sent as prepared (community/report.rs) to the relay's `/reports/anonymous`, without the session; the
//! relay's key for it is kept on this PC (kiln_manage::community::followed, an owner-only file) and never reaches the
//! window. While the Community page is shown, the reports still open are asked about every 5 minutes (community/posts.rs
//! runs it; the page asks when it opens): the Kiln team's replies come back with their words, show on the report, and a
//! new one shows a desktop notification when the report asks for it (on by default). There is no reply from here.

use kiln_manage::community::followed::{self, Followed, FollowedStore};
use kiln_manage::community::{PostStatus, TeamReply, ZipAudience};
use kiln_manage::Error;
use serde::Serialize;
use std::sync::{LazyLock, Mutex};
use tauri::{AppHandle, Emitter};

/// One read-modify-write of the file at a time (the background read and the commands).
static LOCK: LazyLock<Mutex<()>> = LazyLock::new(|| Mutex::new(()));

/// How long the relay's "reports without a sign-in are off" (`anonymous-off`, relay-api.md) is believed: no background
/// read asks again before then, and the send dialog says "not available yet" up front. A send or a refresh the player
/// asks for still goes (the relay may have turned it on meanwhile).
pub const OFF_FOR: std::time::Duration = std::time::Duration::from_secs(60 * 60);

/// The relay's last "off": when it said so.
#[derive(Debug, Default)]
pub struct Off {
    at: Option<std::time::Instant>,
}

impl Off {
    /// Notes how a call to the relay went: `anonymous-off` starts the quiet time, any answer that is not it ends it.
    pub fn note<T>(&mut self, r: &Result<T, Error>, now: std::time::Instant) {
        match r {
            Err(e) if kiln_manage::community::relay::kind_of(e) == Some("anon_off") => self.at = Some(now),
            Ok(_) => self.at = None,
            Err(_) => {}
        }
    }
    pub fn is_off(&self, now: std::time::Instant) -> bool {
        self.at.is_some_and(|at| now.duration_since(at) < OFF_FOR)
    }
}

static OFF: LazyLock<Mutex<Off>> = LazyLock::new(|| Mutex::new(Off::default()));

/// The relay said reports without a sign-in are off, within the last [`OFF_FOR`].
pub fn off() -> bool {
    OFF.lock().unwrap().is_off(std::time::Instant::now())
}

/// Notes a call's answer for [`off`] (sending, and the replies' reads).
pub fn note<T>(r: &Result<T, Error>) {
    OFF.lock().unwrap().note(r, std::time::Instant::now());
}

/// What the window gets of a followed report: everything but its key.
#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ReportView {
    pub id: String,
    pub title: String,
    pub url: String,
    pub created: String,
    pub status: PostStatus,
    pub report_id: String,
    pub zip: ZipAudience,
    pub replies: Vec<TeamReply>,
    pub others: u32,
    pub unread: u32,
    pub notify: bool,
    /// The relay no longer knows it: what it said last, no longer asked about.
    pub gone: bool,
    pub checked: Option<String>,
}

impl From<&Followed> for ReportView {
    fn from(f: &Followed) -> ReportView {
        let p = &f.post;
        ReportView { id: p.id.clone(), title: p.title.clone(), url: p.url.clone(), created: p.created.clone(), status: p.status, report_id: p.report_id.clone(),
            zip: p.zip, replies: p.replies.clone(), others: p.others, unread: f.unread(), notify: f.notify, gone: f.gone, checked: f.checked.clone() }
    }
}

fn store() -> Result<FollowedStore, Error> {
    Ok(FollowedStore::new(&crate::state::dirs()?))
}

fn views(list: &[Followed]) -> Vec<ReportView> {
    list.iter().map(ReportView::from).collect()
}

/// The followed reports as last read (no request).
pub fn list() -> Result<Vec<ReportView>, Error> {
    Ok(views(&store()?.load()))
}

/// Replies the player has not seen, over every followed report (the header's count adds them).
pub fn unread() -> u32 {
    store().map(|s| s.load().iter().map(Followed::unread).sum()).unwrap_or(0)
}

/// Whether any report is followed (the background reads start then).
pub fn any() -> bool {
    store().is_ok_and(|s| !s.load().is_empty())
}

/// Whether a report waits for the relay's answer now (never while the relay said it is off: no loop of refusals).
pub fn any_due() -> bool {
    !off() && store().is_ok_and(|s| !followed::due(&s.load(), kiln_manage::util::now_unix()).is_empty())
}

/// A report just sent: kept first, and the background reads start.
pub fn keep(app: &AppHandle, sent: kiln_manage::community::relay::AnonSent, notify: bool) -> Result<ReportView, Error> {
    let _g = LOCK.lock().unwrap();
    let f = store()?.add(sent.key, sent.post, notify, kiln_manage::util::now_unix())?;
    crate::community::posts::start(app);
    Ok(ReportView::from(&f))
}

/// Asks the relay about the reports still open (their keys in the body), keeps what it says, and tells the window and,
/// for each new team reply of a report that asks for it, the desktop. Nothing is asked when none is open.
pub fn refresh(app: &AppHandle) -> Result<Vec<ReportView>, Error> {
    let _g = LOCK.lock().unwrap();
    let s = store()?;
    let now = kiln_manage::util::now_unix();
    let mut before = s.load();
    let keys = followed::begin_poll(&mut before, now);
    if keys.is_empty() {
        return Ok(views(&before));
    }
    // Persist the attempt before networking: errors and restarts must not turn page opens into rapid retries.
    s.save(&before)?;
    let answer = crate::commands::community::relay_open(|r| r.anonymous_posts(&keys));
    note(&answer);
    let answer = answer?;
    let (list, fresh) = s.update(|l| followed::merge(l, &keys, answer, now))?;
    for n in &fresh {
        let _ = app.emit(crate::commands::community::EVENT, crate::commands::community::CommunityEvent {
            kind: "reply", post: Some(n.post.clone()), title: Some(n.title.clone()), url: Some(n.url.clone()), by: Some(n.reply.name.clone()), anonymous: true, notify: n.notify,
        });
        if n.notify {
            crate::community::posts::notify_report(app, n);
        }
    }
    let changed = views(&before) != views(&list);
    if changed {
        crate::commands::community::emit_changed(app);
    }
    Ok(views(&list))
}

fn change(app: &AppHandle, id: &str, f: impl FnOnce(&mut Vec<Followed>) -> bool) -> Result<Vec<ReportView>, Error> {
    let _g = LOCK.lock().unwrap();
    let (list, found) = store()?.update(f)?;
    if !found {
        return Err(Error::new(kiln_manage::ErrorCode::NotFound, "That report is not in the list.").with_detail(serde_json::json!({ "kind": "not_found", "id": id })));
    }
    crate::commands::community::emit_changed(app);
    Ok(views(&list))
}

/// The player opened the report's replies: they are seen (no request).
pub fn seen(app: &AppHandle, id: &str) -> Result<Vec<ReportView>, Error> {
    change(app, id, |l| match l.iter_mut().find(|f| f.post.id == id) {
        Some(f) => {
            f.seen = f.post.replies.iter().map(|r| r.id.clone()).collect();
            true
        }
        None => false,
    })
}

/// A desktop notification for a new reply to this report, or none (no request).
pub fn set_notify(app: &AppHandle, id: &str, on: bool) -> Result<Vec<ReportView>, Error> {
    change(app, id, |l| match l.iter_mut().find(|f| f.post.id == id) {
        Some(f) => {
            f.notify = on;
            true
        }
        None => false,
    })
}

/// "Remove from this list": the launcher stops following it; the post stays on Discord (no request).
pub fn forget(app: &AppHandle, id: &str) -> Result<Vec<ReportView>, Error> {
    change(app, id, |l| {
        let n = l.len();
        l.retain(|f| f.post.id != id);
        l.len() != n
    })
}

/// "Delete my post": the relay deletes the post and the team's copy of its zip, then the launcher forgets it. A report
/// the relay no longer knows is only forgotten here.
pub fn delete(app: &AppHandle, id: &str) -> Result<Vec<ReportView>, Error> {
    let key = {
        let _g = LOCK.lock().unwrap();
        store()?.load().into_iter().find(|f| f.post.id == id).map(|f| f.key)
    };
    let Some(key) = key else { return forget(app, id) };
    if !key.is_empty() {
        match crate::commands::community::relay_open(|r| r.anonymous_delete(&key)) {
            Err(e) if kiln_manage::community::relay::kind_of(&e) == Some("not_found") => {}
            r => r?,
        }
        crate::commands::app::launcher_log("community", "support report sent without Discord deleted");
    }
    forget(app, id)
}

#[cfg(test)]
mod tests {
    use super::*;
    use kiln_manage::community::AnonPost;

    /// The relay's answer while reports without a sign-in are off (kilnbot master 7643e6a, RELAY_ANON_REPORTS=off), as
    /// the launcher's relay client words it: the background reads stop for an hour, a real answer ends it at once.
    #[test]
    fn the_relays_off_answer_quiets_the_background_reads_for_an_hour() {
        let e = kiln_manage::community::relay::refusal(403, br#"{"error":"anonymous-off","message":"Kiln support takes reports only with a Discord sign-in right now. Sign in with Discord, or save the report."}"#);
        assert_eq!(kiln_manage::community::relay::kind_of(&e), Some("anon_off"));
        let t0 = std::time::Instant::now();
        let mut off = Off::default();
        assert!(!off.is_off(t0));
        off.note::<()>(&Err(e), t0);
        assert!(off.is_off(t0 + std::time::Duration::from_secs(59 * 60)));
        assert!(!off.is_off(t0 + OFF_FOR));
        // offline or the relay down: not "off", nothing changes
        off.note::<()>(&Err(kiln_manage::community::relay::offline()), t0);
        assert!(off.is_off(t0 + std::time::Duration::from_secs(60)));
        off.note(&Ok(()), t0 + std::time::Duration::from_secs(60));
        assert!(!off.is_off(t0 + std::time::Duration::from_secs(61)));
    }

    #[test]
    fn the_window_never_gets_a_reports_key() {
        let f = Followed { key: "YW5vbi1yZXBvcnQta2V5LW9mLWZvcnR5LXRocmVlLWNo".into(),
            post: AnonPost { id: "1".into(), title: "t".into(), url: "https://discord.com/channels/1/1".into(), created: "2026-11-18T12:00:00Z".into(),
                status: PostStatus::Replied, report_id: "KR-7F3Q".into(), zip: ZipAudience::Team,
                replies: vec![TeamReply { id: "9".into(), name: "Rowan".into(), at: "2026-11-18T12:05:00Z".into(), edited: None, text: Some("Try this.".into()), attachments: 0 }], others: 2 },
            seen: vec![], notify: true, gone: false, checked: None, asked: None, status_at: None };
        let v = serde_json::to_value(ReportView::from(&f)).unwrap();
        assert!(!v.to_string().contains(&f.key), "{v}");
        assert_eq!((v["unread"].as_u64(), v["reportId"].as_str(), v["replies"][0]["text"].as_str()), (Some(1), Some("KR-7F3Q"), Some("Try this.")));
    }
}
