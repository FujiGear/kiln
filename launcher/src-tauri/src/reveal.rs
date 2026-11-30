//! "Open folder" / "Open" (`app_open_path`): what the desktop is handed for a path, and how.
//!
//! Windows Explorer opens the player's Documents folder for any path it cannot resolve: a `\\?\` verbatim prefix, a
//! path with `/` in it (`C:\Games\Enshrouded/kiln/plugins/perfdiag.dll`), a relative path, a file it is asked to open
//! as a folder. So the path is made absolute (joined onto the game folder when the front end sends a game-relative
//! one), written with `\` and without the verbatim prefix, and checked: a file is shown selected in its folder
//! (`explorer /select,"<file>"`), a missing path opens its nearest existing parent folder, nothing at all is an error
//! (never Documents). On Linux (also with the game under Proton: the paths are the host's) a file is shown with the
//! file manager's `org.freedesktop.FileManager1.ShowItems` when one answers, else its folder opens with xdg-open; a
//! folder opens with xdg-open. Since kiln#164 (Bazzite KDE: "Open folder" did nothing, and nothing said why) the end of
//! each is waited for, a failed one is followed by the next ([`openers`]: kde-open on KDE, then gio), launcher.log
//! says what each did, and the player sees the error when none of them showed it. They start with the session's
//! environment, not the AppImage's (kiln_manage::hostenv::desktop_command).

use std::path::{Path, PathBuf};

/// What the desktop opens.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Target {
    /// A folder: opened.
    Folder(PathBuf),
    /// A file: its folder opened with it selected.
    File(PathBuf),
}

/// `\\?\C:\x` -> `C:\x`, `\\?\UNC\srv\x` -> `\\srv\x`; `/` -> `\`; runs of `\` -> one (a UNC path keeps its leading
/// `\\`); `.` parts dropped, `..` taken back; no trailing `\` (except a drive root, `C:\`).
pub fn windows_form(s: &str) -> String {
    let s = s.trim().replace('/', "\\");
    let (lead, rest) = if let Some(r) = s.strip_prefix(r"\\?\UNC\") {
        (r"\\", r)
    } else if let Some(r) = s.strip_prefix(r"\\?\") {
        ("", r)
    } else if let Some(r) = s.strip_prefix(r"\\.\") {
        ("", r)
    } else if let Some(r) = s.strip_prefix(r"\\") {
        (r"\\", r)
    } else if let Some(r) = s.strip_prefix('\\') {
        ("\\", r)
    } else {
        ("", s.as_str())
    };
    let mut parts: Vec<&str> = Vec::new();
    for p in rest.split('\\') {
        match p {
            "" | "." => {}
            ".." if parts.last().is_some_and(|l| is_drive(l)) => {} // nothing above a drive root
            ".." if parts.last().is_some_and(|l| *l != "..") => {
                parts.pop();
            }
            p => parts.push(p),
        }
    }
    let mut out = format!("{lead}{}", parts.join("\\"));
    if parts.len() == 1 && lead.is_empty() && is_drive(parts[0]) {
        out.push('\\'); // `C:` alone is the drive's current folder, `C:\` its root
    }
    out
}

fn is_drive(p: &str) -> bool {
    let b = p.as_bytes();
    b.len() == 2 && b[0].is_ascii_alphabetic() && b[1] == b':'
}

/// A Windows path is absolute: `C:\x` or `\\server\share`.
pub fn windows_absolute(s: &str) -> bool {
    let b = s.as_bytes();
    s.starts_with(r"\\") || (b.len() >= 3 && b[0].is_ascii_alphabetic() && b[1] == b':' && b[2] == b'\\')
}

