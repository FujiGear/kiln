//! Read-only .kiln mods, distinct from Crucible's .kilnpack modpacks. Library metadata lives beside the original
//! package, never inside it. Only the manifest and display icons are mirrored; code and baked content stay zipped.
use crate::{Error, ErrorCode, Result};
use std::path::Path;

pub const EXTENSION: &str = "kiln";
pub const MIME: &str = "application/vnd.kiln.mod+zip";
pub const LIBRARY_FILE: &str = "mod.kiln";

pub fn is_package(path: &Path) -> bool {
    path.extension().is_some_and(|e| e.eq_ignore_ascii_case(EXTENSION))
}

#[cfg(feature = "zip")]
fn archive(path: &Path) -> Result<zip::ZipArchive<std::fs::File>> {
    use std::io::Read;
    let mut zip = zip::ZipArchive::new(std::fs::File::open(path)?).map_err(zip_error)?;
    if zip.has_duplicate_names() || zip.has_overlapping_entries().map_err(zip_error)? {
        return Err(Error::invalid("duplicate or overlapping .kiln entries"));
    }
    let mut names = std::collections::HashSet::new();
    let mut total = 0u64;
    for i in 0..zip.len() {
        let mut entry = zip.by_index(i).map_err(zip_error)?; // encrypted / unsupported entries refuse here
        let name = entry.name().map_err(zip_error)?.into_owned();
        let rel = name.trim_end_matches('/');
        crate::bundle::safe_rel_path(rel)?;
        if name.contains('\\') || rel.split('/').any(|p| p.is_empty() || p == "." || p == "..")
            || entry.is_symlink() || !names.insert(rel.to_lowercase())
            || !matches!(entry.compression(), zip::CompressionMethod::Stored | zip::CompressionMethod::Deflated)
        {
            return Err(Error::invalid(format!("unsafe or duplicate .kiln entry: {name}")));
        }
        let declared = entry.size();
        total = total.checked_add(declared).ok_or_else(|| Error::invalid(".kiln declared size overflow"))?;
        // No policy caps: the declared size is the bound, not an arbitrary byte/entry limit. Reading through EOF also
        // checks the CRC. One extra byte detects dishonest sizes without inflating an unbounded stream.
        let actual = std::io::copy(&mut entry.by_ref().take(declared.saturating_add(1)), &mut std::io::sink())?;
        if actual != declared { return Err(Error::invalid(format!(".kiln entry size mismatch: {name}"))); }
    }
    Ok(zip)
}

#[cfg(feature = "zip")]
fn zip_error(e: zip::result::ZipError) -> Error { Error::new(ErrorCode::Parse, format!(".kiln: {e}")) }

/// Integrity check used before the import's legacy folder/zip policy limits. Packages have their own declared bounds.
#[cfg(feature = "zip")]
pub fn validate(path: &Path) -> Result<()> { archive(path).map(|_| ()) }
#[cfg(not(feature = "zip"))]
pub fn validate(_: &Path) -> Result<()> { Err(Error::new(ErrorCode::Unsupported, ".kiln needs zip support")) }

/// Prepare an internal Library folder, without unpacking executable code or content. The ordinary Library import
/// keeps its update, profile, rollback, icon and list behavior; profile rendering points the host at mod.kiln.
#[cfg(feature = "zip")]
pub fn stage(path: &Path, parent: &Path) -> Result<crate::library::TempDir> {
    use std::io::Read;
    let tmp = crate::library::TempDir::new(parent, "kiln-mod-package")?;
    std::fs::copy(path, tmp.path().join(LIBRARY_FILE))?;
    let mut zip = archive(&tmp.path().join(LIBRARY_FILE))?;
    let mut manifest = String::new();
    zip.by_name(crate::manifest::KILN_MANIFEST).map_err(zip_error)?.read_to_string(&mut manifest)?;
    let parsed = crate::manifest::parse_kiln(&manifest)?;
    std::fs::write(tmp.path().join(crate::manifest::KILN_MANIFEST), manifest)?;
    for name in parsed.icon.as_deref().into_iter().chain(Some(crate::mod_icons::CONVENTION)) {
        if let Ok(mut entry) = zip.by_name(name) {
            if entry.size() > crate::mod_icons::MAX_BYTES { continue; }
            let target = tmp.path().join(name);
            std::fs::create_dir_all(target.parent().unwrap())?;
            std::io::copy(&mut entry, &mut std::fs::File::create(target)?)?;
        }
    }
    Ok(tmp)
}
#[cfg(not(feature = "zip"))]
pub fn stage(_: &Path, _: &Path) -> Result<crate::library::TempDir> {
    Err(Error::new(ErrorCode::Unsupported, ".kiln needs zip support"))
}

