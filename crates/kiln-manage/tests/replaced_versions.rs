//! "Remove replaced versions" (kiln_manage::replaced, 0.2.0-dev.32.17; `removeReplacedVersions` in the launcher's
//! settings.json, off by default): an update or import that replaces a mod's version in a profile removes the version it
//! left from the Library when Clean up would (no profile and no game's profile file lists it, no roll back keeps it).
//! Off, nothing changes; a version another profile uses, or one `keepVersions` keeps for a roll back, stays; a kept one
//! the update pushes out goes; while the game runs nothing goes and the add says so; Undo never puts back a version the
//! Library no longer has.

use kiln_manage::game::{GameInstall, GameKind, PathMode, Platform};
use kiln_manage::library::{self, LibraryRef};
use kiln_manage::manifest::ModKind;
use kiln_manage::paths::DataDirs;
use kiln_manage::profile::{self, ProfileMod};
use kiln_manage::task::NoProgress;
use kiln_manage::{kept, quick};
use std::path::{Path, PathBuf};

struct Tmp(PathBuf);
impl Drop for Tmp {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}
fn tmp(tag: &str) -> Tmp {
    let p = std::env::temp_dir().join(format!("km-replaced-{tag}-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&p);
    std::fs::create_dir_all(&p).unwrap();
    Tmp(p.canonicalize().unwrap())
}
fn put(root: &Path, rel: &str, data: &[u8]) {
    let p = root.join(rel);
    std::fs::create_dir_all(p.parent().unwrap()).unwrap();
    std::fs::write(p, data).unwrap();
}

/// A game with Kiln in it (copy mode, no prefix), known to the launcher, not running.
struct World {
    _t: Tmp,
    root: PathBuf,
    dirs: DataDirs,
    g: GameInstall,
}

fn world(tag: &str, settings: &str) -> World {
    let t = tmp(tag);
    let root = t.0.clone();
    let dirs = DataDirs::at(root.join("data"));
    let game = root.join("game");
    put(&game, "enshrouded.exe", b"MZ");
    std::fs::create_dir_all(game.join("kiln")).unwrap();
    let g = GameInstall {
        id: "g-replaced".into(), kind: GameKind::Client, path: game, exe: "enshrouded.exe".into(),
        app_id: kiln_manage::CLIENT_APP_ID, library: None, platform: Platform::Proton, prefix: None, build_id: None,
        exe_sha256: None, steam_flavor: None, path_mode: PathMode::Copy, source: "manual".into(),
    };
    kiln_manage::game::write_record(&dirs, &g, None).unwrap();
    put(&dirs.root, "settings.json", settings.as_bytes());
    World { _t: t, root, dirs, g }
}

impl World {
    /// A Kiln mod folder, "Big Stacks" (id stacks) in `version`.
    fn stacks(&self, version: &str) -> PathBuf {
        let d = self.root.join(format!("src/stacks-{version}"));
        put(&d, "kiln.mod.json", format!(r#"{{ "id": "stacks", "name": "Big Stacks", "version": "{version}", "apiVersion": "0.2", "entryAssembly": "M.dll", "side": "both" }}"#).as_bytes());
        put(&d, "M.dll", format!("stacks {version}").as_bytes());
        d
    }
    /// Drops it on the launcher (quick::add: import, into the active profile, profile.json written).
    fn drop_stacks(&self, version: &str, running: bool) -> quick::AddReport {
        quick::add_with(&self.dirs, &self.g, &[self.stacks(version)], running, &mut NoProgress).unwrap()
    }
    fn pid(&self) -> String {
        profile::read_game_profile(&self.g.path).unwrap().expect("profile.json").id
    }
    /// The Library's versions of Big Stacks: (version, kept for a roll back?), in the list's order.
    fn versions(&self) -> Vec<(String, bool)> {
        library::list(&self.dirs, Some(ModKind::Kiln)).unwrap().into_iter().find(|e| e.id == "stacks")
            .map(|e| e.versions.into_iter().map(|v| (v.version, v.kept.is_some())).collect()).unwrap_or_default()
    }
    fn in_profile(&self, profile_id: &str) -> Vec<String> {
        profile::get(&self.dirs, profile_id).unwrap().mods.kiln.iter().map(|m| m.version.clone()).collect()
    }
    fn entry(&self, version: &str) -> LibraryRef {
        library::list(&self.dirs, Some(ModKind::Kiln)).unwrap().into_iter().find(|e| e.id == "stacks").unwrap().versions.into_iter()
            .find(|v| v.version == version).map(|v| LibraryRef { kind: ModKind::Kiln, id: "stacks".into(), version: v.version, hash: v.hash })
            .expect("in the Library")
    }
}

fn v(s: &str, kept: bool) -> (String, bool) {
    (s.to_string(), kept)
}

#[test]
fn an_update_removes_the_version_it_replaced_when_nothing_uses_it() {
    let w = world("unused", r#"{ "removeReplacedVersions": true, "keepVersions": 0 }"#);
    let first = w.drop_stacks("1.0.0", false);
    assert!(first.removed_from_library.is_empty(), "a new mod replaces nothing");
    let r = w.drop_stacks("1.1.0", false);
    assert_eq!(r.removed_from_library.iter().map(|m| (m.name.as_str(), m.version.as_str())).collect::<Vec<_>>(), [("Big Stacks", "1.0.0")]);
    assert!(r.not_removed.is_empty() && r.notices.is_empty(), "{:?}", r.notices);
    assert_eq!(w.versions(), [v("1.1.0", false)]);
    // the game runs the new one, and Clean up finds nothing left to do
    assert_eq!(profile::read_game_profile(&w.g.path).unwrap().unwrap().mods.kiln[0].version.as_deref(), Some("1.1.0"));
    assert!(library::unused(&w.dirs).unwrap().is_empty());
}

#[test]
fn a_version_another_profile_uses_stays() {
    let w = world("other-profile", r#"{ "removeReplacedVersions": true, "keepVersions": 0 }"#);
    w.drop_stacks("1.0.0", false);
    // a second profile, not loaded, lists 1.0.0 too
    let old = w.entry("1.0.0");
    let mut other = profile::create(&w.dirs, "Old run", None).unwrap();
    other.mods.kiln.push(ProfileMod { id: old.id.clone(), version: old.version.clone(), hash: old.hash.clone(), enabled: true });
    let other = profile::save(&w.dirs, &other).unwrap();
    let r = w.drop_stacks("1.1.0", false);
    assert!(r.removed_from_library.is_empty() && r.not_removed.is_empty() && r.notices.is_empty(), "{r:?}");
    assert_eq!(w.versions(), [v("1.1.0", false), v("1.0.0", false)]);
    assert_eq!(w.in_profile(&other.id), ["1.0.0"]);
    assert_eq!(w.in_profile(&w.pid()), ["1.1.0"]);
}

#[test]
fn with_the_setting_off_every_version_stays() {
    for settings in [r#"{ "keepVersions": 0 }"#, r#"{ "removeReplacedVersions": false, "keepVersions": 0 }"#, r#"{ "removeReplacedVersions": "yes", "keepVersions": 0 }"#] {
        let w = world("off", settings);
        w.drop_stacks("1.0.0", false);
        let r = w.drop_stacks("1.1.0", false);
        assert!(r.removed_from_library.is_empty() && r.not_removed.is_empty(), "{settings}: {r:?}");
        assert_eq!(w.versions(), [v("1.1.0", false), v("1.0.0", false)], "{settings}");
        // Clean up still offers it, as before
        assert_eq!(library::unused(&w.dirs).unwrap(), [w.entry("1.0.0")], "{settings}");
    }
}

/// `keepVersions` keeps its meaning: the version an update keeps for a roll back stays (with its settings, Roll back
/// still works); the one a later update pushes out of the kept ones is a replaced version like any other, and goes.
#[test]
fn roll_back_copies_stay_and_one_pushed_out_goes() {
    let w = world("kept", r#"{ "removeReplacedVersions": true, "keepVersions": 1 }"#);
    w.drop_stacks("1.0.0", false);
    let r = w.drop_stacks("1.1.0", false);
    assert!(r.removed_from_library.is_empty() && r.not_removed.is_empty(), "{r:?}");
    assert_eq!(w.versions(), [v("1.1.0", false), v("1.0.0", true)]);
    let r = w.drop_stacks("1.2.0", false);
    assert_eq!(r.removed_from_library.iter().map(|m| m.version.as_str()).collect::<Vec<_>>(), ["1.0.0"], "{r:?}");
    assert_eq!(w.versions(), [v("1.2.0", false), v("1.1.0", true)]);
    // the roll back copy works as before
    let back = kept::rollback(&w.dirs, Some(&w.g), &w.pid(), ModKind::Kiln, "stacks", None).unwrap();
    assert_eq!(back.to.version, "1.1.0");
    assert_eq!(w.in_profile(&w.pid()), ["1.1.0"]);
    // a roll back is no update: 1.2.0 is kept now, nothing was removed
    assert_eq!(w.versions(), [v("1.1.0", false), v("1.2.0", true)]);
}

/// More kept versions than the update pushes out: only the pushed-out one goes, and Clean up's list never had the kept ones.
#[test]
fn kept_versions_within_the_count_are_untouched() {
    let w = world("kept-two", r#"{ "removeReplacedVersions": true, "keepVersions": 2 }"#);
    for version in ["1.0.0", "1.1.0", "1.2.0"] {
        let r = w.drop_stacks(version, false);
        assert!(r.removed_from_library.is_empty(), "{version}: {r:?}");
    }
    assert_eq!(w.versions(), [v("1.2.0", false), v("1.1.0", true), v("1.0.0", true)]);
    let r = w.drop_stacks("1.3.0", false);
    assert_eq!(r.removed_from_library.iter().map(|m| m.version.as_str()).collect::<Vec<_>>(), ["1.0.0"]);
    assert_eq!(w.versions(), [v("1.3.0", false), v("1.2.0", true), v("1.1.0", true)]);
}

/// The toast's Undo after the old version went: the profile keeps the new one instead of naming a version the Library
/// does not have (the launcher says the earlier version is gone).
#[test]
fn undo_after_the_old_version_went_keeps_the_new_one() {
    let w = world("undo", r#"{ "removeReplacedVersions": true, "keepVersions": 0 }"#);
    w.drop_stacks("1.0.0", false);
    let r = w.drop_stacks("1.1.0", false);
    assert_eq!(r.removed_from_library.len(), 1);
    let p = quick::revert(&w.dirs, r.profile_id.as_deref().unwrap(), &r.changes).unwrap();
    assert_eq!(p.mods.kiln.iter().map(|m| m.version.as_str()).collect::<Vec<_>>(), ["1.1.0"]);
    // with the old version still there (setting off), Undo goes back to it as before
    let w = world("undo-off", r#"{ "keepVersions": 0 }"#);
    w.drop_stacks("1.0.0", false);
    let r = w.drop_stacks("1.1.0", false);
    let p = quick::revert(&w.dirs, r.profile_id.as_deref().unwrap(), &r.changes).unwrap();
    assert_eq!(p.mods.kiln.iter().map(|m| m.version.as_str()).collect::<Vec<_>>(), ["1.0.0"]);
}

/// While the game runs, its profile.json still names the old version (Play writes it again): nothing goes, the add
/// stands and says the old version stays for now.
#[test]
fn while_the_game_runs_the_old_version_stays_and_the_add_says_so() {
    let w = world("running", r#"{ "removeReplacedVersions": true, "keepVersions": 0 }"#);
    w.drop_stacks("1.0.0", false);
    let r = w.drop_stacks("1.1.0", true);
    assert!(r.running && r.removed_from_library.is_empty(), "{r:?}");
    assert_eq!(r.not_removed.len(), 1);
    assert_eq!(r.not_removed[0].entry.version, "1.0.0");
    assert!(r.notices.iter().any(|n| n.contains("Big Stacks 1.0.0 stays in your Library for now: the game is running")), "{:?}", r.notices);
    assert_eq!(w.in_profile(&w.pid()), ["1.1.0"]);
    assert_eq!(w.versions(), [v("1.1.0", false), v("1.0.0", false)]);
}
