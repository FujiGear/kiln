//! (0.2.0-dev.32.17) Mods made before the current game update: the launcher's note on a mod's row and the support report's
//! `mod-built-for-older-game` finding. Only a note: no mod is ever kept from loading or switched off for it.
//!
//! The game's date is its exe's link time (the COFF header's TimeDateStamp; Enshrouded's exes carry a real one, the same
//! value Flame's build key starts with). A mod is named only on a signal that says which game it was made for:
//!
//! - Kiln mod: `"built"` (Kiln.Sdk writes it since 0.2.0-dev.32.17) older than the exe, and only for a mod with its own
//!   signatures for this side (`sigdb/client.json` or `sigdb/server.json`): Kiln keeps a mod that uses only its API working
//!   across game updates, so only a mod's own signatures depend on its author.
//! - Native mod with an author-written `native.json`: its `builds` (the exe sha256s it was made for) do not name this exe
//!   and every one Kiln's build records know is an older Steam build.
//! - Flame mod: its `sigs/<build key>.json` are all for older builds and it has no `symbols/` recipes.
//! - Engine mods (EMF, ShroudForge, Greeneye, Shroudtopia, EML, SET, XHL), DLLs the Library wrapped (a generated
//!   `native.json`) and loose mods found in the game folder: the link time of their DLLs, all older than the exe. A date
//!   says less than a build list, so this one is soft ("likely"). A DLL whose time is not a date (a reproducible build's
//!   hash, 0, a managed assembly, a time before 2024 or in the future) gives the mod no date at all.
//!
//! Nothing else: no file times, no download dates, no note for a mod made for a newer game, and none when the exe has no
//! usable date.

use crate::game::{GameInstall, GameKind};
use crate::library::LibraryRef;
use crate::manifest::{ModKind, NativeManifest};
use crate::paths::DataDirs;
use crate::util::{now_unix, parse_rfc3339, rfc3339};
use serde::{Deserialize, Serialize};
use std::cell::OnceCell;
use std::path::{Component, Path, PathBuf};

/// The support report's finding (report.rs); known-issue entries match it.
pub const FINDING: &str = "mod-built-for-older-game";

/// The earliest link time read as a date (2024-01-01): Enshrouded's first build is from then, so an older time is a
/// reproducible build's hash or a toolchain's placeholder, not when the file was made.
const EARLIEST: i64 = 1_704_067_200;
/// How far ahead of this PC's clock a link time may be (a clock a little behind the author's).
const AHEAD: i64 = 86_400;
/// IMAGE_DEBUG_TYPE_REPRO: the TimeDateStamp is a hash of the file, not a time.
const DEBUG_REPRO: u32 = 16;
/// How deep and how wide a mod folder is looked through for its DLLs; a larger one gets no date.
const MAX_DEPTH: usize = 4;
const MAX_ENTRIES: usize = 4096;
const MAX_DLLS: usize = 64;

/// The game as it is now: its exe's link time and build.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct GameBuildDate {
    /// When the game's exe was linked (UTC, `2026-12-02T16:15:09Z`): the date of the current game update.
    pub linked: String,
    /// Steam's build id now, when Steam says (`27093864`).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub build: Option<String>,
}

/// What says a mod was made for an older game.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum AgeSignal {
    /// A Kiln mod with its own signatures: its manifest's `"built"`.
    Built,
    /// A native mod: its `native.json` `builds`.
    Builds,
    /// A Flame mod: its `sigs/<build key>.json`.
    Sigs,
    /// The link time of the mod's DLLs (soft: a date, not the build it was made for).
    Files,
}

/// One mod made before the current game update.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ModAge {
    /// The Library kind; None for a loose mod found in the game folder that is no mod kind.
    pub kind: Option<ModKind>,
    /// The Library id; for a mod found in the game folder, its path there.
    pub id: String,
    /// The Library version and hash (None for a mod found in the game folder).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub version: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub hash: Option<String>,
    /// A mod found in the game folder: its path there, as the found list gives it (`mods/x/x.dll`).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub path: Option<String>,
    pub signal: AgeSignal,
    /// A date only ([`AgeSignal::Files`]): say "likely".
    pub soft: bool,
    /// When the mod was made (`built`, the newest DLL's link time) or the newest game build it was made for (Flame);
    /// None when the signal has no time (`builds`).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub made: Option<String>,
}

