#![cfg(feature = "zip")]
use kiln_manage::{library, paths::DataDirs, task::NoProgress};
use std::io::Write;
use std::path::{Path, PathBuf};

struct Scratch(PathBuf);
impl Drop for Scratch { fn drop(&mut self) { let _ = std::fs::remove_dir_all(&self.0); } }
fn scratch(tag: &str) -> Scratch {
    let p = std::env::temp_dir().join(format!("km-package-{tag}-{}", std::process::id()));
    std::fs::create_dir_all(&p).unwrap();
    Scratch(p)
}
fn zip(path: &Path, entries: &[(&str, &[u8])]) {
    let mut z = zip::ZipWriter::new(std::fs::File::create(path).unwrap());
    for (name, data) in entries {
        z.start_file(*name, zip::write::SimpleFileOptions::default()).unwrap();
        z.write_all(data).unwrap();
    }
    z.finish().unwrap();
}
const MANIFEST: &[u8] = br#"{"id":"pack-test","name":"Pack Test","version":"1.2.3","apiVersion":"0.2","entryAssembly":"Mod.dll","icon":"icons/mod.png"}"#;

#[test]
fn package_and_release_zip_keep_code_and_bakes_inside_the_package() {
    let s = scratch("import");
    let package = s.0.join("mod.KILN");
    zip(&package, &[("kiln.mod.json", MANIFEST), ("Mod.dll", b"code"), ("blocks/generated/a.json", b"baked")]);
    let detected = library::detect(&package).unwrap();
    assert_eq!(detected.kind, library::DetectKind::Kiln);
    assert_eq!(detected.name.as_deref(), Some("Pack Test"));
    let dirs = DataDirs::at(s.0.join("data"));
    let r = library::import(&dirs, &[package.clone()], &mut NoProgress).unwrap();
    let imported = r.imported.first().expect("a package is a managed mod");
    let folder = library::path_of(&dirs, imported).unwrap();
    assert_eq!(std::fs::read(folder.join("pack-test.kiln")).unwrap(), std::fs::read(&package).unwrap());
    assert!(!folder.join("Mod.dll").exists());
    assert!(!folder.join("blocks").exists());
    assert_eq!(library::list(&dirs, None).unwrap()[0].name, "Pack Test");
    let release = s.0.join("release.zip");
    zip(&release, &[("pack-test-1.2.3.kiln", &std::fs::read(&package).unwrap())]);
    let again = library::import(&dirs, &[release], &mut NoProgress).unwrap();
    assert_eq!(again.existing, r.imported);
    // A modpack is not a mod, even if its name resembles one.
    let pack = s.0.join("mod.kilnpack");
    zip(&pack, &[("kiln-modpack.json", b"{}")]);
    assert_ne!(library::detect(&pack).unwrap().kind, library::DetectKind::Kiln);
}

#[test]
fn unsafe_package_entries_are_refused_without_importing_anything() {
    let s = scratch("unsafe");
    let dirs = DataDirs::at(s.0.join("data"));
    for bad in ["../escape", "/absolute", "C:/drive", "a/../../escape", "a\\..\\escape", "MOD.dll"] {
        let p = s.0.join("bad.kiln");
        zip(&p, &[("kiln.mod.json", MANIFEST), ("Mod.dll", b"code"), (bad, b"bad")]);
        assert!(library::import(&dirs, &[p], &mut NoProgress).is_err(), "accepted {bad}");
    }
    assert!(library::list(&dirs, None).unwrap().is_empty());
}

#[test]
fn mod_list_keeps_folder_and_package_and_explains_folder_wins() {
    use kiln_manage::{found, game::{GameInstall, GameKind, PathMode, Platform}, profile};
    let s = scratch("list");
    let d = DataDirs::at(s.0.join("data"));
    let g = s.0.join("game");
    std::fs::create_dir_all(g.join("kiln/mods/dev")).unwrap();
    std::fs::write(g.join("kiln/mods/dev/kiln.mod.json"), MANIFEST).unwrap();
    zip(&g.join("kiln/mods/pack.kiln"), &[("kiln.mod.json", MANIFEST)]);
    let p = found::with_dropin(&profile::create(&d, "Packages", None).unwrap(), kiln_manage::manifest::ModKind::Kiln);
    let install = GameInstall { id: "test".into(), kind: GameKind::Client, path: g, exe: "enshrouded.exe".into(),
        app_id: kiln_manage::CLIENT_APP_ID, library: None, platform: Platform::Windows, prefix: None, build_id: None,
        exe_sha256: None, steam_flavor: None, path_mode: PathMode::Copy, source: "manual".into() };
    let r = found::scan(&d, &install, &p);
    assert_eq!(r.mods.len(), 2);
    let package = r.mods.iter().find(|m| m.path.ends_with(".kiln")).unwrap();
    assert_eq!(package.state, found::FoundState::Off);
    assert_eq!(package.reason, "package-folder-conflict");
}