/// The path the front end means: `path`, joined onto `base` (the game folder) when it is relative, in the platform's
/// form (Windows: [`windows_form`]; elsewhere `.`/`..`/`//` cleaned lexically). None: no absolute path comes of it.
pub fn absolute(base: Option<&str>, path: &str, windows: bool) -> Option<PathBuf> {
    let path = path.trim();
    let base = base.map(str::trim).filter(|b| !b.is_empty());
    if windows {
        let p = windows_form(path);
        let full = if windows_absolute(&p) {
            p
        } else {
            let b = windows_form(base?);
            if p.is_empty() { b } else { windows_form(&format!("{b}\\{p}")) }
        };
        return windows_absolute(&full).then(|| PathBuf::from(full));
    }
    let p = Path::new(path);
    let full = if p.is_absolute() {
        p.to_path_buf()
    } else {
        let b = Path::new(base?);
        if path.is_empty() { b.to_path_buf() } else { b.join(p) }
    };
    let clean = unix_clean(&full);
    clean.is_absolute().then_some(clean)
}

fn unix_clean(p: &Path) -> PathBuf {
    use std::path::Component;
    let mut out = PathBuf::new();
    for c in p.components() {
        match c {
            Component::CurDir => {}
            Component::ParentDir => {
                if !out.pop() {
                    out.push(c);
                }
            }
            c => out.push(c),
        }
    }
    out
}

/// What to open for an absolute path: the file or folder itself, else the nearest existing parent folder. None:
/// nothing on the way up exists (a drive that is gone).
pub fn target(p: &Path) -> Option<Target> {
    match std::fs::metadata(p) {
        Ok(m) if m.is_dir() => return Some(Target::Folder(p.to_path_buf())),
        Ok(_) => return Some(Target::File(p.to_path_buf())),
        Err(_) => {}
    }
    p.ancestors().skip(1).find(|a| !a.as_os_str().is_empty() && a.is_dir()).map(|a| Target::Folder(a.to_path_buf()))
}

/// Explorer's command line after `explorer` (written raw: Explorer parses its own, `/select,"C:\a b\c.dll"`).
pub fn explorer_line(t: &Target) -> String {
    match t {
        // a drive root (`C:\`) unquoted: `"C:\"` would end in an escaped quote
        Target::Folder(p) if p.to_string_lossy().ends_with('\\') => p.display().to_string(),
        Target::Folder(p) => format!("\"{}\"", p.display()),
        Target::File(p) => format!("/select,\"{}\"", p.display()),
    }
}

/// `file://` URI of an absolute Unix path (the FileManager1 interface takes URIs).
pub fn file_uri(p: &Path) -> String {
    let mut out = String::from("file://");
    for &b in p.as_os_str().as_encoded_bytes() {
        if b.is_ascii_alphanumeric() || b"/-._~".contains(&b) {
            out.push(b as char);
        } else {
            out.push_str(&format!("%{b:02X}"));
        }
    }
    out
}

/// One program the desktop is asked to show a target with (Linux, also with the game under Proton), and how long its
/// end is waited for.
#[cfg(not(windows))]
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Opener {
    /// What launcher.log and the error call it.
    pub label: &'static str,
    pub program: &'static str,
    pub args: Vec<std::ffi::OsString>,
    pub wait: std::time::Duration,
}

/// Is this a KDE Plasma session: `XDG_CURRENT_DESKTOP` names KDE (a `:` list), or `KDE_FULL_SESSION` is set.
#[cfg(not(windows))]
pub fn kde_session(current_desktop: Option<&str>, kde_full_session: Option<&str>) -> bool {
    current_desktop.is_some_and(|d| d.split(':').any(|x| x.trim().eq_ignore_ascii_case("kde")))
        || kde_full_session.is_some_and(|v| !v.trim().is_empty())
}