/// `mod_age`: the game's date and the mods made before it.
#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ModAgeView {
    /// None when the exe has no usable date: then no mod is named.
    pub game: Option<GameBuildDate>,
    pub mods: Vec<ModAge>,
}

/// A mod found in the game folder, as the launcher's found list names it.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct FoundRef {
    #[serde(default)]
    pub kind: Option<ModKind>,
    /// Relative to the game folder, with `/`.
    pub path: String,
}

/// What a signal says of one mod.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Verdict {
    pub signal: AgeSignal,
    pub soft: bool,
    pub made: Option<i64>,
}

/// The game a mod is compared with.
#[derive(Debug, Clone)]
pub struct GameNow {
    game: PathBuf,
    exe: PathBuf,
    /// `client` or `server`: the signatures and build records of this side.
    side: &'static str,
    linked: i64,
    /// Flame's build key (`%08X-%X`: TimeDateStamp, SizeOfImage).
    key: String,
    steam: Option<String>,
    sha: OnceCell<Option<String>>,
}

impl GameNow {
    /// The install's exe, when its header has a usable date.
    pub fn of(install: &GameInstall) -> Option<GameNow> {
        let side = if install.kind == GameKind::Client { "client" } else { "server" };
        let steam = crate::game::steam_build_now(install).or_else(|| install.build_id.clone());
        GameNow::at(&install.path, &install.path.join(&install.exe), side, steam)
    }

    /// A game folder and its exe (tests and [`GameNow::of`]).
    pub fn at(game: &Path, exe: &Path, side: &'static str, steam: Option<String>) -> Option<GameNow> {
        let info = link_info(exe)?;
        let linked = usable(&info, now_unix())?;
        Some(GameNow {
            game: game.to_path_buf(),
            exe: exe.to_path_buf(),
            side,
            linked,
            key: format!("{:08X}-{:X}", info.stamp, info.size_of_image),
            steam,
            sha: OnceCell::new(),
        })
    }

    /// What the launcher shows of it.
    pub fn date(&self) -> GameBuildDate {
        GameBuildDate { linked: rfc3339(self.linked), build: self.steam.clone() }
    }

    fn sha(&self) -> Option<&str> {
        self.sha.get_or_init(|| crate::filecache::sha256(&self.exe).ok().map(|s| s.to_ascii_lowercase())).as_deref()
    }

    /// The Steam build of this exe: its build record's, else Steam's.
    fn steam_build(&self) -> Option<u64> {
        self.sha().and_then(|s| record_build(&self.game, self.side, s)).or_else(|| self.steam.as_deref().and_then(|s| s.trim().parse().ok()))
    }
}

/// What one mod's files say, by its kind. `path` is the mod's folder (a loose found mod: its file or folder).
pub fn judge(kind: Option<ModKind>, path: &Path, g: &GameNow) -> Option<Verdict> {
    match kind {
        Some(ModKind::Kiln) => kiln(path, g),
        Some(ModKind::Native) => native(path, g),
        Some(ModKind::Flame) => flame(path, g),
        Some(ModKind::Emf | ModKind::Eml | ModKind::Xhl | ModKind::ShroudForge | ModKind::Set | ModKind::Greeneye | ModKind::Shroudtopia) => {
            files(path, g, true)
        }
        None => files(path, g, false),
        // plugins and the mods of engines Kiln runs through their published ABI (Enshwick, shroudlink, Enshrouded
        // ModLoader) or does not run (Ember): no signal Kiln trusts
        Some(ModKind::Plugin | ModKind::Enshwick | ModKind::Shroudlink | ModKind::Ember | ModKind::Dllmod) => None,
    }
}

fn kiln(folder: &Path, g: &GameNow) -> Option<Verdict> {
    if !folder.join("sigdb").join(format!("{}.json", g.side)).is_file() {
        return None;
    }
    let built = parse_rfc3339(crate::manifest::read_kiln(folder).ok()?.built.as_deref()?)?;
    (built < g.linked).then_some(Verdict { signal: AgeSignal::Built, soft: false, made: Some(built) })
}

/// How the Library's import starts the description of a `native.json` it made (library::import_item).
const GENERATED: &str = "Generated by Kiln from ";

