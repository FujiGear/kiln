//! Data-only build packs (docs/kiln/build-packs.md, since 0.2.0-dev.32.15): what a new game build needs that is data
//! (its build record, the definitions overlay, its regmap record and engine profile), which Kiln's release session
//! publishes at <https://frostdev.io/kiln/downloads/packs/> while no Kiln release has that data yet.
//!
//! This is the fetch side for the launcher and kilnctl. [`sync`] reads the index over https, removes the packs Kiln
//! withdrew (and those made for another Kiln than the installed one), and installs the newest pack for the game's exe
//! when the installed Kiln has no verified record of it. Integrity is TLS plus the index's sha256: the zip is the
//! entry's size and sha256, every file in it is on a path a pack may hold and is the one its manifest lists, and the
//! manifest is the one the entry names. The pack lands in `kiln/packs/<id>` in one rename, beside `installed.json`
//! (the index entry it came from), which the core checks again at every start (native/core/src/packs.h); the game
//! process itself never fetches anything. Nothing here runs a file it fetched: a pack holds JSON only.

use crate::net::Policy;
#[cfg(feature = "zip")]
use crate::net::{Client, Request};
use crate::semver::SemVersion;
use crate::{Error, ErrorCode, Result};
use serde::{Deserialize, Serialize};
use serde_json::Value;
use std::path::{Path, PathBuf};

/// The host of the index and the packs (the frostdev.io folder Kiln's downloads are served from).
pub const HOST: &str = "frostdev.io";
/// The index (tools/packs/publish.sh writes it).
pub const INDEX_URL: &str = "https://frostdev.io/kiln/downloads/packs/index.json";
/// The folder of the packs: `<BASE_URL><id>.zip`.
pub const BASE_URL: &str = "https://frostdev.io/kiln/downloads/packs/";
/// `<game>/kiln/packs`: one folder per installed pack.
pub const PACKS_DIR: &str = "kiln/packs";
/// `<game>/kiln/packs/.sync.json`: the last [`sync`]'s report (what the launcher and kilnctl show).
pub const SYNC_FILE: &str = ".sync.json";
/// The bound of the index's body.
pub const MAX_INDEX: u64 = 1 << 20;
/// The bounds of a pack (tools/packs/buildpack.py MAX_FILE, MAX_PACK, MAX_FILES; the core's the same).
pub const MAX_FILE: u64 = 16 << 20;
pub const MAX_PACK: u64 = 64 << 20;
pub const MAX_FILES: usize = 64;
const MANIFEST: &str = "kiln-pack.json";
const INSTALLED: &str = "installed.json";

/// The client of the index and the packs: frostdev.io only, no credential.
pub fn policy() -> Policy {
    Policy::new("Kiln build packs").plain_host(HOST)
}

/// One index entry (`buildpack.py index add` writes them).
#[derive(Debug, Clone, PartialEq)]
pub struct Entry {
    pub id: String,
    pub file: String,
    pub sha256: String,
    pub size: u64,
    pub manifest_sha256: String,
    pub created: String,
    pub kiln_min: String,
    pub kiln_max: String,
    /// (side, exe sha256)
    pub builds: Vec<(String, String)>,
    pub withdrawn: bool,
    pub reason: String,
    /// The entry as the index gave it: `installed.json` keeps it whole (the core compares its `kiln` with the manifest's).
    pub raw: Value,
}

impl Entry {
    pub fn is_for(&self, side: &str, sha256: &str) -> bool {
        self.builds.iter().any(|(s, x)| s == side && x.eq_ignore_ascii_case(sha256))
    }

    /// Whether Kiln `version` is inside the pack's range (semver order; build metadata aside).
    pub fn fits(&self, version: &str) -> bool {
        match (SemVersion::try_parse(version), SemVersion::try_parse(&self.kiln_min), SemVersion::try_parse(&self.kiln_max)) {
            (Some(v), Some(lo), Some(hi)) => v.compare(&lo).is_ge() && v.compare(&hi).is_le(),
            _ => false,
        }
    }
}

fn hex64(s: &str) -> bool {
    s.len() == 64 && s.bytes().all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
}

pub(crate) fn id_ok(s: &str) -> bool {
    !s.is_empty() && s.len() <= 96 && s.as_bytes()[0].is_ascii_alphanumeric()
        && s.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'.' || b == b'_' || b == b'-')
}

fn created_ok(s: &str) -> bool {
    const SHAPE: &[u8] = b"dddd-dd-ddTdd:dd:ddZ";
    s.len() == SHAPE.len() && s.bytes().zip(SHAPE.iter()).all(|(c, &w)| if w == b'd' { c.is_ascii_digit() } else { c == w })
}

/// One entry of the index, or why it is not one (the same rules as buildpack.py entry_problems).
pub fn entry(v: &Value) -> std::result::Result<Entry, String> {
    let o = v.as_object().ok_or("an entry that is not an object")?;
    let s = |k: &str| o.get(k).and_then(Value::as_str).unwrap_or_default().to_string();
    let id = s("id");
    if !id_ok(&id) {
        return Err(format!("entry {id:?}: id is not 1 to 96 bytes of A-Z a-z 0-9 . _ -"));
    }
    let tag = format!("entry {id}");
    let file = s("file");
    if file != format!("{id}.zip") {
        return Err(format!("{tag}: file is not <id>.zip"));
    }
    let (sha256, manifest_sha256) = (s("sha256"), s("manifest_sha256"));
    if !hex64(&sha256) || !hex64(&manifest_sha256) {
        return Err(format!("{tag}: sha256 or manifest_sha256 is not a sha256"));
    }
    let size = o.get("size").and_then(Value::as_u64).filter(|&n| n > 0 && n <= MAX_PACK).ok_or(format!("{tag}: size is not 1 .. {MAX_PACK}"))?;
    let created = s("created");
    if !created_ok(&created) {
        return Err(format!("{tag}: created is not YYYY-MM-DDTHH:MM:SSZ"));
    }
    let kiln = o.get("kiln").and_then(Value::as_object).ok_or(format!("{tag}: no kiln range"))?;
    let (kiln_min, kiln_max) = (kiln.get("min").and_then(Value::as_str).unwrap_or_default().to_string(),
                                kiln.get("max").and_then(Value::as_str).unwrap_or_default().to_string());
    match (SemVersion::try_parse(&kiln_min), SemVersion::try_parse(&kiln_max)) {
        (Some(lo), Some(hi)) if lo.compare(&hi).is_le() => {}
        _ => return Err(format!("{tag}: kiln.min and kiln.max are not versions in order")),
    }
    let mut builds = Vec::new();
    for b in o.get("builds").and_then(Value::as_array).into_iter().flatten() {
        let side = b.get("side").and_then(Value::as_str).unwrap_or_default();
        let sha = b.get("sha256").and_then(Value::as_str).unwrap_or_default();
        if !matches!(side, "server" | "client") || !hex64(sha) {
            return Err(format!("{tag}: builds is not a list of {{side, sha256}}"));
        }
        builds.push((side.to_string(), sha.to_string()));
    }
    if builds.is_empty() {
        return Err(format!("{tag}: no builds"));
    }
    let withdrawn = o.get("withdrawn").and_then(Value::as_bool).ok_or(format!("{tag}: withdrawn is not true or false"))?;
    let reason = s("reason");
    if withdrawn && reason.trim().is_empty() {
        return Err(format!("{tag}: withdrawn without a reason"));
    }
    Ok(Entry { id, file, sha256, size, manifest_sha256, created, kiln_min, kiln_max, builds, withdrawn, reason, raw: v.clone() })
}

/// The index's entries, and one line for each entry that is not one (left out: a broken entry installs nothing).
pub fn parse_index(bytes: &[u8]) -> Result<(Vec<Entry>, Vec<String>)> {
    let doc: Value = serde_json::from_slice(bytes).map_err(|_| Error::new(ErrorCode::Schema, "the build pack index is not JSON"))?;
    if doc.get("format").and_then(Value::as_u64) != Some(1) {
        return Err(Error::new(ErrorCode::Unsupported, "the build pack index is not format 1 (a newer Kiln reads it)"));
    }
    let list = doc.get("packs").and_then(Value::as_array).ok_or_else(|| Error::new(ErrorCode::Schema, "the build pack index has no packs list"))?;
    let (mut out, mut bad) = (Vec::new(), Vec::new());
    for v in list {
        match entry(v) {
            Ok(e) if out.iter().any(|o: &Entry| o.id == e.id) => bad.push(format!("entry {}: listed twice (both left out)", e.id)),
            Ok(e) => out.push(e),
            Err(why) => bad.push(why),
        }
    }
    // an id listed twice: neither is trusted
    let twice: Vec<String> = bad.iter().filter_map(|b| b.strip_prefix("entry ").and_then(|r| r.strip_suffix(": listed twice (both left out)")).map(str::to_string)).collect();
    out.retain(|e| !twice.contains(&e.id));
    Ok((out, bad))
}

