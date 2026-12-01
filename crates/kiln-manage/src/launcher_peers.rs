//! (0.2.0-dev.32.7) Other Kiln Launchers on the same data folder: which processes hold its lock ([`crate::data_folder::LOCK`]),
//! which build each one is, and a small request channel so a new launcher can ask the one that runs to come forward or
//! to close.
//!
//! - **Presence** ([`announce`]): every launcher from 0.2.0-dev.32.7 on writes `<pid>.json` ([`Presence`]: its pid and
//!   version) into its peers folder ([`peers_dir`]) and holds `<pid>.alive` locked exclusively for as long as it runs. A
//!   presence whose `.alive` file can be locked belongs to a launcher that ended: it is ignored and removed. The peers
//!   folder is outside the data folder (the runtime folder: `$XDG_RUNTIME_DIR`, else the temp folder), one per data
//!   folder (named by a hash of its path), so nothing is written into the data folder before its gates open.
//! - **Requests** ([`send`], [`take`], [`answer`], [`answered`]): `<pid>.request` says "show" or "quit"; the launcher it
//!   names reads it (about twice a second), writes `<pid>.answer`, and then acts on it. A launcher older than
//!   0.2.0-dev.32.7 has no presence and never answers.
//! - **Lock holders** ([`lock_holders`], Linux): the processes the kernel lists in `/proc/locks` for the inode of the data
//!   folder's lock file, each confirmed by one of its open files being that very file (`/proc/<pid>/fd`). Only such a
//!   process, whose program is the Kiln Launcher ([`is_kiln_launcher`]), may be ended ([`terminate`]: SIGTERM, the
//!   platform's ordinary way). Processes are never looked up by name.
//! - **Holders** ([`holders`]): what the "Kiln Launcher is already running" screen shows: on Linux the verified lock
//!   holders that are Kiln Launchers, with the version from their presence when they have one; elsewhere the launchers
//!   with a live presence (they answer requests; none can be ended from here).

use crate::{Error, ErrorCode, Result};
use serde::{Deserialize, Serialize};
use std::path::{Path, PathBuf};

/// The presence format.
pub const FORMAT: u32 = 1;

/// `<pid>.json`: a running launcher of this data folder.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Presence {
    pub format: u32,
    pub pid: u32,
    pub version: String,
    /// RFC 3339.
    pub started: String,
}

/// What one launcher asks another.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum Request {
    /// Bring the window forward.
    Show,
    /// Close the way the window's own close does (the page may still ask about unsaved work).
    Quit,
}

/// Another launcher that holds the data folder, as the start's screen shows it.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Holder {
    pub pid: u32,
    /// Its version, when it says it (a launcher from 0.2.0-dev.32.7 on).
    pub version: Option<String>,
    /// It reads requests ([`Request`]): it has a live presence.
    pub answers: bool,
    /// The OS confirms it holds the data folder's lock and runs the Kiln Launcher's program: it may be ended
    /// ([`terminate`]) after the player confirms.
    pub can_end: bool,
}

/// The base folder for peers folders: `$XDG_RUNTIME_DIR` (Linux, private to the user), else the temp folder (on Linux
/// and other Unix systems a folder of the user's own: `kiln-launcher-<uid>`, mode 0700).
pub fn default_base() -> PathBuf {
    #[cfg(unix)]
    {
        if let Some(d) = std::env::var_os("XDG_RUNTIME_DIR").filter(|d| !d.is_empty()) {
            return PathBuf::from(d);
        }
        // SAFETY: getuid cannot fail.
        let uid = unsafe { libc::getuid() };
        std::env::temp_dir().join(format!("kiln-launcher-{uid}"))
    }
    #[cfg(not(unix))]
    {
        std::env::temp_dir()
    }
}

/// The peers folder of the data folder `root` under `base`: `<base>/kiln-launcher/<16 hex of the root's path>`.
pub fn peers_dir(base: &Path, root: &Path) -> PathBuf {
    let root = std::fs::canonicalize(root).unwrap_or_else(|_| root.to_path_buf());
    let hash = crate::hash::sha256_hex(root.to_string_lossy().as_bytes());
    base.join("kiln-launcher").join(&hash[..16])
}