fn native(folder: &Path, g: &GameNow) -> Option<Verdict> {
    match crate::manifest::read_native(folder) {
        Ok(m) if !m.description.as_deref().is_some_and(|d| d.starts_with(GENERATED)) => builds(&m, g),
        _ => files(folder, g, false),
    }
}

fn builds(m: &NativeManifest, g: &GameNow) -> Option<Verdict> {
    if m.builds.is_empty() {
        return None;
    }
    let sha = g.sha()?;
    if m.builds.iter().any(|b| b.trim().eq_ignore_ascii_case(sha)) {
        return None;
    }
    let now = g.steam_build()?;
    let known: Vec<u64> = m.builds.iter().filter_map(|b| record_build(&g.game, g.side, b.trim())).collect();
    (!known.is_empty() && known.iter().all(|&b| b < now)).then_some(Verdict { signal: AgeSignal::Builds, soft: false, made: None })
}

/// The Steam build of `<game>/kiln/sigdb/builds/<side>/<sha>.json` (the runtime's build records).
fn record_build(game: &Path, side: &str, sha: &str) -> Option<u64> {
    if sha.len() != 64 || !sha.bytes().all(|c| c.is_ascii_hexdigit()) {
        return None;
    }
    let sha = sha.to_ascii_lowercase();
    let bytes = std::fs::read(game.join("kiln/sigdb/builds").join(side).join(format!("{sha}.json"))).ok()?;
    let v: serde_json::Value = serde_json::from_slice(&bytes).ok()?;
    if !v["sha256"].as_str().is_some_and(|s| s.eq_ignore_ascii_case(&sha)) {
        return None;
    }
    v["steam_build"].as_u64()
}

fn flame(folder: &Path, g: &GameNow) -> Option<Verdict> {
    let has_json = |dir: &Path| {
        std::fs::read_dir(dir).into_iter().flatten().flatten().take(MAX_ENTRIES).any(|e| {
            e.file_type().is_ok_and(|t| t.is_file()) && e.file_name().to_string_lossy().to_ascii_lowercase().ends_with(".json")
        })
    };
    if has_json(&folder.join("symbols")) {
        return None;
    }
    let mut newest: Option<i64> = None;
    for e in std::fs::read_dir(folder.join("sigs")).into_iter().flatten().flatten().take(MAX_ENTRIES) {
        let name = e.file_name().to_string_lossy().to_string();
        let Some(key) = name.strip_suffix(".json").or_else(|| name.strip_suffix(".JSON")) else { continue };
        if key.eq_ignore_ascii_case(&g.key) {
            return None;
        }
        let Some((stamp, size)) = key.split_once('-') else { continue };
        if stamp.len() != 8 || size.is_empty() || u32::from_str_radix(size, 16).is_err() {
            continue;
        }
        let Ok(stamp) = u32::from_str_radix(stamp, 16) else { continue };
        newest = newest.max(Some(stamp as i64));
    }
    let made = newest?;
    (made < g.linked).then_some(Verdict { signal: AgeSignal::Sigs, soft: false, made: Some(made) })
}

fn files(path: &Path, g: &GameNow, skip_proxies: bool) -> Option<Verdict> {
    let made = dll_date(path, skip_proxies)?;
    (made < g.linked).then_some(Verdict { signal: AgeSignal::Files, soft: true, made: Some(made) })
}

/// The newest link time of the DLLs in `path` (a file or a folder), when every one has a usable date.
pub fn dll_date(path: &Path, skip_proxies: bool) -> Option<i64> {
    let now = now_unix();
    let mut newest = None;
    for d in dlls(path, skip_proxies)? {
        let t = usable(&link_info(&d)?, now)?;
        newest = newest.max(Some(t));
    }
    newest
}

fn is_code(name: &str) -> bool {
    let n = name.to_ascii_lowercase();
    n.ends_with(".dll") || n.ends_with(".asi")
}

