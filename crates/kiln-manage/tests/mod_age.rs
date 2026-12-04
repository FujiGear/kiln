//! mod_age over a real Library and game-folder mods: only explicit older build metadata, never artifact dates.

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
fn only_explicit_older_builds_are_named_in_the_library_and_game_folder() {
    let root = std::env::temp_dir().join(format!("km-mod-age-view-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&root);
    let t = Tmp(root.clone());
    let dirs = DataDirs::at(t.0.join("data"));
    let game = t.0.join("Enshrouded");
    put(&game, "enshrouded.exe", &dll("2025-06-02T16:15:09Z"));
    let sha = kiln_manage::filecache::sha256(&game.join("enshrouded.exe")).unwrap();
    let older = "a".repeat(64);
    for (sha, build) in [(&sha, 27093864), (&older, 27063612)] {
        put(&game, &format!("kiln/sigdb/builds/client/{sha}.json"),
            format!(r#"{{"sha256":"{sha}","side":"client","steam_build":{build}}}"#).as_bytes());
    }
    put(&t.0, "src/altars/kiln.mod.json", br#"{"id":"altars","version":"1.0.0","apiVersion":"0.2","built":"2025-05-01T08:00:00Z"}"#);
    put(&t.0, "src/altars/sigdb/client.json", b"{}");
    put(&t.0, "src/speed/native.json", format!(r#"{{"format":1,"id":"speed","version":"1.0.0","dlls":["speed.dll"],"builds":["{older}"]}}"#).as_bytes());
    put(&t.0, "src/speed/speed.dll", &dll("2025-04-01T00:00:00Z"));
    put(&t.0, "src/portable.dll", &dll("2025-04-01T00:00:00Z"));
    let r = library::import(&dirs, &[t.0.join("src/altars"), t.0.join("src/speed"), t.0.join("src/portable.dll")], &mut NoProgress).unwrap();
    assert_eq!(r.imported.len(), 3, "{r:?}");
    put(&game, "mods/old-loose/old.dll", &dll("2025-01-01T00:00:00Z"));
    let stamp = parse_rfc3339("2025-05-01T08:00:00Z").unwrap() as u32;
    put(&game, &format!("mods/creative/sigs/{stamp:08X}-2A7B000.json"), b"{}");
    let found = [
        FoundRef { kind: None, path: "mods/old-loose".into() },
        FoundRef { kind: Some(ModKind::Flame), path: "mods/creative".into() },
        FoundRef { kind: None, path: "../outside.dll".into() },
    ];
    let v = mod_age::view(&dirs, &install_at(&game), &found).unwrap();
    assert_eq!(v.game.as_ref().unwrap().build.as_deref(), Some("27093864"));
    assert_eq!(v.mods.len(), 2, "{v:#?}");
    let speed = v.mods.iter().find(|m| m.id == "speed").unwrap();
    assert_eq!((speed.signal, speed.version.as_deref(), speed.soft), (AgeSignal::Builds, Some("1.0.0"), false));
    assert!(speed.hash.is_some());
    let loose = v.mods.iter().find(|m| m.path.is_some()).unwrap();
    assert_eq!((loose.path.as_deref(), loose.signal), (Some("mods/creative"), AgeSignal::Sigs));
    let json = serde_json::to_value(&v).unwrap();
    assert_eq!(json["game"]["linked"], "2025-06-02T16:15:09Z");
    assert!(!json["mods"].as_array().unwrap().iter().any(|m| m["signal"] == "built" || m["signal"] == "files"));
    put(&game, "enshrouded.exe", b"MZ");
    assert_eq!(mod_age::view(&dirs, &install_at(&game), &found).unwrap(), mod_age::ModAgeView::default());
}