/// Whether `rel` is a path a pack may hold (the same list as buildpack.py PATH and the core's packs::allowed_path).
pub fn allowed_path(rel: &str) -> bool {
    if rel == MANIFEST {
        return true;
    }
    let side_rest = |rest: &str| -> Option<String> {
        ["server", "client"].iter().find_map(|s| rest.strip_prefix(s).map(str::to_string))
    };
    if let Some(r) = rel.strip_prefix("sigdb/overlay/") {
        return side_rest(r).as_deref() == Some(".json");
    }
    if let Some(r) = rel.strip_prefix("sigdb/engine/") {
        let Some(n) = side_rest(r).and_then(|x| x.strip_prefix('/').map(str::to_string)) else { return false };
        let Some(d) = n.strip_suffix(".json") else { return false };
        return (1..=12).contains(&d.len()) && !d.starts_with('0') && d.bytes().all(|b| b.is_ascii_digit());
    }
    for p in ["sigdb/builds/", "sigdb/types/", "sigdb/typealias/", "sigdb/programs/", "regmap/"] {
        if let Some(r) = rel.strip_prefix(p) {
            let Some(n) = side_rest(r).and_then(|x| x.strip_prefix('/').map(str::to_string)) else { return false };
            return n.strip_suffix(".json").is_some_and(hex64);
        }
    }
    false
}

/// A pack folder the launcher or kilnctl installed: its folder and the entry of its `installed.json` (or why it has none).
pub struct Installed {
    pub dir: PathBuf,
    pub folder: String,
    pub entry: std::result::Result<Entry, String>,
}

/// The pack folders of a game (`kiln/packs/*`, not the ones starting with '.': work folders and the sync record).
pub fn installed(game: &Path) -> Vec<Installed> {
    let mut out = Vec::new();
    let Ok(rd) = std::fs::read_dir(game.join(PACKS_DIR)) else { return out };
    for e in rd.flatten() {
        let folder = e.file_name().to_string_lossy().into_owned();
        if folder.starts_with('.') || !e.file_type().is_ok_and(|t| t.is_dir()) {
            continue;
        }
        let dir = e.path();
        let entry = std::fs::read(dir.join(INSTALLED)).ok()
            .and_then(|b| serde_json::from_slice::<Value>(&b).ok())
            .filter(|v| v.get("format").and_then(Value::as_u64) == Some(1))
            .and_then(|v| v.get("entry").cloned())
            .ok_or_else(|| "no installed.json".to_string())
            .and_then(|v| entry(&v));
        out.push(Installed { dir, folder, entry });
    }
    out.sort_by(|a, b| a.folder.cmp(&b.folder));
    out
}

/// A pack Kiln withdrew that the last sync removed, and the index's reason (what the launcher shows).
#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Removed {
    pub id: String,
    pub reason: String,
}

/// What one [`sync`] did (also `kiln/packs/.sync.json`).
#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct SyncReport {
    /// When the index was read (UTC, RFC 3339).
    pub checked: String,
    /// The pack this sync installed.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub installed: Option<String>,
    /// The pack for this exe that was there already (the newest the index has for it).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub kept: Option<String>,
    /// The packs Kiln withdrew that this sync removed, with the index's reason (what players are shown). A pack made
    /// for another Kiln than the installed one is removed too, with a line only.
    #[serde(default)]
    pub removed: Vec<Removed>,
    /// One line per step, for the log.
    #[serde(default)]
    pub lines: Vec<String>,
}

/// The exe a sync is for.
pub struct Target<'a> {
    /// The game folder (Kiln in `<game>/kiln`).
    pub game: &'a Path,
    /// `server` or `client`.
    pub side: &'a str,
    pub sha256: &'a str,
    /// The installed Kiln's version (its install receipt's runtime version).
    pub kiln: &'a str,
}

fn io(path: &Path, what: &str) -> impl FnOnce(std::io::Error) -> Error {
    crate::util::io_at(path, what)
}

/// Marks an installed pack withdrawn (its installed.json says so first, so the core refuses it even when the folder
/// cannot be removed now), then removes its folder.
fn remove_pack(p: &Installed, reason: &str) -> Result<()> {
    let file = p.dir.join(INSTALLED);
    if let Ok(mut doc) = std::fs::read(&file).map_err(|_| ()).and_then(|b| serde_json::from_slice::<Value>(&b).map_err(|_| ())) {
        if let Some(e) = doc.get_mut("entry").and_then(Value::as_object_mut) {
            e.insert("withdrawn".into(), Value::Bool(true));
            e.insert("reason".into(), Value::String(reason.to_string()));
            let _ = crate::util::write_atomic(&file, &serde_json::to_vec_pretty(&doc).unwrap_or_default());
        }
    }
    let parent = p.dir.parent().unwrap_or(&p.dir);
    let gone = parent.join(format!(".removed-{}-{}", p.folder, std::process::id()));
    std::fs::rename(&p.dir, &gone).map_err(io(&p.dir, "removing"))?;
    std::fs::remove_dir_all(&gone).map_err(io(&gone, "removing"))
}

/// The withdrawals: every installed pack the index lists as withdrawn, or made for another Kiln than `kiln`, is removed.
/// Only a withdrawal goes into `report.removed` (what players are shown, with the index's reason); a pack made for
/// another Kiln is the normal end of a pack after a Kiln update and is one log line.
pub fn apply_withdrawals(game: &Path, index: &[Entry], kiln: &str, report: &mut SyncReport) {
    for p in installed(game) {
        let Ok(mine) = &p.entry else { continue };
        let (why, shown) = if let Some(e) = index.iter().find(|e| e.id == mine.id && e.withdrawn) {
            (format!("withdrawn by Kiln: {}", e.reason), Some(e.reason.clone()))
        } else if !mine.fits(kiln) {
            (format!("made for Kiln {} .. {}; this is Kiln {kiln}", mine.kiln_min, mine.kiln_max), None)
        } else {
            continue;
        };
        match remove_pack(&p, &why) {
            Ok(()) => report.lines.push(format!("removed build pack {}: {why}", mine.id)),
            Err(e) => report.lines.push(format!("build pack {} is marked withdrawn ({why}); its folder could not be removed yet: {}", mine.id, e.message)),
        }
        if let Some(reason) = shown {
            report.removed.push(Removed { id: mine.id.clone(), reason });
        }
    }
}

/// The newest entry (created, then id) for the exe and Kiln that is not withdrawn.
pub fn choose<'e>(index: &'e [Entry], side: &str, sha256: &str, kiln: &str) -> Option<&'e Entry> {
    index.iter()
        .filter(|e| !e.withdrawn && e.is_for(side, sha256) && e.fits(kiln))
        .max_by(|a, b| a.created.cmp(&b.created).then_with(|| a.id.cmp(&b.id)))
}

/// The files of a pack's zip, checked against its index entry, or why it is refused. Nothing is written.
#[cfg(feature = "zip")]
pub fn check_zip(entry: &Entry, data: &[u8]) -> Result<Vec<(String, Vec<u8>)>> {
    use std::io::Read;
    let refuse = |why: String| Error::new(ErrorCode::Refused, format!("build pack {}: {why}; nothing was installed", entry.id));
    if data.len() as u64 != entry.size || crate::hash::sha256_hex(data) != entry.sha256 {
        return Err(refuse("the download is not the file the index lists (its size or sha256 differs)".into()));
    }
    let mut a = zip::ZipArchive::new(std::io::Cursor::new(data)).map_err(|_| refuse("not a zip".into()))?;
    if a.len() > MAX_FILES {
        return Err(refuse(format!("{} files, over {MAX_FILES}", a.len())));
    }
    let (mut files, mut total): (Vec<(String, Vec<u8>)>, u64) = (Vec::new(), 0);
    for i in 0..a.len() {
        let f = a.by_index_raw(i).map_err(|_| refuse("an entry that does not read".into()))?;
        let name = f.name().map_err(|_| refuse("an entry without a name".into()))?.to_string();
        if !allowed_path(&name) {
            return Err(refuse(format!("{name} is no path a pack may hold")));
        }
        // a file named for an exe is for one of the pack's exes, on its side
        let stem = name.rsplit('/').next().unwrap_or_default().trim_end_matches(".json");
        if hex64(stem) && !entry.builds.iter().any(|(side, sha)| sha == stem && name.split('/').any(|p| p == side)) {
            return Err(refuse(format!("{name} is for an exe the pack is not for")));
        }
        if f.is_dir() || f.is_symlink() || f.unix_mode().is_some_and(|m| m & 0o170000 != 0 && m & 0o170000 != 0o100000) {
            return Err(refuse(format!("{name} is not a plain file")));
        }
        if f.encrypted() || !matches!(f.compression(), zip::CompressionMethod::Stored | zip::CompressionMethod::Deflated) {
            return Err(refuse(format!("{name} is encrypted or compressed in a way a pack never is")));
        }
        if files.iter().any(|(n, _)| *n == name) {
            return Err(refuse(format!("{name} is in the zip twice")));
        }
        let size = f.size();
        total += size;
        if size > MAX_FILE || total > MAX_PACK {
            return Err(refuse(format!("{name}: over the bounds of a pack")));
        }
        drop(f);
        let f = a.by_index(i).map_err(|_| refuse(format!("{name} does not unpack")))?;
        let mut b = Vec::with_capacity(size as usize);
        f.take(size + 1).read_to_end(&mut b).map_err(|_| refuse(format!("{name} does not unpack")))?;
        if b.len() as u64 != size {
            return Err(refuse(format!("{name}: the size it unpacks to is not the size it declares")));
        }
        files.push((name, b));
    }
    let manifest = files.iter().find(|(n, _)| n == MANIFEST).map(|(_, b)| b.clone()).ok_or_else(|| refuse("no kiln-pack.json".into()))?;
    if crate::hash::sha256_hex(&manifest) != entry.manifest_sha256 {
        return Err(refuse("kiln-pack.json is not the manifest the index lists".into()));
    }
    let m: Value = serde_json::from_slice(&manifest).map_err(|_| refuse("kiln-pack.json is not JSON".into()))?;
    let same = |k: &str| m.get(k) == entry.raw.get(k);
    if m.get("format").and_then(Value::as_u64) != Some(1) || !same("id") || !same("created") || !same("kiln") {
        return Err(refuse("kiln-pack.json's format, id, created or Kiln range is not the index entry's".into()));
    }
    let listed = m.get("files").and_then(Value::as_array).ok_or_else(|| refuse("kiln-pack.json lists no files".into()))?;
    if listed.len() + 1 != files.len() {
        return Err(refuse("the zip holds other files than kiln-pack.json lists".into()));
    }
    for l in listed {
        let path = l.get("path").and_then(Value::as_str).unwrap_or_default();
        let Some((_, b)) = files.iter().find(|(n, _)| n == path && n != MANIFEST) else {
            return Err(refuse(format!("kiln-pack.json lists {path:?}, which the zip does not hold")));
        };
        if l.get("sha256").and_then(Value::as_str) != Some(crate::hash::sha256_hex(b).as_str()) || l.get("size").and_then(Value::as_u64) != Some(b.len() as u64) {
            return Err(refuse(format!("{path} is not the file kiln-pack.json lists")));
        }
    }
    for (name, b) in &files {
        if b.starts_with(b"MZ") || b.starts_with(b"\x7fELF") || b.starts_with(b"#!") || b.contains(&0) || serde_json::from_slice::<Value>(b).is_err() {
            return Err(refuse(format!("{name} is not JSON text")));
        }
    }
    Ok(files)
}