/// The DLLs of a mod, without links, at most [`MAX_DEPTH`] folders down; None when there are none or too many.
fn dlls(path: &Path, skip_proxies: bool) -> Option<Vec<PathBuf>> {
    let wanted = |name: &str| is_code(name) && !(skip_proxies && crate::engines::is_proxy_name(name));
    let meta = std::fs::symlink_metadata(path).ok()?;
    if meta.is_file() {
        return wanted(&path.file_name()?.to_string_lossy()).then(|| vec![path.to_path_buf()]);
    }
    if !meta.is_dir() {
        return None;
    }
    let mut out = Vec::new();
    let mut seen = 0usize;
    let mut todo = vec![(path.to_path_buf(), 0usize)];
    while let Some((dir, depth)) = todo.pop() {
        for e in std::fs::read_dir(&dir).ok()?.flatten() {
            seen += 1;
            if seen > MAX_ENTRIES {
                return None;
            }
            let Ok(t) = e.file_type() else { continue };
            let name = e.file_name().to_string_lossy().to_string();
            if t.is_dir() && depth < MAX_DEPTH && !name.starts_with('.') {
                todo.push((e.path(), depth + 1));
            } else if t.is_file() && wanted(&name) {
                out.push(e.path());
                if out.len() > MAX_DLLS {
                    return None;
                }
            }
        }
    }
    (!out.is_empty()).then_some(out)
}

/// What a PE header says of when and how the file was linked.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct LinkInfo {
    /// The COFF header's TimeDateStamp.
    pub stamp: u32,
    pub size_of_image: u32,
    /// A CLR header (data directory 14): a .NET assembly, whose stamp is not a link time Kiln reads.
    pub managed: bool,
    /// An IMAGE_DEBUG_TYPE_REPRO entry: the stamp is a hash.
    pub repro: bool,
}

fn u16_at(b: &[u8], o: usize) -> Option<u16> {
    Some(u16::from_le_bytes(b.get(o..o.checked_add(2)?)?.try_into().ok()?))
}

fn u32_at(b: &[u8], o: usize) -> Option<u32> {
    Some(u32::from_le_bytes(b.get(o..o.checked_add(4)?)?.try_into().ok()?))
}

/// Reads the headers of a PE file (the first 4 KiB, and its debug directory). None when it is not one.
pub fn link_info(path: &Path) -> Option<LinkInfo> {
    use std::io::{Read, Seek, SeekFrom};
    let mut f = std::fs::File::open(path).ok()?;
    let mut head = Vec::with_capacity(4096);
    (&mut f).take(4096).read_to_end(&mut head).ok()?;
    let b = head.as_slice();
    if b.get(0..2)? != b"MZ" {
        return None;
    }
    let nt = u32_at(b, 0x3c)? as usize;
    if b.get(nt..nt.checked_add(4)?)? != b"PE\0\0" {
        return None;
    }
    let coff = nt + 4;
    let nsect = u16_at(b, coff + 2)? as usize;
    let stamp = u32_at(b, coff + 4)?;
    let opt_size = u16_at(b, coff + 16)? as usize;
    let opt = coff + 20;
    let (ndirs_at, dirs_at) = match u16_at(b, opt)? {
        0x20b => (108, 112),
        0x10b => (92, 96),
        _ => return None,
    };
    let size_of_image = u32_at(b, opt + 56)?;
    let ndirs = u32_at(b, opt + ndirs_at)? as usize;
    let dir = |i: usize| -> Option<(u32, u32)> {
        let at = dirs_at + i * 8;
        if i >= ndirs || at + 8 > opt_size {
            return None;
        }
        Some((u32_at(b, opt + at)?, u32_at(b, opt + at + 4)?))
    };
    let managed = dir(14).is_some_and(|(rva, _)| rva != 0);
    let mut repro = false;
    if let Some((rva, size)) = dir(6).filter(|&(rva, size)| rva != 0 && size != 0) {
        let sections = opt + opt_size;
        let off = (0..nsect.min(96)).find_map(|i| {
            let s = sections + i * 40;
            let (va, raw_size, raw) = (u32_at(b, s + 12)?, u32_at(b, s + 16)?, u32_at(b, s + 20)?);
            let d = rva.checked_sub(va)?;
            (d < raw_size).then_some(raw as u64 + d as u64)
        })?;
        let n = (size as usize / 28).min(32);
        let mut entries = vec![0u8; n * 28];
        f.seek(SeekFrom::Start(off)).ok()?;
        f.read_exact(&mut entries).ok()?;
        repro = (0..n).any(|i| u32_at(&entries, i * 28 + 12) == Some(DEBUG_REPRO));
    }
    Some(LinkInfo { stamp, size_of_image, managed, repro })
}

/// The link time as a date, when it is one.
fn usable(info: &LinkInfo, now: i64) -> Option<i64> {
    let t = info.stamp as i64;
    (!info.managed && !info.repro && (EARLIEST..=now + AHEAD).contains(&t)).then_some(t)
}

