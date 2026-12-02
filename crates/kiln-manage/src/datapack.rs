//! Data-only packs sent from the web generator. The link carries both JSON files and never fetches files.

use crate::library::TempDir;
use crate::lint::{LintOptions, Severity, codes, lint_isolated, lint_paths};
use crate::manifest::parse_kiln;
use crate::{Error, ErrorCode, Result};
use base64::{Engine, engine::general_purpose::URL_SAFE_NO_PAD};
use flate2::bufread::GzDecoder;
use serde::{Deserialize, Serialize};
use serde_json::{Map, Value};
use std::io::Read;
use std::path::Path;

const PREFIX: &str = "kiln://datapack/v1/";
pub const MAX_LINK_BYTES: usize = 8192;
const MAX_PAYLOAD_BYTES: usize = 512 * 1024;
// Deflate can approach 1032:1. Keep the absolute 512 KiB bound as well; do not reject ordinary generated packs.
const MAX_COMPRESSION_RATIO: usize = 1032;
const MAX_JSON_DEPTH: usize = 64;
const MAX_JSON_NODES: usize = 16_384;

/// Link IDs become directory components on Windows too, even when this launcher runs on Unix.
pub(crate) fn validate_id(id: &str) -> Result<()> {
    let device = id.split('.').next().unwrap_or_default();
    let reserved = matches!(device, "con" | "prn" | "aux" | "nul")
        || device.strip_prefix("com").or_else(|| device.strip_prefix("lpt"))
            .is_some_and(|n| n.len() == 1 && matches!(n.as_bytes()[0], b'1'..=b'9'));
    if !crate::manifest::is_mod_id(id) || id.chars().any(char::is_control)
        || crate::bundle::windows_would_rename(id) || reserved
    {
        return Err(Error::invalid("Choose a mod ID that is a safe folder name on Windows and Linux."));
    }
    Ok(())
}

fn bounded_json(value: &Value) -> Result<()> {
    let mut pending = vec![(value, 1)];
    let mut nodes = 0;
    while let Some((v, depth)) = pending.pop() {
        nodes += 1;
        if depth > MAX_JSON_DEPTH || nodes > MAX_JSON_NODES {
            return Err(Error::invalid("The data pack JSON is too deeply nested or has too many values."));
        }
        match v {
            Value::Object(m) => pending.extend(m.values().map(|v| (v, depth + 1))),
            Value::Array(a) => pending.extend(a.iter().map(|v| (v, depth + 1))),
            _ => {}
        }
        if pending.len() + nodes > MAX_JSON_NODES {
            return Err(Error::invalid("The data pack JSON has too many values."));
        }
    }
    Ok(())
}

fn validate_text(name: &str, text: &str) -> Result<()> {
    let report = lint_isolated(name, text, &LintOptions { no_catalog: true, ..Default::default() });
    if let Some(error) = report.diagnostics.iter().find(|d| d.severity == Severity::Error
        || matches!(d.code.as_str(), codes::DUPLICATE_KEY | codes::UNKNOWN_KEY))
    {
        return Err(Error::invalid(format!("Kiln could not validate this data pack. {}", error.message)));
    }
    Ok(())
}

