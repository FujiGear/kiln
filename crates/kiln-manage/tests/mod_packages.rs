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
    assert_eq!(std::fs::read(folder.join("mod.kiln")).unwrap(), std::fs::read(&package).unwrap());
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
    let p = profile::create(&d, "Packages", None).unwrap();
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
        app_id: kiln_manage::CLIENT_APP_ID, library: None, platform: Platform::Windows, prefix: None, build_id: None,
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
        assert!(m.path.ends_with("/mod.kiln"), "{}", m.path);
        assert_eq!(std::fs::read(g.join("kiln").join(&m.path)).unwrap(), std::fs::read(&package).unwrap());
        let p = profile::get(&d, &f.id).unwrap();
        let m = &p.mods.kiln[0];
        let reference = library::LibraryRef { kind: kiln_manage::manifest::ModKind::Kiln, id: m.id.clone(), version: m.version.clone(), hash: m.hash.clone() };
        assert_eq!(library::icon_of(&d, &reference).unwrap().unwrap(), icon);
        if version == "1.2.3" {
            std::fs::write(g.join("kiln/config/pack-test.json"), "settings").unwrap();
            std::fs::write(g.join("kiln/data/pack-test/cache"), "state").unwrap();
        }
    }
    assert_eq!(std::fs::read_to_string(g.join("kiln/config/pack-test.json")).unwrap(), "settings");
    assert_eq!(std::fs::read_to_string(g.join("kiln/data/pack-test/cache")).unwrap(), "state");
}
