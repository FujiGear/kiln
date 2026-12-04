//! mod_age over a real Library: the versions made before the game's exe was linked, by Library ref, and the loose mods
//! found in the game folder, by path (0.2.0-dev.32.17; the launcher's `mod_age` command).

use kiln_manage::game::{GameInstall, GameKind, PathMode, Platform};
use kiln_manage::library;
use kiln_manage::manifest::ModKind;
use kiln_manage::mod_age::{self, AgeSignal, FoundRef};
use kiln_manage::paths::DataDirs;
use kiln_manage::pe::build_test_dll;
use kiln_manage::task::NoProgress;
use kiln_manage::util::parse_rfc3339;
use std::path::{Path, PathBuf};

struct Tmp(PathBuf);
impl Drop for Tmp {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}

fn put(root: &Path, rel: &str, data: &[u8]) {
    let p = root.join(rel);
    std::fs::create_dir_all(p.parent().unwrap()).unwrap();
    std::fs::write(p, data).unwrap();
}

/// A 64-bit DLL linked at `when` (no debug directory: its stamp is a link time).
fn dll(when: &str) -> Vec<u8> {
    let mut b = build_test_dll(&[], b"");
    b[0x88..0x8c].copy_from_slice(&(parse_rfc3339(when).unwrap() as u32).to_le_bytes());
    b
}

fn install_at(game: &Path) -> GameInstall {
    GameInstall {
        id: "g-test".into(), kind: GameKind::Client, path: game.to_path_buf(), exe: "enshrouded.exe".into(),
        app_id: kiln_manage::CLIENT_APP_ID, library: None, platform: Platform::Windows, prefix: None, build_id: Some("27093864".into()),
        exe_sha256: None, steam_flavor: None, path_mode: PathMode::Copy, source: "manual".into(),
    }
}

#[test]
fn the_library_and_the_game_folder_are_dated_against_the_exe() {
    let root = std::env::temp_dir().join(format!("km-mod-age-view-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&root);
    let t = Tmp(root.clone());
    let dirs = DataDirs::at(t.0.join("data"));
    let game = t.0.join("Enshrouded");
    put(&game, "enshrouded.exe", &dll("2025-06-02T16:15:09Z"));
    let kiln = |id: &str, built: &str| {
        let d = t.0.join("src").join(id);
        put(&d, "kiln.mod.json", format!(r#"{{"id": "{id}", "version": "1.0.0", "apiVersion": "0.2", "entryAssembly": "M.dll", "side": "both", "built": "{built}"}}"#).as_bytes());
        put(&d, "M.dll", id.as_bytes());
        put(&d, "sigdb/client.json", b"{}");
        d
    };
    let old = kiln("altars", "2025-05-01T08:00:00Z");
    let fresh = kiln("fresh", "2025-07-01T08:00:00Z");
    // a bare DLL the Library wraps in a native mod (a generated native.json): dated by its link time
    put(&t.0, "src/speedhack.dll", &dll("2025-04-01T00:00:00Z"));
    let r = library::import(&dirs, &[old, fresh, t.0.join("src/speedhack.dll")], &mut NoProgress).unwrap();
    assert_eq!(r.imported.len(), 3, "{r:?}");
    // loose mods in the game folder: one old, one new, and a path out of the game folder that is never read
    put(&game, "mods/old-loose/old.dll", &dll("2025-01-01T00:00:00Z"));
    put(&game, "mods/new-loose/new.dll", &dll("2025-07-01T00:00:00Z"));
    put(&t.0, "outside.dll", &dll("2025-01-01T00:00:00Z"));
    let found = [
        FoundRef { kind: None, path: "mods/old-loose".into() },
        FoundRef { kind: Some(ModKind::Greeneye), path: "mods/new-loose".into() },
        FoundRef { kind: None, path: "../outside.dll".into() },
    ];
    let v = mod_age::view(&dirs, &install_at(&game), &found).unwrap();
    let g = v.game.as_ref().expect("the exe has a date");
    assert_eq!((g.linked.as_str(), g.build.as_deref()), ("2025-06-02T16:15:09Z", Some("27093864")));
    let mut named: Vec<(Option<ModKind>, &str, AgeSignal, bool)> = v.mods.iter().map(|m| (m.kind, m.id.as_str(), m.signal, m.soft)).collect();
    named.sort_by(|a, b| a.1.cmp(b.1));
    let speed = r.imported.iter().find(|x| x.kind == ModKind::Native).unwrap();
    let mut want = vec![
        (Some(ModKind::Kiln), "altars", AgeSignal::Built, false),
        (None, "mods/old-loose", AgeSignal::Files, true),
        (Some(ModKind::Native), speed.id.as_str(), AgeSignal::Files, true),
    ];
    want.sort_by(|a, b| a.1.cmp(b.1));
    assert_eq!(named, want, "{v:#?}");
    let altars = v.mods.iter().find(|m| m.id == "altars").unwrap();
    assert_eq!((altars.version.as_deref(), altars.made.as_deref(), altars.path.as_deref()), (Some("1.0.0"), Some("2025-05-01T08:00:00Z"), None));
    assert!(altars.hash.is_some());
    let loose = v.mods.iter().find(|m| m.path.is_some()).unwrap();
    assert_eq!((loose.path.as_deref(), loose.made.as_deref()), (Some("mods/old-loose"), Some("2025-01-01T00:00:00Z")));
    // the view as the launcher gets it
    let json = serde_json::to_value(&v).unwrap();
    assert_eq!(json["game"]["linked"], "2025-06-02T16:15:09Z");
    assert!(json["mods"].as_array().unwrap().iter().any(|m| m["signal"] == "built" && m["soft"] == false && m["kind"] == "kiln"));
    // an exe without a date names nothing
    put(&game, "enshrouded.exe", b"MZ");
    assert_eq!(mod_age::view(&dirs, &install_at(&game), &found).unwrap(), mod_age::ModAgeView::default());
}
