//! (0.2.0-dev.32.9) The tray icon and "Keep running in the tray when closed" (Settings > General > Tray and
//! notifications). The owner, 12-01: a launcher that is hidden, minimised or closed to the background while the game runs
//! must still be able to offer its updates; crate::notify says them as desktop notifications, this module keeps the
//! launcher running when its window is closed and gives the player a way back.
//!
//! - **The icon** (Tauri's tray: Windows' notification area, Linux StatusNotifierItem through libayatana-appindicator3)
//!   is up only while the setting is on and the system has a tray ([`support`]); its menu: Open Kiln Launcher, Play,
//!   Check for updates, Quit (words from the page, [`set_menu`]; English until it sends them). Windows: a left click
//!   opens the launcher too. Each item but Quit brings the window forward and tells the page what to do (`kiln://tray`).
//! - **The close** ([`close_requested`], from lib.rs before crate::webproc): with the setting on and the icon up, the
//!   main window's close hides it instead; nothing else stops (servers it supervises, the watcher, the self-update's
//!   checks). Never while the page's web process has ended or its fallback screen is up, and never without an icon to
//!   come back through (Linux: a StatusNotifier host on the session bus, looked at again at each close). The page's close
//!   guard asks `tray_hidden` first and leaves a hidden window alone (launcher/src/shell/closeGuard.ts).
//! - **Quit** ([`quit`]): the launcher quits as Deck's Quit does; with unsaved work the window comes back and closes the
//!   ordinary way, so the page still asks.
//! - **Another start** while hidden: the peers folder says this launcher is in the tray (crate::peers::mark_tray), so the
//!   new launcher brings this window forward by itself and quits (launcher/src/shell/AlreadyRunning.tsx).
//! - **No tray** ([`NoTray`]): Steam Deck Game Mode (gamescope), a Linux desktop without a StatusNotifier host (GNOME
//!   without the AppIndicator extension) or without the appindicator library, macOS. Then closing quits, as it always
//!   did, and Settings says why the switch is off. Nothing else changes, nothing is shown.
//!
//! docs/kiln/launcher/app.md, "Tray and desktop notifications".

use serde::{Deserialize, Serialize};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Mutex, MutexGuard};
use tauri::{AppHandle, Emitter, Manager};

/// `kiln://tray`: a tray item or a notification asks the page for something ([`TrayEvent`]).
pub const EVENT: &str = "kiln://tray";
/// The icon's id (one icon).
const ID: &str = "kiln-tray";
/// The menu items' ids (menu events are global in Tauri: only these are ours).
const OPEN: &str = "kiln-tray-open";
const PLAY: &str = "kiln-tray-play";
const CHECK: &str = "kiln-tray-check";
const QUIT: &str = "kiln-tray-quit";
/// How long a look at the StatusNotifier host is reused (Linux).
#[cfg(target_os = "linux")]
const HOST_FRESH: std::time::Duration = std::time::Duration::from_secs(2);
/// (review) Linux, while the window is hidden in the tray: how often the tray is looked at, and how many looks in a row
/// without it bring the window back ([`watch_host`]).
#[cfg(target_os = "linux")]
const HOST_WATCH_EVERY: std::time::Duration = std::time::Duration::from_secs(5);
#[cfg(target_os = "linux")]
const HOST_GONE_CHECKS: u32 = 2;

/// Why this system has no tray.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub enum NoTray {
    /// Steam Deck Game Mode (a gamescope session): no tray, no notifications.
    Gamescope,
    /// No StatusNotifier host on the session bus (KDE's tray, GNOME's AppIndicator extension, a bar's tray).
    NoHost,
    /// Neither libayatana-appindicator3 nor libappindicator3 can be loaded.
    NoLibrary,
    /// None on this system (macOS).
    Platform,
}

/// What the system has for a tray, as [`tray_support`] decides it.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Probe {
    pub linux: bool,
    pub windows: bool,
    pub gamescope: bool,
    /// Linux: the appindicator library can be loaded.
    pub library: bool,
    /// Linux: a StatusNotifier host is on the session bus.
    pub host: bool,
}

