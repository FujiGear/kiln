use super::*;
use crate::compat::{parse_hooks, parse_rules, RuleSource};
use crate::profile::ProfileMod;

fn repo() -> PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR")).join("../..")
}

fn fixture_bytes() -> Vec<u8> {
    std::fs::read(Path::new(env!("CARGO_MANIFEST_DIR")).join("tests/fixtures/foreign-overlap/building-tools-transmog.json")).unwrap()
}

fn fixture() -> (HooksState, Functions, HashMap<String, u64>) {
    let b = fixture_bytes();
    let v: serde_json::Value = serde_json::from_slice(&b).unwrap();
    let f = v["testFunctions"].as_array().unwrap().iter()
        .map(|p| (hex_rva(p[0].as_str().unwrap()).unwrap() as u32, hex_rva(p[1].as_str().unwrap()).unwrap() as u32))
        .collect();
    let s = v["testSymbols"].as_object().unwrap().iter().map(|(k, v)| (k.clone(), hex_rva(v.as_str().unwrap()).unwrap())).collect();
    (parse_hooks(&b).unwrap(), Functions(f), s)
}

fn building_tools() -> ForeignFile {
    serde_json::from_slice(&std::fs::read(repo().join("sigdb/foreign/building-tools.json")).unwrap()).unwrap()
}

fn sf(id: &str, on: Option<bool>) -> ClashMod {
    ClashMod { kind: Some(ModKind::ShroudForge), id: Some(id.into()), name: id.into(), modules: Vec::new(), on }
}

/// The fixture's modules as the player's game had them: ShroudForge copies in mods/<id>/, Greeneye's in greeneye/<id>/.
fn by_folder(m: &PatchModule) -> Option<ClashMod> {
    if is_kiln_own(m) {
        return None;
    }
    let p = parts(&m.path);
    let mut o = match p.as_slice() {
        ["mods", id, _] => sf(id, Some(true)),
        ["greeneye", id, _] => ClashMod { kind: Some(ModKind::Greeneye), ..sf(id, Some(true)) },
        _ => ClashMod { kind: None, id: None, name: m.file.clone(), modules: Vec::new(), on: None },
    };
    o.modules.push(m.file.clone());
    Some(o)
}

fn run(hooks: &HooksState, owner_of: &dyn Fn(&PatchModule) -> Option<ClashMod>, functions: Option<&Functions>, symbols: Option<&HashMap<String, u64>>,
       foreign: &[ForeignFile], rules: &[SourcedRule]) -> (Vec<ForeignClash>, Vec<CuratedPair>) {
    let (owners, sites) = sites(&hooks.code_patches.as_ref().unwrap().rows, owner_of);
    clashes(Inputs { owners, sites, functions, symbols, foreign, side: "client", rules, reader: &|_| None })
}

fn summary(c: &ForeignClash) -> (String, String, ClashHow, Vec<(ClashHow, String, Option<String>, Option<String>)>) {
    (c.a.name.clone(), c.b.name.clone(), c.how,
     c.places.iter().map(|p| (p.how, p.rva.clone(), p.symbol.clone(), p.scan.clone())).collect())
}

#[test]
fn patch_module_reads_every_form_of_by() {
    let m = patch_module("jmp to transmog_station.dll+0x227f0 [mods/transmog-station/transmog_station.dll]").unwrap();
    assert_eq!((m.file.as_str(), m.path.as_str(), m.call), ("transmog_station.dll", "mods/transmog-station/transmog_station.dll", false));
    let m = patch_module("call redirected to BuildingTools.dll+0x33d80 [mods/building-tools/BuildingTools.dll]").unwrap();
    assert_eq!((m.file.as_str(), m.call), ("BuildingTools.dll", true));
    let m = patch_module("jmp to a relay at 0x7ff79e480000 for transmog_station.dll+0x202c0 [mods/transmog-station/transmog_station.dll]").unwrap();
    assert_eq!((m.file.as_str(), m.path.as_str(), m.call), ("transmog_station.dll", "mods/transmog-station/transmog_station.dll", false));
    let m = patch_module("jmp to IPHLPAPI.DLL+0x1a2b [game folder]").unwrap();
    assert_eq!((m.file.as_str(), m.path.as_str()), ("IPHLPAPI.DLL", "IPHLPAPI.DLL"));
    let m = patch_module("jmp to xhl-core.dll+0x10").unwrap();
    assert_eq!((m.file.as_str(), m.path.as_str()), ("xhl-core.dll", ""), "an older core writes no path");
    let m = patch_module(r"jmp to x.dll+0x10 [C:\Users\p\AppData\Local\Kiln\library\native\x\1.0.0\x.dll]").unwrap();
    assert!(m.path.ends_with(r"\x.dll"));
    for none in ["jmp to 0x162ab0f3cc0", "bytes changed in place", "call redirected (jmp to 0x162ab0f3cc0)", "jmp to a relay at 0x1 for 0x2",
                 "jmp to x.dll", "jmp to x.dll+0xzz", "jmp to +0x10", "", "hooked by x.dll+0x10"] {
        assert_eq!(patch_module(none), None, "{none}");
    }
}