/// Import a single immutable mod package. Library updates select another package atomically through the profile;
/// neither that selection nor replacing its game-side copy touches config/ or data/.
pub(crate) fn import(dirs: &crate::paths::DataDirs, path: &Path, source: &crate::library::ImportSource,
    report: &mut crate::library::ImportReport) -> Result<()> {
    let tmp = stage(path, &dirs.library())?;
    let m = crate::manifest::read_kiln(tmp.path())?;
    let rec = crate::library::ImportRecord {
        format: 1, kind: crate::manifest::ModKind::Kiln, id: m.id, name: Some(m.name), version: m.version,
        hash: crate::hash::mod_identity(tmp.path())?, imported: crate::util::now_rfc3339(), source: Some(source.clone()),
        size: std::fs::metadata(tmp.path().join(LIBRARY_FILE))?.len(), side: Some(m.side), clients: Some(m.clients),
        file: Some(LIBRARY_FILE.into()), manifest_id: None, game_folder: None, loader_part: None,
    };
    crate::library::commit_folder(dirs, tmp.path(), rec, report)
}

/// The Mods page keeps both rows and explains why a development folder takes precedence over a package of its id.
pub(crate) fn mark_folder_conflicts(mods: &mut [crate::found::FoundMod]) {
    let folders: std::collections::HashSet<_> = mods.iter()
        .filter(|m| m.kind == Some(crate::manifest::ModKind::Kiln) && !is_package(Path::new(&m.path)))
        .filter_map(|m| m.id.clone()).collect();
    for m in mods.iter_mut().filter(|m| is_package(Path::new(&m.path))) {
        if m.id.as_ref().is_some_and(|id| folders.contains(id)) {
            m.state = crate::found::FoundState::Off;
            m.via = None;
            m.fix = None;
            m.reason = "package-folder-conflict".into(); // localized by the launcher, not a runtime refusal
        }
    }
}

/// Keep `kiln publish --project` working with KilnPack's one-package release zip. Audit the package's contents with
/// the existing publishing policy too: wrapping files must not hide secrets or game-derived output from that audit.
#[cfg(feature = "zip")]
pub(crate) fn audit_release<R: std::io::Read + std::io::Seek>(zip: &mut zip::ZipArchive<R>,
    input: &crate::publish::artifact::AuditInput<'_>) -> Result<crate::publish::artifact::AuditReport> {
    use std::io::Read;
    use crate::publish::{artifact, policy};
    let temp = crate::library::TempDir::new(&std::env::temp_dir(), "kiln-release-audit")?;
    let package = temp.path().join(LIBRARY_FILE);
    let mut member = zip.by_index(0).map_err(zip_error)?;
    let declared = member.size();
    if declared > policy::MAX_ZIP_BYTES { return Err(policy::Refusal::new("too-large", None, "the packaged mod is too large to publish").into()); }
    let size = std::io::copy(&mut member.by_ref().take(declared.saturating_add(1)), &mut std::fs::File::create(&package)?)?;
    if size != declared { return Err(Error::invalid(".kiln release member size mismatch")); }
    let _mod = stage(&package, temp.path())?; // requires the managed kiln.mod.json too: no native .kiln packages
    let normalized = temp.path().join("audit.zip");
    if !artifact::normalize_root(&package, &normalized)? { return Err(Error::invalid(".kiln needs kiln.mod.json at its root")); }
    artifact::audit(&normalized, input)
}
