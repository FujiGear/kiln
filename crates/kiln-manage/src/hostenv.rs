// SPDX-License-Identifier: MIT
//! The environment of programs the launcher starts on the host.
//!
//! The launcher's Linux AppImage runs under AppRun, which points the process at the files inside the mounted image:
//! `PYTHONHOME`, `PYTHONPATH`, `PERLLIB`, `LD_LIBRARY_PATH`, `PATH`, `XDG_DATA_DIRS`, `QT_PLUGIN_PATH`,
//! `GSETTINGS_SCHEMA_DIR`, the GStreamer plugin paths, all with entries under `$APPDIR`. A child process inherits them.
//! On 2026-11-11 a player pressed Play while Steam was closed: `xdg-open steam://...` started Steam with that
//! environment, Proton's launch script (Python) found no standard library under `PYTHONHOME=$APPDIR/usr/` ("Fatal
//! Python error: Failed to import encodings module"), and every game start of that Steam session ended within two
//! seconds, before the game's exe ran.
//!
//! So a program of the host is started through [`command`] (or a `Command` passed to [`clean`]): every entry under
//! `$APPDIR` is taken out of every variable, a variable left empty is removed, and the AppImage's own variables
//! (`APPDIR`, `APPIMAGE`, `ARGV0`, `OWD`) do not go along. Outside an AppImage (`APPDIR` unset) nothing changes.
//!
//! The desktop's opener (xdg-open, kde-open, gio, gdbus: the launcher's "Open folder", "Open", links) goes through
//! [`desktop_command`]: the session's environment as it was before the AppImage started, as far as it can be told
//! (kiln#164), and a working folder outside the AppImage's mount.
use std::ffi::{OsStr, OsString};
use std::process::Command;

/// The AppImage runtime's own variables: of no use to a program of the host.
#[cfg(unix)]
const OWN: [&str; 4] = ["APPDIR", "APPIMAGE", "ARGV0", "OWD"];

/// The Linux launcher's software mode (launcher/src-tauri/src/render.rs) sets these for its own webview, and names the
/// ones it set (not the user's own) in [`RENDER_SET`], comma-separated; so does its choice against WebKit's DMA-BUF
/// renderer (`WEBKIT_DISABLE_DMABUF_RENDERER`, 0.2.0-dev.29.19: set only where that renderer failed), and its switch to
/// X11 on Wayland (`GDK_BACKEND=x11`, 0.2.0-dev.30: only where WebKit drew without the GPU on Wayland), and its opt-in
/// past Ubuntu WebKit's NVIDIA block (`WEBKIT_FORCE_DMABUF_RENDERER`, with the shared-memory step
/// `WEBKIT_DMABUF_RENDERER_FORCE_SHM`, 0.2.0-dev.30.7). They are the launcher's, not the host's: a Steam, game or server
/// it starts would draw its own window in software (or without DMA-BUF, or past a driver guard it never asked to pass),
/// so a program of the host never gets them.
pub const RENDER_VARS: [&str; 7] = [
    "WEBKIT_DISABLE_COMPOSITING_MODE",
    "WEBKIT_SKIA_ENABLE_CPU_RENDERING",
    "LIBGL_ALWAYS_SOFTWARE",
    "WEBKIT_DISABLE_DMABUF_RENDERER",
    "GDK_BACKEND",
    "WEBKIT_FORCE_DMABUF_RENDERER",
    "WEBKIT_DMABUF_RENDERER_FORCE_SHM",
];
pub const RENDER_SET: &str = "KILN_LAUNCHER_RENDER_SET";
/// (dev.29.18) The Linux launcher turns WebKit's process sandbox off for its own webview when the player chose so
/// (launcher/src-tauri/src/sandbox.rs) and names the variable in [`SANDBOX_SET`] when it set it (not the player's own).
/// A browser or another WebKit program the launcher starts keeps its sandbox: a program of the host never gets it.
pub const SANDBOX_VARS: [&str; 1] = ["WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS"];
pub const SANDBOX_SET: &str = "KILN_LAUNCHER_SANDBOX_SET";

/// Each list variable and the launcher's own variables it may name: what the launcher set for its webview only.
#[cfg(unix)]
const LAUNCHER_ONLY: [(&str, &[&str]); 2] = [(RENDER_SET, &RENDER_VARS), (SANDBOX_SET, &SANDBOX_VARS)];

/// [`RENDER_SET`], [`SANDBOX_SET`] and the variables they name ([`RENDER_VARS`], [`SANDBOX_VARS`]), as removals. Any
/// other name in a list is left alone.
#[cfg(unix)]
fn launcher_only_removals(vars: &[(OsString, OsString)]) -> Vec<(OsString, Option<OsString>)> {
    let mut out: Vec<(OsString, Option<OsString>)> = Vec::new();
    for (set, names) in LAUNCHER_ONLY {
        let Some((_, list)) = vars.iter().find(|(k, _)| k == set) else { continue };
        let list = list.to_string_lossy();
        out.extend(names.iter()
            .filter(|v| list.split(',').any(|x| x.trim() == **v) && vars.iter().any(|(k, _)| k == **v))
            .map(|v| (OsString::from(v), None)));
        out.push((OsString::from(set), None));
    }
    out
}