#[test]
fn kiln_own_modules_and_paths() {
    let m = |file: &str, path: &str| PatchModule { file: file.into(), path: path.into(), call: false };
    assert!(is_kiln_own(&m("kiln-items.dll", "kiln/services/kiln-items.dll")));
    assert!(is_kiln_own(&m("KILN-CORE.DLL", "")));
    assert!(is_kiln_own(&m("kfc-runtime.dll", "kiln/plugins/shroudforge/kfc-runtime.dll")));
    assert!(!is_kiln_own(&m("xhl-core.dll", "kiln/chain/xhl-core/xhl-core.dll")), "a DLL Kiln chain-loads for another loader");
    assert!(!is_kiln_own(&m("x.dll", "kiln/profiles/p/native/x/x.dll")), "Copy mode's copy of a mod: by its kind");
    assert!(!is_kiln_own(&m("BuildingTools.dll", "mods/building-tools/BuildingTools.dll")));
    assert!(!is_kiln_own(&m("kiln.dll", r"C:\Games\kiln\kiln.dll")), "a folder named kiln outside the game");
    assert_eq!(kind_id_of_path(r"C:\Users\p\AppData\Local\Kiln\library\native\building-tools\0.0.0+26bc47c7\dinput8.dll"),
               Some((ModKind::Native, "building-tools".into())));
    assert_eq!(kind_id_of_path(r"Z:\home\p\.local\share\kiln\Library\greeneye\radiance\1.2.0+ab\radiance.dll"), Some((ModKind::Greeneye, "radiance".into())));
    assert_eq!(kind_id_of_path("kiln/profiles/my-mods/native/fps/fps.dll"), Some((ModKind::Native, "fps".into())));
    assert_eq!(kind_id_of_path("mods/building-tools/BuildingTools.dll"), None);
    assert_eq!(kind_id_of_path(r"C:\library\nonsense\x\1\x.dll"), None);
}

