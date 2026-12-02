//! The player's support posts while the launcher runs: read every 5 minutes while signed in and the Community page is
//! shown (the page reads them itself when it opens), and, only with "Tell me when Kiln support replies" on, a system
//! notification for a new reply, with "Open in Discord". The reports sent without Discord (community/anon.rs) are read
//! on the same beat while one is open, and each asks for its own notification (on by default), with "Show" (the
//! launcher comes to the front at the report) where the system has buttons.
//!
//! The notification uses what the system already has, without a new library: Linux `notify-send` (its action button
//! opens the post; `gdbus` and the notification service without a button when notify-send is missing), Windows a toast
//! through PowerShell whose button opens the post's link. It says who replied and to which post, nothing else.

use kiln_manage::community::SupportPost;
use std::sync::{Condvar, LazyLock, Mutex, Once};
use std::time::Duration;

/// How often the posts are read in the background.
pub const EVERY: Duration = Duration::from_secs(5 * 60);
/// The first background read after the launcher starts (so the header's count is there).
const FIRST: Duration = Duration::from_secs(20);

/// Posts with replies the player has not seen and that were not unread before.
pub fn new_replies(before: &[SupportPost], after: &[SupportPost]) -> Vec<SupportPost> {
    after.iter().filter(|p| p.unread > before.iter().find(|b| b.id == p.id).map(|b| b.unread).unwrap_or(0)).cloned().collect()
}

static WAKE: LazyLock<(Mutex<bool>, Condvar)> = LazyLock::new(|| (Mutex::new(false), Condvar::new()));
static START: Once = Once::new();

/// Starts the background reads (once).
pub fn start(app: &tauri::AppHandle) {
    START.call_once(|| {
        let app = app.clone();
        let _ = std::thread::Builder::new().name("kiln-community-posts".into()).spawn(move || {
            let mut wait = FIRST;
            loop {
                {
                    let (m, cv) = &*WAKE;
                    let mut woke = m.lock().unwrap();
                    if !*woke {
                        woke = cv.wait_timeout(woke, wait).unwrap().0;
                    }
                    *woke = false;
                }
                wait = EVERY;
                // only signed in with the page shown: the relay hears nothing otherwise
                if crate::commands::community::signed_in() {
                    let _ = crate::commands::community::refresh_posts(&app);
                }
                // reports sent without Discord: only while one is open, with the page shown (refused otherwise)
                if crate::community::anon::any_due() {
                    let _ = crate::community::anon::refresh(&app);
                }
            }
        });
    });
}

/// Reads the posts soon (after a sign-in).
pub fn wake() {
    let (m, cv) = &*WAKE;
    *m.lock().unwrap() = true;
    cv.notify_all();
}

/// The notification's words in the launcher's language (en.json community.notify.*, community.posts.open).
#[derive(Debug, Clone, PartialEq, Eq, serde::Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct NotifyTexts {
    /// "Kiln support replied"
    pub title: String,
    /// "{by} replied to “{title}”."
    pub detail: String,
    /// "Open in Discord"
    pub open: String,
    /// "Show": a reply to a report sent without Discord brings the launcher to the front at it.
    #[serde(default = "show_word")]
    pub show: String,
}

fn show_word() -> String {
    "Show".into()
}

impl Default for NotifyTexts {
    fn default() -> Self {
        NotifyTexts { title: "Kiln support replied".into(), detail: "{by} replied to “{title}”.".into(), open: "Open in Discord".into(), show: show_word() }
    }
}

static TEXTS: LazyLock<Mutex<NotifyTexts>> = LazyLock::new(|| Mutex::new(NotifyTexts::default()));

pub fn set_texts(t: NotifyTexts) {
    *TEXTS.lock().unwrap() = t;
}

/// The notification's two lines for a post.
pub fn lines(t: &NotifyTexts, p: &SupportPost) -> (String, String) {
    let by = p.last_reply.as_ref().map(|r| r.name.as_str()).unwrap_or("Kiln support");
    said(t, by, &p.title)
}

/// Who replied to which post, nothing else (never the reply's words: a notification can show on a locked screen).
fn said(t: &NotifyTexts, by: &str, title: &str) -> (String, String) {
    let clean = |s: &str| s.chars().filter(|c| !c.is_control()).take(120).collect::<String>();
    (clean(&t.title), clean(&t.detail.replace("{by}", by).replace("{title}", title)))
}