/// Whether a tray icon can be shown and found again (Windows always; Linux with the library and a host, never in Game
/// Mode).
pub fn tray_support(p: Probe) -> Result<(), NoTray> {
    if p.windows {
        return Ok(());
    }
    if !p.linux {
        return Err(NoTray::Platform);
    }
    if p.gamescope {
        return Err(NoTray::Gamescope);
    }
    if !p.library {
        return Err(NoTray::NoLibrary);
    }
    if !p.host {
        return Err(NoTray::NoHost);
    }
    Ok(())
}

/// What the main window's close does.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum OnClose {
    /// Hide the window; the launcher keeps running in the tray.
    Hide,
    /// The close as before (crate::webproc, the page's close guard).
    Close,
}

/// The close's decision: hide only with the setting on (`keep`), the icon up and still findable (`icon`), not after the
/// tray's Quit (`quitting`), and not while the page is gone (its web process ended: a dead window is never kept).
pub fn on_close(keep: bool, icon: bool, quitting: bool, page_gone: bool) -> OnClose {
    if keep && icon && !quitting && !page_gone { OnClose::Hide } else { OnClose::Close }
}

/// The menu's words in the launcher's language (en.json `shell.tray.*`).
#[derive(Debug, Clone, PartialEq, Eq, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TrayTexts {
    pub open: String,
    pub play: String,
    pub check: String,
    pub quit: String,
}

impl Default for TrayTexts {
    fn default() -> Self {
        TrayTexts { open: "Open Kiln Launcher".into(), play: "Play".into(), check: "Check for updates".into(), quit: "Quit".into() }
    }
}

/// What a tray item or a notification asks the page (`kiln://tray`).
#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct TrayEvent {
    /// "open" (a page, `target`), "play" (Play, as its button), "check" (Check for updates); "hidden" / "shown" (the
    /// window went into the tray or came back: launcher/src/shell/pageHidden.ts).
    pub kind: &'static str,
    /// For "open": what the notification was about (crate::notify::Target); none: the page as it was.
    #[serde(skip_serializing_if = "Option::is_none")]
    pub target: Option<crate::notify::Target>,
}

/// `tray_status`: what Settings shows.
#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct TrayStatus {
    /// A tray icon can be shown here.
    pub tray: bool,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub no_tray: Option<NoTray>,
    /// Desktop notifications can be shown here (crate::notify::supported).
    pub notifications: bool,
    /// The icon is up now.
    pub active: bool,
    /// The window is hidden in the tray now.
    pub hidden: bool,
}

#[derive(Clone)]
struct Items {
    open: tauri::menu::MenuItem<tauri::Wry>,
    play: tauri::menu::MenuItem<tauri::Wry>,
    check: tauri::menu::MenuItem<tauri::Wry>,
    quit: tauri::menu::MenuItem<tauri::Wry>,
}

struct State {
    /// The setting.
    keep: bool,
    /// The icon is up.
    shown: bool,
    texts: TrayTexts,
    can_play: bool,
    /// The menu, once the icon was made (made once: Tauri's menu listeners are never removed, so the icon is hidden, not
    /// dropped, when the setting goes off).
    items: Option<Items>,
    /// Making the icon failed (a library that loads but does not work): not tried again this start.
    broken: bool,
}

static STATE: Mutex<State> = Mutex::new(State { keep: false, shown: false, texts: TrayTexts { open: String::new(), play: String::new(), check: String::new(), quit: String::new() }, can_play: true, items: None, broken: false });
/// Only one thread makes the icon (never held by the main thread's handlers: making it waits for the main thread).
static BUILD: Mutex<()> = Mutex::new(());
/// The tray's Quit asked the window to close: that one close quits.
static QUITTING: AtomicBool = AtomicBool::new(false);
/// The tray hid the window (and nothing showed it since).
static HIDDEN: AtomicBool = AtomicBool::new(false);

/// Never held while calling into Tauri (those calls wait for the main thread, whose handlers take this lock).
fn state() -> MutexGuard<'static, State> {
    STATE.lock().unwrap_or_else(|e| e.into_inner())
}