fn io_at(p: &Path, what: &str) -> impl FnOnce(std::io::Error) -> Error {
    crate::util::io_at(p, what)
}

/// Makes `dir` (and its parents) and refuses one that is a link or (Unix) belongs to another user.
fn ensure_dir(dir: &Path) -> Result<()> {
    #[cfg(unix)]
    {
        use std::os::unix::fs::{DirBuilderExt, MetadataExt};
        std::fs::DirBuilder::new().recursive(true).mode(0o700).create(dir).map_err(io_at(dir, "creating"))?;
        let m = std::fs::symlink_metadata(dir).map_err(io_at(dir, "checking"))?;
        // SAFETY: getuid cannot fail.
        if !m.is_dir() || m.uid() != unsafe { libc::getuid() } {
            return Err(Error::new(ErrorCode::Refused, format!("{}: not a folder of this user", dir.display())));
        }
    }
    #[cfg(not(unix))]
    {
        std::fs::create_dir_all(dir).map_err(io_at(dir, "creating"))?;
        if std::fs::symlink_metadata(dir).map_err(io_at(dir, "checking"))?.file_type().is_symlink() {
            return Err(Error::new(ErrorCode::Refused, format!("{}: a link", dir.display())));
        }
    }
    Ok(())
}

/// This process's presence: kept for as long as the launcher runs; the files go when it is dropped.
#[derive(Debug)]
pub struct Announced {
    alive: std::fs::File,
    dir: PathBuf,
    pid: u32,
}

impl Announced {
    pub fn dir(&self) -> &Path {
        &self.dir
    }
    pub fn pid(&self) -> u32 {
        self.pid
    }
}

impl Drop for Announced {
    fn drop(&mut self) {
        let _ = self.alive.unlock();
        for ext in ["json", "request", "answer", "alive"] {
            let _ = std::fs::remove_file(self.dir.join(format!("{}.{ext}", self.pid)));
        }
    }
}

/// Announces this process (`pid`, `version`) in `dir`.
pub fn announce(dir: &Path, pid: u32, version: &str) -> Result<Announced> {
    ensure_dir(dir)?;
    let alive_path = dir.join(format!("{pid}.alive"));
    let alive = std::fs::OpenOptions::new().create(true).truncate(false).read(true).write(true).open(&alive_path)
        .map_err(io_at(&alive_path, "opening"))?;
    match alive.try_lock() {
        Ok(()) => {}
        Err(std::fs::TryLockError::WouldBlock) => return Err(Error::new(ErrorCode::Busy, format!("{}: held by another process", alive_path.display()))),
        Err(std::fs::TryLockError::Error(e)) => return Err(io_at(&alive_path, "locking")(e)),
    }
    for ext in ["request", "answer"] {
        let _ = std::fs::remove_file(dir.join(format!("{pid}.{ext}")));
    }
    let presence = Presence { format: FORMAT, pid, version: version.into(), started: crate::util::now_rfc3339() };
    let bytes = serde_json::to_vec_pretty(&presence).map_err(|e| Error::new(ErrorCode::Internal, e.to_string()))?;
    crate::util::write_atomic(&dir.join(format!("{pid}.json")), &bytes)?;
    Ok(Announced { alive, dir: dir.to_path_buf(), pid })
}

/// Whether the launcher `pid` of `dir` runs: its `.alive` file is locked. A presence left by one that ended is removed.
pub fn alive(dir: &Path, pid: u32) -> bool {
    let p = dir.join(format!("{pid}.alive"));
    let Ok(f) = std::fs::OpenOptions::new().read(true).write(true).open(&p) else { return false };
    match f.try_lock_shared() {
        Err(std::fs::TryLockError::WouldBlock) => true,
        Err(std::fs::TryLockError::Error(_)) => false,
        Ok(()) => {
            let _ = f.unlock();
            drop(f);
            for ext in ["json", "request", "answer", "alive"] {
                let _ = std::fs::remove_file(dir.join(format!("{pid}.{ext}")));
            }
            false
        }
    }
}