#[test]
fn package_updates_replace_the_profile_copy_and_preserve_settings_and_data() {
    use kiln_manage::{game::{GameInstall, GameKind, PathMode, Platform}, profile, quick};
    let s = scratch("update");
    let d = DataDirs::at(s.0.join("data"));
    let g = s.0.join("game");
    std::fs::create_dir_all(g.join("kiln/config")).unwrap();
    std::fs::create_dir_all(g.join("kiln/data/pack-test")).unwrap();
    std::fs::write(g.join("enshrouded.exe"), "MZ").unwrap();
    let install = GameInstall { id: "test".into(), kind: GameKind::Client, path: g.clone(), exe: "enshrouded.exe".into(),
        app_id: kiln_manage::CLIENT_APP_ID, library: None, platform: Platform::Proton, prefix: None, build_id: None,
        exe_sha256: None, steam_flavor: None, path_mode: PathMode::Copy, source: "manual".into() };
    let package = s.0.join("pack-test.kiln");
    let icon = include_bytes!("../../../launcher/src/assets/mod-icons/default-other.png");
    for version in ["1.2.3", "1.2.4"] {
        let manifest = String::from_utf8(MANIFEST.to_vec()).unwrap().replace("1.2.3", version);
        zip(&package, &[("kiln.mod.json", manifest.as_bytes()), ("Mod.dll", version.as_bytes()), ("icons/mod.png", icon)]);
        let r = quick::add_with(&d, &install, &[package.clone()], false, &mut NoProgress).unwrap();
        assert!(r.applied);
        let f = profile::read_game_profile(&g).unwrap().unwrap();
        let m = &f.mods.kiln[0];
        assert_eq!(m.version.as_deref(), Some(version));
        assert_eq!(m.path, format!("profiles/{}/kiln/pack-test.kiln", f.id));
        assert_eq!(std::fs::read(g.join("kiln").join(&m.path)).unwrap(), std::fs::read(&package).unwrap());
        let p = profile::get(&d, &f.id).unwrap();
        let m = &p.mods.kiln[0];
        let reference = library::LibraryRef { kind: kiln_manage::manifest::ModKind::Kiln, id: m.id.clone(), version: m.version.clone(), hash: m.hash.clone() };
        assert_eq!(library::icon_of(&d, &reference).unwrap().unwrap(), icon);
        let direct = profile::render(&d, &p, &install, PathMode::Native).unwrap();
        assert_eq!(Path::new(&direct.mods.kiln[0].path), library::path_of(&d, &reference).unwrap().join("pack-test.kiln"));
        if version == "1.2.3" {
            std::fs::write(g.join("kiln/config/pack-test.json"), "settings").unwrap();
            std::fs::write(g.join("kiln/data/pack-test/cache"), "state").unwrap();
        }
    }
    let f = profile::read_game_profile(&g).unwrap().unwrap();
    let mut p = profile::get(&d, &f.id).unwrap();
    // A profile-selected package cannot claim precedence over a same-id development folder.
    std::fs::create_dir_all(g.join("kiln/mods/dev")).unwrap();
    std::fs::write(g.join("kiln/mods/dev/kiln.mod.json"), MANIFEST).unwrap();
    let scan = kiln_manage::found::scan(&d, &install, &p);
    assert_eq!(scan.mods.iter().find(|m| m.path.ends_with("/dev")).unwrap().reason, "package-folder-conflict");
    p.mods.kiln.clear();
    profile::save(&d, &p).unwrap();
    profile::activate(&d, &p.id, &install).unwrap();
    assert!(!g.join("kiln").join(&f.mods.kiln[0].path).exists());
    assert_eq!(std::fs::read_to_string(g.join("kiln/config/pack-test.json")).unwrap(), "settings");
    assert_eq!(std::fs::read_to_string(g.join("kiln/data/pack-test/cache")).unwrap(), "state");
}