/// Installs a pack's zip (checked by [`check_zip`]) into `<game>/kiln/packs/<id>`: written into a work folder beside it
/// with `installed.json`, then renamed into place (a pack of that id already there is replaced in the same step).
#[cfg(feature = "zip")]
pub fn install_zip(game: &Path, entry: &Entry, data: &[u8], now: &str) -> Result<PathBuf> {
    let files = check_zip(entry, data)?;
    let root = game.join(PACKS_DIR);
    std::fs::create_dir_all(&root).map_err(io(&root, "creating"))?;
    let work = root.join(format!(".tmp-{}-{}", entry.id, std::process::id()));
    let _ = std::fs::remove_dir_all(&work);
    let written = (|| -> Result<()> {
        for (name, b) in &files {
            let p = work.join(name);
            if let Some(d) = p.parent() {
                std::fs::create_dir_all(d).map_err(io(d, "creating"))?;
            }
            std::fs::write(&p, b).map_err(io(&p, "writing"))?;
        }
        let inst = serde_json::json!({ "format": 1, "installed": now, "index": INDEX_URL, "entry": entry.raw });
        let p = work.join(INSTALLED);
        std::fs::write(&p, serde_json::to_vec_pretty(&inst).unwrap_or_default()).map_err(io(&p, "writing"))
    })();
    if let Err(e) = written {
        let _ = std::fs::remove_dir_all(&work);
        return Err(e);
    }
    let dest = root.join(&entry.id);
    let old = root.join(format!(".old-{}-{}", entry.id, std::process::id()));
    let had = dest.exists();
    if had {
        std::fs::rename(&dest, &old).map_err(io(&dest, "replacing")).inspect_err(|_| { let _ = std::fs::remove_dir_all(&work); })?;
    }
    if let Err(e) = std::fs::rename(&work, &dest).map_err(io(&dest, "installing")) {
        if had {
            let _ = std::fs::rename(&old, &dest);
        }
        let _ = std::fs::remove_dir_all(&work);
        return Err(e);
    }
    if had {
        let _ = std::fs::remove_dir_all(&old);
    }
    Ok(dest)
}

/// Reads the index, applies its withdrawals, and installs the newest pack for the exe when the installed Kiln has no
/// verified record of it and that pack is not there yet. Writes `kiln/packs/.sync.json`. An error (no answer, an index
/// that does not read, a download that is not the indexed file) changes nothing that is installed.
#[cfg(feature = "zip")]
pub fn sync(client: &Client, t: &Target, now: &str) -> Result<SyncReport> {
    let mut report = SyncReport { checked: now.to_string(), ..SyncReport::default() };
    if !t.game.join("kiln").is_dir() {
        report.lines.push("Kiln is not in this game folder: no build pack is needed".into());
        return Ok(report);
    }
    let fetched = fetch(client, t, now, &mut report);
    // the engine profiles follow what is installed now, also after a failed download (a withdrawal may have gone first)
    report.lines.extend(land(t.game, t.side, t.sha256, t.kiln));
    match fetched {
        Ok(()) => {
            write_report(t.game, &report);
            Ok(report)
        }
        Err(mut e) => {
            if !report.lines.is_empty() {
                e.message = format!("{} (before it: {})", e.message, report.lines.join("; "));
            }
            Err(e)
        }
    }
}

#[cfg(feature = "zip")]
fn fetch(client: &Client, t: &Target, now: &str, report: &mut SyncReport) -> Result<()> {
    let r = client.send(Request::get(INDEX_URL).header("Accept", "application/json").max_response(MAX_INDEX))?;
    if r.status == 404 {
        // no index on the host (none is published yet): nothing to install or withdraw, and no failure to retry soon;
        // what is installed stays as it is, as after a failed read
        report.lines.push("no build pack index is published yet: nothing to install or withdraw".into());
        return Ok(());
    }
    if r.status != 200 {
        return Err(Error::new(ErrorCode::Network, format!("the build pack index answered {}", r.status)));
    }
    let (index, bad) = parse_index(&r.body)?;
    report.lines.extend(bad.into_iter().map(|b| format!("index: {b} (left out)")));
    apply_withdrawals(t.game, &index, t.kiln, report);
    if crate::direct::known_in_game(t.game, t.side, t.sha256) == Some(true) {
        report.lines.push(format!("Kiln {} has a verified record of this game build: no build pack is needed", t.kiln));
        return Ok(());
    }
    let Some(best) = choose(&index, t.side, t.sha256, t.kiln) else {
        report.lines.push(format!("no build pack for this game build ({} exe {}) and Kiln {} yet", t.side, &t.sha256[..t.sha256.len().min(12)], t.kiln));
        return Ok(());
    };
    let there = installed(t.game).into_iter().any(|p| p.entry.as_ref().is_ok_and(|e| e.id == best.id && e.manifest_sha256 == best.manifest_sha256 && !e.withdrawn));
    if there {
        report.lines.push(format!("build pack {} ({}) is installed for this game build", best.id, best.created));
        report.kept = Some(best.id.clone());
    } else {
        let mut data = Vec::new();
        let r = client.download(Request::get(format!("{BASE_URL}{}", best.file)).max_response(best.size), &mut data)?;
        if r.status != 200 {
            return Err(Error::new(ErrorCode::Network, format!("build pack {} answered {}", best.id, r.status)));
        }
        install_zip(t.game, best, &data, now)?;
        report.lines.push(format!("installed build pack {} ({}) for this game build: Kiln uses it from the next start", best.id, best.created));
        report.installed = Some(best.id.clone());
    }
    Ok(())
}

/// `kiln/packs/.sync.json`, only where a pack was ever installed (the folder is there): a sync that finds nothing to
/// do makes no folder in a game that never had a pack.
fn write_report(game: &Path, report: &SyncReport) {
    if !game.join(PACKS_DIR).is_dir() {
        return;
    }
    let p = game.join(PACKS_DIR).join(SYNC_FILE);
    if let Ok(b) = serde_json::to_vec_pretty(report) {
        let _ = crate::util::write_atomic(&p, &b);
    }
}

/// The last [`sync`]'s report of a game, if any.
pub fn last_sync(game: &Path) -> Option<SyncReport> {
    std::fs::read(game.join(PACKS_DIR).join(SYNC_FILE)).ok().and_then(|b| serde_json::from_slice(&b).ok())
}

/// What the launcher shows of the packs of a game's exe (direct::BuildCheck, server::ServerStatus).
#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PackNote {
    /// The installed pack that stands in for Kiln's data of this exe, as the core would choose it ([`standing_in`]).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub used: Option<String>,
    /// Its manifest's created (UTC).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub created: Option<String>,
    /// Its build record says verified.
    #[serde(default)]
    pub verified: bool,
    /// The packs Kiln withdrew that the last sync removed, with the index's reason.
    #[serde(default)]
    pub removed: Vec<Removed>,
    /// When the index was last read.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub checked: Option<String>,
}