/// The presence of `pid`, if it runs.
pub fn presence(dir: &Path, pid: u32) -> Option<Presence> {
    if !alive(dir, pid) {
        return None;
    }
    crate::util::read_json::<Presence>(&dir.join(format!("{pid}.json"))).ok().flatten().filter(|p| p.format == FORMAT && p.pid == pid)
}

/// Every running launcher with a presence in `dir`, by pid.
pub fn present(dir: &Path) -> Vec<Presence> {
    let mut out: Vec<Presence> = std::fs::read_dir(dir).into_iter().flatten().flatten()
        .filter_map(|e| e.file_name().to_str().and_then(|n| n.strip_suffix(".json")).and_then(|n| n.parse::<u32>().ok()))
        .filter_map(|pid| presence(dir, pid))
        .collect();
    out.sort_by_key(|p| p.pid);
    out
}

/// Asks the launcher `pid` of `dir` for `req` (an earlier answer goes first).
pub fn send(dir: &Path, pid: u32, req: Request) -> Result<()> {
    ensure_dir(dir)?;
    let _ = std::fs::remove_file(dir.join(format!("{pid}.answer")));
    let bytes = serde_json::to_vec(&req).map_err(|e| Error::new(ErrorCode::Internal, e.to_string()))?;
    crate::util::write_atomic(&dir.join(format!("{pid}.request")), &bytes)
}

/// The request waiting for this launcher (`pid`), taken: it is removed.
pub fn take(dir: &Path, pid: u32) -> Option<Request> {
    let p = dir.join(format!("{pid}.request"));
    let bytes = std::fs::read(&p).ok()?;
    let _ = std::fs::remove_file(&p);
    serde_json::from_slice(&bytes).ok()
}

/// This launcher (`pid`) took `req` and acts on it now.
pub fn answer(dir: &Path, pid: u32, req: Request) -> Result<()> {
    let bytes = serde_json::to_vec(&req).map_err(|e| Error::new(ErrorCode::Internal, e.to_string()))?;
    crate::util::write_atomic(&dir.join(format!("{pid}.answer")), &bytes)
}

/// The answer of the launcher `pid`, if it gave one.
pub fn answered(dir: &Path, pid: u32) -> Option<Request> {
    serde_json::from_slice(&std::fs::read(dir.join(format!("{pid}.answer"))).ok()?).ok()
}

/// The pids `/proc/locks` lists for the FLOCK locks on inode `ino` (granted locks only; a waiter's "->" line is skipped).
/// The device column is not compared: on btrfs it is the file system's, not the subvolume's `st_dev`.
pub fn parse_proc_locks(text: &str, ino: u64) -> Vec<u32> {
    let mut out = Vec::new();
    for line in text.lines() {
        let mut f = line.split_whitespace();
        let Some(_) = f.next() else { continue };
        let Some(kind) = f.next() else { continue };
        if kind != "FLOCK" {
            continue;
        }
        let (Some(_), Some(_), Some(pid), Some(dev_ino)) = (f.next(), f.next(), f.next(), f.next()) else { continue };
        let Some(i) = dev_ino.rsplit(':').next().and_then(|i| i.parse::<u64>().ok()) else { continue };
        if i != ino {
            continue;
        }
        if let Ok(pid) = pid.parse::<u32>()
            && pid > 0
            && !out.contains(&pid)
        {
            out.push(pid);
        }
    }
    out
}