/// The notification for a Kiln team reply to a report sent without Discord: who and which report. Its button (Linux)
/// brings the launcher to the front at the report; Windows' toast opens the post in Discord, as for a signed-in post
/// (the launcher registers no link of its own to come back through).
pub fn notify_report(app: &tauri::AppHandle, n: &kiln_manage::community::followed::NewReply) {
    if !kiln_manage::community::is_discord_url(&n.url) {
        return;
    }
    let t = TEXTS.lock().unwrap().clone();
    let (title, body) = said(&t, &n.reply.name, &n.title);
    let (app, post, url) = (app.clone(), n.post.clone(), n.url.clone());
    std::thread::spawn(move || {
        #[cfg(target_os = "linux")]
        {
            let _ = url;
            show_then(&title, &body, &t.show, move || to_report(&app, &post));
        }
        #[cfg(not(target_os = "linux"))]
        {
            let _ = (app, post);
            show(&title, &body, &t.open, &url);
        }
    });
}

/// The launcher to the front at a report (a notification's Show).
#[cfg(target_os = "linux")]
fn to_report(app: &tauri::AppHandle, post: &str) {
    use tauri::Emitter;
    // also out of the tray (0.2.0-dev.32.9: the tray's state and the page's countdown follow)
    crate::tray::show_window(app);
    let _ = app.emit(crate::commands::community::EVENT, crate::commands::community::CommunityEvent {
        kind: "show", post: Some(post.to_string()), title: None, url: None, by: None, anonymous: true, notify: false });
}

/// A notification whose one button runs `then`: notify-send waits and prints the action's key when it is pressed;
/// an older notify-send without actions, a plain one; without notify-send, the notification service without a button.
#[cfg(target_os = "linux")]
fn show_then(title: &str, body: &str, label: &str, then: impl FnOnce()) {
    use std::process::Stdio;
    // (review, 0.2.0-dev.32.9) a replier's name or a title stays text in the server's body markup
    let body = &crate::notify::markup_text(body);
    if let Some(exe) = kiln_manage::util::which("notify-send") {
        let out = kiln_manage::hostenv::command(&exe)
            .args(["--app-name=Kiln Launcher", "--icon=kiln-launcher", &format!("--action=go={label}"), "--wait", "--", title, body])
            .stdin(Stdio::null()).stderr(Stdio::null()).output();
        match out {
            Ok(o) if o.status.success() => {
                if String::from_utf8_lossy(&o.stdout).trim() == "go" {
                    then();
                }
                return;
            }
            _ => {
                if kiln_manage::hostenv::command(&exe).args(["--app-name=Kiln Launcher", "--", title, body]).stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::null()).status().is_ok_and(|s| s.success()) {
                    return;
                }
            }
        }
    }
    show_plain(title, body);
}

/// A system notification for a new reply (only called with the switch on). Runs apart: it never holds anything up.
pub fn notify(_app: &tauri::AppHandle, p: &SupportPost) {
    if !kiln_manage::community::is_discord_url(&p.url) {
        return;
    }
    let t = TEXTS.lock().unwrap().clone();
    let (title, body) = lines(&t, p);
    let url = p.url.clone();
    std::thread::spawn(move || show(&title, &body, &t.open, &url));
}

#[cfg(target_os = "linux")]
fn show(title: &str, body: &str, open: &str, url: &str) {
    let url = url.to_string();
    show_then(title, body, open, move || {
        let _ = crate::commands::app::open_discord_link(&url, None);
    });
}

/// The notification service without a button (no notify-send).
#[cfg(target_os = "linux")]
fn show_plain(title: &str, body: &str) {
    use std::process::Stdio;
    if let Some(exe) = kiln_manage::util::which("gdbus") {
        let q = |s: &str| format!("'{}'", s.replace('\\', "\\\\").replace('\'', "\\'"));
        let _ = kiln_manage::hostenv::command(&exe)
            .args(["call", "--session", "--dest", "org.freedesktop.Notifications", "--object-path", "/org/freedesktop/Notifications",
                "--method", "org.freedesktop.Notifications.Notify", "'Kiln Launcher'", "0", "'kiln-launcher'", &q(title), &q(body), "[]", "{}", "10000"])
            .stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::null()).status();
    }
}