/// "+YYYYMMDD.<git>" (or a version with it) -> "YYYYMMDD".
fn stamp_day(version: &str) -> Option<String> {
    let s = &version[version.find('+')? + 1..];
    let d = s.get(..8)?;
    (d.bytes().all(|b| b.is_ascii_digit()) && s.as_bytes().get(8).is_none_or(|&c| c == b'.')).then(|| d.to_string())
}

/// Whether the files of an installed pack that the core reads for the exe are the ones its manifest lists, as
/// packs.cpp check_pack has them: the record (which must be listed), the side's overlay, the exe's regmap record and
/// the side's engine profiles, each on an allowed path with the listed size and sha256; and none of the last three is
/// there unlisted.
fn files_as_listed(dir: &Path, manifest: &Value, side: &str, sha256: &str) -> bool {
    let record = format!("sigdb/builds/{side}/{sha256}.json");
    let overlay = format!("sigdb/overlay/{side}.json");
    let regmap = format!("regmap/{side}/{sha256}.json");
    let engine = format!("sigdb/engine/{side}/");
    let Some(files) = manifest.get("files").and_then(Value::as_array).filter(|f| f.len() <= MAX_FILES) else { return false };
    let mut listed: Vec<&str> = Vec::new();
    for f in files {
        let Some(path) = f.get("path").and_then(Value::as_str) else { return false };
        if !allowed_path(path) || path == MANIFEST {
            return false;
        }
        listed.push(path);
        if path != record && path != overlay && path != regmap && !path.starts_with(&engine) {
            continue;
        }
        let ok = std::fs::symlink_metadata(dir.join(path)).is_ok_and(|m| m.is_file() && m.len() <= MAX_FILE)
            && std::fs::read(dir.join(path)).is_ok_and(|b| {
                f.get("size").and_then(Value::as_u64) == Some(b.len() as u64)
                    && f.get("sha256").and_then(Value::as_str) == Some(crate::hash::sha256_hex(&b).as_str())
            });
        if !ok {
            return false;
        }
    }
    if !listed.contains(&record.as_str()) {
        return false;
    }
    let unlisted = |rel: &str| !listed.contains(&rel) && std::fs::symlink_metadata(dir.join(rel)).is_ok();
    if unlisted(&overlay) || unlisted(&regmap) {
        return false;
    }
    std::fs::read_dir(dir.join(&engine)).into_iter().flatten().flatten()
        .all(|e| listed.contains(&format!("{engine}{}", e.file_name().to_string_lossy()).as_str()))
}

/// The installed pack the core would use for the exe (native/core/src/packs.cpp select, its overlay load and its
/// one-key-once JSON reading aside): one installed from an index entry that is not withdrawn, for this exe and Kiln
/// `kiln`, whose manifest is the entry's and whose files the core reads are the manifest's ([`files_as_listed`]), with a
/// record of this exe; the newest such. None when this Kiln's own record of the exe is verified (as the core and
/// [`crate::direct::known_in_game`] read it), or is there unverified and the pack was not made on a later day than the
/// Kiln build (`kiln`'s "+YYYYMMDD").
pub fn standing_in(game: &Path, side: &str, sha256: &str, kiln: &str) -> Option<(Entry, bool)> {
    let release = game.join("kiln/sigdb/builds").join(side).join(format!("{sha256}.json"));
    let own = std::fs::read(&release).ok().and_then(|b| serde_json::from_slice::<Value>(&b).ok());
    let names = |v: &Value| v.get("sha256").and_then(Value::as_str) == Some(sha256)
        && v.get("side").is_none_or(|s| s.as_str() == Some(side));
    if own.as_ref().is_some_and(|v| names(v) && v.get("verified").and_then(Value::as_bool) == Some(true)) {
        return None;
    }
    let mut best: Option<(Entry, bool)> = None;
    for p in installed(game) {
        let Ok(e) = p.entry else { continue };
        if e.withdrawn || e.folder_mismatch(&p.folder) || !e.is_for(side, sha256) || !e.fits(kiln) {
            continue;
        }
        let Ok(m) = std::fs::read(p.dir.join(MANIFEST)) else { continue };
        if crate::hash::sha256_hex(&m) != e.manifest_sha256 {
            continue;
        }
        let Ok(manifest) = serde_json::from_slice::<Value>(&m) else { continue };
        if !files_as_listed(&p.dir, &manifest, side, sha256) {
            continue;
        }
        let rel = format!("sigdb/builds/{side}/{sha256}.json");
        let Some(rec) = std::fs::read(p.dir.join(&rel)).ok().and_then(|b| serde_json::from_slice::<Value>(&b).ok()) else { continue };
        if !names(&rec) {
            continue;
        }
        let verified = rec.get("verified").and_then(Value::as_bool) == Some(true);
        if best.as_ref().is_none_or(|(b, _)| (e.created.as_str(), e.id.as_str()) > (b.created.as_str(), b.id.as_str())) {
            best = Some((e, verified));
        }
    }
    let (e, verified) = best?;
    if own.is_some() || release.exists() {
        let later = stamp_day(kiln).is_some_and(|day| e.created.replace('-', "").get(..8).is_some_and(|c| c > day.as_str()));
        if !later {
            return None;
        }
    }
    Some((e, verified))
}

impl Entry {
    fn folder_mismatch(&self, folder: &str) -> bool {
        self.id != folder
    }
}

/// [`PackNote`] of a game's exe: the pack standing in (if any) and the last sync's removals.
pub fn note(game: &Path, side: &str, sha256: &str, kiln: Option<&str>) -> Option<PackNote> {
    let last = last_sync(game);
    let used = kiln.and_then(|k| standing_in(game, side, sha256, k));
    if used.is_none() && last.is_none() {
        return None;
    }
    let (used, created, verified) = match used {
        Some((e, v)) => (Some(e.id), Some(e.created), v),
        None => (None, None, false),
    };
    Some(PackNote { used, created, verified, removed: last.as_ref().map(|l| l.removed.clone()).unwrap_or_default(), checked: last.map(|l| l.checked) })
}

/// Where kiln.engine reads a side's engine profiles (`<ENGINE_DIR>/<side>/`; tools/package/stage.sh lays them there).
pub const ENGINE_DIR: &str = "kiln/sigdb/engine";
/// The bundled ShroudForge runtime's profile catalog; stage.sh overlays the same files at `enshrouded/<side>/`.
pub const SF_PROFILES: &str = "kiln/plugins/shroudforge/profiles";
const LANDED: &str = ".landed.json";
const MAX_CATALOG: usize = 4096;

/// An engine profile a pack put in a catalog (`kiln/packs/.landed.json`). Only these are ever replaced or removed, and
/// only while they hold the bytes the pack wrote.
#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Landed {
    /// From the game folder, '/'-separated.
    pub path: String,
    /// The sha256 of the bytes written: a file that changed since (a Kiln install laid its own there) is no longer the pack's.
    pub sha256: String,
    pub pack: String,
    /// The exe the profile is of.
    pub exe: String,
}

/// The engine profiles packs landed in a game folder.
pub fn landed(game: &Path) -> Vec<Landed> {
    std::fs::read(game.join(PACKS_DIR).join(LANDED)).ok()
        .and_then(|b| serde_json::from_slice::<Value>(&b).ok())
        .filter(|v| v.get("format").and_then(Value::as_u64) == Some(1))
        .and_then(|v| v.get("files").cloned())
        .and_then(|v| serde_json::from_value(v).ok())
        .unwrap_or_default()
}

fn write_landed(game: &Path, files: &[Landed]) -> Result<()> {
    let p = game.join(PACKS_DIR).join(LANDED);
    if files.is_empty() {
        return match std::fs::remove_file(&p) {
            Err(e) if e.kind() != std::io::ErrorKind::NotFound => Err(io(&p, "removing")(e)),
            _ => Ok(()),
        };
    }
    let root = game.join(PACKS_DIR);
    std::fs::create_dir_all(&root).map_err(io(&root, "creating"))?;
    crate::util::write_atomic(&p, &serde_json::to_vec_pretty(&serde_json::json!({ "format": 1, "files": files })).unwrap_or_default())
}

fn exe_name(side: &str) -> &'static str {
    if side == "server" { "enshrouded_server.exe" } else { "enshrouded.exe" }
}

fn file_sha(p: &Path) -> Option<String> {
    let m = std::fs::symlink_metadata(p).ok()?;
    (m.is_file() && m.len() <= MAX_FILE).then(|| std::fs::read(p).ok().map(|b| crate::hash::sha256_hex(&b))).flatten()
}

/// The exe a profile is of, as kiln.engine and ShroudForge match profiles to the running exe: (target, image sha256,
/// image timestamp, image size). None for a file that is no profile, or a beta one (both skip those, as stage.sh does).
fn identity(bytes: &[u8]) -> Option<(String, String, Option<u64>, Option<u64>)> {
    let v: Value = serde_json::from_slice(bytes).ok()?;
    let id = v.get("id")?.as_str()?;
    if id.is_empty() || id.starts_with("beta_") {
        return None;
    }
    let img = v.get("image")?;
    Some((v.get("target")?.as_str()?.to_string(), img.get("sha256")?.as_str()?.to_ascii_lowercase(),
          img.get("timestamp").and_then(Value::as_u64), img.get("size").and_then(Value::as_u64)))
}