fn texts(st: &State) -> TrayTexts {
    if st.texts.open.is_empty() { TrayTexts::default() } else { st.texts.clone() }
}

fn log(msg: &str) {
    crate::commands::app::launcher_log("tray", msg);
}

// ---------------------------------------------------------------- what the system has

/// This system's tray, looked at now (Linux: the host again, at most every [`HOST_FRESH`]).
pub fn support() -> Result<(), NoTray> {
    tray_support(Probe {
        linux: cfg!(target_os = "linux"),
        windows: cfg!(windows),
        gamescope: crate::deck::detect::current().gamescope,
        library: library(),
        host: host(),
    })
}

/// Linux: libayatana-appindicator3 (or the older libappindicator3) loads. Tauri's tray loads it the same way and panics
/// without it, so the icon is never made without this. Looked at once.
#[cfg(target_os = "linux")]
fn library() -> bool {
    static LOADS: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    *LOADS.get_or_init(|| {
        ["libayatana-appindicator3.so.1", "libappindicator3.so.1"].iter().any(|name| {
            let c = std::ffi::CString::new(*name).unwrap();
            // SAFETY: dlopen with a valid C string; the handle is kept (the tray loads the same library again).
            !unsafe { libc::dlopen(c.as_ptr(), libc::RTLD_LAZY) }.is_null()
        })
    })
}

#[cfg(not(target_os = "linux"))]
fn library() -> bool {
    true
}

/// Linux: a StatusNotifier host (`org.kde.StatusNotifierWatcher`) owns its name on the session bus: KDE Plasma, GNOME
/// with the AppIndicator extension, a bar with a tray (waybar, …). Without one the icon would be nowhere to be seen.
#[cfg(target_os = "linux")]
fn host() -> bool {
    use std::time::Instant;
    static LAST: Mutex<Option<(Instant, bool)>> = Mutex::new(None);
    if let Some((at, up)) = *LAST.lock().unwrap_or_else(|e| e.into_inner())
        && at.elapsed() < HOST_FRESH
    {
        return up;
    }
    let up = name_has_owner("org.kde.StatusNotifierWatcher");
    *LAST.lock().unwrap_or_else(|e| e.into_inner()) = Some((Instant::now(), up));
    up
}

#[cfg(target_os = "linux")]
fn name_has_owner(name: &str) -> bool {
    use gtk::gio;
    use gtk::glib::prelude::*;
    let Ok(bus) = gio::bus_get_sync(gio::BusType::Session, gio::Cancellable::NONE) else { return false };
    bus.call_sync(Some("org.freedesktop.DBus"), "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameHasOwner",
        Some(&(name,).to_variant()), Some(gtk::glib::VariantTy::new("(b)").unwrap()), gio::DBusCallFlags::NONE, 500, gio::Cancellable::NONE)
        .ok()
        .and_then(|v| v.get::<(bool,)>())
        .is_some_and(|(owned,)| owned)
}

#[cfg(not(target_os = "linux"))]
fn host() -> bool {
    true
}

// ---------------------------------------------------------------- the icon

/// At start (after the data folder's gate): the icon, when the setting is on.
pub fn start(app: &AppHandle) {
    let keep = crate::state::read_settings().map(|s| s.tray_on_close).unwrap_or(false);
    if !keep {
        return;
    }
    let app = app.clone();
    let _ = std::thread::Builder::new().name("kiln-tray".into()).spawn(move || apply(&app, true));
}