#[cfg(windows)]
fn show(title: &str, body: &str, open: &str, url: &str) {
    use std::os::windows::process::CommandExt;
    // the Discord app's link when it is there (the toast opens it through Windows' protocol activation), else the web link
    let app = crate::commands::app::discord_app_usable(url).then(|| kiln_manage::community::open::app_link(url)).flatten();
    let url = app.as_deref().unwrap_or(url);
    let x = |s: &str| s.replace('&', "&amp;").replace('<', "&lt;").replace('>', "&gt;").replace('"', "&quot;").replace('\'', "&apos;");
    let xml = format!(
        "<toast activationType=\"protocol\" launch=\"{u}\"><visual><binding template=\"ToastGeneric\"><text>{t}</text><text>{b}</text></binding></visual><actions><action content=\"{o}\" activationType=\"protocol\" arguments=\"{u}\"/></actions></toast>",
        u = x(url), t = x(title), b = x(body), o = x(open));
    // PowerShell's own app id: a desktop app without a Start menu shortcut of its own may show toasts under it.
    // (review, 0.2.0-dev.32.9) The script is a constant and the XML reaches it as data (KILN_TOAST_XML): a replier's name
    // or a post's title with a curly single quote (PowerShell ends '...' at U+2018..U+201B too) ran as script before.
    const SCRIPT: &str = "[Windows.UI.Notifications.ToastNotificationManager, Windows.UI.Notifications, ContentType = WindowsRuntime] > $null; \
         [Windows.Data.Xml.Dom.XmlDocument, Windows.Data.Xml.Dom.XmlDocument, ContentType = WindowsRuntime] > $null; \
         $d = New-Object Windows.Data.Xml.Dom.XmlDocument; $d.LoadXml($env:KILN_TOAST_XML); \
         [Windows.UI.Notifications.ToastNotificationManager]::CreateToastNotifier('{1AC14E77-02E7-4E5D-B744-2EB1AE5198B7}\\WindowsPowerShell\\v1.0\\powershell.exe').Show([Windows.UI.Notifications.ToastNotification]::new($d))";
    const CREATE_NO_WINDOW: u32 = 0x0800_0000;
    let _ = std::process::Command::new("powershell.exe")
        .args(["-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-Command", SCRIPT])
        .env("KILN_TOAST_XML", &xml)
        .creation_flags(CREATE_NO_WINDOW)
        .stdin(std::process::Stdio::null()).stdout(std::process::Stdio::null()).stderr(std::process::Stdio::null())
        .status();
}

#[cfg(not(any(target_os = "linux", windows)))]
fn show(_title: &str, _body: &str, _open: &str, _url: &str) {}

#[cfg(test)]
mod tests {
    use super::*;
    use kiln_manage::community::{LastReply, PostStatus, ZipAudience};

    fn post(id: &str, unread: u32) -> SupportPost {
        SupportPost { id: id.into(), title: "Mods don't load after the game update".into(), url: "https://discord.com/channels/1/2".into(), created: "2026-11-18T10:00:00Z".into(),
            status: PostStatus::Replied, replies: 3, unread, last_reply: Some(LastReply { name: "Rowan".into(), team: true, at: "2026-11-18T11:00:00Z".into() }), tags: vec![], zip: ZipAudience::Team }
    }

    #[test]
    fn only_replies_that_are_new_since_the_last_read_count() {
        assert_eq!(new_replies(&[post("a", 1)], &[post("a", 1)]), vec![]);
        assert_eq!(new_replies(&[post("a", 0)], &[post("a", 1)]).len(), 1);
        assert_eq!(new_replies(&[], &[post("b", 2), post("c", 0)]).iter().map(|p| p.id.as_str()).collect::<Vec<_>>(), ["b"]);
        assert_eq!(new_replies(&[post("a", 2)], &[post("a", 0)]), vec![], "seen elsewhere: nothing to tell");
    }

    #[test]
    fn the_notification_says_who_replied_to_which_post_and_nothing_else() {
        let (t, b) = lines(&NotifyTexts::default(), &post("a", 1));
        assert_eq!(t, "Kiln support replied");
        assert_eq!(b, "Rowan replied to “Mods don't load after the game update”.");
    }

    #[test]
    fn the_default_words_are_en_jsons() {
        let en: serde_json::Value = serde_json::from_str(include_str!("../../../src/i18n/en.json")).unwrap();
        let d = NotifyTexts::default();
        assert_eq!(en["community"]["notify"]["title"], d.title.as_str());
        assert_eq!(en["community"]["notify"]["detail"], d.detail.as_str());
        assert_eq!(en["community"]["posts"]["open"], d.open.as_str());
        assert_eq!(en["community"]["notify"]["show"], d.show.as_str());
        // a window from before Show keeps working: its words without it
        let old: NotifyTexts = serde_json::from_value(serde_json::json!({ "title": "a", "detail": "b", "open": "c" })).unwrap();
        assert_eq!(old.show, "Show");
    }

    #[test]
    fn a_reply_to_a_report_sent_without_discord_says_who_and_which_report_never_its_words() {
        let (t, b) = said(&NotifyTexts::default(), "Rowan", "Mods don't load\u{7}");
        assert_eq!((t.as_str(), b.as_str()), ("Kiln support replied", "Rowan replied to “Mods don't load”."));
    }
}