fn age(kind: Option<ModKind>, r: Option<&LibraryRef>, found: Option<&str>, v: Verdict) -> ModAge {
    ModAge {
        kind,
        id: r.map(|r| r.id.clone()).or_else(|| found.map(str::to_string)).unwrap_or_default(),
        version: r.map(|r| r.version.clone()),
        hash: r.map(|r| r.hash.clone()),
        path: found.map(str::to_string),
        signal: v.signal,
        soft: v.soft,
        made: v.made.map(rfc3339),
    }
}

/// Every Library version made before the game of `install`, and the mods `found` in its folder that were.
pub fn view(dirs: &DataDirs, install: &GameInstall, found: &[FoundRef]) -> crate::Result<ModAgeView> {
    let Some(g) = GameNow::of(install) else { return Ok(ModAgeView::default()) };
    let mut mods = Vec::new();
    for e in crate::library::list(dirs, None)? {
        for v in &e.versions {
            let r = LibraryRef { kind: e.kind, id: e.id.clone(), version: v.version.clone(), hash: v.hash.clone() };
            let Ok(p) = crate::library::path_of(dirs, &r) else { continue };
            if let Some(x) = judge(Some(e.kind), &p, &g) {
                mods.push(age(Some(e.kind), Some(&r), None, x));
            }
        }
    }
    for f in found {
        let Some(p) = in_game(&install.path, &f.path) else { continue };
        if let Some(x) = judge(f.kind, &p, &g) {
            mods.push(age(f.kind, None, Some(&f.path), x));
        }
    }
    Ok(ModAgeView { game: Some(g.date()), mods })
}

/// A found mod's path inside the game folder: relative, without `..`.
fn in_game(game: &Path, rel: &str) -> Option<PathBuf> {
    let rel = Path::new(rel);
    rel.components().all(|c| matches!(c, Component::Normal(_))).then(|| game.join(rel))
}

/// The enabled mods of a profile made before the game of `install` (the report's finding).
pub fn in_profile(dirs: &DataDirs, install: &GameInstall, profile: &crate::profile::Profile) -> (Option<GameBuildDate>, Vec<ModAge>) {
    let Some(g) = GameNow::of(install) else { return (None, Vec::new()) };
    let mut out = Vec::new();
    for kind in ModKind::ALL {
        for m in profile.mods.list(kind).iter().filter(|m| m.enabled) {
            let r = LibraryRef { kind, id: m.id.clone(), version: m.version.clone(), hash: m.hash.clone() };
            let Ok(p) = crate::library::path_of(dirs, &r) else { continue };
            if let Some(x) = judge(Some(kind), &p, &g) {
                out.push(age(Some(kind), Some(&r), None, x));
            }
        }
    }
    (Some(g.date()), out)
}

/// The finding's sentence: the mods by id, with what says so.
pub fn sentence(game: &GameBuildDate, mods: &[ModAge]) -> String {
    let day = |t: &str| t.get(..10).unwrap_or(t).to_string();
    let list: Vec<String> = mods.iter().map(|m| {
        let what = match (m.signal, m.made.as_deref()) {
            (AgeSignal::Built, Some(t)) => format!("built {}", day(t)),
            (AgeSignal::Builds, _) => "its native.json lists only older game builds".to_string(),
            (AgeSignal::Sigs, Some(t)) => format!("signatures for the game of {}", day(t)),
            (AgeSignal::Files, Some(t)) => format!("likely: its DLLs are from {}", day(t)),
            (_, None) => String::new(),
        };
        let version = m.version.as_deref().map(|v| format!(" {v}")).unwrap_or_default();
        if what.is_empty() { format!("{}{version}", m.id) } else { format!("{}{version} ({what})", m.id) }
    }).collect();
    let build = game.build.as_deref().map(|b| format!("build {b}, ")).unwrap_or_default();
    format!("{} {} made before the current game update ({build}{}): {} may not work until {} {}.",
        list.join(", "), if mods.len() == 1 { "was" } else { "were" }, day(&game.linked),
        if mods.len() == 1 { "it" } else { "they" }, if mods.len() == 1 { "its author" } else { "their authors" },
        if mods.len() == 1 { "updates it" } else { "update them" })
}

#[cfg(test)]
#[path = "mod_age_tests.rs"]
mod tests;