fn payload(url: &str) -> Option<&str> {
    if url.len() > MAX_LINK_BYTES || !url.get(..7)?.eq_ignore_ascii_case("kiln://") {
        return None;
    }
    let encoded = url.get(7..)?.strip_prefix(&PREFIX[7..])?;
    (!encoded.is_empty() && encoded.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_' || b == b'-')).then_some(encoded)
}

pub fn accepted(url: &str) -> bool {
    payload(url).is_some()
}

#[derive(Debug, Serialize)]
pub struct Preview {
    pub id: String,
    pub name: String,
    pub version: String,
    sections: Vec<SectionPreview>,
    manifest: String,
    changes: String,
}

#[derive(Debug, Serialize)]
struct SectionPreview {
    name: String,
    count: usize,
    all: bool,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Envelope {
    manifest: String,
    pack: String,
}

pub struct Datapack {
    pub preview: Preview,
    manifest: String,
}

impl Datapack {
    pub fn from_link(url: &str) -> Result<Self> {
        let invalid_link = || Error::invalid("The data pack link is invalid. Open it again from the generator.");
        let encoded = payload(url).ok_or_else(invalid_link)?;
        let compressed = URL_SAFE_NO_PAD.decode(encoded).map_err(|_| invalid_link())?;
        let mut gzip = GzDecoder::new(compressed.as_slice());
        let limit = MAX_PAYLOAD_BYTES.min(compressed.len().saturating_mul(MAX_COMPRESSION_RATIO));
        let mut bytes = Vec::new();
        (&mut gzip).take(limit as u64 + 1).read_to_end(&mut bytes).map_err(|_| invalid_link())?;
        if bytes.len() > limit || !gzip.get_ref().is_empty() {
            return Err(invalid_link());
        }
        let envelope: Envelope = serde_json::from_slice(&bytes).map_err(|_| invalid_link())?;
        let manifest: Map<String, Value> = serde_json::from_str(&envelope.manifest).map_err(|_| invalid_link())?;
        let pack: Value = serde_json::from_str(&envelope.pack).map_err(|_| invalid_link())?;
        bounded_json(&pack)?;
        let pack = pack.as_object().ok_or_else(invalid_link)?;
        for (key, value) in &manifest {
            let allowed = match key.as_str() {
                "id" | "name" | "version" | "apiVersion" | "side" | "clients" => value.is_string(),
                "boot" => value.is_boolean() || value.as_str() == Some("required"),
                _ => false,
            };
            if !allowed {
                return Err(Error::invalid("Website imports support generated data packs. Use a mod ZIP to import other files."));
            }
        }
        let parsed = parse_kiln(&envelope.manifest)?;
        validate_id(&parsed.id)?;
        if parsed.version != parsed.version.trim() {
            return Err(Error::invalid("The data pack version must not contain surrounding whitespace."));
        }
        validate_text("kiln.mod.json", &envelope.manifest)?;
        validate_text("content/changes.json", &envelope.pack)?;
        if parsed.name.trim().is_empty() || parsed.name.chars().any(char::is_control) || parsed.name.chars().count() > 100 {
            return Err(Error::invalid("Give the data pack a name between 1 and 100 characters."));
        }
        let sections: Vec<_> = pack.iter().filter(|(name, _)| !matches!(name.as_str(), "format" | "comment") && !name.starts_with(['$', '@']))
            .map(|(name, section)| {
                let (count, all) = section.as_object().map_or((1, false), |rules| {
                    let count = rules.values().map(|value| value.as_array().map_or(1, Vec::len)).sum();
                    (count, rules.contains_key("*"))
                });
                SectionPreview { name: name.clone(), count, all }
            }).filter(|section| section.count > 0).collect();
        if sections.is_empty() {
            return Err(Error::invalid("The linked data pack has no changes."));
        }
        Ok(Self {
            preview: Preview { id: parsed.id, name: parsed.name, version: parsed.version, sections, manifest: envelope.manifest.clone(), changes: envelope.pack },
            manifest: envelope.manifest,
        })
    }

    /// Stage only the two generated files and run the regular Kiln checks before handing them to Add mods.
    fn stage(&self, parent: &Path) -> Result<TempDir> {
        std::fs::create_dir_all(parent).map_err(crate::util::io_at(parent, "creating"))?;
        let staging = TempDir::create_new(parent.join(format!(".website-pack-{}", crate::hash::hex(&crate::util::random_bytes::<16>()?))))?;
        let manifest = staging.path().join("kiln.mod.json");
        let content = staging.path().join("content");
        let changes = content.join("changes.json");
        std::fs::create_dir(&content).map_err(crate::util::io_at(&content, "creating"))?;
        crate::util::write_atomic(&manifest, self.manifest.as_bytes())?;
        crate::util::write_atomic(&changes, self.preview.changes.as_bytes())?;
        let report = lint_paths(&[manifest, changes], &LintOptions { no_catalog: true, ..Default::default() });
        if let Some(error) = report.diagnostics.iter().find(|d| d.severity == Severity::Error) {
            return Err(Error::invalid(format!("Kiln could not validate this data pack. {}", error.message)));
        }
        Ok(staging)
    }

    pub fn add(&self, dirs: &crate::paths::DataDirs, game: &crate::game::GameInstall, target: &crate::quick::DatapackTarget, progress: &mut dyn crate::task::Progress) -> Result<crate::quick::AddReport> {
        let staging = self.stage(&dirs.root)?;
        let report = crate::quick::add_datapack(dirs, game, staging.path().to_owned(), &self.preview.id, target, progress)?;
        if report.import.imported.is_empty() && report.import.existing.is_empty() {
            let detail = report.import.skipped.first().map(|s| s.reason.as_str()).unwrap_or("No changes were imported.");
            return Err(Error::new(ErrorCode::Unsupported, detail));
        }
        Ok(report)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::game::{GameInstall, GameKind, PathMode, Platform};
    use crate::paths::DataDirs;
    use crate::task::NoProgress;
    use flate2::{Compression, write::GzEncoder};
    use serde_json::json;
    use std::io::Write;

    // Produced by the website's fflate encoder for a starter recipe change.
    const WEBSITE_LINK: &str = "kiln://datapack/v1/H4sIACuaD2sAA02OwQ6DIAyGX4VwXNSoRx9jh524INasmRQCuB2M7z4Qx7zQ9Pu_lm5cS8IZfOAD3wQxJjhOgg-xfmD0GKAOMa2tVC_Bq2yQ1JCdOygIUWATsNFJ9JGf0hucR0PZ65q2aUskLT6uadv0JfM4nbtHE54FqwWBgs8JGYqOoF0Qr3g67X_9bJyWIXndOepAoYVj9HASu1261Js12DWvLzRxvS6J9T8WfywlPumA_QsDxEdERAEAAA";

    fn encoded(bytes: &[u8]) -> String {
        let mut gzip = GzEncoder::new(Vec::new(), Compression::default());
        gzip.write_all(bytes).unwrap();
        format!("{PREFIX}{}", URL_SAFE_NO_PAD.encode(gzip.finish().unwrap()))
    }

    #[test]
    fn website_pack_installs_then_replaces_one_profile_entry() {
        let root = TempDir::new(&std::env::temp_dir(), "kiln-datapack-test").unwrap();
        let path = root.path().join("game");
        std::fs::create_dir_all(path.join("kiln")).unwrap();
        std::fs::write(path.join("enshrouded.exe"), b"MZ").unwrap();
        let game = GameInstall {
            id: "g-datapack-test".into(), kind: GameKind::Client, path, exe: "enshrouded.exe".into(), app_id: crate::CLIENT_APP_ID,
            library: None, platform: Platform::Proton, prefix: None, build_id: None, exe_sha256: None, steam_flavor: None,
            path_mode: PathMode::Copy, source: "manual".into(),
        };
        let dirs = DataDirs::at(root.path().join("data"));
        let pack = Datapack::from_link(WEBSITE_LINK).unwrap();
        assert_eq!(pack.preview.name, "Recettes de braise");
        assert_eq!(pack.preview.sections[0].name, "recipes");
        assert_eq!(pack.preview.sections[0].count, 1);
        assert!(pack.preview.sections[0].all);
        let target = crate::quick::datapack_target(&dirs, &game, &pack.preview.id).unwrap();
        let first = pack.add(&dirs, &game, &target, &mut NoProgress).unwrap();
        assert_eq!(first.added.len(), 1, "{first:?}");
        assert_eq!(first.added[0].id, "website-test-pack");

        let changed = json!({"manifest": pack.manifest, "pack": json!({"format":1,"recipes":{"*":{"outputs":{"mul":3}}}}).to_string()});
        let updated = Datapack::from_link(&encoded(changed.to_string().as_bytes())).unwrap();
        let current = crate::quick::datapack_target(&dirs, &game, &pack.preview.id).unwrap();
        let other = crate::profile::create(&dirs, "Other profile", None).unwrap();
        crate::profile::activate(&dirs, &other.id, &game).unwrap();
        assert_eq!(updated.add(&dirs, &game, &current, &mut NoProgress).unwrap_err().code, ErrorCode::Conflict);
        let other_profile = crate::profile::get(&dirs, &other.id).unwrap();
        assert!(other_profile.mods.kiln.is_empty());
        crate::profile::activate(&dirs, first.profile_id.as_deref().unwrap(), &game).unwrap();
        let second = updated.add(&dirs, &game, &current, &mut NoProgress).unwrap();
        assert_eq!(second.profile_id, first.profile_id);
        assert_eq!(second.added.len(), 1, "{second:?}");
        assert_eq!(second.added[0].version, first.added[0].version);
        assert_ne!(second.added[0].hash, first.added[0].hash);
        // The same version string with different content still needs a new review.
        assert_eq!(pack.add(&dirs, &game, &current, &mut NoProgress).unwrap_err().code, ErrorCode::Conflict);
        let profile = crate::profile::read_game_profile(&game.path).unwrap().unwrap();
        assert_eq!(profile.mods.kiln.len(), 1);
        assert_eq!(profile.mods.kiln[0].id, "website-test-pack");
    }

    #[test]
    fn malformed_and_non_data_imports_are_refused() {
        assert!(!accepted(&format!("{PREFIX}{}", "a".repeat(MAX_LINK_BYTES))));
        assert!(!accepted(&format!("{PREFIX}a/b")));
        assert!(!accepted("kiln://crucible/H7QK3MZP"));
        assert!(Datapack::from_link(&WEBSITE_LINK[..WEBSITE_LINK.len() - 4]).is_err());
        assert!(Datapack::from_link(&encoded(&vec![b' '; MAX_PAYLOAD_BYTES + 1])).is_err());
        let code_mod = json!({"manifest":json!({"id":"bad-pack","apiVersion":"0.2","name":"Bad Pack","version":"1.0.0","entryAssembly":"code.dll"}).to_string(),"pack":"{\"items\":{}}"});
        assert!(Datapack::from_link(&encoded(code_mod.to_string().as_bytes())).is_err());
    }

    fn generated(manifest: &str, pack: &str) -> String {
        encoded(json!({"manifest": manifest, "pack": pack}).to_string().as_bytes())
    }

    fn manifest(id: &str, version: &str) -> String {
        json!({"id": id, "name": "Test pack", "version": version, "apiVersion": "0.2"}).to_string()
    }

    const CHANGES: &str = r#"{"format":1,"recipes":{"*":{"outputs":{"mul":2}}}}"#;

    #[test]
    fn unsafe_manifest_components_are_rejected_before_review() {
        for id in ["../escape", "/absolute", "c:\\escape", "pack\n", "pack.", "con", "con.txt", "aux", "lpt1", "com9"] {
            assert!(Datapack::from_link(&generated(&manifest(id, "1.0.0"), CHANGES)).is_err(), "id {id:?}");
        }
        for version in [" 1.0.0", "1.0.0\n", "../escape", "1.0.0/escape"] {
            assert!(Datapack::from_link(&generated(&manifest("test-pack", version), CHANGES)).is_err(), "version {version:?}");
        }
    }

    #[test]
    fn invalid_or_ambiguous_content_is_rejected_before_review() {
        let m = manifest("test-pack", "1.0.0");
        for pack in [r#"{"format":2,"recipes":{"*":{"outputs":{"mul":2}}}}"#,
            r#"{"recpies":{"*":{"outputs":{"mul":2}}}}"#,
            r#"{"recipes":{"*":{"outputs":{"mul":2,"mul":3}}}}"#,
            r#"{"recipes":false}"#,
            r#"{"recipes":{"*":{"outputs":{"mul":2}}},"comment":"first","comment":"last"}"#] {
            assert!(Datapack::from_link(&generated(&m, pack)).is_err(), "pack {pack}");
        }
        let duplicate = m.replacen('{', "{\"id\":\"another-pack\",", 1);
        assert!(Datapack::from_link(&generated(&duplicate, CHANGES)).is_err());
        let deep = format!(r#"{{"recipes":{{"*":{{"outputs":{{"mul":2}}}}}},"comment":{}{}}}"#, "[".repeat(65), "]".repeat(65));
        assert!(Datapack::from_link(&generated(&m, &deep)).is_err());
    }

    #[test]
    fn preview_contains_both_exact_files() {
        let m = manifest("test-pack", "1.0.0");
        let pack = Datapack::from_link(&generated(&m, CHANGES)).unwrap();
        let preview = serde_json::to_value(&pack.preview).unwrap();
        assert_eq!(preview["manifest"], m);
        assert_eq!(preview["changes"], CHANGES);
    }

    #[test]
    fn highly_compressible_payloads_still_obey_the_absolute_limit() {
        let m = manifest("test-pack", "1.0.0");
        let pack = json!({"recipes":{"*":{"outputs":{"mul":2}}}, "comment":"x".repeat(MAX_PAYLOAD_BYTES)}).to_string();
        let oversized = generated(&m, &pack);
        assert!(oversized.len() < MAX_LINK_BYTES);
        assert!(Datapack::from_link(&oversized).is_err());
        // A valid, compressible generator payload must not be blocked by an arbitrary low ratio.
        let pack = json!({"recipes":{"*":{"outputs":{"mul":2}}}, "comment":"x".repeat(128 * 1024)}).to_string();
        assert!(Datapack::from_link(&generated(&m, &pack)).is_ok());
        let wide = json!({"recipes":{"*":{"outputs":{"mul":2}}}, "comment":vec![0; MAX_JSON_NODES]}).to_string();
        assert!(Datapack::from_link(&generated(&m, &wide)).is_err());
    }

    #[test]
    fn strict_link_and_envelope_fuzz_cases() {
        let m = manifest("test-pack", "1.0.0");
        let valid = generated(&m, CHANGES);
        for suffix in ["=", "/", "+", "%20", "?x=1", "#fragment", "\n"] {
            assert!(Datapack::from_link(&format!("{valid}{suffix}")).is_err());
        }
        for bytes in [b"{}".as_slice(), b"[]", b"null", b"{\"manifest\":{},\"pack\":\"{}\"}", b"{\"manifest\":\"{}\",\"pack\":\"{}\",\"files\":[]}"] {
            assert!(Datapack::from_link(&encoded(bytes)).is_err());
        }
        let compressed = URL_SAFE_NO_PAD.decode(payload(&valid).unwrap()).unwrap();
        for end in 0..compressed.len() {
            let link = format!("{PREFIX}{}", URL_SAFE_NO_PAD.encode(&compressed[..end]));
            assert!(Datapack::from_link(&link).is_err(), "truncation {end}");
        }
        for extra in [b"junk".as_slice(), compressed.as_slice()] {
            let mut bytes = compressed.clone();
            bytes.extend_from_slice(extra);
            assert!(Datapack::from_link(&format!("{PREFIX}{}", URL_SAFE_NO_PAD.encode(bytes))).is_err());
        }
        let mut corrupt = compressed;
        let end = corrupt.len();
        corrupt[end - 8] ^= 1;
        assert!(Datapack::from_link(&format!("{PREFIX}{}", URL_SAFE_NO_PAD.encode(corrupt))).is_err());
        // A non-canonical spelling of an otherwise valid website payload must not decode to the same pack.
        assert!(Datapack::from_link(&format!("{}B", &WEBSITE_LINK[..WEBSITE_LINK.len() - 1])).is_err());
    }

    #[test]
    fn staging_writes_only_the_reviewed_files() {
        let root = TempDir::new(&std::env::temp_dir(), "kiln-datapack-stage-test").unwrap();
        let m = manifest("test-pack", "1.0.0");
        let pack = Datapack::from_link(&generated(&m, CHANGES)).unwrap();
        let stage = pack.stage(root.path()).unwrap();
        assert_eq!(std::fs::read_to_string(stage.path().join("kiln.mod.json")).unwrap(), m);
        assert_eq!(std::fs::read_to_string(stage.path().join("content/changes.json")).unwrap(), CHANGES);
        assert_eq!(std::fs::read_dir(stage.path()).unwrap().count(), 2);
        assert_eq!(std::fs::read_dir(stage.path().join("content")).unwrap().count(), 1);
        let path = stage.path().to_owned();
        drop(stage);
        assert!(!path.exists());
    }

    #[cfg(unix)]
    #[test]
    fn library_symlinks_and_case_aliases_are_refused_without_writes() {
        for alias in ["symlink", "case", "version-symlink"] {
            let root = TempDir::new(&std::env::temp_dir(), "kiln-datapack-path-test").unwrap();
            let game_path = root.path().join("game");
            std::fs::create_dir_all(game_path.join("kiln")).unwrap();
            std::fs::write(game_path.join("enshrouded.exe"), b"MZ").unwrap();
            let game = GameInstall {
                id: "g-datapack-test".into(), kind: GameKind::Client, path: game_path, exe: "enshrouded.exe".into(), app_id: crate::CLIENT_APP_ID,
                library: None, platform: Platform::Proton, prefix: None, build_id: None, exe_sha256: None, steam_flavor: None,
                path_mode: PathMode::Copy, source: "manual".into(),
            };
            let dirs = DataDirs::at(root.path().join("data"));
            let pack = Datapack::from_link(&generated(&manifest("test-pack", "1.0.0"), CHANGES)).unwrap();
            let target = crate::quick::datapack_target(&dirs, &game, &pack.preview.id).unwrap();
            let library = dirs.library().join("kiln");
            std::fs::create_dir_all(&library).unwrap();
            let outside = root.path().join("outside");
            std::fs::create_dir(&outside).unwrap();
            if alias == "symlink" {
                std::os::unix::fs::symlink(&outside, library.join("test-pack")).unwrap();
            } else if alias == "case" {
                std::fs::create_dir(library.join("TEST-PACK")).unwrap();
            } else {
                let stage = pack.stage(&dirs.root).unwrap();
                let hash = crate::hash::of_mod(crate::manifest::ModKind::Kiln, stage.path()).unwrap();
                let entry = dirs.library_entry(crate::manifest::ModKind::Kiln, "test-pack", "1.0.0", &hash).unwrap();
                std::fs::create_dir_all(entry.parent().unwrap()).unwrap();
                std::os::unix::fs::symlink(&outside, entry).unwrap();
            }
            assert!(pack.add(&dirs, &game, &target, &mut NoProgress).is_err(), "{alias} must not import");
            assert_eq!(std::fs::read_dir(&outside).unwrap().count(), 0);
            assert!(!game.path.join("kiln/profile.json").exists());
        }
    }

    #[cfg(feature = "http")]
    #[test]
    fn a_running_launcher_can_take_both_link_types() {
        use crate::crucible::links;
        let root = TempDir::new(&std::env::temp_dir(), "kiln-link-test").unwrap();
        let dirs = DataDirs::at(root.path().to_owned());
        let datapack = format!("{PREFIX}{}", "a".repeat(420));
        let crucible = "kiln://crucible/H7QK3MZP";
        links::queue(&dirs, &datapack).unwrap();
        links::queue(&dirs, crucible).unwrap();
        let got = links::take(&dirs);
        assert_eq!(got.len(), 2);
        assert!(got.iter().any(|url| url == crucible));
        assert!(got.contains(&datapack));
        assert!(links::take(&dirs).is_empty());
    }
}