/// The processes (other than this one) that hold `lock` (the data folder's lock file), confirmed through the kernel:
/// `/proc/locks` names them and one of each one's open files is that file. Empty where that cannot be known (not Linux).
pub fn lock_holders(lock: &Path) -> Vec<u32> {
    #[cfg(target_os = "linux")]
    {
        use std::os::unix::fs::MetadataExt;
        let Ok(m) = std::fs::metadata(lock) else { return Vec::new() };
        let Ok(text) = std::fs::read_to_string("/proc/locks") else { return Vec::new() };
        let me = std::process::id();
        parse_proc_locks(&text, m.ino()).into_iter().filter(|&pid| pid != me && holds_open(pid, m.dev(), m.ino())).collect()
    }
    #[cfg(not(target_os = "linux"))]
    {
        let _ = lock;
        Vec::new()
    }
}

/// Linux: one of `pid`'s open files is the file `dev`/`ino`.
#[cfg(target_os = "linux")]
fn holds_open(pid: u32, dev: u64, ino: u64) -> bool {
    use std::os::unix::fs::MetadataExt;
    let Ok(fds) = std::fs::read_dir(format!("/proc/{pid}/fd")) else { return false };
    fds.flatten().any(|fd| std::fs::metadata(fd.path()).is_ok_and(|m| m.dev() == dev && m.ino() == ino))
}

/// The program file names of the Kiln Launcher (tauri.conf.json `mainBinaryName`; Windows adds `.exe`).
pub fn is_launcher_program(name: &str) -> bool {
    let name = name.strip_suffix(" (deleted)").unwrap_or(name);
    name == "kiln-launcher" || name.eq_ignore_ascii_case("kiln-launcher.exe")
}

/// Linux: `pid` runs the Kiln Launcher's program (`/proc/<pid>/exe`). False elsewhere.
pub fn is_kiln_launcher(pid: u32) -> bool {
    #[cfg(target_os = "linux")]
    {
        std::fs::read_link(format!("/proc/{pid}/exe")).ok()
            .and_then(|p| p.file_name().map(|n| n.to_string_lossy().to_string()))
            .is_some_and(|n| is_launcher_program(&n))
    }
    #[cfg(not(target_os = "linux"))]
    {
        let _ = pid;
        false
    }
}

/// The launchers that hold the data folder `root` (its lock file `lock`), other than this process, as the start's
/// screen shows them (see the module docs). `peers`: the peers folder.
pub fn holders(lock: &Path, peers: &Path) -> Vec<Holder> {
    let me = std::process::id();
    if cfg!(target_os = "linux") {
        return lock_holders(lock).into_iter().filter(|&pid| is_kiln_launcher(pid)).map(|pid| {
            let p = presence(peers, pid);
            Holder { pid, version: p.as_ref().map(|p| p.version.clone()), answers: p.is_some(), can_end: true }
        }).collect();
    }
    present(peers).into_iter().filter(|p| p.pid != me)
        .map(|p| Holder { pid: p.pid, version: Some(p.version), answers: true, can_end: false }).collect()
}

/// Whether `pid` still holds the data folder (Linux: the kernel's lock list; elsewhere: its presence is alive).
pub fn still_holds(lock: &Path, peers: &Path, pid: u32) -> bool {
    if cfg!(target_os = "linux") { lock_holders(lock).contains(&pid) } else { alive(peers, pid) }
}