/// The setting is `keep` now (a start, a settings save, Settings opened): the icon goes up or away.
pub fn apply(app: &AppHandle, keep: bool) {
    let _one = BUILD.lock().unwrap_or_else(|e| e.into_inner());
    let available = support();
    let want = keep && available.is_ok();
    let (need, snapshot) = {
        let mut st = state();
        st.keep = keep;
        (want && st.items.is_none() && !st.broken, (texts(&st), st.can_play))
    };
    if need {
        let made = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| build(app, &snapshot.0, snapshot.1)));
        let mut st = state();
        match made {
            Ok(Ok(items)) => {
                st.items = Some(items);
                drop(st);
                log("the tray icon is up (Keep running in the tray when closed)");
            }
            Ok(Err(e)) => {
                st.broken = true;
                drop(st);
                log(&format!("the tray icon could not be made: {e}; closing the window quits the launcher"));
            }
            Err(_) => {
                st.broken = true;
                drop(st);
                log("the tray icon could not be made (a panic in the tray library); closing the window quits the launcher");
            }
        }
    } else if keep && let Err(why) = available {
        log(&format!("no tray here ({why:?}): closing the window quits the launcher"));
    }
    let made = state().items.is_some();
    if made && let Some(icon) = app.tray_by_id(ID) {
        let _ = icon.set_visible(want);
    }
    state().shown = want && made;
}

fn build(app: &AppHandle, texts: &TrayTexts, can_play: bool) -> tauri::Result<Items> {
    use tauri::menu::{Menu, MenuItem, PredefinedMenuItem};
    use tauri::tray::TrayIconBuilder;
    let open = MenuItem::with_id(app, OPEN, &texts.open, true, None::<&str>)?;
    let play = MenuItem::with_id(app, PLAY, &texts.play, can_play, None::<&str>)?;
    let check = MenuItem::with_id(app, CHECK, &texts.check, true, None::<&str>)?;
    let quit = MenuItem::with_id(app, QUIT, &texts.quit, true, None::<&str>)?;
    let line = PredefinedMenuItem::separator(app)?;
    let menu = Menu::with_items(app, &[&open, &play, &check, &line, &quit])?;
    let mut b = TrayIconBuilder::with_id(ID)
        .menu(&menu)
        .tooltip("Kiln Launcher")
        // Windows: the left click opens the launcher, the right click the menu (Linux trays always open the menu)
        .show_menu_on_left_click(false)
        .on_menu_event(|app, e| menu_event(app, e.id().as_ref()))
        .on_tray_icon_event(|icon, e| icon_event(icon.app_handle(), e));
    if let Some(image) = app.default_window_icon() {
        b = b.icon(image.clone());
    }
    b.build(app)?;
    Ok(Items { open, play, check, quit })
}

fn menu_event(app: &AppHandle, id: &str) {
    match id {
        OPEN => open(app, None),
        PLAY => ask(app, "play"),
        CHECK => ask(app, "check"),
        QUIT => quit(app),
        _ => {}
    }
}

fn icon_event(app: &AppHandle, e: tauri::tray::TrayIconEvent) {
    use tauri::tray::{MouseButton, MouseButtonState, TrayIconEvent};
    if matches!(e, TrayIconEvent::Click { button: MouseButton::Left, button_state: MouseButtonState::Up, .. } | TrayIconEvent::DoubleClick { button: MouseButton::Left, .. }) {
        open(app, None);
    }
}

/// The page's words for the menu and whether Play can start now (`tray_menu`).
pub fn set_menu(texts: TrayTexts, can_play: bool) {
    let items = {
        let mut st = state();
        let same = st.texts == texts && st.can_play == can_play;
        st.texts = texts.clone();
        st.can_play = can_play;
        if same { None } else { st.items.clone() }
    };
    if let Some(i) = items {
        let _ = i.open.set_text(&texts.open);
        let _ = i.play.set_text(&texts.play);
        let _ = i.play.set_enabled(can_play);
        let _ = i.check.set_text(&texts.check);
        let _ = i.quit.set_text(&texts.quit);
    }
}

/// `tray_status`. Settings opened: a host that came up since (a bar started after the launcher) brings the icon now.
pub fn status(app: &AppHandle) -> TrayStatus {
    let available = support();
    let (keep, shown, made, broken) = {
        let st = state();
        (st.keep, st.shown, st.items.is_some(), st.broken)
    };
    if keep && available.is_ok() && !shown && !broken {
        apply(app, true);
    } else if keep && shown && available.is_err() && made {
        // the host went away: the icon cannot be found, so the window is not hidden into it either (close_requested)
        apply(app, true);
    }
    TrayStatus {
        tray: available.is_ok() && !broken,
        no_tray: available.err(),
        notifications: crate::notify::supported(),
        active: state().shown,
        hidden: hidden(app),
    }
}