/// The profiles in a catalog folder (`deep`: and its subfolders, ShroudForge's mod-profiles aside) that are of the exe
/// `sha256` for `target`, sorted. Any timestamp and size: one exe is one exe. A catalog of more than [`MAX_CATALOG`]
/// entries is not read to the end: the answer is then the folder itself, as if it had a profile of the exe (a pack's is
/// kept aside rather than risk a second one).
fn naming(dir: &Path, deep: bool, target: &str, sha256: &str) -> Vec<PathBuf> {
    let mut out = Vec::new();
    let mut todo = vec![(dir.to_path_buf(), 0usize)];
    let mut seen = 0usize;
    while let Some((d, depth)) = todo.pop() {
        let Ok(rd) = std::fs::read_dir(&d) else { continue };
        for e in rd.flatten() {
            seen += 1;
            if seen > MAX_CATALOG {
                return vec![dir.to_path_buf()];
            }
            let name = e.file_name().to_string_lossy().into_owned();
            let Ok(ft) = e.file_type() else { continue };
            if ft.is_dir() {
                if deep && depth < 4 && name != "mod-profiles" {
                    todo.push((e.path(), depth + 1));
                }
            } else if ft.is_file() && name.ends_with(".json") && !name.starts_with("beta_")
                && e.metadata().is_ok_and(|m| m.len() <= MAX_FILE)
                && let Ok(b) = std::fs::read(e.path())
                && identity(&b).is_some_and(|(t, s, ..)| t == target && s == sha256)
            {
                out.push(e.path());
            }
        }
    }
    out.sort();
    out
}

/// The engine profile of the exe in an installed pack, listed in its manifest with these bytes: (file name, bytes).
fn pack_profile(game: &Path, e: &Entry, side: &str, sha256: &str) -> Option<(String, Vec<u8>)> {
    let dir = game.join(PACKS_DIR).join(&e.id);
    let m: Value = serde_json::from_slice(&std::fs::read(dir.join(MANIFEST)).ok()?).ok()?;
    let prefix = format!("sigdb/engine/{side}/");
    for f in m.get("files")?.as_array()? {
        let Some(path) = f.get("path").and_then(Value::as_str) else { continue };
        let Some(name) = path.strip_prefix(&prefix) else { continue };
        if !allowed_path(path) {
            continue;
        }
        let Ok(b) = std::fs::read(dir.join(path)) else { continue };
        if f.get("sha256").and_then(Value::as_str) != Some(crate::hash::sha256_hex(&b).as_str()) {
            continue;
        }
        let whole = |n: Option<u64>| n.is_some_and(|n| n <= u64::from(u32::MAX));
        if identity(&b).is_some_and(|(t, s, ts, size)| t == exe_name(side) && s == sha256 && whole(ts) && whole(size)) {
            return Some((name.to_string(), b));
        }
    }
    None
}

/// Puts the engine profile of the pack standing in for the exe ([`standing_in`]) where kiln.engine and the bundled
/// ShroudForge runtime read profiles, as tools/package/stage.sh lays them: `kiln/sigdb/engine/<side>/` and, with
/// ShroudForge installed, its catalog's `enshrouded/<side>/`. Never a second profile of an exe: where a catalog has one
/// of the exe already (Kiln's or ShroudForge's own, under any name) the pack's is kept aside there, and a file of the
/// same name that is not the pack's is never replaced. The pack standing in (the newest) replaces an older pack's
/// landing (same or better); when no pack stands in any more (withdrawn, made for another Kiln, Kiln's own verified
/// record, the game updated to another exe) its landings are removed. Only what [`landed`] lists, still with the bytes
/// the pack wrote, is ever replaced or removed. Lines for the log.
pub fn land(game: &Path, side: &str, sha256: &str, kiln: &str) -> Vec<String> {
    let mut lines = Vec::new();
    if side != "server" && side != "client" {
        return lines;
    }
    let want = standing_in(game, side, sha256, kiln)
        .and_then(|(e, _)| pack_profile(game, &e, side, sha256).map(|(name, b)| (e.id, name, b)));
    let mut dests: Vec<(String, bool)> = Vec::new();
    if let Some((_, name, _)) = &want {
        dests.push((format!("{ENGINE_DIR}/{side}/{name}"), false));
        if game.join("kiln/plugins/shroudforge").is_dir() {
            dests.push((format!("{SF_PROFILES}/enshrouded/{side}/{name}"), true));
        }
    }
    let ours = |l: &Landed| file_sha(&game.join(&l.path)).as_deref() == Some(l.sha256.as_str());
    let mut ledger: Vec<Landed> = Vec::new();
    for l in landed(game) {
        if !ours(&l) {
            continue; // changed or gone since: not the pack's any more, left alone
        }
        if l.exe == sha256 && dests.iter().any(|(d, _)| *d == l.path) {
            ledger.push(l);
            continue;
        }
        match std::fs::remove_file(game.join(&l.path)) {
            Ok(()) => lines.push(format!("removed engine profile {} (build pack {}): no pack stands in for it now", l.path, l.pack)),
            Err(e) => {
                lines.push(format!("engine profile {} (build pack {}) could not be removed yet: {e}", l.path, l.pack));
                ledger.push(l);
            }
        }
    }
    if let Some((id, _, bytes)) = &want {
        let sha = crate::hash::sha256_hex(bytes);
        for (rel, deep) in &dests {
            let path = game.join(rel);
            let mine = ledger.iter().position(|l| l.path == *rel);
            let root = if *deep { game.join(SF_PROFILES) } else { path.parent().map(Path::to_path_buf).unwrap_or_default() };
            let catalog = if *deep { "ShroudForge's catalog" } else { "Kiln's engine profiles" };
            let other = naming(&root, *deep, exe_name(side), sha256).into_iter().find(|p| mine.is_none() || *p != path);
            if let Some(o) = other {
                let shown = o.strip_prefix(game).unwrap_or(&o).to_string_lossy().replace('\\', "/");
                if let Some(i) = mine {
                    let l = ledger.remove(i);
                    if let Err(e) = std::fs::remove_file(&path) {
                        lines.push(format!("engine profile {rel} (build pack {}) could not be removed yet: {e}", l.pack));
                        ledger.push(l);
                    }
                }
                if o == root {
                    lines.push(format!("kept aside the engine profile of build pack {id} for {catalog}: {shown} has over {MAX_CATALOG} entries, too many to check for a profile of this exe"));
                } else {
                    lines.push(format!("kept aside the engine profile of build pack {id} for {catalog}: {shown} is this exe's profile there already (a pack never adds a second)"));
                }
                continue;
            }
            if mine.is_none() && std::fs::symlink_metadata(&path).is_ok() {
                lines.push(format!("kept aside the engine profile of build pack {id} for {catalog}: {rel} is there and is not the pack's"));
                continue;
            }
            if let Some(i) = mine.filter(|&i| ledger[i].sha256 == sha) {
                ledger[i].pack = id.clone();
                continue;
            }
            let written = path.parent().map_or(Ok(()), |d| std::fs::create_dir_all(d).map_err(io(d, "creating")))
                .and_then(|()| crate::util::write_atomic(&path, bytes));
            match written {
                Ok(()) => {
                    ledger.retain(|l| l.path != *rel);
                    ledger.push(Landed { path: rel.clone(), sha256: sha.clone(), pack: id.clone(), exe: sha256.to_string() });
                    lines.push(format!("landed the engine profile of build pack {id} in {rel}"));
                }
                Err(e) => lines.push(format!("the engine profile of build pack {id} could not be written to {rel}: {}", e.message)),
            }
        }
    }
    if let Err(e) = write_landed(game, &ledger) {
        lines.push(format!("the list of landed engine profiles could not be written: {}", e.message));
    }
    lines
}

/// Removes every engine profile a pack landed that still holds the bytes the pack wrote: before a Kiln install or
/// uninstall lays or removes its own catalogs (install.rs), so a release never meets a pack's file as a foreign one.
/// [`land`] puts back what still stands in after an install. Lines for the log.
pub fn unland_all(game: &Path) -> Vec<String> {
    let mut lines = Vec::new();
    let mut left = Vec::new();
    for l in landed(game) {
        let p = game.join(&l.path);
        if file_sha(&p).as_deref() != Some(l.sha256.as_str()) {
            continue;
        }
        match std::fs::remove_file(&p) {
            Ok(()) => lines.push(format!("removed engine profile {} of build pack {} before the install", l.path, l.pack)),
            Err(e) => {
                lines.push(format!("engine profile {} of build pack {} could not be removed: {e}", l.path, l.pack));
                left.push(l);
            }
        }
    }
    if let Err(e) = write_landed(game, &left) {
        lines.push(format!("the list of landed engine profiles could not be written: {}", e.message));
    }
    lines
}