/// What has to change in `vars` (a process environment) before a host program gets it: `(name, None)` removes the
/// variable, `(name, Some(value))` replaces it. The launcher's own software-mode variables ([`RENDER_SET`]) always
/// go; the rest is empty when `APPDIR` is unset or empty.
///
/// A value is read as a `:`-separated list (a single path is a list of one). An entry is the AppImage's when it is
/// `$APPDIR` or lies under it; AppRun writes `$APPDIR/usr/lib/:$OLD`, so with nothing in `$OLD` the list ends in an
/// empty entry, which for `PATH`-like variables means the current folder: empty entries at the ends go with them.
#[cfg(unix)]
pub fn changes<I>(vars: I) -> Vec<(OsString, Option<OsString>)>
where
    I: IntoIterator<Item = (OsString, OsString)>,
{
    use std::os::unix::ffi::{OsStrExt, OsStringExt};
    let vars: Vec<(OsString, OsString)> = vars.into_iter().collect();
    let mut out = launcher_only_removals(&vars);
    let Some(appdir) = appdir_of(&vars) else { return out };
    let inside = |entry: &[u8]| under(entry, &appdir);
    for (name, value) in &vars {
        if out.iter().any(|(k, _)| k == name) {
            continue;  // a software-mode variable already removed
        }
        if OWN.iter().any(|own| name == own) {
            out.push((name.clone(), None));
            continue;
        }
        let entries: Vec<&[u8]> = value.as_bytes().split(|b| *b == b':').collect();
        if !entries.iter().any(|e| inside(e)) { continue; }
        let mut kept: Vec<&[u8]> = entries.into_iter().filter(|e| !inside(e)).collect();
        while kept.last().is_some_and(|e| e.is_empty()) { kept.pop(); }
        while kept.first().is_some_and(|e| e.is_empty()) { kept.remove(0); }
        out.push((name.clone(), (!kept.is_empty()).then(|| OsString::from_vec(kept.join(&b':')))));
    }
    out
}

/// Windows has no AppImage: nothing to change.
#[cfg(not(unix))]
pub fn changes<I>(_vars: I) -> Vec<(OsString, Option<OsString>)>
where
    I: IntoIterator<Item = (OsString, OsString)>,
{
    Vec::new()
}

/// Applies [`changes`] of `vars` to `cmd`. Call it before the caller's own `env` calls: those then win.
pub fn clean_with<I>(cmd: &mut Command, vars: I) -> &mut Command
where
    I: IntoIterator<Item = (OsString, OsString)>,
{
    for (name, value) in changes(vars) {
        match value {
            Some(v) => cmd.env(name, v),
            None => cmd.env_remove(name),
        };
    }
    cmd
}

/// Takes the AppImage's entries out of what `cmd` inherits from this process.
pub fn clean(cmd: &mut Command) -> &mut Command {
    clean_with(cmd, std::env::vars_os())
}

/// A `Command` for a program of the host (Steam, Wine, SteamCMD, tar, ssh, an archive tool): it inherits this
/// process's environment without the AppImage's entries. The desktop's opener: [`desktop_command`].
pub fn command<S: AsRef<OsStr>>(program: S) -> Command {
    let mut cmd = Command::new(program);
    clean(&mut cmd);
    cmd
}

/// The variables a desktop gives the program it starts, for its first window only (Wayland's xdg-activation token, the
/// X11 startup id): the launcher's own, used once by its window.
#[cfg(unix)]
const START_TOKENS: [&str; 2] = ["XDG_ACTIVATION_TOKEN", "DESKTOP_STARTUP_ID"];

/// What the AppImage's start sets that is no path, so [`changes`] cannot tell it from the host's: the GTK hook
/// (apprun-hooks/linuxdeploy-plugin-gtk.sh) sets `GTK_THEME` to `$APPIMAGE_GTK_THEME`, by default `Adwaita:light` or
/// `Adwaita:dark` after the desktop's colour scheme; AppRun sets `PYTHONDONTWRITEBYTECODE=1`.
#[cfg(unix)]
fn appimage_values(vars: &[(OsString, OsString)]) -> Vec<(OsString, Option<OsString>)> {
    let get = |name: &str| vars.iter().find(|(k, _)| k == name).map(|(_, v)| v.as_os_str());
    let mut out = Vec::new();
    if let Some(theme) = get("GTK_THEME")
        && (theme == "Adwaita:light" || theme == "Adwaita:dark" || get("APPIMAGE_GTK_THEME").is_some_and(|t| t == theme))
    {
        out.push((OsString::from("GTK_THEME"), None));
    }
    if get("PYTHONDONTWRITEBYTECODE").is_some_and(|v| v == "1") {
        out.push((OsString::from("PYTHONDONTWRITEBYTECODE"), None));
    }
    out
}