/// What is asked to show `t`, in order, until one of them does (kiln#164: one that failed was never seen). A file:
/// the file manager over D-Bus (`org.freedesktop.FileManager1.ShowItems`, it shows the file selected), then its
/// folder as a folder is. A folder: `xdg-open`; on KDE then `kde-open` (Plasma 6) and `kde-open5` (Plasma 5), which
/// xdg-open itself calls there; then GLib's `gio open`.
#[cfg(not(windows))]
pub fn openers(t: &Target, kde: bool) -> Vec<Opener> {
    use std::time::Duration;
    let o = |label, program, args: Vec<std::ffi::OsString>, wait| Opener { label, program, args, wait: Duration::from_secs(wait) };
    let mut out = Vec::new();
    let dir = match t {
        Target::Folder(d) => d.clone(),
        Target::File(f) => {
            out.push(o("gdbus FileManager1.ShowItems", "gdbus", ["call", "--session", "--timeout", "5", "--dest", "org.freedesktop.FileManager1",
                "--object-path", "/org/freedesktop/FileManager1", "--method", "org.freedesktop.FileManager1.ShowItems"]
                .into_iter().map(Into::into).chain([format!("['{}']", file_uri(f)).into(), "".into()]).collect(), 6));
            f.parent().map(Path::to_path_buf).unwrap_or_else(|| PathBuf::from("/"))
        }
    };
    out.push(o("xdg-open", "xdg-open", vec![dir.clone().into()], 3));
    if kde {
        out.push(o("kde-open", "kde-open", vec![dir.clone().into()], 3));
        out.push(o("kde-open5", "kde-open5", vec![dir.clone().into()], 3));
    }
    out.push(o("gio open", "gio", vec!["open".into(), dir.into()], 3));
    out
}

/// How one opener ended.
#[cfg(not(windows))]
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Ended {
    /// It exited with 0: the desktop took it.
    Opened,
    /// Still running after its wait (a file manager that stays in front, or the program it started): taken as opened;
    /// it is reaped in the background.
    Running,
    /// Not on this system.
    Missing,
    /// It could not start, or exited otherwise: how, and what it wrote to stderr.
    Failed(String),
}

#[cfg(not(windows))]
impl Ended {
    fn opened(&self) -> bool {
        matches!(self, Ended::Opened | Ended::Running)
    }
    fn said(&self) -> String {
        match self {
            Ended::Opened => "opened".into(),
            Ended::Running => "still running after its wait, taken as opened".into(),
            Ended::Missing => "not installed".into(),
            Ended::Failed(why) => why.clone(),
        }
    }
}

