//! (0.2.0-dev.32.9) Desktop notifications while the launcher is out of sight (Settings > General > Tray and
//! notifications, "Desktop notifications", on by default). The page knows what needs the player and asks once per event
//! (`tray_notify`, launcher/src/shell/trayNotify.ts): a Kiln update, mod updates, mods that did not start, a game build
//! Kiln has not verified yet. Here, per event key ([`Ledger`]):
//! - **once**: a key is decided once per run of the launcher, whatever the answer (a page loaded again asks again: no
//!   second notification);
//! - **only out of sight** ([`out_of_sight`]): the window hidden (in the tray), minimised, its page hidden, or behind the
//!   running game (not focused while the game runs). An event that comes while the window is in sight is seen there, and
//!   never notified later;
//! - **never spam**: at most [`BURST`] in [`BURST_WINDOW`]; more are dropped (each still once);
//! - **off, or no notifications here** (Steam Deck Game Mode; a Linux without notify-send or gdbus): nothing is shown,
//!   and the key is decided all the same (switching it on later brings no old ones).
//!
//! Shown with what the system already has, as the support replies are (community/posts.rs): Linux `notify-send` with
//! an action (clicking the notification, or its button, brings the launcher forward on the right page: crate::tray::open),
//! without actions where notify-send is older, else the notification service through `gdbus` without a click; Windows a
//! toast through PowerShell whose click does the same (the toast's Activated event, while the PowerShell that showed it
//! waits; the toast expires with that wait). Tauri's notification plugin has no click on the desktop, so it is not used.
//! Words (title, line, the button) come from the page in the launcher's language; nothing else is in a notification.

use serde::{Deserialize, Serialize};
use std::collections::{BTreeSet, VecDeque};
use std::sync::Mutex;
use std::time::{Duration, Instant};
use tauri::{AppHandle, Manager};

/// At most this many notifications in [`BURST_WINDOW`].
pub const BURST: usize = 3;
pub const BURST_WINDOW: Duration = Duration::from_secs(60);
/// Keys remembered (the oldest go first past this).
const REMEMBER: usize = 512;
/// Windows: how long the toast stays (and its click works).
#[cfg_attr(not(windows), allow(dead_code))]
const TOAST_MINUTES: u32 = 30;

/// What a notification is about: the page it opens (launcher/src/shell/trayNotify.ts `routeOf`).
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum Target {
    /// A Kiln update (the launcher's, with the Kiln it brings): Play, the update's notice open.
    Update,
    /// Mod updates: the main list.
    Mods,
    /// Mods that did not start: Play, where the strip says which and why.
    Start,
    /// A game build Kiln has not verified: Play, where the banner says it.
    Build,
}

/// `tray_notify`'s request.
#[derive(Debug, Clone, PartialEq, Eq, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Note {
    /// One per event ("kiln-update:available:0.2.0-dev.32.9", "mod-start:<game>:<pid>:<written>").
    pub key: String,
    pub target: Target,
    pub title: String,
    pub body: String,
    /// The button's word ("Open Kiln Launcher").
    pub action: String,
    /// The page's own visibility (document.visibilityState): a Wayland compositor does not say when a window is
    /// minimised, the page may.
    #[serde(default = "yes")]
    pub page_visible: bool,
    /// The game runs: a launcher window without the focus is behind it then.
    #[serde(default)]
    pub game_running: bool,
}

fn yes() -> bool {
    true
}

/// What became of a request.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub enum Verdict {
    /// Shown.
    Shown,
    /// This event was decided before.
    Again,
    /// The window is in sight: the player sees it there.
    InSight,
    /// "Desktop notifications" is off.
    Off,
    /// No notifications on this system.
    Unsupported,
    /// Too many just now.
    TooMany,
}

/// The main window as the system says it.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct WindowSeen {
    pub visible: bool,
    pub minimized: bool,
    pub focused: bool,
}

/// The launcher is out of the player's sight: hidden (the tray), minimised, its page hidden, or behind the running game.
pub fn out_of_sight(w: WindowSeen, page_visible: bool, game_running: bool) -> bool {
    !w.visible || w.minimized || !page_visible || (game_running && !w.focused)
}

