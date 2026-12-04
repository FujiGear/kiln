// SPDX-License-Identifier: MIT
// Explicit native build lists and Flame keys may name an older target. Artifact dates, unknown metadata and
// portable recipes never establish that a mod needs an update.
use super::*;
use crate::util::parse_rfc3339;
use std::path::{Path, PathBuf};

/// The game's exe in these tests: linked 2025-06-02 (a game update), SizeOfImage 0x2A7B000.
const GAME: &str = "2025-06-02T16:15:09Z";
const OLDER: &str = "2025-05-01T08:00:00Z";
const NEWER: &str = "2025-07-01T08:00:00Z";
const SIZE: u32 = 0x2A7B000;

fn t(s: &str) -> u32 {
    parse_rfc3339(s).unwrap() as u32
}

/// A PE32+ DLL linked at `stamp`, with debug entries of these types and a CLR header when `managed`.
fn pe(stamp: u32, debug: &[u32], managed: bool) -> Vec<u8> {
    let mut b = crate::pe::build_test_dll(&[], b"");
    let (coff, opt) = (0x84, 0x98);
    b[coff + 4..coff + 8].copy_from_slice(&stamp.to_le_bytes());
    b[opt + 56..opt + 60].copy_from_slice(&SIZE.to_le_bytes());
    let dirs = opt + 112;
    if managed {
        b[dirs + 14 * 8..dirs + 14 * 8 + 4].copy_from_slice(&0x1180u32.to_le_bytes());
        b[dirs + 14 * 8 + 4..dirs + 14 * 8 + 8].copy_from_slice(&72u32.to_le_bytes());
    }
    if !debug.is_empty() {
        // the debug directory at RVA 0x1100: file offset 0x300, inside the one section's raw bytes
        b[dirs + 6 * 8..dirs + 6 * 8 + 4].copy_from_slice(&0x1100u32.to_le_bytes());
        b[dirs + 6 * 8 + 4..dirs + 6 * 8 + 8].copy_from_slice(&(28 * debug.len() as u32).to_le_bytes());
        for (i, ty) in debug.iter().enumerate() {
            let at = 0x300 + i * 28;
            b[at + 12..at + 16].copy_from_slice(&ty.to_le_bytes());
        }
    }
    b
}

struct Fx {
    root: PathBuf,
    game: PathBuf,
}