/// `XDG_DATA_DIRS` as the session had it before the AppImage started: the GTK hook writes `$APPDIR/usr/share:/usr/share:`
/// in front of it and AppRun `$APPDIR/usr/share/:` in front of that. [`changes`] takes the `$APPDIR` entries out and
/// keeps the hook's `/usr/share`, which moves the system's folder ahead of the session's (Flatpak's exports, the
/// desktop's own): the list a program sees is no longer the session's (KDE keeps its application cache per list). The
/// hook's pair is exactly `$APPDIR/usr/share` followed by `/usr/share`; any other `/usr/share` is the session's. None:
/// no such pair (nothing to change beyond [`changes`]); Some(None): the session had no list.
#[cfg(unix)]
fn session_data_dirs(vars: &[(OsString, OsString)], appdir: &[u8]) -> Option<Option<OsString>> {
    use std::os::unix::ffi::{OsStrExt, OsStringExt};
    let value = vars.iter().find(|(k, _)| k == "XDG_DATA_DIRS")?.1.as_bytes();
    let entries: Vec<&[u8]> = value.split(|b| *b == b':').collect();
    let hook = [appdir, b"/usr/share"].concat();
    let at = entries.windows(2).position(|w| w[0] == hook.as_slice() && w[1] == b"/usr/share")?;
    let mut kept: Vec<&[u8]> = entries.iter().enumerate().filter(|(i, e)| *i != at && *i != at + 1 && !under(e, appdir)).map(|(_, e)| *e).collect();
    while kept.last().is_some_and(|e| e.is_empty()) { kept.pop(); }
    while kept.first().is_some_and(|e| e.is_empty()) { kept.remove(0); }
    Some((!kept.is_empty()).then(|| OsString::from_vec(kept.join(&b':'))))
}

/// An entry is the AppImage's when it is `$APPDIR` or lies under it (`appdir` without a trailing `/`).
#[cfg(unix)]
fn under(entry: &[u8], appdir: &[u8]) -> bool {
    entry.strip_prefix(appdir).is_some_and(|rest| rest.is_empty() || rest[0] == b'/')
}

/// `$APPDIR` without a trailing `/`; None outside an AppImage (unset or empty).
#[cfg(unix)]
fn appdir_of(vars: &[(OsString, OsString)]) -> Option<Vec<u8>> {
    use std::os::unix::ffi::OsStrExt;
    let v = vars.iter().find(|(k, _)| k == "APPDIR")?.1.as_bytes();
    let v = v.strip_suffix(b"/").unwrap_or(v);
    (!v.is_empty()).then(|| v.to_vec())
}

/// [`changes`] for the desktop's opener (xdg-open, kde-open, gio, gdbus: what shows a folder, a file or a link in
/// the player's own programs), kiln#164: the program the desktop then starts (the file manager, through KDE's
/// launcher or D-Bus) gets the session's environment, not one the AppImage made. On top of [`changes`]:
/// - `XDG_DATA_DIRS` as the session had it (see [`session_data_dirs`]);
/// - the AppImage's values that are no paths: the GTK hook's `GTK_THEME`, AppRun's `PYTHONDONTWRITEBYTECODE`;
/// - the launcher's start-up token (`XDG_ACTIVATION_TOKEN`, `DESKTOP_STARTUP_ID`, in and outside an AppImage): the
///   desktop gave it to the launcher's window, for one use.
#[cfg(unix)]
pub fn desktop_changes<I>(vars: I) -> Vec<(OsString, Option<OsString>)>
where
    I: IntoIterator<Item = (OsString, OsString)>,
{
    let vars: Vec<(OsString, OsString)> = vars.into_iter().collect();
    let mut out = changes(vars.iter().cloned());
    let mut put = |name: OsString, value: Option<OsString>| {
        out.retain(|(k, _)| *k != name);
        out.push((name, value));
    };
    for t in START_TOKENS {
        if vars.iter().any(|(k, _)| k == t) {
            put(OsString::from(t), None);
        }
    }
    if let Some(appdir) = appdir_of(&vars) {
        for (name, value) in appimage_values(&vars) {
            put(name, value);
        }
        if let Some(dirs) = session_data_dirs(&vars, &appdir) {
            put(OsString::from("XDG_DATA_DIRS"), dirs);
        }
    }
    out
}