/// What the openers did for one target: each one asked, in order, and how it ended.
#[cfg(not(windows))]
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Tried(pub Vec<(&'static str, Ended)>);

#[cfg(not(windows))]
impl Tried {
    pub fn opened(&self) -> bool {
        self.0.last().is_some_and(|(_, e)| e.opened())
    }
    /// launcher.log's line: the target, then every opener asked and how it ended.
    pub fn log_line(&self, t: &Target) -> String {
        let what = match t {
            Target::Folder(p) => format!("the folder {}", p.display()),
            Target::File(p) => format!("the file {} (selected in its folder)", p.display()),
        };
        let steps: Vec<String> = self.0.iter().map(|(l, e)| format!("{l}: {}", e.said())).collect();
        format!("{what}: {}", steps.join("; "))
    }
    /// The player's message when none of them showed it.
    pub fn error(&self, t: &Target) -> Option<String> {
        if self.opened() {
            return None;
        }
        let p = match t {
            Target::Folder(p) | Target::File(p) => p,
        };
        let steps: Vec<String> = self.0.iter().map(|(l, e)| format!("{l}: {}", e.said())).collect();
        Some(format!("Could not open {}: {}.", p.display(), steps.join("; ")))
    }
}

/// Asks the openers in order with `run` until one of them shows the target.
#[cfg(not(windows))]
pub fn try_openers(list: &[Opener], mut run: impl FnMut(&Opener) -> Ended) -> Tried {
    let mut out = Vec::new();
    for o in list {
        let e = run(o);
        let done = e.opened();
        out.push((o.label, e));
        if done {
            break;
        }
    }
    Tried(out)
}

/// What an opener wrote to stderr that is kept (the start of it).
#[cfg(not(windows))]
const SAID_MAX: usize = 2048;

/// Starts one opener (the desktop's environment: kiln_manage::hostenv::desktop_command) and waits up to its `wait`
/// for its end. stderr is read to its end in the background: a program it started (the file manager) may hold it open
/// long after the opener ended, and must never find it closed.
#[cfg(not(windows))]
pub fn run_opener(o: &Opener) -> Ended {
    use std::io::Read;
    use std::process::Stdio;
    use std::sync::{Arc, Mutex, mpsc};
    use std::time::{Duration, Instant};
    let mut child = match kiln_manage::hostenv::desktop_command(o.program).args(&o.args)
        .stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::piped()).spawn()
    {
        Ok(c) => c,
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => return Ended::Missing,
        Err(e) => return Ended::Failed(format!("could not start it: {e}")),
    };
    let said = Arc::new(Mutex::new(Vec::<u8>::new()));
    let (ended, eof) = mpsc::channel::<()>();
    if let Some(mut err) = child.stderr.take() {
        let said = said.clone();
        std::thread::spawn(move || {
            let mut buf = [0u8; 1024];
            loop {
                match err.read(&mut buf) {
                    Ok(0) | Err(_) => break,
                    Ok(n) => {
                        let mut s = said.lock().unwrap_or_else(|e| e.into_inner());
                        let room = SAID_MAX.saturating_sub(s.len());
                        s.extend_from_slice(&buf[..n.min(room)]);
                    }
                }
            }
            let _ = ended.send(());
        });
    }
    let until = Instant::now() + o.wait;
    loop {
        match child.try_wait() {
            Ok(Some(status)) => {
                if status.success() {
                    return Ended::Opened;
                }
                // what it wrote before it ended (a program it started may keep stderr open: not waited for long)
                let _ = eof.recv_timeout(Duration::from_millis(250));
                let text = String::from_utf8_lossy(&said.lock().unwrap_or_else(|e| e.into_inner())).split_whitespace().collect::<Vec<_>>().join(" ");
                let text: String = if text.chars().count() > 300 { text.chars().take(300).chain("...".chars()).collect() } else { text };
                return Ended::Failed(if text.is_empty() { status.to_string() } else { format!("{status} ({text})") });
            }
            Ok(None) if Instant::now() < until => std::thread::sleep(Duration::from_millis(20)),
            Ok(None) => {
                std::thread::spawn(move || {
                    let _ = child.wait();
                });
                return Ended::Running;
            }
            Err(e) => return Ended::Failed(format!("could not wait for it: {e}")),
        }
    }
}

/// Opens `path` (relative ones under `base`) with the desktop; see the module docs. On Linux it waits for the opener's
/// end (a few seconds at most each, [`openers`]): run it off the UI thread. launcher.log gets one line: the target and
/// how each opener asked ended; the error, when none of them showed it, is the player's message (kiln#164).
pub fn open(base: Option<&str>, path: &str) -> Result<(), kiln_manage::Error> {
    use kiln_manage::{Error, ErrorCode};
    let shown = if path.trim().is_empty() { base.unwrap_or_default() } else { path };
    let abs = absolute(base, path, cfg!(windows)).ok_or_else(|| Error::not_found(format!("{shown} is not a folder Kiln can open")))?;
    let t = target(&abs).ok_or_else(|| Error::not_found(format!("{} does not exist", abs.display())))?;
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        std::process::Command::new("explorer")
            .raw_arg(explorer_line(&t))
            .stdin(std::process::Stdio::null())
            .stdout(std::process::Stdio::null())
            .stderr(std::process::Stdio::null())
            .spawn()
            .map(|_| ())
            .map_err(|e| Error::new(ErrorCode::Unsupported, format!("could not open it: {e}")))
    }
    #[cfg(not(windows))]
    {
        let kde = kde_session(std::env::var("XDG_CURRENT_DESKTOP").ok().as_deref(), std::env::var("KDE_FULL_SESSION").ok().as_deref());
        let tried = try_openers(&openers(&t, kde), run_opener);
        crate::commands::app::launcher_log("open", &tried.log_line(&t));
        match tried.error(&t) {
            None => Ok(()),
            Some(msg) => Err(Error::new(ErrorCode::Unsupported, msg)),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn windows_form_strips_verbatim_and_fixes_slashes() {
        assert_eq!(windows_form(r"\\?\C:\Games\Enshrouded\kiln\plugins"), r"C:\Games\Enshrouded\kiln\plugins");
        assert_eq!(windows_form(r"\\?\UNC\nas\games\Enshrouded"), r"\\nas\games\Enshrouded");
        assert_eq!(windows_form(r"C:\Games\Enshrouded/kiln/plugins/perfdiag.dll"), r"C:\Games\Enshrouded\kiln\plugins\perfdiag.dll");
        assert_eq!(windows_form("c:/program files (x86)/steam/"), r"c:\program files (x86)\steam");
        assert_eq!(windows_form(r"C:\Games\\Enshrouded\.\kiln\..\mods\"), r"C:\Games\Enshrouded\mods");
        assert_eq!(windows_form(r"\\nas\share\x"), r"\\nas\share\x");
        assert_eq!(windows_form("C:"), r"C:\");
        assert_eq!(windows_form(r"C:\.."), r"C:\");
    }

    #[test]
    fn windows_absolute_paths() {
        // the bug: game folder + "/" + the entry's game-relative path, a DLL in kiln/plugins
        assert_eq!(absolute(Some(r"C:\Games\Enshrouded"), "kiln/plugins/perfdiag.dll", true),
                   Some(PathBuf::from(r"C:\Games\Enshrouded\kiln\plugins\perfdiag.dll")));
        assert_eq!(absolute(Some(r"\\?\D:\SteamLibrary\steamapps\common\Enshrouded"), "mods/MyMod", true),
                   Some(PathBuf::from(r"D:\SteamLibrary\steamapps\common\Enshrouded\mods\MyMod")));
        // ShroudForge's mods folder outside the game: absolute, the game folder is not prefixed
        assert_eq!(absolute(Some(r"C:\Games\Enshrouded"), "E:/SF/mods", true), Some(PathBuf::from(r"E:\SF\mods")));
        // a Library folder (absolute, verbatim)
        assert_eq!(absolute(None, r"\\?\C:\Users\p\AppData\Roaming\kiln\library\x\1.0.0", true),
                   Some(PathBuf::from(r"C:\Users\p\AppData\Roaming\kiln\library\x\1.0.0")));
        // no path: the game folder itself
        assert_eq!(absolute(Some(r"C:\Games\Enshrouded\"), "", true), Some(PathBuf::from(r"C:\Games\Enshrouded")));
        // relative with nothing to anchor it, or empty: refused (Explorer would open Documents)
        assert_eq!(absolute(None, "kiln/plugins", true), None);
        assert_eq!(absolute(None, "", true), None);
        assert_eq!(absolute(Some("Enshrouded"), "kiln", true), None);
    }

    #[test]
    fn unix_absolute_paths() {
        let game = "/home/p/.local/share/Steam/steamapps/common/Enshrouded";
        assert_eq!(absolute(Some(game), "kiln/plugins/perfdiag.dll", false), Some(PathBuf::from(format!("{game}/kiln/plugins/perfdiag.dll"))));
        assert_eq!(absolute(Some(game), "/mnt/sf/mods", false), Some(PathBuf::from("/mnt/sf/mods")));
        assert_eq!(absolute(Some(&format!("{game}/")), "./mods//x/../y", false), Some(PathBuf::from(format!("{game}/mods/y"))));
        assert_eq!(absolute(Some(game), "", false), Some(PathBuf::from(game)));
        assert_eq!(absolute(None, "kiln/plugins", false), None);
        assert_eq!(absolute(None, "  ", false), None);
    }

    #[test]
    fn target_per_kind() {
        let root = std::env::temp_dir().join(format!("kiln-reveal-{}", std::process::id()));
        let plugins = root.join("kiln").join("plugins");
        std::fs::create_dir_all(&plugins).unwrap();
        std::fs::create_dir_all(root.join("mods").join("SomeEml")).unwrap();
        std::fs::write(plugins.join("perfdiag.dll"), b"MZ").unwrap();
        let game = root.to_str().unwrap();
        let t = |rel: &str| target(&absolute(Some(game), rel, cfg!(windows)).unwrap());
        // a hand-placed DLL in kiln/plugins: its folder, the DLL selected
        assert_eq!(t("kiln/plugins/perfdiag.dll"), Some(Target::File(plugins.join("perfdiag.dll"))));
        // a mod folder (EML, SF, EMF, Shroudtopia): the folder itself
        assert_eq!(t("mods/SomeEml"), Some(Target::Folder(root.join("mods").join("SomeEml"))));
        // gone since the scan: the nearest folder that is there, never somewhere else
        assert_eq!(t("kiln/plugins/gone.dll"), Some(Target::Folder(plugins.clone())));
        assert_eq!(t("mods/Gone/sub/x.pak"), Some(Target::Folder(root.join("mods"))));
        assert_eq!(t(""), Some(Target::Folder(root.clone())));
        let _ = std::fs::remove_dir_all(&root);
    }

    #[test]
    fn explorer_command_lines() {
        assert_eq!(explorer_line(&Target::File(PathBuf::from(r"C:\Games\Enshrouded\kiln\plugins\perfdiag.dll"))),
                   r#"/select,"C:\Games\Enshrouded\kiln\plugins\perfdiag.dll""#);
        assert_eq!(explorer_line(&Target::Folder(PathBuf::from(r"C:\Program Files\x"))), r#""C:\Program Files\x""#);
        assert_eq!(explorer_line(&Target::Folder(PathBuf::from(r"D:\"))), r"D:\");
    }

    /// kiln#164: what is asked, in which order. A folder: xdg-open, kde-open/kde-open5 on KDE only, gio open last. A
    /// file: the file manager's ShowItems (the file selected) first, then its folder the same way.
    #[cfg(not(windows))]
    #[test]
    fn openers_in_order() {
        let labels = |t: &Target, kde| openers(t, kde).iter().map(|o| o.label).collect::<Vec<_>>();
        let dir = Target::Folder(PathBuf::from("/home/p/Steam Library/Enshrouded/mods/first-person"));
        assert_eq!(labels(&dir, false), ["xdg-open", "gio open"]);
        assert_eq!(labels(&dir, true), ["xdg-open", "kde-open", "kde-open5", "gio open"]);
        let file = Target::File(PathBuf::from("/home/p/Steam Library/Enshrouded/mods/first-person/extended.mod.json"));
        assert_eq!(labels(&file, true), ["gdbus FileManager1.ShowItems", "xdg-open", "kde-open", "kde-open5", "gio open"]);
        let o = openers(&file, true);
        let folder = std::ffi::OsString::from("/home/p/Steam Library/Enshrouded/mods/first-person");
        assert_eq!(o[0].program, "gdbus");
        assert_eq!(o[0].args.last().map(|a| a.as_os_str()), Some(std::ffi::OsStr::new("")), "no startup id");
        assert!(o[0].args.iter().any(|a| a == "['file:///home/p/Steam%20Library/Enshrouded/mods/first-person/extended.mod.json']"), "{:?}", o[0].args);
        assert!(o[0].wait > std::time::Duration::from_secs(5), "longer than gdbus's own --timeout 5");
        // every other one gets the file's folder
        assert!(o[1..].iter().all(|x| x.args.last() == Some(&folder)), "{o:?}");
        assert_eq!(o[4].program, "gio");
        assert_eq!(o[4].args[0], "open");
        assert!(o.iter().all(|x| x.wait <= std::time::Duration::from_secs(6)), "bounded");
    }

    #[cfg(not(windows))]
    #[test]
    fn kde_sessions() {
        assert!(kde_session(Some("KDE"), None));
        assert!(kde_session(Some("ubuntu:KDE"), None));
        assert!(kde_session(None, Some("true")));
        assert!(!kde_session(Some("GNOME"), None));
        assert!(!kde_session(Some("Hyprland"), Some("")));
        assert!(!kde_session(None, None));
    }

    /// The next one is asked after one that failed or is not there, never after one that opened it; the log line and
    /// the error say what each did.
    #[cfg(not(windows))]
    #[test]
    fn a_failed_opener_is_followed_by_the_next() {
        let dir = Target::Folder(PathBuf::from("/home/p/mods"));
        let list = openers(&dir, true);
        let mut asked = Vec::new();
        let tried = try_openers(&list, |o| {
            asked.push(o.label);
            match o.label {
                "xdg-open" => Ended::Failed("exit status: 4 (kde-open: cannot start)".into()),
                "kde-open" => Ended::Missing,
                _ => Ended::Opened,
            }
        });
        assert_eq!(asked, ["xdg-open", "kde-open", "kde-open5"], "gio is not asked after kde-open5 opened it");
        assert!(tried.opened());
        assert_eq!(tried.error(&dir), None);
        assert_eq!(tried.log_line(&dir),
                   "the folder /home/p/mods: xdg-open: exit status: 4 (kde-open: cannot start); kde-open: not installed; kde-open5: opened");
        // the first one works: only it
        let tried = try_openers(&list, |_| Ended::Running);
        assert_eq!(tried.0.len(), 1);
        assert!(tried.opened());
        // none: the player's message names each
        let tried = try_openers(&list, |o| if o.label == "gio open" { Ended::Missing } else { Ended::Failed("exit status: 1".into()) });
        assert!(!tried.opened());
        assert_eq!(tried.error(&dir).as_deref(),
                   Some("Could not open /home/p/mods: xdg-open: exit status: 1; kde-open: exit status: 1; kde-open5: exit status: 1; gio open: not installed."));
        let file = Target::File(PathBuf::from("/home/p/mods/x/extended.mod.json"));
        let tried = try_openers(&openers(&file, false), |o| if o.program == "gdbus" { Ended::Failed("exit status: 1 (Error: GDBus.Error:org.freedesktop.DBus.Error.ServiceUnknown)".into()) } else { Ended::Opened });
        assert_eq!(tried.log_line(&file), "the file /home/p/mods/x/extended.mod.json (selected in its folder): gdbus FileManager1.ShowItems: \
            exit status: 1 (Error: GDBus.Error:org.freedesktop.DBus.Error.ServiceUnknown); xdg-open: opened");
    }

    /// The real start and wait (programs of the test, never the desktop's): an exit with 0 opened it, another exit is a
    /// failure with what it wrote to stderr, a missing program is "not installed", one still running after its wait is
    /// taken as opened, and the wait is bounded even when what it started keeps stderr open.
    #[cfg(not(windows))]
    #[test]
    fn run_opener_waits_for_the_end_and_reads_stderr() {
        use std::time::{Duration, Instant};
        let sh = |script: &str, wait_ms| Opener { label: "sh", program: "/bin/sh", args: vec!["-c".into(), script.into()], wait: Duration::from_millis(wait_ms) };
        assert_eq!(run_opener(&sh("exit 0", 3000)), Ended::Opened);
        assert_eq!(run_opener(&sh("printf 'kde-open: could not launch\\n  dolphin\\n' >&2; exit 4", 3000)),
                   Ended::Failed("exit status: 4 (kde-open: could not launch dolphin)".into()));
        assert_eq!(run_opener(&sh("exit 3", 3000)), Ended::Failed("exit status: 3".into()));
        assert_eq!(run_opener(&Opener { label: "x", program: "kiln-no-such-opener-164", args: vec![], wait: Duration::from_secs(1) }), Ended::Missing);
        let at = Instant::now();
        assert_eq!(run_opener(&sh("sleep 5", 300)), Ended::Running);
        assert!(at.elapsed() < Duration::from_secs(2), "{:?}", at.elapsed());
        // a program it started keeps stderr: the end is still seen, and the opener's own words are kept
        let at = Instant::now();
        assert_eq!(run_opener(&sh("sleep 5 & echo failed >&2; exit 2", 3000)),
                   Ended::Failed("exit status: 2 (failed)".into()));
        assert!(at.elapsed() < Duration::from_secs(2), "{:?}", at.elapsed());
        // a long stderr is cut
        match run_opener(&sh("i=0; while [ $i -lt 400 ]; do printf 'word '; i=$((i+1)); done >&2; exit 1", 3000)) {
            Ended::Failed(s) => assert!(s.len() < 340 && s.ends_with("...)"), "{s}"),
            e => panic!("{e:?}"),
        }
    }

    #[test]
    fn file_uris() {
        assert_eq!(file_uri(Path::new("/home/p/Steam Library/kiln/plugins/perf'diag.dll")),
                   "file:///home/p/Steam%20Library/kiln/plugins/perf%27diag.dll");
    }
}
