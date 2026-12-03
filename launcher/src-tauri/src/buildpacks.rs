//! Data-only build packs (docs/kiln/build-packs.md, since 0.2.0-dev.32.14): the launcher keeps the packs of the game
//! folders it knows in step with the index on frostdev.io (kiln_manage::buildpacks::sync): every client install and
//! every server it runs from this computer, with Kiln installed. The index is read 20 s after the start and every two
//! hours; a game folder whose exe or Kiln changed (a game update on patch day, a Kiln update) is read again at the next
//! look, every ten minutes. Each sync's lines go to launcher.log; the Play page and the server's page show what stands
//! in and what was removed (the game status' `build.pack`, the server status' `pack`). The game itself never fetches.

use kiln_manage::buildpacks::{self, Target};
use std::collections::HashMap;
use std::path::PathBuf;
use std::time::{Duration, Instant};

/// How often the index is read when nothing changed.
pub const EVERY: Duration = Duration::from_secs(2 * 60 * 60);
/// How often the game folders are looked at (local reads only).
pub const LOOK: Duration = Duration::from_secs(10 * 60);
const FIRST: Duration = Duration::from_secs(20);
const TIMEOUT: Duration = Duration::from_secs(30);

/// One game folder to keep in step: its folder, side, the exe's sha256 and the installed Kiln's version.
#[derive(Debug, Clone, PartialEq, Eq, Hash)]
pub struct Folder {
    pub game: PathBuf,
    pub side: &'static str,
    pub sha256: String,
    pub kiln: String,
}

/// The game folders now: the launcher's client installs and its local servers, with Kiln installed (an install receipt).
pub fn folders() -> Vec<Folder> {
    let mut out = Vec::new();
    let mut add = |game: PathBuf, side: &'static str, exe: &str| {
        let Ok(Some(r)) = kiln_manage::install::read_receipt(&game) else { return };
        let Ok(sha) = kiln_manage::filecache::sha256(&game.join(exe)) else { return };
        let f = Folder { game, side, sha256: sha.to_ascii_lowercase(), kiln: r.runtime.version };
        if !out.contains(&f) {
            out.push(f);
        }
    };
    if let Ok(d) = crate::state::dirs() {
        for g in kiln_manage::game::known(&d).unwrap_or_default() {
            let side = if g.kind == kiln_manage::game::GameKind::Server { "server" } else { "client" };
            add(g.path.clone(), side, &g.exe);
        }
    }
    for s in kiln_manage::server::instance::list().unwrap_or_default() {
        if let Ok(dir) = s.local_dir() {
            add(dir.to_path_buf(), "server", kiln_manage::game::SERVER_EXE);
        }
    }
    out
}

/// One sync of one folder through `transport`, its lines into launcher.log.
pub fn sync_one(transport: &dyn kiln_manage::net::Transport, f: &Folder, log: fn(&str, &str)) -> bool {
    let client = kiln_manage::net::Client::new(buildpacks::policy(), transport, &format!("kiln-launcher/{}", env!("CARGO_PKG_VERSION")));
    let target = Target { game: &f.game, side: f.side, sha256: &f.sha256, kiln: &f.kiln };
    match buildpacks::sync(&client, &target, &kiln_manage::util::now_rfc3339()) {
        Ok(r) => {
            for l in &r.lines {
                log("packs", &format!("{}: {l}", f.game.display()));
            }
            true
        }
        Err(e) => {
            log("packs", &format!("{}: the build pack index was not read ({}); nothing new was installed", f.game.display(), e.message));
            false
        }
    }
}

/// Which folders are due: new or changed since their last sync, or not synced for [`EVERY`].
pub fn due(now: Instant, folders: &[Folder], last: &HashMap<Folder, Instant>) -> Vec<Folder> {
    folders.iter().filter(|f| last.get(*f).is_none_or(|&t| now.duration_since(t) >= EVERY)).cloned().collect()
}

/// The worker: in its own thread, for as long as the launcher runs.
pub fn start() {
    let _ = std::thread::Builder::new().name("kiln-build-packs".into()).spawn(|| {
        std::thread::sleep(FIRST);
        let transport = kiln_manage::net::UreqTransport::with_timeouts(TIMEOUT, TIMEOUT);
        let mut last: HashMap<Folder, Instant> = HashMap::new();
        loop {
            let now = Instant::now();
            let folders = folders();
            last.retain(|f, _| folders.contains(f));
            for f in due(now, &folders, &last) {
                // a folder whose sync failed is tried again at the next look, not two hours later
                if sync_one(&transport, &f, crate::commands::app::launcher_log) {
                    last.insert(f, now);
                }
            }
            std::thread::sleep(LOOK);
        }
    });
}

#[cfg(test)]
mod tests {
    use super::*;
    use kiln_manage::net::fake::{FakeTransport, Reply};
    use kiln_manage::net::Method;

    fn folder(name: &str, sha: char) -> Folder {
        Folder { game: std::env::temp_dir().join(name), side: "server", sha256: sha.to_string().repeat(64), kiln: "0.2.0-dev.32.14".into() }
    }

    #[test]
    fn due_when_new_changed_or_two_hours_old() {
        let now = Instant::now();
        let (a, b) = (folder("a", 'a'), folder("b", 'b'));
        let mut last = HashMap::new();
        assert_eq!(due(now, &[a.clone(), b.clone()], &last).len(), 2, "never synced: both");
        last.insert(a.clone(), now);
        last.insert(b.clone(), now - EVERY);
        assert_eq!(due(now, &[a.clone(), b.clone()], &last), vec![b.clone()], "two hours old: again");
        // the game updated: another exe, a folder of its own
        let a2 = Folder { sha256: "c".repeat(64), ..a.clone() };
        assert_eq!(due(now, &[a2.clone()], &last), vec![a2], "a new exe: at once");
    }

    #[test]
    fn one_get_to_frostdev_io_and_a_failure_changes_nothing() {
        static LINES: std::sync::Mutex<Vec<String>> = std::sync::Mutex::new(Vec::new());
        fn log(_: &str, l: &str) {
            LINES.lock().unwrap().push(l.to_string());
        }
        let game = std::env::temp_dir().join(format!("kiln-launcher-packs-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&game);
        std::fs::create_dir_all(game.join("kiln/sigdb/builds/server")).unwrap();
        let f = Folder { game: game.clone(), ..folder("x", 'a') };
        let t = FakeTransport::new();
        t.reply(Method::Get, buildpacks::INDEX_URL, Reply::json(200, r#"{"format": 1, "updated": "2026-12-04T10:00:00Z", "packs": []}"#));
        assert!(sync_one(&t, &f, log));
        let sent = t.sent();
        assert_eq!(sent.len(), 1);
        assert_eq!(sent[0].host, buildpacks::HOST);
        assert!(sent[0].header("user-agent").is_some_and(|a| a.starts_with("kiln-launcher/")), "the tool and its version only");
        assert!(LINES.lock().unwrap().iter().any(|l| l.contains("no build pack for this game build")));
        let t = FakeTransport::new();
        t.reply(Method::Get, buildpacks::INDEX_URL, Reply::NotSent);
        assert!(!sync_one(&t, &f, log));
        assert!(LINES.lock().unwrap().iter().any(|l| l.contains("nothing new was installed")));
        let _ = std::fs::remove_dir_all(&game);
    }
}