/// The events decided this run and the last notifications' times.
#[derive(Debug, Default)]
pub struct Ledger {
    seen: BTreeSet<String>,
    order: VecDeque<String>,
    shown: VecDeque<Instant>,
}

impl Ledger {
    pub const fn new() -> Ledger {
        Ledger { seen: BTreeSet::new(), order: VecDeque::new(), shown: VecDeque::new() }
    }

    /// Decides the event `key` at `now`: once, whatever the answer (see the module docs).
    pub fn admit(&mut self, key: &str, now: Instant, supported: bool, enabled: bool, away: bool) -> Verdict {
        if self.seen.contains(key) {
            return Verdict::Again;
        }
        self.seen.insert(key.to_string());
        self.order.push_back(key.to_string());
        while self.order.len() > REMEMBER {
            if let Some(old) = self.order.pop_front() {
                self.seen.remove(&old);
            }
        }
        if !supported {
            return Verdict::Unsupported;
        }
        if !enabled {
            return Verdict::Off;
        }
        if !away {
            return Verdict::InSight;
        }
        while self.shown.front().is_some_and(|t| now.saturating_duration_since(*t) >= BURST_WINDOW) {
            self.shown.pop_front();
        }
        if self.shown.len() >= BURST {
            return Verdict::TooMany;
        }
        self.shown.push_back(now);
        Verdict::Shown
    }
}

static LEDGER: Mutex<Ledger> = Mutex::new(Ledger::new());

/// A text for a notification: no control characters, at most `max` characters (it can show on a locked screen; the
/// page sends only names and counts).
pub fn clean(s: &str, max: usize) -> String {
    s.chars().filter(|c| !c.is_control()).take(max).collect::<String>().trim().to_string()
}

/// Notifications can be shown here: Windows (PowerShell's toasts); Linux outside Game Mode with notify-send or gdbus.
pub fn supported() -> bool {
    #[cfg(windows)]
    return true;
    #[cfg(target_os = "linux")]
    return !crate::deck::detect::current().gamescope
        && (kiln_manage::util::which("notify-send").is_some() || kiln_manage::util::which("gdbus").is_some());
    #[cfg(not(any(windows, target_os = "linux")))]
    return false;
}

/// `tray_notify`: decides the event and shows it when it is to be shown (on its own thread: nothing waits for it).
pub fn notify(app: &AppHandle, note: Note) -> Verdict {
    let w = app.get_webview_window("main").map(|w| WindowSeen {
        visible: w.is_visible().unwrap_or(true),
        minimized: w.is_minimized().unwrap_or(false),
        focused: w.is_focused().unwrap_or(true),
    });
    // no main window: the launcher is quitting
    let away = w.is_some_and(|w| out_of_sight(w, note.page_visible, note.game_running));
    let enabled = crate::state::read_settings().map(|s| s.desktop_notifications).unwrap_or(true);
    let verdict = LEDGER.lock().unwrap_or_else(|e| e.into_inner()).admit(&note.key, Instant::now(), supported(), enabled, away);
    if verdict == Verdict::Shown {
        crate::commands::app::launcher_log("notify", &format!("a desktop notification ({:?}): {}", note.target, note.key));
        let (title, body, action) = (clean(&note.title, 120), clean(&note.body, 300), clean(&note.action, 40));
        let (app, target) = (app.clone(), note.target);
        let _ = std::thread::Builder::new().name("kiln-notify".into()).spawn(move || {
            show(&app, &title, &body, &action, move |app| crate::tray::open(app, Some(target)));
        });
    }
    verdict
}