/// Removes `kiln/packs` (every installed pack, the sync report and the landing list) when Kiln is uninstalled; call
/// [`unland_all`] first. A packs folder that is a link is only unlinked, never followed (`remove_dir_all`). A warning
/// when it could not be removed (nothing else depends on it: a pack is never used without a Kiln install that fits it).
pub fn remove_all(game: &Path) -> Option<String> {
    let dir = game.join(PACKS_DIR);
    let meta = std::fs::symlink_metadata(&dir).ok()?;
    let gone = if meta.is_file() { std::fs::remove_file(&dir) } else { std::fs::remove_dir_all(&dir) };
    match gone {
        Ok(()) => None,
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => None,
        Err(e) => Some(format!("Kiln's build packs in {} could not be removed: {e}", dir.display())),
    }
}

#[cfg(all(test, feature = "zip"))]
mod tests {
    use super::*;
    use crate::net::fake::{FakeTransport, Reply};
    use crate::net::Method;
    use serde_json::json;
    use std::io::Write;

    const SHA: &str = "5e7e5e7e5e7e5e7e5e7e5e7e5e7e5e7e5e7e5e7e5e7e5e7e5e7e5e7e5e7e5e7e";
    const OTHER: &str = "c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1";
    const KILN: &str = "0.2.0-dev.32.14";
    const NOW: &str = "2026-12-04T10:00:00Z";