// ---------------------------------------------------------------- the window

/// The main window's close request, before crate::webproc (lib.rs): true when the window was hidden into the tray
/// (the caller stops the close). The main thread.
pub fn close_requested(window: &tauri::Window) -> bool {
    let quitting = QUITTING.swap(false, Ordering::SeqCst);
    let (keep, shown) = {
        let st = state();
        (st.keep, st.shown)
    };
    // the icon must still be findable now (a bar that ended took its tray with it)
    let icon = shown && support().is_ok();
    if on_close(keep, icon, quitting, crate::webproc::page_gone()) == OnClose::Close {
        return false;
    }
    if window.hide().is_err() {
        return false;
    }
    if set_hidden(window.app_handle(), true) {
        log("the window was closed: the launcher keeps running in the tray");
    }
    #[cfg(target_os = "linux")]
    watch_host(window.app_handle());
    true
}

/// (review) Linux: a window hidden in the tray whose tray went away afterwards (the bar ended, GNOME's AppIndicator
/// extension was switched off) comes back by itself after [`HOST_GONE_CHECKS`] looks [`HOST_WATCH_EVERY`] apart (a tray
/// that restarts takes a moment): with no icon to return through, only another start would bring it back.
#[cfg(target_os = "linux")]
fn watch_host(app: &AppHandle) {
    static ONCE: std::sync::Once = std::sync::Once::new();
    ONCE.call_once(|| {
        let app = app.clone();
        let _ = std::thread::Builder::new().name("kiln-tray-host".into()).spawn(move || {
            let mut gone = 0;
            loop {
                std::thread::sleep(HOST_WATCH_EVERY);
                if !HIDDEN.load(Ordering::SeqCst) {
                    gone = 0;
                    continue;
                }
                gone = if support().is_ok() { 0 } else { gone + 1 };
                if gone >= HOST_GONE_CHECKS {
                    gone = 0;
                    log("the tray went away while the window was hidden in it: the window comes back");
                    show_window(&app);
                }
            }
        });
    });
}

/// (review) The window went into the tray (`on`) or came back: the flag, the peers mark (another start brings a hidden
/// window forward by itself) and the page (`kiln://tray` "hidden" / "shown": its update countdown waits while hidden,
/// and WebView2 is not told the window is hidden), together under one lock, so the mark always says the last change
/// (a close and a show on two threads left a mark on a shown window). True when it changed.
fn set_hidden(app: &AppHandle, on: bool) -> bool {
    static ONE: Mutex<()> = Mutex::new(());
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    if HIDDEN.swap(on, Ordering::SeqCst) == on {
        return false;
    }
    crate::peers::mark_tray(on);
    let _ = app.emit(EVENT, TrayEvent { kind: if on { "hidden" } else { "shown" }, target: None });
    true
}

/// The window is hidden in the tray now (`tray_hidden`: the page's close guard leaves such a window alone).
pub fn hidden(app: &AppHandle) -> bool {
    HIDDEN.load(Ordering::SeqCst) && app.get_webview_window("main").is_some_and(|w| !w.is_visible().unwrap_or(true))
}

/// The window comes forward (shown, restored, focused): the tray's items, a notification, another start's request.
pub fn show_window(app: &AppHandle) {
    if let Some(w) = app.get_webview_window("main") {
        let _ = w.unminimize();
        let _ = w.show();
        let _ = w.set_focus();
    }
    set_hidden(app, false);
}

/// Open Kiln Launcher (and a notification's click: the page about `target`).
pub fn open(app: &AppHandle, target: Option<crate::notify::Target>) {
    show_window(app);
    let _ = app.emit(EVENT, TrayEvent { kind: "open", target });
}