/// Ends the launcher `pid` the platform's ordinary way (SIGTERM), only when the kernel confirms it holds `lock` and runs
/// the Kiln Launcher's program. Refused on other systems.
pub fn terminate(lock: &Path, pid: u32) -> Result<()> {
    if pid == std::process::id() || !lock_holders(lock).contains(&pid) || !is_kiln_launcher(pid) {
        return Err(Error::new(ErrorCode::Refused, format!("Process {pid} is not a Kiln Launcher that holds this data folder.")));
    }
    #[cfg(unix)]
    {
        // SAFETY: kill only sends a signal to a pid confirmed above.
        if unsafe { libc::kill(pid as libc::pid_t, libc::SIGTERM) } == 0 {
            return Ok(());
        }
        Err(Error::new(ErrorCode::Io, format!("Could not end process {pid}: {}", std::io::Error::last_os_error())))
    }
    #[cfg(not(unix))]
    {
        Err(Error::new(ErrorCode::Refused, "Ending another launcher is not supported here."))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    struct Tmp(PathBuf);
    impl Drop for Tmp {
        fn drop(&mut self) { let _ = std::fs::remove_dir_all(&self.0); }
    }
    fn tmp(tag: &str) -> Tmp {
        let p = std::env::temp_dir().join(format!("kiln-peers-{tag}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&p);
        std::fs::create_dir_all(&p).unwrap();
        Tmp(p)
    }

    #[test]
    fn proc_locks_lines_name_the_holders_of_one_inode() {
        let text = "\
1: POSIX  ADVISORY  WRITE 900 00:1f:777 0 EOF
2: FLOCK  ADVISORY  READ  4242 00:2a:5551212 0 EOF
2: -> FLOCK  ADVISORY  WRITE 5151 00:2a:5551212 0 EOF
3: FLOCK  ADVISORY  READ  4343 fd:01:5551212 0 EOF
4: FLOCK  ADVISORY  WRITE 6000 00:2a:12 0 EOF
5: FLOCK  ADVISORY  READ  4242 00:2a:5551212 0 EOF
6: OFDLCK ADVISORY  READ  -1 00:2a:5551212 0 EOF
garbage
";
        assert_eq!(parse_proc_locks(text, 5551212), [4242, 4343], "granted FLOCKs on the inode, once each, any device");
        assert!(parse_proc_locks(text, 1).is_empty());
        assert!(parse_proc_locks("", 5551212).is_empty());
    }

    #[test]
    fn only_the_launchers_program_names_count() {
        for ok in ["kiln-launcher", "kiln-launcher (deleted)", "kiln-launcher.exe", "Kiln-Launcher.EXE"] {
            assert!(is_launcher_program(ok), "{ok}");
        }
        for no in ["kiln", "kilnctl", "kiln-launcher-old", "bash", "Kiln Launcher", ""] {
            assert!(!is_launcher_program(no), "{no}");
        }
    }

    #[test]
    fn a_presence_lives_while_its_launcher_holds_it_and_goes_with_it() {
        let t = tmp("presence");
        let dir = t.0.join("peers");
        let a = announce(&dir, 4242, "0.2.0-dev.32.7").unwrap();
        assert!(alive(&dir, 4242));
        let p = presence(&dir, 4242).unwrap();
        assert_eq!((p.pid, p.version.as_str()), (4242, "0.2.0-dev.32.7"));
        assert_eq!(present(&dir).len(), 1);
        assert!(announce(&dir, 4242, "x").is_err(), "one presence per pid");
        drop(a);
        assert!(!alive(&dir, 4242));
        assert!(present(&dir).is_empty());
        assert!(!dir.join("4242.json").exists());
    }

    #[test]
    fn a_presence_left_by_a_launcher_that_ended_is_ignored_and_removed() {
        let t = tmp("stale");
        let dir = t.0.join("peers");
        std::fs::create_dir_all(&dir).unwrap();
        std::fs::write(dir.join("77.json"), r#"{"format":1,"pid":77,"version":"0.2.0-dev.32.7","started":"x"}"#).unwrap();
        std::fs::write(dir.join("77.alive"), "").unwrap();
        std::fs::write(dir.join("78.json"), r#"{"format":1,"pid":78,"version":"0.2.0-dev.32.7","started":"x"}"#).unwrap();
        assert!(presence(&dir, 77).is_none());
        assert!(present(&dir).is_empty());
        assert!(!dir.join("77.json").exists(), "the unlocked presence is cleaned up");
    }

    #[test]
    fn a_request_is_taken_once_and_answered() {
        let t = tmp("request");
        let dir = t.0.join("peers");
        let a = announce(&dir, 99, "v").unwrap();
        assert!(take(&dir, 99).is_none());
        send(&dir, 99, Request::Show).unwrap();
        assert_eq!(take(&dir, 99), Some(Request::Show));
        assert!(take(&dir, 99).is_none(), "once");
        assert!(answered(&dir, 99).is_none());
        answer(&dir, 99, Request::Show).unwrap();
        assert_eq!(answered(&dir, 99), Some(Request::Show));
        send(&dir, 99, Request::Quit).unwrap();
        assert!(answered(&dir, 99).is_none(), "a new request clears the old answer");
        assert_eq!(take(&dir, 99), Some(Request::Quit));
        drop(a);
        assert!(!dir.join("99.request").exists() && !dir.join("99.answer").exists());
    }

    #[test]
    fn each_data_folder_has_its_own_peers_folder() {
        let t = tmp("dirs");
        let (a, b) = (t.0.join("a"), t.0.join("b"));
        std::fs::create_dir_all(&a).unwrap();
        std::fs::create_dir_all(&b).unwrap();
        let base = t.0.join("run");
        assert_ne!(peers_dir(&base, &a), peers_dir(&base, &b));
        assert_eq!(peers_dir(&base, &a), peers_dir(&base, &a.join(".")));
        assert!(peers_dir(&base, &a).starts_with(base.join("kiln-launcher")));
    }

    /// The child holds the lock shared (another launcher); the parent finds it through the kernel, never by name.
    #[cfg(target_os = "linux")]
    #[test]
    #[ignore = "child process fixture, invoked by the lock-holder test"]
    fn lock_peer_fixture() {
        let root = PathBuf::from(std::env::var_os("KILN_TEST_PEER_ROOT").unwrap());
        let _lock = crate::data_folder::DataLock::shared(&root).unwrap().unwrap();
        std::fs::write(root.join("peer-ready"), std::process::id().to_string()).unwrap();
        let deadline = std::time::Instant::now() + std::time::Duration::from_secs(30);
        while !root.join("peer-done").exists() {
            assert!(std::time::Instant::now() < deadline, "parent did not release the peer");
            std::thread::sleep(std::time::Duration::from_millis(10));
        }
    }

    #[cfg(target_os = "linux")]
    #[test]
    fn the_kernel_names_the_other_holder_of_the_data_folder_lock() {
        let t = tmp("holders");
        let root = t.0.join("data");
        std::fs::create_dir_all(&root).unwrap();
        let own = crate::data_folder::DataLock::shared(&root).unwrap().unwrap();
        let lock = own.path().to_path_buf();
        assert!(lock_holders(&lock).is_empty(), "this process is never its own peer");
        let mut child = std::process::Command::new(std::env::current_exe().unwrap())
            .args(["--exact", "launcher_peers::tests::lock_peer_fixture", "--ignored"])
            .env("KILN_TEST_PEER_ROOT", &root).spawn().unwrap();
        let deadline = std::time::Instant::now() + std::time::Duration::from_secs(30);
        while !root.join("peer-ready").exists() {
            assert!(std::time::Instant::now() < deadline, "peer never took its lock");
            std::thread::sleep(std::time::Duration::from_millis(10));
        }
        std::thread::sleep(std::time::Duration::from_millis(50));
        let pid: u32 = std::fs::read_to_string(root.join("peer-ready")).unwrap().trim().parse().unwrap();
        let found = lock_holders(&lock);
        // the test binary is no Kiln Launcher: listed as a holder, never offered to be ended
        let ended = terminate(&lock, pid);
        let peers = t.0.join("peers");
        let shown = holders(&lock, &peers);
        std::fs::write(root.join("peer-done"), "done").unwrap();
        assert!(child.wait().unwrap().success());
        assert_eq!(found, [pid]);
        assert!(!is_kiln_launcher(pid));
        assert!(shown.is_empty(), "a holder that is not the Kiln Launcher's program is not shown as one");
        assert_eq!(ended.unwrap_err().code, ErrorCode::Refused);
        assert!(lock_holders(&lock).is_empty(), "the peer's lock went with it");
        assert_eq!(terminate(&lock, std::process::id()).unwrap_err().code, ErrorCode::Refused);
        drop(own);
    }
}