    fn scratch(name: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("kiln-buildpacks-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(d.join("kiln/sigdb/builds/server")).unwrap();
        d
    }

    /// A pack as buildpack.py makes it: (zip bytes, index entry).
    fn pack(id: &str, created: &str, kiln: (&str, &str), extra: &[(&str, &[u8])]) -> (Vec<u8>, Value) {
        let record = serde_json::to_vec(&json!({"sha256": SHA, "side": "server", "record": 2, "verified": true, "note": "pack"})).unwrap();
        let regmap = serde_json::to_vec(&json!({"regmap": 1, "side": "server", "exeSha256": SHA, "verified": true, "provenBy": "lab"})).unwrap();
        let mut files: Vec<(String, Vec<u8>)> = vec![(format!("sigdb/builds/server/{SHA}.json"), record), (format!("regmap/server/{SHA}.json"), regmap)];
        for (n, b) in extra {
            files.push((n.to_string(), b.to_vec()));
        }
        let listed: Vec<Value> = files.iter().map(|(n, b)| json!({"path": n, "sha256": crate::hash::sha256_hex(b), "size": b.len()})).collect();
        let manifest = serde_json::to_vec(&json!({"format": 1, "id": id, "created": created, "kiln": {"min": kiln.0, "max": kiln.1},
                                                 "builds": [{"side": "server", "sha256": SHA, "verified": true}], "files": listed})).unwrap();
        let mut buf = std::io::Cursor::new(Vec::new());
        {
            let mut z = zip::ZipWriter::new(&mut buf);
            let o = zip::write::SimpleFileOptions::default().compression_method(zip::CompressionMethod::Deflated);
            for (n, b) in files.iter().chain(std::iter::once(&(MANIFEST.to_string(), manifest.clone()))) {
                z.start_file(n.as_str(), o).unwrap();
                z.write_all(b).unwrap();
            }
            z.finish().unwrap();
        }
        let data = buf.into_inner();
        let entry = json!({"id": id, "file": format!("{id}.zip"), "sha256": crate::hash::sha256_hex(&data), "size": data.len(),
                           "manifest_sha256": crate::hash::sha256_hex(&manifest), "created": created, "kiln": {"min": kiln.0, "max": kiln.1},
                           "builds": [{"side": "server", "sha256": SHA}], "withdrawn": false});
        (data, entry)
    }

    fn index(entries: &[&Value]) -> String {
        json!({"format": 1, "updated": NOW, "packs": entries}).to_string()
    }

    fn run(t: &FakeTransport, game: &Path) -> Result<SyncReport> {
        let client = Client::new(policy(), t, "kiln/0.2.0-test");
        sync(&client, &Target { game, side: "server", sha256: SHA, kiln: KILN }, NOW)
    }

    #[test]
    fn installs_the_newest_pack_for_the_exe_and_keeps_it() {
        let game = scratch("install");
        let (old, e_old) = pack("p-old", "2026-12-03T09:00:00Z", (KILN, KILN), &[]);
        let (new, e_new) = pack("p-new", "2026-12-04T09:00:00Z", (KILN, KILN), &[]);
        let (_, mut e_other) = pack("p-other", "2026-12-05T09:00:00Z", (KILN, KILN), &[]);
        e_other["builds"] = json!([{"side": "server", "sha256": OTHER}]);
        let (_, e_later_kiln) = pack("p-later-kiln", "2026-12-06T09:00:00Z", ("0.2.0-dev.32.15", "0.2.0-dev.32.15"), &[]);
        let t = FakeTransport::new();
        t.reply(Method::Get, INDEX_URL, Reply::json(200, &index(&[&e_old, &e_new, &e_other, &e_later_kiln])));
        t.reply(Method::Get, &format!("{BASE_URL}p-new.zip"), Reply::bytes(200, &new));
        let r = run(&t, &game).unwrap();
        assert_eq!(r.installed.as_deref(), Some("p-new"), "{:?}", r.lines);
        let dir = game.join("kiln/packs/p-new");
        assert!(dir.join(format!("sigdb/builds/server/{SHA}.json")).is_file() && dir.join(MANIFEST).is_file());
        let inst: Value = serde_json::from_slice(&std::fs::read(dir.join(INSTALLED)).unwrap()).unwrap();
        assert_eq!(inst["entry"], e_new, "installed.json keeps the entry whole (the core reads it)");
        assert_eq!(inst["format"], 1);
        assert!(t.unexpected().is_empty() && t.unused().is_empty(), "{:?} {:?}", t.unexpected(), t.unused());
        // every request went to frostdev.io and named nobody
        for s in t.sent() {
            assert_eq!(s.host, HOST);
            assert!(s.header("authorization").is_none() && s.header("cookie").is_none());
        }
        // the launcher sees it standing in (no own record of the exe in this Kiln)
        let (e, verified) = standing_in(&game, "server", SHA, KILN).unwrap();
        assert!(e.id == "p-new" && verified);
        // the next sync keeps it without a download
        let t2 = FakeTransport::new();
        t2.reply(Method::Get, INDEX_URL, Reply::json(200, &index(&[&e_old, &e_new])));
        let r2 = run(&t2, &game).unwrap();
        assert_eq!(r2.kept.as_deref(), Some("p-new"));
        assert_eq!(t2.sent().len(), 1, "the index only");
        let _ = old;
        let _ = std::fs::remove_dir_all(&game);
    }

    #[test]
    fn a_verified_own_record_needs_no_pack() {
        let game = scratch("known");
        std::fs::write(game.join(format!("kiln/sigdb/builds/server/{SHA}.json")), json!({"sha256": SHA, "verified": true}).to_string()).unwrap();
        let (_, e) = pack("p", "2026-12-04T09:00:00Z", (KILN, KILN), &[]);
        let t = FakeTransport::new();
        t.reply(Method::Get, INDEX_URL, Reply::json(200, &index(&[&e])));
        let r = run(&t, &game).unwrap();
        assert!(r.installed.is_none() && r.lines.iter().any(|l| l.contains("no build pack is needed")), "{:?}", r.lines);
        assert_eq!(t.sent().len(), 1);
        let _ = std::fs::remove_dir_all(&game);
    }

    #[test]
    fn no_index_published_yet_is_quiet_and_changes_nothing() {
        // today's state: frostdev.io has no index. One line, no error (no retry storm), no folder made in the game
        let game = scratch("no-index");
        let t = FakeTransport::new();
        t.reply(Method::Get, INDEX_URL, Reply::status(404));
        let r = run(&t, &game).unwrap();
        assert!(r.lines.iter().any(|l| l.contains("no build pack index is published yet")), "{:?}", r.lines);
        assert!(r.installed.is_none() && r.removed.is_empty());
        assert!(!game.join(PACKS_DIR).exists(), "no kiln/packs for a read that found nothing");
        assert_eq!(t.sent().len(), 1, "the index only");
        // with a pack installed, a missing index withdraws nothing: the pack keeps standing in
        let (data, e) = pack("p", "2026-12-04T09:00:00Z", (KILN, KILN), &[]);
        install_zip(&game, &entry(&e).unwrap(), &data, NOW).unwrap();
        let t = FakeTransport::new();
        t.reply(Method::Get, INDEX_URL, Reply::status(404));
        run(&t, &game).unwrap();
        assert!(standing_in(&game, "server", SHA, KILN).is_some());
        // any other answer is an error (the caller tries again later), and changes nothing either
        let t = FakeTransport::new();
        t.reply(Method::Get, INDEX_URL, Reply::status(503));
        assert!(run(&t, &game).unwrap_err().message.contains("503"));
        assert!(standing_in(&game, "server", SHA, KILN).is_some());
        let _ = std::fs::remove_dir_all(&game);
    }

    #[test]
    fn a_pack_whose_files_are_not_the_manifests_does_not_stand_in() {
        // the launcher's view follows the core's check_pack: a file the core reads that changed, or one the manifest
        // does not list, and the pack is not used (nor its engine profile landed)
        let regmap = format!("regmap/server/{SHA}.json");
        let cases: [(&str, &dyn Fn(&Path)); 4] = [
            ("record changed", &|d: &Path| std::fs::write(d.join(format!("sigdb/builds/server/{SHA}.json")),
                json!({"sha256": SHA, "side": "server", "record": 2, "verified": true, "note": "edited by hand"}).to_string()).unwrap()),
            ("regmap changed", &|d: &Path| std::fs::write(d.join(&regmap), b"{}").unwrap()),
            ("unlisted overlay", &|d: &Path| {
                std::fs::create_dir_all(d.join("sigdb/overlay")).unwrap();
                std::fs::write(d.join("sigdb/overlay/server.json"), b"{}").unwrap()
            }),
            ("unlisted engine profile", &|d: &Path| {
                std::fs::create_dir_all(d.join("sigdb/engine/server")).unwrap();
                std::fs::write(d.join("sigdb/engine/server/1.json"), b"{}").unwrap()
            }),
        ];
        for (what, spoil) in cases {
            let game = scratch("spoiled");
            let (data, e) = pack("p", "2026-12-04T09:00:00Z", (KILN, KILN), &[]);
            install_zip(&game, &entry(&e).unwrap(), &data, NOW).unwrap();
            assert!(standing_in(&game, "server", SHA, KILN).is_some(), "{what}: as installed");
            spoil(&game.join("kiln/packs/p"));
            assert!(standing_in(&game, "server", SHA, KILN).is_none(), "{what}");
            let _ = std::fs::remove_dir_all(&game);
        }
    }

    #[test]
    fn withdrawn_packs_and_packs_of_another_kiln_are_removed() {
        let game = scratch("withdraw");
        let (a, ea) = pack("p-a", "2026-12-04T09:00:00Z", (KILN, KILN), &[]);
        let (b, eb) = pack("p-b", "2026-12-04T08:00:00Z", ("0.2.0-dev.32.13", "0.2.0-dev.32.13"), &[]);
        install_zip(&game, &entry(&ea).unwrap(), &a, NOW).unwrap();
        install_zip(&game, &entry(&eb).unwrap(), &b, NOW).unwrap();
        let mut wa = ea.clone();
        wa["withdrawn"] = json!(true);
        wa["reason"] = json!("it held a wrong record");
        let t = FakeTransport::new();
        t.reply(Method::Get, INDEX_URL, Reply::json(200, &index(&[&wa, &eb])));
        let r = run(&t, &game).unwrap();
        assert!(!game.join("kiln/packs/p-a").exists() && !game.join("kiln/packs/p-b").exists());
        // players are shown the withdrawal with the index's reason; a pack of another Kiln (the normal end of a pack
        // after a Kiln update) is a log line only
        assert_eq!(r.removed, vec![Removed { id: "p-a".into(), reason: "it held a wrong record".into() }], "{:?}", r.lines);
        assert!(r.lines.iter().any(|l| l.contains("p-b") && l.contains("made for Kiln")), "{:?}", r.lines);
        assert!(r.installed.is_none(), "a withdrawn pack is never installed again");
        let n = note(&game, "server", SHA, Some(KILN)).unwrap();
        assert!(n.used.is_none() && n.removed.len() == 1 && n.checked.as_deref() == Some(NOW), "{n:?}");
        let _ = std::fs::remove_dir_all(&game);
    }

    #[test]
    fn a_download_that_is_not_the_indexed_file_installs_nothing() {
        let game = scratch("tampered");
        let (data, e) = pack("p", "2026-12-04T09:00:00Z", (KILN, KILN), &[]);
        let mut bad = data.clone();
        let last = bad.len() - 30;
        bad[last] ^= 1;
        let t = FakeTransport::new();
        t.reply(Method::Get, INDEX_URL, Reply::json(200, &index(&[&e])));
        t.reply(Method::Get, &format!("{BASE_URL}p.zip"), Reply::bytes(200, &bad));
        let err = run(&t, &game).unwrap_err();
        assert!(err.message.contains("not the file the index lists"), "{}", err.message);
        assert!(!game.join("kiln/packs/p").exists());
        // longer than the entry says: refused by the transport's bound before anything is kept
        let mut long = data.clone();
        long.push(0);
        let t = FakeTransport::new();
        t.reply(Method::Get, INDEX_URL, Reply::json(200, &index(&[&e])));
        t.reply(Method::Get, &format!("{BASE_URL}p.zip"), Reply::bytes(200, &long));
        assert!(run(&t, &game).is_err() && !game.join("kiln/packs/p").exists());
        // no answer: nothing changes, an error comes back
        let t = FakeTransport::new();
        t.reply(Method::Get, INDEX_URL, Reply::NotSent);
        assert!(run(&t, &game).is_err());
        let _ = std::fs::remove_dir_all(&game);
    }

    #[test]
    fn a_zip_with_anything_but_listed_json_is_refused() {
        let other_types = format!("sigdb/types/server/{OTHER}.json");
        for (name, bytes) in [("kiln/services/kiln-x.dll", &b"MZ"[..]), ("../evil.json", &b"{}"[..]), (other_types.as_str(), &b"{}"[..])] {
            let (data, e) = pack("p", "2026-12-04T09:00:00Z", (KILN, KILN), &[(name, bytes)]);
            assert!(check_zip(&entry(&e).unwrap(), &data).is_err(), "{name}");
        }
        // a listed file that is not JSON text
        let types = format!("sigdb/types/server/{SHA}.json");
        let (data, e) = pack("p", "2026-12-04T09:00:00Z", (KILN, KILN), &[(types.as_str(), &b"MZ\x90\x00"[..])]);
        assert!(check_zip(&entry(&e).unwrap(), &data).unwrap_err().message.contains("not JSON text"));
        // an entry whose manifest sha256 is not the zip's
        let (data, mut e) = pack("p", "2026-12-04T09:00:00Z", (KILN, KILN), &[]);
        e["manifest_sha256"] = json!("0".repeat(64));
        assert!(check_zip(&entry(&e).unwrap(), &data).is_err());
    }

    #[test]
    fn index_entries_that_break_the_rules_are_left_out() {
        let (_, good) = pack("p", "2026-12-04T09:00:00Z", (KILN, KILN), &[]);
        let mut no_reason = good.clone();
        no_reason["id"] = json!("q");
        no_reason["file"] = json!("q.zip");
        no_reason["withdrawn"] = json!(true);
        let mut bad_file = good.clone();
        bad_file["id"] = json!("r");
        let (list, bad) = parse_index(index(&[&good, &no_reason, &bad_file, &good]).as_bytes()).unwrap();
        assert!(list.is_empty(), "an id listed twice: neither is used");
        assert_eq!(bad.len(), 3, "{bad:?}");
        assert!(parse_index(br#"{"format": 2, "packs": []}"#).is_err());
        for p in ["kiln-pack.json", "sigdb/overlay/server.json", "sigdb/engine/client/12345678.json", &format!("regmap/server/{SHA}.json")] {
            assert!(allowed_path(p), "{p}");
        }
        for p in ["sigdb/overlay/both.json", "sigdb/engine/server/0123.json", "regmap/common/items.json", "sigdb/builds/server/x.json", "a/../kiln-pack.json"] {
            assert!(!allowed_path(p), "{p}");
        }
    }

    #[test]
    fn an_unverified_own_record_yields_only_to_a_pack_of_a_later_day() {
        let game = scratch("precedence");
        let (data, e) = pack("p", "2026-12-04T09:00:00Z", (KILN, KILN), &[]);
        install_zip(&game, &entry(&e).unwrap(), &data, NOW).unwrap();
        std::fs::write(game.join(format!("kiln/sigdb/builds/server/{SHA}.json")), json!({"sha256": SHA, "verified": false}).to_string()).unwrap();
        assert!(standing_in(&game, "server", SHA, "0.2.0-dev.32.14+20261203.8bfea76").is_some(), "made a day after the build");
        assert!(standing_in(&game, "server", SHA, "0.2.0-dev.32.14+20261204.8bfea76").is_none(), "the same day: the release's");
        assert!(standing_in(&game, "server", SHA, KILN).is_none(), "no build date: the release's");
        std::fs::write(game.join(format!("kiln/sigdb/builds/server/{SHA}.json")), json!({"sha256": SHA, "verified": true}).to_string()).unwrap();
        assert!(standing_in(&game, "server", SHA, "0.2.0-dev.32.14+20261203.8bfea76").is_none(), "a verified own record always wins");
        let _ = std::fs::remove_dir_all(&game);
    }

    /// An engine profile as kiln.engine and ShroudForge match it (target, image sha256, timestamp, size).
    fn profile(sha: &str, id: &str) -> Vec<u8> {
        serde_json::to_vec_pretty(&json!({"schemaVersion": 2, "id": id, "target": "enshrouded_server.exe",
            "image": {"sha256": sha, "timestamp": 1764000000u64, "size": 60000000u64}, "provenance": {"status": "read-validated"}})).unwrap()
    }

    /// The files under `dir` (recursive) whose profile names `sha`.
    fn profiles_of(dir: &Path, sha: &str) -> Vec<PathBuf> {
        let mut out = Vec::new();
        let mut todo = vec![dir.to_path_buf()];
        while let Some(d) = todo.pop() {
            for e in std::fs::read_dir(&d).into_iter().flatten().flatten() {
                let p = e.path();
                if p.is_dir() {
                    todo.push(p);
                } else if std::fs::read(&p).ok().and_then(|b| serde_json::from_slice::<Value>(&b).ok())
                    .is_some_and(|v| v["image"]["sha256"] == sha) {
                    out.push(p);
                }
            }
        }
        out.sort();
        out
    }

    #[test]
    fn engine_profiles_land_once_where_stage_sh_puts_them_and_go_with_the_pack() {
        let game = scratch("engine");
        let engine = game.join("kiln/sigdb/engine/server");
        let sf = game.join("kiln/plugins/shroudforge/profiles");
        std::fs::create_dir_all(&engine).unwrap();
        std::fs::create_dir_all(sf.join("enshrouded/server")).unwrap();
        // what Kiln shipped: another exe's profile in both catalogs
        std::fs::write(engine.join("26430253.json"), profile(OTHER, "kiln-26430253")).unwrap();
        std::fs::write(sf.join("enshrouded/server/26430253.json"), profile(OTHER, "kiln-26430253")).unwrap();
        let name = "sigdb/engine/server/12345679.json";
        let (a, ea) = pack("p-a", "2026-12-04T09:00:00Z", (KILN, KILN), &[(name, &profile(SHA, "a"))]);
        let t = FakeTransport::new();
        t.reply(Method::Get, INDEX_URL, Reply::json(200, &index(&[&ea])));
        t.reply(Method::Get, &format!("{BASE_URL}p-a.zip"), Reply::bytes(200, &a));
        let r = run(&t, &game).unwrap();
        assert_eq!(r.installed.as_deref(), Some("p-a"), "{:?}", r.lines);
        // landed in kiln/sigdb/engine/<side> and the ShroudForge overlay, as stage.sh lays them; one file per exe
        assert_eq!(profiles_of(&engine, SHA), vec![engine.join("12345679.json")], "{:?}", r.lines);
        assert_eq!(profiles_of(&sf, SHA), vec![sf.join("enshrouded/server/12345679.json")]);
        assert_eq!(std::fs::read(engine.join("12345679.json")).unwrap(), profile(SHA, "a"));
        assert_eq!(landed(&game).len(), 2);

        // a newer pack: its profile replaces the older pack's (same or better), never beside it
        let (b, eb) = pack("p-b", "2026-12-05T09:00:00Z", (KILN, KILN), &[(name, &profile(SHA, "b"))]);
        let t = FakeTransport::new();
        t.reply(Method::Get, INDEX_URL, Reply::json(200, &index(&[&ea, &eb])));
        t.reply(Method::Get, &format!("{BASE_URL}p-b.zip"), Reply::bytes(200, &b));
        let r = run(&t, &game).unwrap();
        assert_eq!(r.installed.as_deref(), Some("p-b"), "{:?}", r.lines);
        assert_eq!(profiles_of(&engine, SHA).len(), 1);
        assert_eq!(profiles_of(&sf, SHA).len(), 1);
        assert_eq!(std::fs::read(sf.join("enshrouded/server/12345679.json")).unwrap(), profile(SHA, "b"));

        // ShroudForge has its own profile of this exe under another name: the pack's comes out of SF's catalog (never
        // two), and stays in Kiln's, which has none of its own
        std::fs::write(sf.join("enshrouded/server/sf-own.json"), profile(SHA, "sf")).unwrap();
        let t = FakeTransport::new();
        t.reply(Method::Get, INDEX_URL, Reply::json(200, &index(&[&ea, &eb])));
        let r = run(&t, &game).unwrap();
        assert_eq!(profiles_of(&sf, SHA), vec![sf.join("enshrouded/server/sf-own.json")], "{:?}", r.lines);
        assert!(r.lines.iter().any(|l| l.contains("kept aside") && l.contains("sf-own.json")), "{:?}", r.lines);
        assert_eq!(profiles_of(&engine, SHA), vec![engine.join("12345679.json")]);

        // withdrawn: the pack's files go, Kiln's and ShroudForge's own stay
        let mut wb = eb.clone();
        wb["withdrawn"] = json!(true);
        wb["reason"] = json!("a wrong profile");
        let mut wa = ea.clone();
        wa["withdrawn"] = json!(true);
        wa["reason"] = json!("replaced by p-b");
        let t = FakeTransport::new();
        t.reply(Method::Get, INDEX_URL, Reply::json(200, &index(&[&wa, &wb])));
        let r = run(&t, &game).unwrap();
        assert!(profiles_of(&engine, SHA).is_empty(), "{:?}", r.lines);
        assert_eq!(profiles_of(&sf, SHA), vec![sf.join("enshrouded/server/sf-own.json")]);
        assert!(engine.join("26430253.json").is_file() && sf.join("enshrouded/server/26430253.json").is_file());
        assert!(landed(&game).is_empty());
        let _ = std::fs::remove_dir_all(&game);
    }

    #[test]
    fn a_catalog_too_big_to_read_through_gets_no_pack_profile() {
        // over MAX_CATALOG entries Kiln can't tell whether the exe has a profile there: the pack's is kept aside
        let game = scratch("engine-big");
        let engine = game.join("kiln/sigdb/engine/server");
        std::fs::create_dir_all(&engine).unwrap();
        for i in 0..=MAX_CATALOG {
            std::fs::write(engine.join(format!("x{i}.txt")), b"").unwrap();
        }
        let (a, ea) = pack("p-a", "2026-12-04T09:00:00Z", (KILN, KILN), &[("sigdb/engine/server/12345679.json", &profile(SHA, "a"))]);
        install_zip(&game, &entry(&ea).unwrap(), &a, NOW).unwrap();
        let lines = land(&game, "server", SHA, KILN);
        assert!(!engine.join("12345679.json").exists() && landed(&game).is_empty(), "{lines:?}");
        assert!(lines.iter().any(|l| l.contains("kept aside")), "{lines:?}");
        let _ = std::fs::remove_dir_all(&game);
    }

    #[test]
    fn a_profile_kiln_has_is_never_replaced_or_doubled() {
        let game = scratch("engine-own");
        let engine = game.join("kiln/sigdb/engine/server");
        std::fs::create_dir_all(&engine).unwrap();
        let name = "sigdb/engine/server/12345679.json";
        let (a, ea) = pack("p-a", "2026-12-04T09:00:00Z", (KILN, KILN), &[(name, &profile(SHA, "a"))]);
        // the file name the pack uses holds another exe's profile: not replaced
        std::fs::write(engine.join("12345679.json"), profile(OTHER, "x")).unwrap();
        let t = FakeTransport::new();
        t.reply(Method::Get, INDEX_URL, Reply::json(200, &index(&[&ea])));
        t.reply(Method::Get, &format!("{BASE_URL}p-a.zip"), Reply::bytes(200, &a));
        let r = run(&t, &game).unwrap();
        assert_eq!(r.installed.as_deref(), Some("p-a"));
        assert_eq!(std::fs::read(engine.join("12345679.json")).unwrap(), profile(OTHER, "x"), "{:?}", r.lines);
        assert!(r.lines.iter().any(|l| l.contains("kept aside")), "{:?}", r.lines);
        assert!(landed(&game).is_empty());
        // Kiln's own profile of the exe (any name): the pack's is kept aside
        std::fs::remove_file(engine.join("12345679.json")).unwrap();
        std::fs::write(engine.join("kiln-own.json"), profile(SHA, "kiln")).unwrap();
        let t = FakeTransport::new();
        t.reply(Method::Get, INDEX_URL, Reply::json(200, &index(&[&ea])));
        let r = run(&t, &game).unwrap();
        assert_eq!(profiles_of(&engine, SHA), vec![engine.join("kiln-own.json")], "{:?}", r.lines);
        // landed, then a Kiln install lays its own file on the same path: unland_all leaves Kiln's file alone
        std::fs::remove_file(engine.join("kiln-own.json")).unwrap();
        assert!(land(&game, "server", SHA, KILN).iter().any(|l| l.contains("landed")));
        assert_eq!(landed(&game).len(), 1);
        std::fs::write(engine.join("12345679.json"), profile(SHA, "release")).unwrap();
        unland_all(&game);
        assert_eq!(std::fs::read(engine.join("12345679.json")).unwrap(), profile(SHA, "release"));
        assert!(landed(&game).is_empty());
        // ... and removes the pack's own landing when it is still the pack's
        assert!(land(&game, "server", SHA, KILN).iter().any(|l| l.contains("kept aside")), "Kiln's file is there");
        std::fs::remove_file(engine.join("12345679.json")).unwrap();
        land(&game, "server", SHA, KILN);
        assert!(engine.join("12345679.json").is_file());
        unland_all(&game);
        assert!(!engine.join("12345679.json").exists());
        // a verified own record: the pack no longer stands in, nothing of it stays landed
        land(&game, "server", SHA, KILN);
        std::fs::write(game.join(format!("kiln/sigdb/builds/server/{SHA}.json")), json!({"sha256": SHA, "verified": true}).to_string()).unwrap();
        land(&game, "server", SHA, KILN);
        assert!(!engine.join("12345679.json").exists() && landed(&game).is_empty());
        let _ = std::fs::remove_dir_all(&game);
    }
}