/// Play / Check for updates: the window comes forward and the page does it (Play's checks and dialogs are the page's).
fn ask(app: &AppHandle, kind: &'static str) {
    show_window(app);
    let _ = app.emit(EVENT, TrayEvent { kind, target: None });
}

/// The next close request closes (never hides into the tray): another launcher asked this one to close (crate::peers).
pub fn quit_next_close() {
    QUITTING.store(true, Ordering::SeqCst);
}

/// The tray's Quit: the launcher quits as Deck's Quit does. Unsaved work (Pack Studio, an editor, a save being written)
/// brings the window back and closes it the ordinary way, so the page asks first.
pub fn quit(app: &AppHandle) {
    if crate::webproc::unsaved() && !crate::webproc::page_gone()
        && let Some(w) = app.get_webview_window("main")
    {
        QUITTING.store(true, Ordering::SeqCst);
        show_window(app);
        let _ = w.close();
        return;
    }
    log("the tray's Quit: the launcher quits");
    app.exit(0);
}

#[cfg(test)]
mod tests {
    use super::*;

    const LINUX: Probe = Probe { linux: true, windows: false, gamescope: false, library: true, host: true };

    #[test]
    fn windows_always_has_a_tray_linux_needs_the_library_and_a_host() {
        assert_eq!(tray_support(Probe { linux: false, windows: true, gamescope: false, library: false, host: false }), Ok(()));
        assert_eq!(tray_support(LINUX), Ok(()));
        assert_eq!(tray_support(Probe { host: false, ..LINUX }), Err(NoTray::NoHost), "GNOME without the AppIndicator extension");
        assert_eq!(tray_support(Probe { library: false, ..LINUX }), Err(NoTray::NoLibrary));
        assert_eq!(tray_support(Probe { library: false, host: false, ..LINUX }), Err(NoTray::NoLibrary), "the library is said first");
        assert_eq!(tray_support(Probe { linux: false, ..LINUX }), Err(NoTray::Platform), "macOS");
    }

    #[test]
    fn steam_deck_game_mode_has_no_tray_whatever_else_is_there() {
        assert_eq!(tray_support(Probe { gamescope: true, ..LINUX }), Err(NoTray::Gamescope));
    }

    #[test]
    fn the_close_hides_only_with_the_setting_on_and_an_icon_to_come_back_through() {
        assert_eq!(on_close(true, true, false, false), OnClose::Hide);
        assert_eq!(on_close(false, true, false, false), OnClose::Close, "the setting off: closing quits, as always");
        assert_eq!(on_close(true, false, false, false), OnClose::Close, "no icon (no tray here, or its host went away)");
    }

    #[test]
    fn the_trays_quit_and_a_dead_page_always_close() {
        assert_eq!(on_close(true, true, true, false), OnClose::Close, "the tray's Quit: that close quits");
        assert_eq!(on_close(true, true, false, true), OnClose::Close, "the page's web process ended: never kept hidden");
    }

    #[test]
    fn the_default_menu_words_are_en_jsons() {
        let en: serde_json::Value = serde_json::from_str(include_str!("../../src/i18n/en.json")).unwrap();
        let d = TrayTexts::default();
        let menu = &en["shell"]["tray"]["menu"];
        assert_eq!(menu["open"], d.open.as_str());
        assert_eq!(menu["play"], d.play.as_str());
        assert_eq!(menu["check"], d.check.as_str());
        assert_eq!(menu["quit"], d.quit.as_str());
    }

    #[test]
    fn the_page_hears_what_an_item_or_a_notification_asks() {
        let e = serde_json::to_value(TrayEvent { kind: "open", target: Some(crate::notify::Target::Update) }).unwrap();
        assert_eq!(e, serde_json::json!({ "kind": "open", "target": "update" }));
        let e = serde_json::to_value(TrayEvent { kind: "play", target: None }).unwrap();
        assert_eq!(e, serde_json::json!({ "kind": "play" }));
        let s = serde_json::to_value(TrayStatus { tray: false, no_tray: Some(NoTray::NoHost), notifications: true, active: false, hidden: false }).unwrap();
        assert_eq!(s["noTray"], "noHost");
    }
}