#[test]
fn server_package_sync_places_updates_and_removes_only_its_file() {
    use kiln_manage::server::control;
    let s = scratch("server");
    let d = DataDirs::at(s.0.join("library"));
    let game = s.0.join("server");
    let server = serde_json::from_value(serde_json::json!({
        "id":"test", "name":"test", "kind":"local", "dir":game, "port":27140,
        "queryPort":27140, "policy":"any", "source":"launcher"
    })).unwrap();
    let root = game.join("kiln/mods");
    std::fs::create_dir_all(&root).unwrap();
    for path in ["config/settings", "data/pack-test/state"] {
        let path = game.join("kiln").join(path);
        std::fs::create_dir_all(path.parent().unwrap()).unwrap();
        std::fs::write(path, "keep").unwrap();
    }
    let target = root.join("pack-test.kiln");
    for v in ["1.2.3", "1.2.4"] {
        let p = s.0.join(format!("pack-test-{v}.kiln"));
        let manifest = String::from_utf8(MANIFEST.to_vec()).unwrap().replace("1.2.3", v);
        zip(&p, &[("kiln.mod.json", manifest.as_bytes())]);
        let imported = library::import(&d, &[p.clone()], &mut NoProgress).unwrap().imported;
        let list = control::sync(&d, &server, &imported, &mut NoProgress).unwrap();
        assert_eq!(list[0].folder, "pack-test.kiln");
        assert_eq!(list[0].version.as_deref(), Some(v));
        assert_eq!(list[0].source.as_ref(), imported.first());
        assert_eq!(std::fs::read(&target).unwrap(), std::fs::read(p).unwrap());
        assert!(!root.join("pack-test").exists());
        control::set_enabled(&server, "pack-test.kiln", false).unwrap();
        assert!(!target.exists());
        let disabled = control::sync(&d, &server, &imported, &mut NoProgress).unwrap();
        assert!(!disabled[0].enabled);
        control::set_enabled(&server, "pack-test.kiln", true).unwrap();
    }
    std::fs::create_dir_all(root.join("development")).unwrap();
    std::fs::write(root.join("development/kiln.mod.json"), MANIFEST).unwrap();
    let rows = control::mods(&server).unwrap();
    let package = rows.iter().find(|m| m.folder == "pack-test.kiln").unwrap();
    assert_eq!(serde_json::to_value(package).unwrap()["folderConflict"], true);
    control::sync(&d, &server, &[], &mut NoProgress).unwrap();
    assert!(!target.exists());
    for path in ["config/settings", "data/pack-test/state"] {
        assert_eq!(std::fs::read(game.join("kiln").join(path)).unwrap(), b"keep");
    }
}

#[test]
fn package_namespace_cannot_be_both_a_file_and_a_directory() {
    let s = scratch("namespace");
    let p = s.0.join("test.kiln");
    for pair in [["assets", "Assets/image.png"], ["Assets/image.png", "assets"]] {
        zip(&p, &[("kiln.mod.json", MANIFEST), (pair[0], b"one"), (pair[1], b"two")]);
        assert!(kiln_manage::mod_package::validate(&p).is_err());
    }
}

#[test]
fn release_wrapper_rejects_colliding_names_before_import() {
    let s = scratch("wrapper");
    let path = s.0.join("release.zip");
    zip(&path, &[("mod.kiln", b"one"), ("MOD.kiln", b"two")]);
    assert!(library::unpack_to_temp(&path, &s.0).is_err());
}

#[test]
fn the_directory_and_local_headers_must_name_the_same_entry() {
    let s = scratch("header");
    let path = s.0.join("header.kiln");
    zip(&path, &[("one.txt", b"one"), ("kiln.mod.json", MANIFEST)]);
    let mut bytes = std::fs::read(&path).unwrap();
    let local = bytes.windows(7).position(|name| name == b"one.txt").unwrap();
    bytes[local..local + 7].copy_from_slice(b"two.txt");
    std::fs::write(&path, bytes).unwrap();
    assert!(kiln_manage::mod_package::validate(&path).is_err());
}

#[test]
fn folder_mod_payload_is_not_interpreted_as_another_install() {
    let s = scratch("opaque");
    std::fs::write(s.0.join("kiln.mod.json"), MANIFEST).unwrap();
    std::fs::write(s.0.join("sample.kiln"), "example data").unwrap();
    assert_eq!(library::detect(&s.0).unwrap().kind, library::DetectKind::Kiln);
}