/// Windows has no AppImage: nothing to change.
#[cfg(not(unix))]
pub fn desktop_changes<I>(_vars: I) -> Vec<(OsString, Option<OsString>)>
where
    I: IntoIterator<Item = (OsString, OsString)>,
{
    Vec::new()
}

/// Where the desktop's opener starts: AppRun starts the launcher in `$APPDIR/usr`, inside the AppImage's mount (gone
/// when the launcher quits); an opener there would start the file manager there. Then `$HOME` (`/` without one). None:
/// `cwd` is the host's, nothing changes.
#[cfg(unix)]
pub fn desktop_dir(cwd: &std::path::Path, vars: &[(OsString, OsString)]) -> Option<std::path::PathBuf> {
    use std::os::unix::ffi::OsStrExt;
    let appdir = appdir_of(vars)?;
    if !under(cwd.as_os_str().as_bytes(), &appdir) {
        return None;
    }
    let home = vars.iter().find(|(k, _)| k == "HOME").map(|(_, v)| std::path::PathBuf::from(v)).filter(|h| h.is_absolute());
    Some(home.unwrap_or_else(|| std::path::PathBuf::from("/")))
}

#[cfg(not(unix))]
pub fn desktop_dir(_cwd: &std::path::Path, _vars: &[(OsString, OsString)]) -> Option<std::path::PathBuf> {
    None
}

/// Applies [`desktop_changes`] of `vars` and [`desktop_dir`] of `cwd` to `cmd`.
pub fn desktop_clean_with<'a, I>(cmd: &'a mut Command, vars: I, cwd: &std::path::Path) -> &'a mut Command
where
    I: IntoIterator<Item = (OsString, OsString)>,
{
    let vars: Vec<(OsString, OsString)> = vars.into_iter().collect();
    for (name, value) in desktop_changes(vars.iter().cloned()) {
        match value {
            Some(v) => cmd.env(name, v),
            None => cmd.env_remove(name),
        };
    }
    if let Some(dir) = desktop_dir(cwd, &vars) {
        cmd.current_dir(dir);
    }
    cmd
}

/// A `Command` for the desktop's opener (xdg-open, kde-open, gio, gdbus): see [`desktop_changes`] and [`desktop_dir`].
pub fn desktop_command<S: AsRef<OsStr>>(program: S) -> Command {
    let mut cmd = Command::new(program);
    let cwd = std::env::current_dir().unwrap_or_default();
    desktop_clean_with(&mut cmd, std::env::vars_os(), &cwd);
    cmd
}

#[cfg(all(test, unix))]
mod tests {
    use super::*;
    use std::path::{Path, PathBuf};