#[cfg(target_os = "linux")]
fn show(app: &AppHandle, title: &str, body: &str, action: &str, then: impl FnOnce(&AppHandle)) {
    use std::process::Stdio;
    if let Some(exe) = kiln_manage::util::which("notify-send") {
        // notify-send waits (--wait) and prints the action's key: "default" is a click on the notification itself, "open"
        // its button (servers that draw buttons)
        let out = kiln_manage::hostenv::command(&exe)
            .args(["--app-name=Kiln Launcher", "--icon=kiln-launcher", "--hint=string:desktop-entry:kiln-launcher",
                &format!("--action=default={action}"), &format!("--action=open={action}"), "--wait", "--", title, body])
            .stdin(Stdio::null()).stderr(Stdio::null()).output();
        match out {
            Ok(o) if o.status.success() => {
                if matches!(String::from_utf8_lossy(&o.stdout).trim(), "default" | "open") {
                    then(app);
                }
                return;
            }
            // an older notify-send without actions: a plain one
            _ => {
                if kiln_manage::hostenv::command(&exe).args(["--app-name=Kiln Launcher", "--icon=kiln-launcher", "--", title, body])
                    .stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::null()).status().is_ok_and(|s| s.success())
                {
                    return;
                }
            }
        }
    }
    // the notification service without notify-send: no click
    if let Some(exe) = kiln_manage::util::which("gdbus") {
        let q = |s: &str| format!("'{}'", s.replace('\\', "\\\\").replace('\'', "\\'"));
        let _ = kiln_manage::hostenv::command(&exe)
            .args(["call", "--session", "--dest", "org.freedesktop.Notifications", "--object-path", "/org/freedesktop/Notifications",
                "--method", "org.freedesktop.Notifications.Notify", "'Kiln Launcher'", "0", "'kiln-launcher'", &q(title), &q(body), "[]", "{}", "10000"])
            .stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::null()).status();
    }
}

#[cfg(windows)]
fn show(app: &AppHandle, title: &str, body: &str, action: &str, then: impl FnOnce(&AppHandle)) {
    use std::os::windows::process::CommandExt;
    const CREATE_NO_WINDOW: u32 = 0x0800_0000;
    let script = toast_script(&app_id(app), title, body, action);
    let out = std::process::Command::new("powershell.exe")
        .args(["-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-EncodedCommand", &encoded_command(&script)])
        .creation_flags(CREATE_NO_WINDOW)
        .stdin(std::process::Stdio::null()).stderr(std::process::Stdio::null())
        .output();
    if out.is_ok_and(|o| String::from_utf8_lossy(&o.stdout).lines().any(|l| l.trim() == "go")) {
        then(app);
    }
}

#[cfg(not(any(target_os = "linux", windows)))]
fn show(_app: &AppHandle, _title: &str, _body: &str, _action: &str, _then: impl FnOnce(&AppHandle)) {}

/// Windows: the toast's app: the launcher's own (its Start menu shortcut carries the bundle id as its AppUserModelID:
/// Tauri's NSIS installer sets it) when that shortcut is there, else PowerShell's (a portable copy, a development run).
#[cfg(windows)]
fn app_id(app: &AppHandle) -> String {
    let installed = std::env::var_os("APPDATA").map(std::path::PathBuf::from)
        .map(|d| d.join("Microsoft").join("Windows").join("Start Menu").join("Programs").join("Kiln Launcher.lnk"))
        .is_some_and(|p| p.is_file());
    if installed { app.config().identifier.clone() } else { POWERSHELL_APP_ID.to_string() }
}

/// PowerShell's own AppUserModelID: a desktop program without a Start menu shortcut of its own may show toasts under it.
#[cfg_attr(not(any(windows, test)), allow(dead_code))]
const POWERSHELL_APP_ID: &str = "{1AC14E77-02E7-4E5D-B744-2EB1AE5198B7}\\WindowsPowerShell\\v1.0\\powershell.exe";

/// The toast's XML: the title, the line, one button; a click on the toast or its button activates it (foreground).
#[cfg_attr(not(any(windows, test)), allow(dead_code))]
fn toast_xml(title: &str, body: &str, action: &str) -> String {
    let x = |s: &str| s.replace('&', "&amp;").replace('<', "&lt;").replace('>', "&gt;").replace('"', "&quot;").replace('\'', "&apos;");
    format!(
        "<toast launch=\"kiln-open\"><visual><binding template=\"ToastGeneric\"><text>{}</text><text>{}</text></binding></visual><actions><action content=\"{}\" arguments=\"kiln-open\"/></actions></toast>",
        x(title), x(body), x(action))
}