#[test]
fn hooks_json_reads_code_patches_leniently() {
    let s = parse_hooks(&fixture_bytes()).unwrap();
    let cp = s.code_patches.as_ref().unwrap();
    assert_eq!((cp.available, cp.total, cp.rows.len(), s.pid), (true, 252, 17, Some(8740)));
    // an odd row, an odd section or an odd pid never hides the rest of hooks.json
    let s = parse_hooks(br#"{"format":1,"pid":"x","targets":[],"codePatches":{"available":true,"rows":[
        {"rva":"0x10","size":"five","by":"jmp to a.dll+0x1"}, {"rva":"0x20","size":5,"by":"jmp to b.dll+0x1","symbol":null}, 7]}}"#).unwrap();
    let cp = s.code_patches.unwrap();
    assert_eq!((s.pid, cp.rows.len(), cp.rows[0].rva.as_str(), cp.total), (None, 1, "0x20", 1));
    assert_eq!(parse_hooks(br#"{"format":1,"codePatches":"nope"}"#).unwrap().code_patches, None);
    let cp = parse_hooks(br#"{"format":1,"codePatches":{"available":false,"reason":"no file view"}}"#).unwrap().code_patches.unwrap();
    assert_eq!((cp.available, cp.reason.as_deref()), (false, Some("no file view")));
    assert_eq!(parse_hooks(br#"{"format":1,"targets":[]}"#).unwrap().code_patches, None, "a core before 0.2.0-dev.29.8");
}

/// The report that asked for this (Building Tools' menu stayed off next to Transmogrification Station): one warning, for
/// that pair: Transmog's jump on ui/NativeTextLine, which Building Tools' menu finds by its bytes, and both in one
/// function (Transmog's relay jump at 0x2dc500, Building Tools' redirected ApplyMaterials calls). InventoryLock, Radiance
/// and Kiln's own detours meet nobody; Transmog's 18-byte jump on ui/PlayStateUi is one Building Tools accepts.
#[test]
fn the_building_tools_transmog_report() {
    let (h, f, s) = fixture();
    let (c, curated) = run(&h, &by_folder, Some(&f), Some(&s), &[building_tools()], &[]);
    assert!(curated.is_empty());
    assert_eq!(c.iter().map(summary).collect::<Vec<_>>(), [(
        "transmog-station".into(), "building-tools".into(), ClashHow::Needs,
        vec![(ClashHow::Needs, "0xb23c60".into(), Some("ui/NativeTextLine".into()), Some("UI_BEGIN_TEXT".into())),
             (ClashHow::Function, "0x2dbe24".into(), None, None)],
    )]);
    assert_eq!(c[0].key, "shroudforge:building-tools|shroudforge:transmog-station");
    assert_eq!(c[0].places[0].feature.as_deref(), Some("its menu (required)"));
    assert_eq!(c[0].a.modules, ["transmog_station.dll"]);
}

#[test]
fn without_the_exe_or_its_build_record_a_symbol_still_counts() {
    let (h, _, _) = fixture();
    let (c, _) = run(&h, &by_folder, None, None, &[building_tools()], &[]);
    assert_eq!(c.iter().map(summary).collect::<Vec<_>>(), [(
        "transmog-station".into(), "building-tools".into(), ClashHow::Needs,
        vec![(ClashHow::Needs, "0xb23c60".into(), Some("ui/NativeTextLine".into()), Some("UI_BEGIN_TEXT".into()))],
    )]);
    // no registry: the function test alone
    let (_, f, _) = fixture();
    let (c, _) = run(&h, &by_folder, Some(&f), None, &[], &[]);
    assert_eq!(c.iter().map(|c| (c.how, c.places.len())).collect::<Vec<_>>(), [(ClashHow::Function, 1)]);
    // no registry, no function table: nothing overlaps byte for byte in that start
    assert!(run(&h, &by_folder, None, None, &[], &[]).0.is_empty());
}

#[test]
fn a_registry_mod_that_patched_nothing_is_the_profiles() {
    let (mut h, _, s) = fixture();
    // Building Tools found nothing and patched nothing: the profile says it runs
    h.code_patches.as_mut().unwrap().rows.retain(|r| !r.by.contains("BuildingTools.dll"));
    let (owners, sites) = sites(&h.code_patches.as_ref().unwrap().rows, &by_folder);
    let reader = |id: &str| (id == "building-tools").then(|| sf("building-tools", Some(true)));
    let (c, _) = clashes(Inputs { owners: owners.clone(), sites: sites.clone(), functions: None, symbols: Some(&s), foreign: &[building_tools()], side: "client", rules: &[], reader: &reader });
    assert_eq!(c.iter().map(|c| (c.a.name.as_str(), c.b.name.as_str(), c.how)).collect::<Vec<_>>(), [("transmog-station", "building-tools", ClashHow::Needs)]);
    // not in the profile (or off there): nobody looks for those bytes
    let (c, _) = clashes(Inputs { owners: owners.clone(), sites: sites.clone(), functions: None, symbols: Some(&s), foreign: &[building_tools()], side: "client", rules: &[], reader: &|_| None });
    assert!(c.is_empty());
    // a server reads only the registry's server scans (UI_BEGIN_TEXT is the client's)
    let (c, _) = clashes(Inputs { owners, sites, functions: None, symbols: Some(&s), foreign: &[building_tools()], side: "server", rules: &[], reader: &reader });
    assert!(c.is_empty());
}

#[test]
fn one_mods_patches_never_pair_and_kiln_never_counts() {
    let row = |rva: &str, size: u64, by: &str| CodePatchRow { rva: rva.into(), size, by: by.into(), ..Default::default() };
    let f = Functions(vec![(0x1000, 0x2000)]);
    let rows = vec![
        row("0x1000", 5, "jmp to a.dll+0x10 [mods/a/a.dll]"),
        row("0x1002", 14, "jmp to a2.dll+0x10 [mods/a/a2.dll]"), // the same mod's second DLL, on the same bytes
        row("0x1100", 5, "jmp to kiln-items.dll+0x10 [kiln/services/kiln-items.dll]"),
        row("0x1200", 5, "jmp to 0x7ff00000"),
        row("0x1300", 5, "jmp to k.dll+0x10 [kiln/plugins/k.dll]"),
    ];
    let (owners, sites) = sites(&rows, &by_folder);
    assert_eq!(owners.len(), 1, "{owners:?}");
    assert_eq!(owners[0].modules, ["a.dll", "a2.dll"]);
    assert_eq!(sites.len(), 2);
    let (c, _) = clashes(Inputs { owners, sites, functions: Some(&f), symbols: None, foreign: &[], side: "client", rules: &[], reader: &|_| None });
    assert!(c.is_empty(), "{c:?}");
}

#[test]
fn bytes_overlap_between_two_dlls_kiln_does_not_know() {
    let row = |rva: &str, size: u64, by: &str, symbol: Option<&str>| CodePatchRow { rva: rva.into(), size, by: by.into(), symbol: symbol.map(Into::into), ..Default::default() };
    let rows = vec![
        row("0x5000", 14, "jmp to trainer.dll+0x10 [C:\\Tools\\trainer.dll]", Some("combat/RegenAdd")),
        row("0x5005", 5, "call redirected to overlay.dll+0x20 [overlay.dll]", None),
        row("0x5013", 5, "jmp to third.dll+0x30 [third.dll]", None), // right after: no byte in common
    ];
    let (owners, sites) = sites(&rows, &by_folder);
    let (c, _) = clashes(Inputs { owners, sites, functions: None, symbols: None, foreign: &[], side: "client", rules: &[], reader: &|_| None });
    assert_eq!(c.iter().map(summary).collect::<Vec<_>>(), [(
        "trainer.dll".into(), "overlay.dll".into(), ClashHow::Bytes, vec![(ClashHow::Bytes, "0x5005".into(), Some("combat/RegenAdd".into()), None)],
    )]);
    assert_eq!((c[0].a.on, c[0].a.kind, c[0].key.as_str()), (None, None, "dll:overlay.dll|dll:trainer.dll"));
}

#[test]
fn a_compat_rule_that_names_both_keeps_the_pair() {
    let (h, f, s) = fixture();
    let rules = |text: &str| parse_rules(format!(r#"{{"format":1,"rules":[{text}]}}"#).as_bytes(), RuleSource::Kiln).0;
    for (text, deduped) in [
        (r#"{"id":"bt-tm","when":[{"module":"BuildingTools.dll"},{"module":"transmog_station.dll"}],"action":"warn","message":"m"}"#, true),
        (r#"{"id":"bt-tm","when":[{"module":"transmog_*.dll"},{"mod":"shroudforge:building-tools"}],"action":"warn","message":"m"}"#, true),
        (r#"{"id":"bt-tm","when":[{"mod":"shroudforge:transmog-station"},{"mod":"shroudforge:building-tools"}],"action":"late","subject":{"mod":"shroudforge:x"}}"#, true),
        // one side only, one glob for both, the wrong engine: not that pair
        (r#"{"id":"bt","when":[{"module":"BuildingTools.dll"}],"action":"warn","message":"m"}"#, false),
        (r#"{"id":"any","when":[{"module":"*.dll"}],"action":"warn","message":"m"}"#, false),
        (r#"{"id":"emf","when":[{"mod":"emf:building-tools"},{"module":"transmog_station.dll"}],"action":"warn","message":"m"}"#, false),
    ] {
        let r = rules(text);
        assert_eq!(r.len(), 1, "{text}");
        let (c, curated) = run(&h, &by_folder, Some(&f), Some(&s), &[building_tools()], &r);
        assert_eq!((c.is_empty(), curated.len()), (deduped, deduped as usize), "{text}");
        if deduped {
            assert_eq!(curated[0], CuratedPair { rule: r[0].rule.id.clone(), key: "shroudforge:building-tools|shroudforge:transmog-station".into() });
        }
    }
}

#[test]
fn switching_one_off_ends_the_pair() {
    let (h, f, s) = fixture();
    let off = |m: &PatchModule| by_folder(m).map(|mut o| {
        if o.id.as_deref() == Some("transmog-station") {
            o.on = Some(false);
        }
        o
    });
    assert!(run(&h, &off, Some(&f), Some(&s), &[building_tools()], &[]).0.is_empty());
}

#[test]
fn function_table_from_the_exception_directory() {
    let exe = crate::pe::build_test_exe_with_functions(&[(0x3000, 0x3100), (0x1000, 0x1200), (0x2000, 0x2000), (0x1200, 0x1300)]);
    let d = std::env::temp_dir().join(format!("km-foreign-pe-{}", std::process::id()));
    std::fs::create_dir_all(&d).unwrap();
    std::fs::write(d.join("a.exe"), &exe).unwrap();
    let t = crate::pe::function_table(&d.join("a.exe")).unwrap();
    assert_eq!(t, [(0x1000, 0x1200), (0x1200, 0x1300), (0x3000, 0x3100)], "sorted, empty ranges dropped");
    let f = Functions(t);
    assert_eq!((f.at(0xfff), f.at(0x1000), f.at(0x11ff), f.at(0x1200), f.at(0x1300), f.at(0x30ff)),
               (None, Some((0x1000, 0x1200)), Some((0x1000, 0x1200)), Some((0x1200, 0x1300)), None, Some((0x3000, 0x3100))));
    std::fs::write(d.join("b.dll"), crate::pe::build_test_dll(&["X"], b"")).unwrap();
    assert_eq!(crate::pe::function_table(&d.join("b.dll")).unwrap(), [], "no exception directory");
    std::fs::write(d.join("c.exe"), b"MZ").unwrap();
    assert!(crate::pe::function_table(&d.join("c.exe")).is_err());
    let _ = std::fs::remove_dir_all(&d);
}

// ---- attribution and the launcher's view, on a game folder

struct Scratch(PathBuf);
impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}

fn scratch(tag: &str) -> (Scratch, DataDirs, GameInstall, Profile) {
    let t = Scratch(std::env::temp_dir().join(format!("km-foreign-{tag}-{}", std::process::id())));
    let _ = std::fs::remove_dir_all(&t.0);
    std::fs::create_dir_all(t.0.join("game/kiln/state")).unwrap();
    std::fs::write(t.0.join("game/enshrouded.exe"), b"MZ").unwrap();
    let install = GameInstall {
        id: "g".into(), kind: GameKind::Client, path: t.0.join("game"), exe: "enshrouded.exe".into(),
        app_id: crate::CLIENT_APP_ID, library: None, platform: crate::game::Platform::Proton, prefix: None, build_id: None,
        exe_sha256: None, steam_flavor: None, path_mode: crate::game::PathMode::Copy, source: "manual".into(),
    };
    let dirs = DataDirs::at(t.0.join("data"));
    let mut p = crate::profile::create(&dirs, "Foreign", None).unwrap();
    for id in ["building-tools", "transmog-station", "inventorylock"] {
        p.mods.shroudforge.push(ProfileMod { id: id.into(), version: "1.0.0".into(), hash: format!("kdh1:{}", "a".repeat(64)), enabled: true });
    }
    p.mods.greeneye.push(ProfileMod { id: "radiance".into(), version: "1.2.0".into(), hash: format!("kdh1:{}", "b".repeat(64)), enabled: true });
    (t, dirs, install, p)
}

fn marker(game: &Path, folder: &str, kind: ModKind, id: &str) {
    std::fs::create_dir_all(game.join(folder)).unwrap();
    let m = crate::engine_mods::Marker { format: 1, kind, id: id.into(), version: "1.0.0".into(), hash: format!("kdh1:{}", "a".repeat(64)) };
    std::fs::write(game.join(folder).join(crate::engine_mods::MARKER), serde_json::to_vec(&m).unwrap()).unwrap();
}

#[test]
fn attribution_by_marker_folder_library_and_dll() {
    let (_t, dirs, install, mut p) = scratch("who");
    let game = &install.path;
    marker(game, "mods/transmog-station", ModKind::ShroudForge, "transmog-station");
    marker(game, "greeneye/radiance", ModKind::Greeneye, "radiance");
    marker(game, "mods/own-kiln-copy", ModKind::Kiln, "x");
    p.mods.native.push(ProfileMod { id: "fps".into(), version: "1.0.0".into(), hash: format!("kdh1:{}", "c".repeat(64)), enabled: false });
    let lib = |kind, id: &str, name: &str| LibraryEntry { kind, id: id.into(), name: name.into(), versions: Vec::new() };
    let mut library = vec![lib(ModKind::ShroudForge, "transmog-station", "Transmogrification Station"), lib(ModKind::ShroudForge, "building-tools", " ")];
    let mut native = lib(ModKind::Native, "fps", "FPS Unlock");
    native.versions.push(serde_json::from_value(serde_json::json!({
        "version": "1.0.0", "hash": format!("kdh1:{}", "c".repeat(64)), "folder": dirs.root.join("none"), "imported": "now", "side": null,
        "clients": null, "size": 1, "source": null, "manifestId": null, "manifest": {"dlls": ["bin/fps_unlock.dll"]}
    })).unwrap());
    library.push(native);
    let who = Attribution { dirs: Some(&dirs), game, library: &library, profile: &p };
    let m = |by: &str| who.owner(&patch_module(by).unwrap());

    let o = m("jmp to transmog_station.dll+0x1 [mods/transmog-station/transmog_station.dll]").unwrap();
    assert_eq!((o.kind, o.id.as_deref(), o.name.as_str(), o.on), (Some(ModKind::ShroudForge), Some("transmog-station"), "Transmogrification Station", Some(true)));
    let o = m("call redirected to radiance.dll+0x1 [greeneye/radiance/radiance.dll]").unwrap();
    assert_eq!((o.kind, o.name.as_str()), (Some(ModKind::Greeneye), "radiance"));
    // no marker (the player's own folder): the profile's mod of that folder's name; a blank Library name reads as the id
    let o = m("jmp to BuildingTools.dll+0x1 [mods/building-tools/BuildingTools.dll]").unwrap();
    assert_eq!((o.kind, o.id.as_deref(), o.name.as_str()), (Some(ModKind::ShroudForge), Some("building-tools"), "building-tools"));
    // a Library native by its DLL's name, switched off in the profile
    let o = m("jmp to fps_unlock.dll+0x1 [kiln/chain/fps_unlock.dll]").unwrap();
    assert_eq!((o.kind, o.id.as_deref(), o.name.as_str(), o.on), (Some(ModKind::Native), Some("fps"), "FPS Unlock", Some(false)));
    // a Library path names its mod; Kiln mods and plugins and Kiln's own files are not foreign
    let o = m(r"jmp to x.dll+0x1 [C:\Kiln\library\eml\quick-stack\1.1.0+aa\x.dll]").unwrap();
    assert_eq!((o.kind, o.id.as_deref(), o.on), (Some(ModKind::Eml), Some("quick-stack"), None));
    assert_eq!(m(r"jmp to y.dll+0x1 [C:\Kiln\library\plugin\y\1.0.0\y.dll]"), None);
    assert_eq!(m("jmp to own.dll+0x1 [mods/own-kiln-copy/own.dll]"), None);
    assert_eq!(m("jmp to kiln-ui.dll+0x1 [kiln/services/kiln-ui.dll]"), None);
    // a DLL no mod is known for
    let o = m("jmp to d3d11.dll+0x1 [game folder]").unwrap();
    assert_eq!((o.kind, o.name.as_str(), o.modules.as_slice(), o.on), (None, "d3d11.dll", &["d3d11.dll".to_string()][..], None));
    assert_eq!(who.profile_mod("building-tools").and_then(|o| o.kind), Some(ModKind::ShroudForge));
    assert_eq!(who.profile_mod("fps"), None, "off in the profile");
}

fn put_start(game: &Path, exe: &[u8], hooks: &[u8], boot_pid: u64) -> String {
    std::fs::write(game.join("enshrouded.exe"), exe).unwrap();
    std::fs::write(game.join(compat::HOOKS_JSON), hooks).unwrap();
    let sha = crate::hash::sha256_hex(exe);
    std::fs::write(game.join(BOOT_JSON), serde_json::to_vec(&serde_json::json!({"pid": boot_pid, "exe": {"name": "enshrouded.exe", "sha256": sha.to_uppercase()}})).unwrap()).unwrap();
    sha
}

#[test]
fn the_view_on_a_game_folder() {
    let (_t, dirs, install, p) = scratch("view");
    let game = &install.path;
    // no hooks.json yet: nothing, quietly
    assert_eq!(view(&dirs, &p, &install).unwrap(), ForeignClashes::default());
    // a broken one: nothing, with why
    std::fs::write(game.join(compat::HOOKS_JSON), b"{").unwrap();
    let v = view(&dirs, &p, &install).unwrap();
    assert!(v.clashes.is_empty() && v.off[0].starts_with("hooks.json did not read"), "{v:?}");
    // a core before codePatches
    std::fs::write(game.join(compat::HOOKS_JSON), br#"{"format":1,"generated":"2026-11-01T00:00:00Z","targets":[]}"#).unwrap();
    let v = view(&dirs, &p, &install).unwrap();
    assert_eq!((v.session.as_deref(), v.clashes.len()), (Some("2026-11-01T00:00:00Z"), 0));
    assert!(v.off[0].contains("no patch map"), "{v:?}");

    // the report's start: the exe it ran (its function table), boot.json of the same pid, the build record, the registry
    let (_, f, s) = fixture();
    marker(game, "mods/transmog-station", ModKind::ShroudForge, "transmog-station");
    let exe = crate::pe::build_test_exe_with_functions(&f.0);
    let sha = put_start(game, &exe, &fixture_bytes(), 8740);
    let rec = game.join("kiln/sigdb/builds/client");
    std::fs::create_dir_all(&rec).unwrap();
    let symbols: serde_json::Map<String, serde_json::Value> = s.iter().map(|(k, v)| (k.clone(), format!("{v:#x}").into())).collect();
    std::fs::write(rec.join(format!("{sha}.json")), serde_json::to_vec(&serde_json::json!({"sha256": sha, "symbols": symbols})).unwrap()).unwrap();
    std::fs::create_dir_all(game.join(FOREIGN_DIR)).unwrap();
    std::fs::copy(repo().join("sigdb/foreign/building-tools.json"), game.join(FOREIGN_DIR).join("building-tools.json")).unwrap();
    std::fs::write(game.join(FOREIGN_DIR).join("broken.json"), b"{").unwrap();
    let v = view(&dirs, &p, &install).unwrap();
    assert!(v.off.is_empty(), "{:?}", v.off);
    assert_eq!(v.clashes.iter().map(summary).collect::<Vec<_>>(), [(
        "transmog-station".into(), "building-tools".into(), ClashHow::Needs,
        vec![(ClashHow::Needs, "0xb23c60".into(), Some("ui/NativeTextLine".into()), Some("UI_BEGIN_TEXT".into())),
             (ClashHow::Function, "0x2dbe24".into(), None, None)],
    )]);
    assert_eq!((v.clashes[0].a.on, v.clashes[0].b.on), (Some(true), Some(true)));

    // the shipped compat rules name the pair: theirs, not this warning
    std::fs::write(game.join(compat::SHIPPED_RULES), br#"{"format":1,"rules":[{"id":"bt-tm","when":[{"module":"BuildingTools.dll"},{"module":"transmog_station.dll"}],"action":"warn","message":"m"}]}"#).unwrap();
    let v = view(&dirs, &p, &install).unwrap();
    assert_eq!((v.clashes.len(), v.curated.len()), (0, 1));
    std::fs::remove_file(game.join(compat::SHIPPED_RULES)).unwrap();

    // boot.json of another start: no function test, no build record; the symbol on the row still counts
    put_start(game, &exe, &fixture_bytes(), 1);
    let v = view(&dirs, &p, &install).unwrap();
    assert_eq!(v.clashes.iter().map(|c| c.places.len()).collect::<Vec<_>>(), [1]);
    assert!(v.off.iter().any(|o| o.starts_with("function:")) && v.off.iter().any(|o| o.starts_with("needs: no build record")), "{:?}", v.off);
    // the game updated since: the function test is off
    put_start(game, &exe, &fixture_bytes(), 8740);
    std::fs::write(game.join("enshrouded.exe"), crate::pe::build_test_exe_with_functions(&[(1, 2)])).unwrap();
    let v = view(&dirs, &p, &install).unwrap();
    assert!(v.off.iter().any(|o| o.contains("exe changed")), "{:?}", v.off);
    // an older Kiln without the registry in the game
    std::fs::remove_dir_all(game.join(FOREIGN_DIR)).unwrap();
    let v = view(&dirs, &p, &install).unwrap();
    assert!(v.off.iter().any(|o| o.starts_with("needs: no kiln/sigdb/foreign")), "{:?}", v.off);
}
