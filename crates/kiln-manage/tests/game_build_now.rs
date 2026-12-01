//! (0.2.0-dev.32.7) The game build after a Steam update. The install record keeps the build id Steam had when the folder
//! was added and the last boot.json says the exe of the run before the update was verified: the Play header read both
//! and said "build 26430625, verified" after two updates while the banner said Kiln does not know the build. Here a
//! fixture Steam library is updated under a recorded install: `GameStatus.steam_build` gives the app manifest's build
//! id now, `GameStatus.build` checks the exe as it is now, and `game::refresh_build` brings the record in line. Nothing
//! here starts a program or reads the real Steam or Kiln folders.

use kiln_manage::direct::Host;
use kiln_manage::game;
use kiln_manage::paths::DataDirs;
use kiln_manage::steam::{SteamFlavor, SteamRoot};
use std::path::{Path, PathBuf};

struct Tmp(PathBuf);
impl Drop for Tmp {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}
fn tmp(tag: &str) -> Tmp {
    let p = std::env::temp_dir().join(format!("km-buildnow-{tag}-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&p);
    std::fs::create_dir_all(&p).unwrap();
    Tmp(p)
}

fn put(p: &Path, bytes: &[u8]) {
    std::fs::create_dir_all(p.parent().unwrap()).unwrap();
    std::fs::write(p, bytes).unwrap();
}

fn manifest(lib: &Path, build: &str) {
    let text = format!(r#""AppState" {{ "appid" "1203620" "name" "Enshrouded" "installdir" "Enshrouded" "buildid" "{build}" "StateFlags" "4" }}"#);
    put(&lib.join("steamapps/appmanifest_1203620.acf"), text.as_bytes());
}

fn sha(p: &Path) -> String {
    kiln_manage::hash::sha256_file(p).unwrap().0.to_ascii_lowercase()
}

fn host(t: &Path) -> Host {
    Host { home: Some(t.join("home")), xdg_data_home: None, path: Some(t.join("bin").into_os_string()), shared: Vec::new() }
}

#[test]
fn a_steam_update_shows_the_manifests_build_and_the_current_exes_check() {
    let t = tmp("update");
    let lib = t.0.join("SteamLibrary");
    let folder = lib.join("steamapps/common/Enshrouded");
    let exe = folder.join("enshrouded.exe");
    let roots = vec![SteamRoot { path: lib.clone(), flavor: SteamFlavor::Native }];
    let dirs = DataDirs::at(t.0.join("data"));

    // the folder as it was added: build 26430625, Kiln in the game with a verified record of that exe
    put(&exe, b"MZ the game before the update");
    manifest(&lib, "26430625");
    let g = game::add_on(&dirs, &folder, &roots, &host(&t.0)).unwrap();
    assert_eq!((g.source.as_str(), g.build_id.as_deref()), ("steam", Some("26430625")));
    let old = sha(&exe);
    put(&folder.join(format!("kiln/sigdb/builds/client/{old}.json")),
        format!(r#"{{"format":1,"sha256":"{old}","verified":true}}"#).as_bytes());
    // the last boot was on that exe: boot.json says verified
    let boot = include_str!("../../../schema/examples/state-boot.json")
        .replace("ce6fdba63e27744943b695921383a29133285d359e07671f6ca33a47e2147618", &old);
    put(&folder.join("kiln/state/boot.json"), boot.as_bytes());
    let before = game::status_with(&dirs, &g, &roots).unwrap();
    assert_eq!(before.steam_build.as_deref(), Some("26430625"));
    assert!(before.build.as_ref().unwrap().known);

    // two Steam updates later: a new exe, the manifest's new build id, the old boot.json and install record left
    put(&exe, b"MZ the game after two updates");
    manifest(&lib, "27063612");
    let new = sha(&exe);
    assert_ne!(old, new);
    let recorded = game::known(&dirs).unwrap().into_iter().find(|k| k.id == g.id).unwrap();
    assert_eq!(recorded.build_id.as_deref(), Some("26430625"), "the record still has the build seen at add");

    let now = game::status_with(&dirs, &recorded, &roots).unwrap();
    // the stale sources the header used to read
    assert_eq!(now.boot.as_ref().and_then(|b| b.exe.as_ref()).and_then(|e| e.verified), Some(true));
    // what it reads now: the manifest's build id and the check of the exe as it is now (the banner's source)
    assert_eq!(now.steam_build.as_deref(), Some("27063612"));
    let check = now.build.as_ref().unwrap();
    assert_eq!((check.sha256.as_str(), check.known, check.from.as_str()), (new.as_str(), false, "game"));
    // additive: `steamBuild` in the JSON the launcher reads
    let json = serde_json::to_value(&now).unwrap();
    assert_eq!(json["steamBuild"], "27063612");
    assert_eq!(json["build"]["known"], false);

    // the game list brings the record in line, once
    let fresh = game::refresh_build(&dirs, &recorded).unwrap();
    assert_eq!(fresh.build_id.as_deref(), Some("27063612"));
    let rec = game::record(&dirs, &g.id).unwrap().unwrap();
    assert_eq!(rec.install.build_id.as_deref(), Some("27063612"));
    assert!(rec.added.is_some());
    let again = game::refresh_build(&dirs, &fresh).unwrap();
    assert_eq!(again, fresh);
}

#[test]
fn the_build_now_needs_a_manifest_that_names_the_folder() {
    let t = tmp("names");
    let lib = t.0.join("SteamLibrary");
    let folder = lib.join("steamapps/common/Enshrouded");
    put(&folder.join("enshrouded.exe"), b"MZ the game");
    manifest(&lib, "27063612");
    let dirs = DataDirs::at(t.0.join("data"));
    let roots = vec![SteamRoot { path: lib.clone(), flavor: SteamFlavor::Native }];
    let mut g = game::add_on(&dirs, &folder, &roots, &host(&t.0)).unwrap();

    // a recorded install with no library (a manual folder inside one): the library the folder sits in
    g.library = None;
    assert_eq!(game::steam_build_now(&g).as_deref(), Some("27063612"));

    // a manifest that names another folder: nothing said
    let other = lib.join("steamapps/common/Enshrouded-copy");
    put(&other.join("enshrouded.exe"), b"MZ a copy");
    let copy = game::GameInstall { path: other, library: Some(lib.clone()), ..g.clone() };
    assert_eq!(game::steam_build_now(&copy), None);
    assert_eq!(game::refresh_build(&dirs, &copy).unwrap(), copy, "kept as it is when no manifest says");

    // no manifest at all: the record's build id stays
    std::fs::remove_file(lib.join("steamapps/appmanifest_1203620.acf")).unwrap();
    let kept = game::GameInstall { build_id: Some("26430625".into()), ..g };
    assert_eq!(game::steam_build_now(&kept), None);
    assert_eq!(game::refresh_build(&dirs, &kept).unwrap().build_id.as_deref(), Some("26430625"));
}

#[test]
fn the_build_refresh_keeps_what_another_writer_changed_since_the_list_was_read() {
    let t = tmp("writer");
    let lib = t.0.join("SteamLibrary");
    let folder = lib.join("steamapps/common/Enshrouded");
    put(&folder.join("enshrouded.exe"), b"MZ the game");
    manifest(&lib, "26430625");
    let dirs = DataDirs::at(t.0.join("data"));
    let roots = vec![SteamRoot { path: lib.clone(), flavor: SteamFlavor::Native }];
    let g = game::add_on(&dirs, &folder, &roots, &host(&t.0)).unwrap();

    // the game list reads the records, Steam has updated the game since
    manifest(&lib, "27063612");
    let listed = game::known(&dirs).unwrap().into_iter().find(|k| k.id == g.id).unwrap();
    // another writer (a start choice, a Kiln install) writes the record before the list's refresh does
    let prefix = t.0.join("own-prefix/pfx");
    let changed = game::GameInstall { prefix: Some(prefix.clone()), ..listed.clone() };
    game::write_record(&dirs, &changed, None).unwrap();

    let fresh = game::refresh_build(&dirs, &listed).unwrap();
    let rec = game::record(&dirs, &g.id).unwrap().unwrap().install;
    assert_eq!(rec.build_id.as_deref(), Some("27063612"));
    assert_eq!(rec.prefix.as_deref(), Some(prefix.as_path()), "the other writer's change stays");
    assert_eq!(fresh, rec);
}