/// The PowerShell that shows the toast and waits for its click (prints "go"), its dismissal by the player, a failure, or
/// the end of [`TOAST_MINUTES`] (the toast expires then: a click after nobody waits does nothing).
#[cfg_attr(not(any(windows, test)), allow(dead_code))]
fn toast_script(app_id: &str, title: &str, body: &str, action: &str) -> String {
    let q = |s: &str| s.replace('\'', "''");
    format!(
        "[Windows.UI.Notifications.ToastNotificationManager, Windows.UI.Notifications, ContentType = WindowsRuntime] > $null\n\
         [Windows.Data.Xml.Dom.XmlDocument, Windows.Data.Xml.Dom.XmlDocument, ContentType = WindowsRuntime] > $null\n\
         $d = New-Object Windows.Data.Xml.Dom.XmlDocument\n\
         $d.LoadXml('{xml}')\n\
         $t = [Windows.UI.Notifications.ToastNotification]::new($d)\n\
         $t.ExpirationTime = [DateTimeOffset]::Now.AddMinutes({m})\n\
         Register-ObjectEvent -InputObject $t -EventName Activated -SourceIdentifier kilnGo > $null\n\
         Register-ObjectEvent -InputObject $t -EventName Dismissed -SourceIdentifier kilnGone > $null\n\
         Register-ObjectEvent -InputObject $t -EventName Failed -SourceIdentifier kilnFailed > $null\n\
         [Windows.UI.Notifications.ToastNotificationManager]::CreateToastNotifier('{id}').Show($t)\n\
         $until = [DateTime]::Now.AddMinutes({m})\n\
         while ([DateTime]::Now -lt $until) {{\n\
         \x20 $e = Wait-Event -Timeout 60\n\
         \x20 if (-not $e) {{ continue }}\n\
         \x20 Remove-Event -EventIdentifier $e.EventIdentifier\n\
         \x20 if ($e.SourceIdentifier -eq 'kilnGo') {{ 'go'; break }}\n\
         \x20 if ($e.SourceIdentifier -eq 'kilnFailed') {{ break }}\n\
         \x20 if ($e.SourceIdentifier -eq 'kilnGone' -and [string]$e.SourceEventArgs.Reason -ne 'TimedOut') {{ break }}\n\
         }}\n",
        xml = q(&toast_xml(title, body, action)), m = TOAST_MINUTES, id = q(app_id))
}

/// `-EncodedCommand`: the script as base64 of its UTF-16LE (no quoting of the script on the command line at all).
#[cfg_attr(not(any(windows, test)), allow(dead_code))]
fn encoded_command(script: &str) -> String {
    let bytes: Vec<u8> = script.encode_utf16().flat_map(|u| u.to_le_bytes()).collect();
    base64(&bytes)
}