impl Fx {
    fn new(name: &str) -> Fx {
        let root = std::env::temp_dir().join(format!("km-mod-age-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&root);
        let game = root.join("Enshrouded");
        std::fs::create_dir_all(&game).unwrap();
        // a debug directory with CodeView, POGO and ILTCG entries (2, 12, 13), as Enshrouded's exes have
        std::fs::write(game.join("enshrouded.exe"), pe(t(GAME), &[2, 12, 13], false)).unwrap();
        Fx { root, game }
    }

    fn g(&self) -> GameNow {
        GameNow::at(&self.game, &self.game.join("enshrouded.exe"), "client", Some("27093864".into())).unwrap()
    }

    fn w(&self, rel: &str, bytes: impl AsRef<[u8]>) -> PathBuf {
        let p = self.root.join(rel);
        std::fs::create_dir_all(p.parent().unwrap()).unwrap();
        std::fs::write(&p, bytes).unwrap();
        p
    }

    fn dir(&self, rel: &str) -> PathBuf {
        self.root.join(rel)
    }

    fn kiln_mod(&self, rel: &str, built: Option<&str>, fragment: Option<&str>) -> PathBuf {
        let built = built.map(|b| format!(r#", "built": "{b}""#)).unwrap_or_default();
        self.w(&format!("{rel}/kiln.mod.json"), format!(r#"{{"id": "altars", "version": "1.0.0", "apiVersion": "0.2", "entryAssembly": "Altars.dll"{built}}}"#));
        self.w(&format!("{rel}/Altars.dll"), pe(t(OLDER), &[], true));
        if let Some(side) = fragment {
            self.w(&format!("{rel}/sigdb/{side}.json"), "{}");
        }
        self.dir(rel)
    }

    /// A build record the runtime ships: `<game>/kiln/sigdb/builds/client/<sha>.json`.
    fn record(&self, sha: &str, steam: u64) {
        let p = self.game.join(format!("kiln/sigdb/builds/client/{sha}.json"));
        std::fs::create_dir_all(p.parent().unwrap()).unwrap();
        std::fs::write(p, format!(r#"{{"sha256": "{sha}", "side": "client", "steam_build": {steam}, "verified": true}}"#)).unwrap();
    }

    fn native(&self, rel: &str, description: &str, builds: &[&str], dll: Vec<u8>) -> PathBuf {
        let builds: Vec<String> = builds.iter().map(|b| format!("\"{b}\"")).collect();
        self.w(&format!("{rel}/native.json"), format!(
            r#"{{"format": 1, "id": "speed", "version": "1.0.0", "description": "{description}", "dlls": ["speed.dll"], "builds": [{}]}}"#, builds.join(", ")));
        self.w(&format!("{rel}/speed.dll"), dll);
        self.dir(rel)
    }
}

impl Drop for Fx {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.root);
    }
}

#[test]
fn the_pe_header_gives_the_link_time_and_whether_it_is_one() {
    let f = Fx::new("header");
    let p = f.w("a.dll", pe(t(OLDER), &[2, 12], false));
    assert_eq!(link_info(&p), Some(LinkInfo { stamp: t(OLDER), size_of_image: SIZE, managed: false, repro: false }));
    let now = parse_rfc3339("2026-01-01T00:00:00Z").unwrap();
    assert_eq!(usable(&link_info(&p).unwrap(), now), Some(t(OLDER) as i64));
    // a reproducible build: the stamp is a hash
    let repro = f.w("r.dll", pe(t(OLDER), &[2, 16], false));
    assert!(link_info(&repro).unwrap().repro);
    assert_eq!(usable(&link_info(&repro).unwrap(), now), None);
    // a .NET assembly, a zero stamp, a time before 2024, one in the future: no date
    assert_eq!(usable(&link_info(&f.w("m.dll", pe(t(OLDER), &[], true))).unwrap(), now), None);
    assert_eq!(usable(&link_info(&f.w("z.dll", pe(0, &[], false))).unwrap(), now), None);
    assert_eq!(usable(&link_info(&f.w("o.dll", pe(t("2016-03-01T00:00:00Z"), &[], false))).unwrap(), now), None);
    assert_eq!(usable(&link_info(&f.w("f.dll", pe(t("2081-03-01T00:00:00Z"), &[], false))).unwrap(), now), None);
    // not a PE file at all
    assert_eq!(link_info(&f.w("x.dll", b"MZ but nothing else")), None);
    // the game's build key, as Flame names it
    assert_eq!(f.g().key, format!("{:08X}-{SIZE:X}", t(GAME)));
}

#[test]
fn no_game_date_names_no_mod() {
    let f = Fx::new("no-game-date");
    std::fs::write(f.game.join("enshrouded.exe"), pe(t(GAME), &[16], false)).unwrap();
    assert!(GameNow::at(&f.game, &f.game.join("enshrouded.exe"), "client", None).is_none());
    std::fs::write(f.game.join("enshrouded.exe"), b"MZ").unwrap();
    assert!(GameNow::at(&f.game, &f.game.join("enshrouded.exe"), "client", None).is_none());
}

#[test]
fn kiln_artifact_dates_are_not_compatibility_evidence() {
    let f = Fx::new("kiln");
    let g = f.g();
    let old = f.kiln_mod("old", Some(OLDER), Some("client"));
    assert_eq!(judge(Some(ModKind::Kiln), &old, &g), None);
    // built after the game update
    assert_eq!(judge(Some(ModKind::Kiln), &f.kiln_mod("new", Some(NEWER), Some("client")), &g), None);
    // only Kiln's API (no signatures of its own): Kiln keeps it working, no note however old
    assert_eq!(judge(Some(ModKind::Kiln), &f.kiln_mod("api", Some(OLDER), None), &g), None);
    // signatures for the other side only
    assert_eq!(judge(Some(ModKind::Kiln), &f.kiln_mod("server", Some(OLDER), Some("server")), &g), None);
    // built before "built" existed: nothing (its assembly's file time is not read)
    assert_eq!(judge(Some(ModKind::Kiln), &f.kiln_mod("unstamped", None, Some("client")), &g), None);
}

#[test]
fn a_native_mod_is_named_by_its_builds() {
    let f = Fx::new("native");
    let g = f.g();
    let sha = crate::filecache::sha256(&f.game.join("enshrouded.exe")).unwrap().to_ascii_lowercase();
    let (older, newer, unknown) = ("a".repeat(64), "b".repeat(64), "c".repeat(64));
    f.record(&sha, 27093864);
    f.record(&older, 27063612);
    f.record(&newer, 27100000);
    let new_dll = pe(t(NEWER), &[], false);
    let upper = sha.to_ascii_uppercase();
    let named = f.native("older", "Speed", &[older.as_str()], new_dll.clone());
    assert_eq!(judge(Some(ModKind::Native), &named, &g), Some(Verdict { signal: AgeSignal::Builds, soft: false, made: None }));
    // made for this exe, or for a newer build too
    assert_eq!(judge(Some(ModKind::Native), &f.native("this", "Speed", &[older.as_str(), upper.as_str()], new_dll.clone()), &g), None);
    assert_eq!(judge(Some(ModKind::Native), &f.native("newer", "Speed", &[older.as_str(), newer.as_str()], new_dll.clone()), &g), None);
    // builds Kiln has no record of say nothing; no builds say nothing, and an author's DLL dates are not read
    assert_eq!(judge(Some(ModKind::Native), &f.native("unknown", "Speed", &[unknown.as_str()], new_dll), &g), None);
    assert_eq!(judge(Some(ModKind::Native), &f.native("none", "Speed", &[], pe(t(OLDER), &[], false)), &g), None);
    // An unreadable build list is unknown, not grounds for a date fallback.
    assert_eq!(judge(Some(ModKind::Native), &f.native("path", "Speed", &["../../../../etc/passwd"], pe(t(NEWER), &[], false)), &g), None);
}

#[test]
fn a_dll_the_library_wrapped_has_no_build_contract() {
    let f = Fx::new("generated");
    let g = f.g();
    let old = f.native("old", "Generated by Kiln from speed.dll", &[], pe(t(OLDER), &[2], false));
    assert_eq!(judge(Some(ModKind::Native), &old, &g), None);
    assert_eq!(judge(Some(ModKind::Native), &f.native("new", "Generated by Kiln from speed.dll", &[], pe(t(NEWER), &[], false)), &g), None);
    assert_eq!(judge(Some(ModKind::Native), &f.native("repro", "Generated by Kiln from speed.dll", &[], pe(t(OLDER), &[16], false)), &g), None);
}

#[test]
fn a_flame_mod_is_named_by_its_build_keys() {
    let f = Fx::new("flame");
    let g = f.g();
    let key = |s: &str| format!("{:08X}-{SIZE:X}", t(s));
    f.w(&format!("old/sigs/{}.json", key(OLDER)), "{}");
    f.w(&format!("old/sigs/{}.json", key("2025-03-01T00:00:00Z")), "{}");
    assert_eq!(judge(Some(ModKind::Flame), &f.dir("old"), &g), Some(Verdict { signal: AgeSignal::Sigs, soft: false, made: Some(t(OLDER) as i64) }));
    // signatures for this build
    f.w(&format!("this/sigs/{}.json", key(OLDER)), "{}");
    f.w(&format!("this/sigs/{}.json", g.key.to_ascii_lowercase()), "{}");
    assert_eq!(judge(Some(ModKind::Flame), &f.dir("this"), &g), None);
    // recipes resolve any build
    f.w(&format!("recipes/sigs/{}.json", key(OLDER)), "{}");
    f.w("recipes/symbols/creative.json", "{}");
    assert_eq!(judge(Some(ModKind::Flame), &f.dir("recipes"), &g), None);
    // for a newer game, or no keys at all
    f.w(&format!("newer/sigs/{}.json", key(NEWER)), "{}");
    assert_eq!(judge(Some(ModKind::Flame), &f.dir("newer"), &g), None);
    f.w("plain/flame.json", "{}");
    f.w("plain/sigs/notes.json", "{}");
    assert_eq!(judge(Some(ModKind::Flame), &f.dir("plain"), &g), None);
}

#[test]
fn engine_and_loose_dll_dates_do_not_warn() {
    let f = Fx::new("engines");
    let g = f.g();
    f.w("emf/mod.json", "{}");
    f.w("emf/bin/a.dll", pe(t("2025-04-01T00:00:00Z"), &[2], false));
    f.w("emf/bin/b.dll", pe(t(OLDER), &[], false));
    assert_eq!(judge(Some(ModKind::Emf), &f.dir("emf"), &g), None);
    // Reproducible DLLs are no stronger evidence than ordinary DLLs.
    f.w("mixed/a.dll", pe(t(OLDER), &[], false));
    f.w("mixed/b.dll", pe(t(OLDER), &[2, 16], false));
    assert_eq!(judge(Some(ModKind::Greeneye), &f.dir("mixed"), &g), None);
    // A newer DLL is not evidence of compatibility either; no date-only verdict.
    f.w("updated/a.dll", pe(t(OLDER), &[], false));
    f.w("updated/b.asi", pe(t(NEWER), &[], false));
    assert_eq!(judge(Some(ModKind::Shroudtopia), &f.dir("updated"), &g), None);
    // Proxy names do not change the no-date-only rule.
    f.w("proxy/dinput8.dll", pe(t(OLDER), &[], false));
    assert_eq!(judge(Some(ModKind::ShroudForge), &f.dir("proxy"), &g), None);
    // managed (XHL), Lua or data only: no DLL date
    f.w("xhl/Mod.dll", pe(t(OLDER), &[], true));
    assert_eq!(judge(Some(ModKind::Xhl), &f.dir("xhl"), &g), None);
    f.w("lua/src/mod.lua", "return {}");
    assert_eq!(judge(Some(ModKind::Eml), &f.dir("lua"), &g), None);
    // a loose DLL found in the game folder, a proxy name included
    let loose = f.w("game-root/winmm.dll", pe(t(OLDER), &[], false));
    assert_eq!(judge(None, &loose, &g).map(|v| v.signal), None);
}

#[test]
fn kinds_without_a_trusted_signal_are_never_named() {
    let f = Fx::new("others");
    let g = f.g();
    f.w("old/a.dll", pe(t(OLDER), &[], false));
    for kind in [ModKind::Plugin, ModKind::Enshwick, ModKind::Shroudlink, ModKind::Ember, ModKind::Dllmod] {
        assert_eq!(judge(Some(kind), &f.dir("old"), &g), None, "{kind:?}");
    }
}

#[test]
fn found_paths_stay_in_the_game_folder() {
    let game = Path::new("/games/Enshrouded");
    assert_eq!(in_game(game, "mods/x/x.dll"), Some(game.join("mods/x/x.dll")));
    assert_eq!(in_game(game, "../x.dll"), None);
    assert_eq!(in_game(game, "mods/../../x.dll"), None);
    assert_eq!(in_game(game, "/etc/x.dll"), None);
}

#[test]
fn the_finding_names_each_mod_and_why() {
    let game = GameBuildDate { linked: GAME.into(), build: Some("27093864".into()) };
    let m = |id: &str, signal, soft, made: Option<&str>| ModAge {
        kind: Some(ModKind::Kiln), id: id.into(), version: Some("1.0.0".into()), hash: None, path: None, signal, soft, made: made.map(str::to_string),
    };
    assert_eq!(sentence(&game, &[m("altars", AgeSignal::Built, false, Some(OLDER))]),
        "altars 1.0.0 (built 2025-05-01) was made before the current game update (build 27093864, 2025-06-02): it may not work until its author updates it.");
    let two = sentence(&game, &[m("altars", AgeSignal::Built, false, Some(OLDER)), m("speed", AgeSignal::Files, true, Some(OLDER))]);
    assert!(two.contains("speed 1.0.0 (likely: its DLLs are from 2025-05-01) were made before"), "{two}");
    assert!(two.ends_with("they may not work until their authors update them."), "{two}");
}

#[test]
fn artifact_dates_do_not_prove_a_mod_needs_an_update() {
    let f = Fx::new("cross-update");
    let g = f.g();
    // Portable signatures, a small exe relink, a data-only update, and an author's clock behind the game's:
    // neither an old artifact nor a same-day difference establishes that the mod needs updating.
    for built in [OLDER, "2025-06-02T15:15:09Z"] {
        let p = f.kiln_mod("portable", Some(built), Some("client"));
        assert_eq!(judge(Some(ModKind::Kiln), &p, &g), None);
    }
    let p = f.w("portable.dll", pe(t(OLDER), &[], false));
    assert_eq!(judge(None, &p, &g), None);
    let p = f.native("wrapped", "Generated by Kiln from portable.dll", &[], pe(t(OLDER), &[], false));
    assert_eq!(judge(Some(ModKind::Native), &p, &g), None);
    for kind in [ModKind::Emf, ModKind::Eml, ModKind::ShroudForge, ModKind::Set, ModKind::Greeneye, ModKind::Shroudtopia, ModKind::Xhl] {
        assert_eq!(judge(Some(kind), &f.dir("wrapped"), &g), None, "{kind:?}");
    }
}

#[test]
fn an_unknown_supported_native_build_is_not_evidence_of_age() {
    let f = Fx::new("mixed-builds");
    let g = f.g();
    let sha = g.sha().unwrap().to_string();
    f.record(&sha, 27093864);
    let (older, unknown) = ("a".repeat(64), "b".repeat(64));
    f.record(&older, 27063612);
    let p = f.native("mixed", "Portable", &[&older, &unknown], pe(t(OLDER), &[], false));
    assert_eq!(judge(Some(ModKind::Native), &p, &g), None);
}

#[test]
fn a_flame_directory_must_be_understood_in_full_before_warning() {
    let f = Fx::new("flame-unknown");
    let g = f.g();
    let key = format!("{:08X}-{SIZE:X}", t(OLDER));
    f.w(&format!("mixed/sigs/{key}.json"), "{}");
    f.w("mixed/sigs/not-a-build.json", "{}");
    assert_eq!(judge(Some(ModKind::Flame), &f.dir("mixed"), &g), None);
    // Not being able to enumerate recipes must not mean that there are no recipes.
    f.w(&format!("unreadable/sigs/{key}.json"), "{}");
    f.w("unreadable/symbols", "not a directory");
    assert_eq!(judge(Some(ModKind::Flame), &f.dir("unreadable"), &g), None);
    // A canonical current key with a mixed-case extension is still a current-build file on Windows.
    f.w(&format!("case/sigs/{key}.json"), "{}");
    f.w(&format!("case/sigs/{}.JsOn", g.key), "{}");
    assert_eq!(judge(Some(ModKind::Flame), &f.dir("case"), &g), None);
}

#[test]
fn flame_uses_the_game_data_folder_when_it_differs_from_the_library() {
    let f = Fx::new("flame-effective-folder");
    let g = f.g();
    let old = format!("{:08X}-{SIZE:X}", t(OLDER));
    f.w("library/creative/mod.json", r#"{"id":"creative"}"#);
    f.w(&format!("library/creative/sigs/{old}.json"), "{}");
    f.w(&format!("Enshrouded/mods/creative/sigs/{}.json", g.key), "{}");
    assert_eq!(judge(Some(ModKind::Flame), &f.dir("library/creative"), &g), None);
    std::fs::remove_file(f.game.join(format!("mods/creative/sigs/{}.json", g.key))).unwrap();
    f.w("Enshrouded/mods/creative/symbols/portable.json", "{}");
    assert_eq!(judge(Some(ModKind::Flame), &f.dir("library/creative"), &g), None);
}

#[test]
fn a_flame_update_in_the_library_is_not_judged_by_an_old_installed_copy() {
    let f = Fx::new("flame-new-library");
    let g = f.g();
    f.w("library/creative/mod.json", r#"{"id":"creative"}"#);
    f.w(&format!("library/creative/sigs/{}.json", g.key), "{}");
    let old = format!("{:08X}-{SIZE:X}", t(OLDER));
    f.w(&format!("Enshrouded/mods/creative/sigs/{old}.json"), "{}");
    assert_eq!(judge(Some(ModKind::Flame), &f.dir("library/creative"), &g), None);
    // Both copies explicitly list only old keys: this is evidence, not a date-only guess.
    std::fs::remove_file(f.dir("library/creative").join(format!("sigs/{}.json", g.key))).unwrap();
    f.w(&format!("library/creative/sigs/{old}.json"), "{}");
    assert_eq!(judge(Some(ModKind::Flame), &f.dir("library/creative"), &g).unwrap().signal, AgeSignal::Sigs);
}