    fn vars(list: &[(&str, &str)]) -> Vec<(OsString, OsString)> {
        list.iter().map(|(k, v)| (OsString::from(k), OsString::from(v))).collect()
    }
    fn of<'a>(changes: &'a [(OsString, Option<OsString>)], name: &str) -> Option<&'a Option<OsString>> {
        changes.iter().find(|(k, _)| k == name).map(|(_, v)| v)
    }
    fn set(value: &str) -> Option<OsString> { Some(OsString::from(value)) }

    /// The environment Steam had on 2026-11-11 after the launcher's AppImage started it (shortened): the mount point
    /// has a space, AppRun's lists end in ":" where the variable was unset before, and Steam had already put its own
    /// folders in front.
    const A: &str = "/tmp/.mount_Kiln LMJEMBn";
    fn seen() -> Vec<(OsString, OsString)> {
        vars(&[
            ("APPDIR", A),
            ("APPIMAGE", "/games/Kiln Launcher_0.2.0-dev.23.2_amd64.AppImage"),
            ("ARGV0", "/games/Kiln Launcher_0.2.0-dev.23.2_amd64.AppImage"),
            ("OWD", "/games"),
            ("PYTHONHOME", "/tmp/.mount_Kiln LMJEMBn/usr/"),
            ("PYTHONPATH", "/tmp/.mount_Kiln LMJEMBn/usr/share/pyshared/:"),
            ("PERLLIB", "/tmp/.mount_Kiln LMJEMBn/usr/share/perl5/:/tmp/.mount_Kiln LMJEMBn/usr/lib/perl5/:"),
            ("GSETTINGS_SCHEMA_DIR", "/tmp/.mount_Kiln LMJEMBn/usr/share/glib-2.0/schemas/:/tmp/.mount_Kiln LMJEMBn//usr/share/glib-2.0/schemas"),
            ("LD_LIBRARY_PATH", "/steam/ubuntu12_32:/steam/pinned_libs_64:/tmp/.mount_Kiln LMJEMBn/usr/lib/:/tmp/.mount_Kiln LMJEMBn/lib/:"),
            ("XDG_DATA_DIRS", "/tmp/.mount_Kiln LMJEMBn/usr/share/:/tmp/.mount_Kiln LMJEMBn/usr/share:/usr/share:/usr/local/share/:/usr/share/"),
            ("PATH", "/steam/bin:/tmp/.mount_Kiln LMJEMBn/usr/bin/:/tmp/.mount_Kiln LMJEMBn/usr/sbin/:/usr/local/bin:/usr/bin"),
            ("HOME", "/home/player"),
            ("LANG", "en_US.UTF-8"),
        ])
    }

    #[test]
    fn the_appimages_entries_leave_and_the_hosts_stay() {
        let c = changes(seen());
        // what broke Proton: gone
        assert_eq!(of(&c, "PYTHONHOME"), Some(&None));
        assert_eq!(of(&c, "PYTHONPATH"), Some(&None), "only AppImage entries and AppRun's trailing ':'");
        assert_eq!(of(&c, "PERLLIB"), Some(&None));
        assert_eq!(of(&c, "GSETTINGS_SCHEMA_DIR"), Some(&None), "an entry with a doubled slash is under APPDIR too");
        // lists that also hold the host's entries keep exactly those, in order, with no empty entry at an end
        assert_eq!(of(&c, "LD_LIBRARY_PATH"), Some(&set("/steam/ubuntu12_32:/steam/pinned_libs_64")));
        assert_eq!(of(&c, "XDG_DATA_DIRS"), Some(&set("/usr/share:/usr/local/share/:/usr/share/")));
        assert_eq!(of(&c, "PATH"), Some(&set("/steam/bin:/usr/local/bin:/usr/bin")));
        // the AppImage's own variables do not go along
        for own in ["APPDIR", "APPIMAGE", "ARGV0", "OWD"] { assert_eq!(of(&c, own), Some(&None), "{own}"); }
        // what has nothing of the AppImage is not touched
        assert_eq!(of(&c, "HOME"), None);
        assert_eq!(of(&c, "LANG"), None);
    }

    #[test]
    fn outside_an_appimage_nothing_changes() {
        let mut v = seen();
        v.retain(|(k, _)| k != "APPDIR");
        assert!(changes(v).is_empty(), "no APPDIR: not an AppImage, even with paths that look like one");
        let mut v = seen();
        v.iter_mut().find(|(k, _)| k == "APPDIR").unwrap().1 = OsString::new();
        assert!(changes(v).is_empty(), "an empty APPDIR names no folder");
        assert!(changes(vars(&[("PATH", "/usr/bin"), ("HOME", "/home/p")])).is_empty());
    }

    #[test]
    fn only_entries_under_the_mount_are_the_appimages() {
        let c = changes(vars(&[
            ("APPDIR", "/tmp/.mount_Kiln/"),  // a trailing slash names the same folder
            ("A", "/tmp/.mount_Kiln"),  // the folder itself
            ("B", "/tmp/.mount_Kiln2/usr/lib:/tmp/.mount_Kiln/usr/lib"),  // a sibling with the same prefix is the host's
            ("C", "/data/tmp/.mount_Kiln/usr/lib"),  // the path inside another one is the host's
            ("D", "x:/tmp/.mount_Kiln/y::z"),  // an empty entry in the middle is the host's
            ("E", ":/tmp/.mount_Kiln/y:x"),  // one at the front goes (it would name the current folder)
        ]));
        assert_eq!(of(&c, "A"), Some(&None));
        assert_eq!(of(&c, "B"), Some(&set("/tmp/.mount_Kiln2/usr/lib")));
        assert_eq!(of(&c, "C"), None);
        assert_eq!(of(&c, "D"), Some(&set("x::z")));
        assert_eq!(of(&c, "E"), Some(&set("x")));
    }

    /// The launcher's software mode set its variables (and named them): a host program gets none of those, keeps the
    /// user's own value of the same kind, and an unknown name in the list is not touched. In and outside an AppImage.
    #[test]
    fn the_launchers_software_mode_variables_stay_with_the_launcher() {
        let user = vars(&[
            (RENDER_SET, "WEBKIT_SKIA_ENABLE_CPU_RENDERING, LIBGL_ALWAYS_SOFTWARE,HOME"),
            ("WEBKIT_SKIA_ENABLE_CPU_RENDERING", "1"),
            ("LIBGL_ALWAYS_SOFTWARE", "1"),
            ("WEBKIT_DISABLE_COMPOSITING_MODE", "1"),  // the user's own (not in the list)
            ("HOME", "/home/player"),
        ]);
        for env in [user.clone(), user.iter().cloned().chain(seen()).collect()] {
            let c = changes(env);
            assert_eq!(of(&c, "LIBGL_ALWAYS_SOFTWARE"), Some(&None), "{c:?}");
            assert_eq!(of(&c, "WEBKIT_SKIA_ENABLE_CPU_RENDERING"), Some(&None));
            assert_eq!(of(&c, RENDER_SET), Some(&None));
            assert_eq!(of(&c, "WEBKIT_DISABLE_COMPOSITING_MODE"), None, "the user's own value stays");
            assert_eq!(of(&c, "HOME"), None, "only the software-mode names are taken back");
            assert_eq!(c.iter().filter(|(k, _)| k == "LIBGL_ALWAYS_SOFTWARE").count(), 1, "once");
        }
        // no list: nothing of the kind changes
        assert!(changes(vars(&[("LIBGL_ALWAYS_SOFTWARE", "1")])).is_empty());
    }

    /// (dev.29.19) The launcher's own WEBKIT_DISABLE_DMABUF_RENDERER (set where the DMA-BUF renderer failed) stays with
    /// it; the user's own (not in the list) goes along to Steam as before.
    #[test]
    fn the_launchers_dmabuf_variable_stays_with_the_launcher() {
        let ours = vars(&[(RENDER_SET, "WEBKIT_DISABLE_DMABUF_RENDERER"), ("WEBKIT_DISABLE_DMABUF_RENDERER", "1")]);
        for env in [ours.clone(), ours.iter().cloned().chain(seen()).collect()] {
            let c = changes(env);
            assert_eq!(of(&c, "WEBKIT_DISABLE_DMABUF_RENDERER"), Some(&None), "{c:?}");
            assert_eq!(of(&c, RENDER_SET), Some(&None));
        }
        assert!(changes(vars(&[("WEBKIT_DISABLE_DMABUF_RENDERER", "1")])).is_empty(), "the user's own value goes along");
    }

    /// (dev.30.7) The opt-in past Ubuntu WebKit's NVIDIA block (WEBKIT_FORCE_DMABUF_RENDERER, with its shared-memory
    /// step WEBKIT_DMABUF_RENDERER_FORCE_SHM) is the launcher's own: the game, a server or Steam it starts never gets it.
    #[test]
    fn the_launchers_forced_dmabuf_variables_stay_with_the_launcher() {
        let ours = vars(&[
            (RENDER_SET, "WEBKIT_FORCE_DMABUF_RENDERER,WEBKIT_DMABUF_RENDERER_FORCE_SHM"),
            ("WEBKIT_FORCE_DMABUF_RENDERER", "1"),
            ("WEBKIT_DMABUF_RENDERER_FORCE_SHM", "1"),
        ]);
        for env in [ours.clone(), ours.iter().cloned().chain(seen()).collect()] {
            let c = changes(env);
            for name in ["WEBKIT_FORCE_DMABUF_RENDERER", "WEBKIT_DMABUF_RENDERER_FORCE_SHM"] {
                assert_eq!(of(&c, name), Some(&None), "{name}: {c:?}");
            }
            assert_eq!(of(&c, RENDER_SET), Some(&None));
        }
        // the user's own values (not in the list) go along as before
        assert!(changes(vars(&[("WEBKIT_FORCE_DMABUF_RENDERER", "1"), ("WEBKIT_DMABUF_RENDERER_FORCE_SHM", "1")])).is_empty());
        // and a program really started for the host (a server's Wine, Steam through xdg-open) sees neither. /bin/sh by
        // path: the PATH this command gets is the filtered test one (/usr/bin, no /bin), and macOS has no /usr/bin/sh
        let mut cmd = Command::new("/bin/sh");
        for (k, v) in &ours {
            cmd.env(k, v);
        }
        clean_with(&mut cmd, ours.iter().cloned().chain(seen()));
        let out = cmd.arg("-c")
            .arg("printf %s \"${WEBKIT_FORCE_DMABUF_RENDERER-unset} ${WEBKIT_DMABUF_RENDERER_FORCE_SHM-unset} ${KILN_LAUNCHER_RENDER_SET-unset}\"")
            .output().unwrap();
        assert_eq!(String::from_utf8_lossy(&out.stdout), "unset unset unset");
    }

    /// (dev.29.18) WebKit's sandbox turned off for the launcher's own page: a browser or Steam the launcher starts gets
    /// its sandbox back; a value the player set themselves (not in the list) goes along as before.
    #[test]
    fn the_launchers_sandbox_variable_stays_with_the_launcher() {
        let ours = vars(&[
            (SANDBOX_SET, "WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS"),
            ("WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS", "1"),
            (RENDER_SET, "LIBGL_ALWAYS_SOFTWARE"),
            ("LIBGL_ALWAYS_SOFTWARE", "1"),
        ]);
        for env in [ours.clone(), ours.iter().cloned().chain(seen()).collect()] {
            let c = changes(env);
            assert_eq!(of(&c, "WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS"), Some(&None), "{c:?}");
            assert_eq!(of(&c, SANDBOX_SET), Some(&None));
            assert_eq!(of(&c, "LIBGL_ALWAYS_SOFTWARE"), Some(&None), "both lists are read");
            assert_eq!(c.iter().filter(|(k, _)| k == "WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS").count(), 1, "once");
        }
        // the player's own value: no list, nothing changes
        assert!(changes(vars(&[("WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS", "1")])).is_empty());
    }

    /// kiln#164 (Bazzite KDE, the AppImage from the start menu: "Open folder" did nothing). The desktop's opener gets
    /// what [`changes`] gives every host program, and the session's environment back where the AppImage's start left
    /// more: the GTK hook's `/usr/share` in front of XDG_DATA_DIRS, its GTK_THEME, AppRun's PYTHONDONTWRITEBYTECODE,
    /// and the launcher's own start-up token. The values are the ones the shipped AppImage's AppRun, AppRun.wrapped and
    /// apprun-hooks/linuxdeploy-plugin-gtk.sh write (0.2.0-dev.29.23, read from its squashfs).
    #[test]
    fn the_desktop_opener_gets_the_sessions_environment_back() {
        let mut env = seen();
        env.extend(vars(&[
            ("GTK_THEME", "Adwaita:dark"),
            ("PYTHONDONTWRITEBYTECODE", "1"),
            ("XDG_ACTIVATION_TOKEN", "kwin-1234"),
            ("DESKTOP_STARTUP_ID", "kwin-1234"),
            ("GTK_DATA_PREFIX", A),
            ("GIO_MODULE_DIR", "/tmp/.mount_Kiln LMJEMBn//usr/lib/gio/modules"),
            ("XDG_CURRENT_DESKTOP", "KDE"),
        ]));
        let c = desktop_changes(env.clone());
        // everything changes() does, the same way
        for (name, value) in changes(env.clone()) {
            if name != "XDG_DATA_DIRS" {
                assert_eq!(of(&c, name.to_str().unwrap()), Some(&value), "{name:?}");
            }
        }
        // the hook wrote "$APPDIR/usr/share:/usr/share:" before the session's list, AppRun "$APPDIR/usr/share/:" before
        // that: the session's own list comes back as it was, in its order
        assert_eq!(of(&c, "XDG_DATA_DIRS"), Some(&set("/usr/local/share/:/usr/share/")));
        assert_eq!(of(&changes(env.clone()), "XDG_DATA_DIRS"), Some(&set("/usr/share:/usr/local/share/:/usr/share/")), "changes() as before");
        for name in ["GTK_THEME", "PYTHONDONTWRITEBYTECODE", "XDG_ACTIVATION_TOKEN", "DESKTOP_STARTUP_ID", "GTK_DATA_PREFIX", "GIO_MODULE_DIR"] {
            assert_eq!(of(&c, name), Some(&None), "{name}");
        }
        assert_eq!(of(&c, "XDG_CURRENT_DESKTOP"), None, "the session's desktop stays");
        assert_eq!(of(&c, "HOME"), None);
        assert_eq!(c.iter().filter(|(k, _)| k == "XDG_DATA_DIRS").count(), 1, "once");
    }

    /// The session had no XDG_DATA_DIRS: the opener gets none either (the spec's /usr/local/share:/usr/share), not
    /// the hook's lone /usr/share. A theme the player chose for the AppImage (APPIMAGE_GTK_THEME) is the AppImage's too.
    #[test]
    fn the_desktop_opener_without_a_session_list_and_with_the_players_appimage_theme() {
        let c = desktop_changes(vars(&[
            ("APPDIR", A),
            ("XDG_DATA_DIRS", "/tmp/.mount_Kiln LMJEMBn/usr/share/:/tmp/.mount_Kiln LMJEMBn/usr/share:/usr/share:"),
            ("APPIMAGE_GTK_THEME", "Breeze"),
            ("GTK_THEME", "Breeze"),
        ]));
        assert_eq!(of(&c, "XDG_DATA_DIRS"), Some(&None));
        assert_eq!(of(&c, "GTK_THEME"), Some(&None));
    }

    /// Outside an AppImage the opener's environment is the session's: only a start-up token the launcher was given goes
    /// (it was the launcher window's, for one use); a GTK_THEME, XDG_DATA_DIRS with /usr/share first, or
    /// PYTHONDONTWRITEBYTECODE the player has are theirs. Inside one, a /usr/share that is not the hook's stays.
    #[test]
    fn the_desktop_opener_keeps_what_is_the_players() {
        let own = vars(&[
            ("GTK_THEME", "Adwaita:dark"),
            ("PYTHONDONTWRITEBYTECODE", "1"),
            ("XDG_DATA_DIRS", "/usr/share:/usr/local/share"),
            ("XDG_ACTIVATION_TOKEN", "kwin-1"),
        ]);
        let c = desktop_changes(own.clone());
        assert_eq!(c, vec![(OsString::from("XDG_ACTIVATION_TOKEN"), None)]);
        assert!(desktop_changes(vars(&[("HOME", "/home/p")])).is_empty());
        let c = desktop_changes(vars(&[
            ("APPDIR", A),
            ("XDG_DATA_DIRS", "/usr/share:/tmp/.mount_Kiln LMJEMBn/usr/share:/usr/local/share"),
            ("GTK_THEME", "Breeze-Dark"),
        ]));
        assert_eq!(of(&c, "XDG_DATA_DIRS"), Some(&set("/usr/share:/usr/local/share")), "only the hook's own pair is the AppImage's");
        assert_eq!(of(&c, "GTK_THEME"), None, "not the hook's Adwaita, no APPIMAGE_GTK_THEME: the player's own");
    }

    /// AppRun starts the launcher in $APPDIR/usr (the sandbox probe in a player's launcher.log looked for
    /// "/tmp/.mount_kiln_lKoobjE/usr/././/bin/bwrap"): the desktop's opener starts in the home folder instead, never
    /// inside the AppImage's mount (gone when the launcher quits). A working folder of the host stays as it is.
    #[test]
    fn the_desktop_opener_starts_outside_the_appimage() {
        let env = seen();
        assert_eq!(desktop_dir(Path::new("/tmp/.mount_Kiln LMJEMBn/usr"), &env), Some(PathBuf::from("/home/player")));
        assert_eq!(desktop_dir(Path::new("/tmp/.mount_Kiln LMJEMBn"), &env), Some(PathBuf::from("/home/player")));
        assert_eq!(desktop_dir(Path::new("/tmp/.mount_Kiln LMJEMBn2"), &env), None, "a sibling with the same prefix is the host's");
        assert_eq!(desktop_dir(Path::new("/home/player/Games"), &env), None);
        let no_home: Vec<_> = env.iter().filter(|(k, _)| k != "HOME").cloned().collect();
        assert_eq!(desktop_dir(Path::new("/tmp/.mount_Kiln LMJEMBn/usr"), &no_home), Some(PathBuf::from("/")));
        assert_eq!(desktop_dir(Path::new("/tmp/.mount_Kiln LMJEMBn/usr"), &vars(&[("HOME", "/home/p")])), None, "no AppImage");
    }

    /// A real start: the opener's child sees the session's values, not the AppImage's, and starts in $HOME.
    #[test]
    fn a_desktop_command_runs_with_the_cleaned_environment() {
        let home = std::env::temp_dir();
        let mut env = seen();
        env.retain(|(k, _)| k != "HOME");
        env.push(("HOME".into(), home.clone().into()));
        env.push(("GTK_THEME".into(), "Adwaita:light".into()));
        let mut cmd = Command::new("/bin/sh");
        for (k, v) in &env {
            cmd.env(k, v);
        }
        desktop_clean_with(&mut cmd, env.clone(), Path::new("/tmp/.mount_Kiln LMJEMBn/usr"));
        let out = cmd.arg("-c").arg("printf '%s|%s|%s|%s' \"${GTK_THEME-unset}\" \"${XDG_DATA_DIRS-unset}\" \"${APPDIR-unset}\" \"$(pwd -P)\"").output().unwrap();
        let home = home.canonicalize().unwrap();
        assert_eq!(String::from_utf8_lossy(&out.stdout), format!("unset|/usr/local/share/:/usr/share/|unset|{}", home.display()));
    }

    /// A command built for the host carries the removals, and the caller's own `env` after it wins.
    #[test]
    fn a_host_command_does_not_get_the_appimages_python() {
        let mut cmd = Command::new("sh");
        cmd.env("PYTHONHOME", "/tmp/.mount_Kiln LMJEMBn/usr/").env("LD_LIBRARY_PATH", "/tmp/.mount_Kiln LMJEMBn/usr/lib/:/opt/lib");
        clean_with(&mut cmd, seen());
        cmd.env("LANG", "C");
        let envs: Vec<(String, Option<String>)> = cmd.get_envs()
            .map(|(k, v)| (k.to_string_lossy().into_owned(), v.map(|v| v.to_string_lossy().into_owned()))).collect();
        let get = |name: &str| envs.iter().find(|(k, _)| k == name).map(|(_, v)| v.clone());
        assert_eq!(get("PYTHONHOME"), Some(None));
        assert_eq!(get("LD_LIBRARY_PATH"), Some(Some("/steam/ubuntu12_32:/steam/pinned_libs_64".into())));
        assert_eq!(get("LANG"), Some(Some("C".into())));
        // and it holds when the program really runs: the child sees no PYTHONHOME
        let out = cmd.arg("-c").arg("printf %s \"${PYTHONHOME-unset}\"").output().unwrap();
        assert_eq!(String::from_utf8_lossy(&out.stdout), "unset");
    }
}