#[cfg_attr(not(any(windows, test)), allow(dead_code))]
fn base64(bytes: &[u8]) -> String {
    const A: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut out = String::with_capacity(bytes.len().div_ceil(3) * 4);
    for c in bytes.chunks(3) {
        let n = (c[0] as u32) << 16 | (*c.get(1).unwrap_or(&0) as u32) << 8 | *c.get(2).unwrap_or(&0) as u32;
        out.push(A[(n >> 18) as usize & 63] as char);
        out.push(A[(n >> 12) as usize & 63] as char);
        out.push(if c.len() > 1 { A[(n >> 6) as usize & 63] as char } else { '=' });
        out.push(if c.len() > 2 { A[n as usize & 63] as char } else { '=' });
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    const SHOWN: WindowSeen = WindowSeen { visible: true, minimized: false, focused: true };

    #[test]
    fn out_of_sight_is_hidden_minimised_a_hidden_page_or_behind_the_running_game() {
        assert!(!out_of_sight(SHOWN, true, false), "in front");
        assert!(!out_of_sight(SHOWN, true, true), "in front while the game runs (a second screen)");
        assert!(!out_of_sight(WindowSeen { focused: false, ..SHOWN }, true, false), "beside other windows, no game");
        assert!(out_of_sight(WindowSeen { visible: false, ..SHOWN }, true, false), "hidden in the tray");
        assert!(out_of_sight(WindowSeen { minimized: true, ..SHOWN }, true, false), "minimised");
        assert!(out_of_sight(SHOWN, false, false), "the page says it is hidden (Wayland's minimise)");
        assert!(out_of_sight(WindowSeen { focused: false, ..SHOWN }, true, true), "behind the running game");
    }

    #[test]
    fn each_event_is_decided_once_whatever_the_answer() {
        let mut l = Ledger::new();
        let t = Instant::now();
        assert_eq!(l.admit("kiln-update:available:1", t, true, true, true), Verdict::Shown);
        assert_eq!(l.admit("kiln-update:available:1", t, true, true, true), Verdict::Again, "never twice");
        assert_eq!(l.admit("mod-start:a", t, true, true, false), Verdict::InSight);
        assert_eq!(l.admit("mod-start:a", t, true, true, true), Verdict::Again, "seen in the window: never notified later");
        assert_eq!(l.admit("build:x", t, true, false, true), Verdict::Off);
        assert_eq!(l.admit("build:x", t, true, true, true), Verdict::Again, "switched on later: no old ones");
        assert_eq!(l.admit("mods:y", t, false, true, true), Verdict::Unsupported);
        assert_eq!(l.admit("mods:y", t, true, true, true), Verdict::Again);
    }

    #[test]
    fn never_more_than_a_burst_in_a_minute() {
        let mut l = Ledger::new();
        let t = Instant::now();
        for i in 0..BURST {
            assert_eq!(l.admit(&format!("k{i}"), t, true, true, true), Verdict::Shown);
        }
        assert_eq!(l.admit("one-too-many", t + Duration::from_secs(10), true, true, true), Verdict::TooMany);
        assert_eq!(l.admit("one-too-many", t + BURST_WINDOW * 2, true, true, true), Verdict::Again, "dropped, still once");
        assert_eq!(l.admit("later", t + BURST_WINDOW, true, true, true), Verdict::Shown, "a minute on: room again");
        // decisions that show nothing take no room
        let mut l = Ledger::new();
        for i in 0..10 {
            assert_eq!(l.admit(&format!("s{i}"), t, true, true, false), Verdict::InSight);
        }
        assert_eq!(l.admit("away", t, true, true, true), Verdict::Shown);
    }

    #[test]
    fn the_ledger_forgets_the_oldest_keys_past_its_size() {
        let mut l = Ledger::new();
        let t = Instant::now();
        for i in 0..REMEMBER + 5 {
            l.admit(&format!("k{i}"), t, true, true, false);
        }
        assert_eq!(l.seen.len(), REMEMBER);
        assert_eq!(l.admit(&format!("k{}", REMEMBER + 4), t, true, true, false), Verdict::Again);
    }

    #[test]
    fn a_request_reads_as_the_page_sends_it() {
        let n: Note = serde_json::from_str(r#"{"key":"mods:a@2","target":"mods","title":"Mod updates","body":"2 mods","action":"Open Kiln Launcher","pageVisible":false,"gameRunning":true}"#).unwrap();
        assert_eq!(n.target, Target::Mods);
        assert!(!n.page_visible && n.game_running);
        let n: Note = serde_json::from_str(r#"{"key":"k","target":"build","title":"t","body":"b","action":"a"}"#).unwrap();
        assert!(n.page_visible && !n.game_running, "an older page: visible, no game");
        assert_eq!(serde_json::to_value(Verdict::InSight).unwrap(), "inSight");
    }

    #[test]
    fn texts_lose_control_characters_and_their_tail() {
        assert_eq!(clean("Kiln\n0.2.0\u{7}", 120), "Kiln0.2.0");
        assert_eq!(clean("abcdef", 3), "abc");
    }

    #[test]
    fn the_toast_escapes_its_words_and_its_script_needs_no_quoting() {
        let xml = toast_xml("Mods <did not> start", "\"Vein\" & 'Ore'", "Open");
        assert!(xml.contains("Mods &lt;did not&gt; start"));
        assert!(xml.contains("&quot;Vein&quot; &amp; &apos;Ore&apos;"));
        let script = toast_script(POWERSHELL_APP_ID, "It's", "b", "Open");
        assert!(script.contains("$d.LoadXml('<toast"), "the XML in single quotes");
        assert!(!script.contains("It's") || script.contains("It&apos;s"), "a quote in a word never ends the string");
        assert!(script.contains("CreateToastNotifier('{1AC14E77"));
        assert!(script.contains("'go'; break"));
        assert_eq!(base64(b""), "");
        assert_eq!(base64(b"f"), "Zg==");
        assert_eq!(base64(b"fo"), "Zm8=");
        assert_eq!(base64(b"foo"), "Zm9v");
        assert_eq!(base64(b"foobar"), "Zm9vYmFy");
        // "a" in UTF-16LE is 61 00
        assert_eq!(encoded_command("a"), "YQA=");
    }
}
