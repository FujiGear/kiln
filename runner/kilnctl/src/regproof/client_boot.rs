// SPDX-License-Identifier: MIT
//! The offline client boot proof (client-only step 3; regmap/README.md "Client records"). A client-local row (schema side client,
//! joinedClient localOnly) is each player's own: no server record covers it, and no game client is ever run for a proof (owner
//! ruling, 2026-11-23). Its boot fields are proven offline instead: kilnctl copies the client resources the rows' entries are in
//! from the client's own archive (tools/kfc's read-only reader, the `.bak` pair a mod loader kept when it patched the archive, as
//! regmap_check.py reads the game's programs for the client mirror's candidate; copies only under `--out`, the game folder is only
//! read), and a host-native harness (native/services/content/tests/client_boot_host.h; Linux, no Wine, no game process) runs
//! Kiln's REAL boot writer on them with the client exe's reflected layouts: read, probe written, read back, the value written back
//! the same way (the bytes must be the base's again), and every byte the probe changed inside the field's own members (a list's:
//! inside its element). This module makes the harness run ([`produce`]) and judges its proof ([`judge`]): only on the exact
//! client exe, regmap/common and archive the proof records, only for client-local boot rows; a row it proves is `ok` with the
//! provenance `client-boot` in the record (`"provenance": {"<registry>.<field>": "client-boot"}`). Shared rows are never its.
//!
//! The proof (`"kind": "registry-client-boot"`, format 1, written by the harness):
//! ```jsonc
//! { "format": 1, "kind": "registry-client-boot", "side": "client", "exeSha256": "<client exe>", "regmapDigest": "<sha256>",
//!   "archive": { "indexSha256": "<sha256>", "resourcesSha256": "<sha256>", "backup": true },  // the pair the copies came from
//!   "reflSha256": "<the reflection dump's sha256>", "resources": [ { "guid", "type", "part", "sha256" } ],
//!   "samples": [ { "field": "looks.fog.density", "entry": "game:fog", "element": null, "provenance": "client-boot",
//!                  "read": 0.02, "probe": 0.025, "readBack": 0.025, "rawBefore": [0.02], "rawAfter": [0.025],
//!                  "reverted": true, "bytesBefore": "<sha256>", "bytesAfter": "<sha256>",
//!                  "allowed": [[48, 4]], "touched": [[49, 3]] } ],          // [offset, length] in the resource's bytes
//!   "unsampled": { "<registry>.<field>": "why" } }
//! ```
use super::regmap::{self, RegMap};
use super::roundtrip;
use super::RowVerdict;
use anyhow::{Context, Result, bail};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::{BTreeMap, BTreeSet};
use std::path::{Path, PathBuf};

pub const KIND: &str = "registry-client-boot";
/// A row's provenance in a client record when this proof proved it (regmap_check.py accepts it for client-local rows only).
pub const PROVENANCE: &str = "client-boot";

/// The archive the copies came from: its index and resources files' SHA-256, and whether they are the `.bak` pair a mod loader
/// kept beside the archive it patched (the game's own; else the pair is the folder's own).
#[derive(Debug, Clone, Default, PartialEq, Eq, Deserialize, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct Archive {
    #[serde(default)]
    pub index_sha256: String,
    #[serde(default)]
    pub resources_sha256: String,
    #[serde(default)]
    pub backup: bool,
}

#[derive(Debug, Clone, Default, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Sample {
    #[serde(flatten)]
    pub trip: roundtrip::Sample,
    #[serde(default)]
    pub provenance: String,
    /// the byte spans [offset, length] the field may change
    #[serde(default)]
    pub allowed: Vec<[u64; 2]>,
    /// the byte spans the probe changed
    #[serde(default)]
    pub touched: Vec<[u64; 2]>,
}

#[derive(Debug, Clone, Default, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Proof {
    #[serde(default)]
    pub format: u32,
    #[serde(default)]
    pub kind: String,
    #[serde(default)]
    pub side: String,
    #[serde(default)]
    pub exe_sha256: String,
    #[serde(default)]
    pub regmap_digest: String,
    #[serde(default)]
    pub archive: Option<Archive>,
    #[serde(default)]
    pub samples: Vec<Sample>,
    #[serde(default)]
    pub unsampled: BTreeMap<String, String>,
}

/// A client boot proof; refuses another kind or format.
pub fn parse(text: &str) -> Result<Proof> {
    let p: Proof = serde_json::from_str(text).context("not a client boot proof")?;
    if p.kind != KIND || p.format != 1 {
        bail!("not a {KIND} file of format 1 (kind {:?}, format {})", p.kind, p.format);
    }
    Ok(p)
}

/// The rows this proof covers: every mapped boot row of a client-local field (a list's leaf: of a client-local list too) that
/// applies on the client, of a registry whose entries are a resource, a single resource or an array (proof.cpp client_boot_rows).
pub fn rows(map: &RegMap) -> BTreeSet<String> {
    let client = regmap::on_side(map, "client");
    regmap::qualified(&client)
        .into_iter()
        .filter(|(_, f, field, row)| {
            matches!(f.entries.kind.as_str(), "single" | "resource" | "array")
                && row.has_mapping()
                && row.backend == "boot"
                && row.client_local()
                && regmap::list_of(field).and_then(|l| f.rows.get(l)).is_none_or(regmap::Row::client_local)
        })
        .map(|(q, ..)| q)
        .collect()
}

/// What a proof must be of: the client exe, the tree's regmap/common and the archive kilnctl hashed itself ([`archive_identity`]).
#[derive(Debug, Clone, Default)]
pub struct Expected {
    pub client_sha: String,
    pub regmap_digest: String,
    pub archive: Option<Archive>,
}

/// The rows a proof proves (or disproves), and what refuses it whole.
#[derive(Debug, Clone, Default)]
pub struct Judged {
    pub rows: BTreeMap<String, RowVerdict>,
    pub blockers: Vec<String>,
    /// (rows ok, rows the proof covers)
    pub ok: (usize, usize),
}

fn short(s: &str) -> &str {
    s.get(..12).unwrap_or(s)
}

/// The byte spans of a sample the probe changed outside the field's own (each touched span must lie inside one allowed span).
fn outside(x: &Sample) -> Vec<[u64; 2]> {
    if x.allowed.is_empty() {
        return x.touched.clone();
    }
    x.touched.iter().copied().filter(|t| !x.allowed.iter().any(|a| t[0] >= a[0] && t[0].saturating_add(t[1]) <= a[0].saturating_add(a[1]))).collect()
}

/// The proof against what it must be of: a blocker (and no row) for another client exe, regmap/common or archive, another side,
/// or a sample of a row that is not a client-local boot row; else each covered row `ok` (provenance client-boot) where a sample
/// passed every check of the lab's round trip (roundtrip.rs) and changed bytes inside the field's own only, `changed` where a
/// sample failed one, `unproven` without a sample.
pub fn judge(map: &RegMap, p: &Proof, want: &Expected) -> Judged {
    let mut j = Judged::default();
    if p.side != "client" {
        j.blockers.push(format!("the client boot proof is of the {:?} side: it is the game client's", p.side));
    }
    if !p.exe_sha256.eq_ignore_ascii_case(&want.client_sha) {
        j.blockers.push(format!("the client boot proof is of exe {}, not the client exe {}", short(&p.exe_sha256), short(&want.client_sha)));
    }
    if !p.regmap_digest.eq_ignore_ascii_case(&want.regmap_digest) {
        j.blockers.push(format!("the client boot proof was made on another regmap/common ({}, this tree's is {})", short(&p.regmap_digest),
                                short(&want.regmap_digest)));
    }
    match (&p.archive, &want.archive) {
        (_, None) => j.blockers.push("the client boot proof cannot be tied to an archive: pass --archive (the client's game folder, only read)".into()),
        (None, _) => j.blockers.push("the client boot proof names no archive it copied from".into()),
        (Some(a), Some(b)) if a != b => j.blockers.push(format!(
            "the client boot proof copied from another archive (index {}, resources {}{}) than the client's own (index {}, resources {}{})",
            short(&a.index_sha256), short(&a.resources_sha256), if a.backup { ", the .bak pair" } else { "" }, short(&b.index_sha256),
            short(&b.resources_sha256), if b.backup { ", the .bak pair" } else { "" })),
        _ => {}
    }
    let covered = rows(map);
    for x in &p.samples {
        if !covered.contains(&x.trip.field) {
            j.blockers.push(format!("the client boot proof holds a sample of {}, which is not a client-local boot row (side client, joinedClient \
                                     localOnly): it proves client-local rows only", x.trip.field));
        }
    }
    if !j.blockers.is_empty() {
        return j;
    }
    let all = regmap::qualified(map);
    for q in &covered {
        let Some((_, _, _, row)) = all.iter().find(|(r, ..)| r == q) else { continue };
        let (mut problems, mut passed, mut missing) = (Vec::new(), false, Vec::new());
        for x in p.samples.iter().filter(|x| &x.trip.field == q) {
            let mut e = roundtrip::sample_problems(row, &x.trip, roundtrip::raw_kind(&row.conv));
            if x.provenance != PROVENANCE {
                e.push(format!("{}: the sample does not carry provenance {PROVENANCE} ({:?})", x.trip.entry, x.provenance));
            }
            let out = outside(x);
            if x.touched.is_empty() && e.is_empty() {
                e.push(format!("{}: the sample names no bytes the probe changed", x.trip.entry));
            } else if !out.is_empty() {
                e.push(format!("{}: the write changed bytes outside the field's own members (at {:?}; the field's are {:?})", x.trip.entry, out, x.allowed));
            }
            let unread = |v: &Option<Vec<Value>>| v.as_ref().is_some_and(|v| v.iter().any(Value::is_null));
            if e.is_empty() && (unread(&x.trip.raw_before) || unread(&x.trip.raw_after)) {
                missing.push(format!("{}: a raw member could not be read", x.trip.entry));
                continue;
            }
            passed |= e.is_empty();
            problems.extend(e);
        }
        let verdict = if !problems.is_empty() {
            RowVerdict { state: "changed".into(), why: problems.into_iter().map(|w| format!("client boot: {w}")).collect(), reason: None, provenance: None }
        } else if passed {
            RowVerdict { state: "ok".into(), why: vec![format!("client boot proof on the client exe {}", short(&want.client_sha))], reason: None,
                         provenance: Some(PROVENANCE.into()) }
        } else {
            let r = p.unsampled.get(q).cloned().unwrap_or_else(|| "no client boot sample of it on this build".into());
            missing.push(format!("no client boot sample ({r})"));
            RowVerdict { state: "unproven".into(), why: missing, reason: Some(r), provenance: None }
        };
        j.rows.insert(q.clone(), verdict);
    }
    j.ok = (j.rows.values().filter(|r| r.state == "ok").count(), covered.len());
    j
}

/// The game's own archive in a client game folder, as tools/kfc's `Kfc.unpatched` picks it (regmap_check.py `game_archive`): the
/// `.bak` pair a mod loader kept beside the archive it patched (`<name>.kfc.bak`, `<name>.kfc_resources.bak`), else the folder's
/// `<name>.kfc` and `<name>.kfc_resources`; `<name>` the first `.kfc` by name. Both files are only read.
pub fn archive_identity(dir: &Path) -> Result<Archive> {
    let mut kfcs: Vec<PathBuf> = std::fs::read_dir(dir).with_context(|| format!("reading {}", dir.display()))?.flatten().map(|e| e.path())
        .filter(|p| p.extension().is_some_and(|x| x == "kfc")).collect();
    kfcs.sort();
    let index = kfcs.into_iter().next().with_context(|| format!("no .kfc in {}", dir.display()))?;
    let stem = index.with_extension("");
    let (bak_index, bak_res) = (PathBuf::from(format!("{}.bak", index.display())), PathBuf::from(format!("{}.kfc_resources.bak", stem.display())));
    let backup = bak_index.is_file() && bak_res.is_file();
    let (i, r) = if backup { (bak_index, bak_res) } else { (index, PathBuf::from(format!("{}.kfc_resources", stem.display()))) };
    Ok(Archive { index_sha256: crate::util::sha256(&i)?, resources_sha256: crate::util::sha256(&r)?, backup })
}

/// The tools a proof run uses, from the Kiln tree: the resources copier and the harness's build script.
const COPIER: &str = "tools/registrygen/client_boot_resources.py";
const HARNESS: &str = "native/services/content/tests/client_boot_harness.sh";

/// Makes the proof of this client build in `<out>/client-boot/`: the client resources of the rows' entries copied from the
/// archive in `game` (read only), the harness built from the tree and run on them with the client reflection dump `refl`.
/// Returns the proof file. Nothing is written outside `out`; the game folder and the tree are only read.
pub fn produce(tree: &Path, out: &Path, game: &Path, refl: &Path, client_sha: &str, regmap_digest: &str, archive: &Archive) -> Result<PathBuf> {
    let dir = out.join("client-boot");
    let _ = std::fs::remove_dir_all(&dir);
    std::fs::create_dir_all(&dir).with_context(|| format!("creating {}", dir.display()))?;
    let copies = dir.join("resources");
    let st = super::python(tree, COPIER, &["--root".as_ref(), tree.as_os_str(), "--archive".as_ref(), game.as_os_str(), "--refl".as_ref(), refl.as_os_str(),
                                           "--out".as_ref(), copies.as_os_str()], &dir, "resources.log")?;
    if !st.success() {
        bail!("{COPIER} did not copy the client resources ({st}; {})", dir.join("resources.log").display());
    }
    let manifest: Value = serde_json::from_str(&std::fs::read_to_string(copies.join("resources.json"))?).context("the copies' manifest")?;
    let copied: Archive = serde_json::from_value(manifest["archive"].clone()).context("the copies' archive")?;
    if &copied != archive {
        bail!("the resources were copied from another archive than the one kilnctl hashed in {}", game.display());
    }
    let harness = dir.join("client-boot-harness");
    let build = std::process::Command::new("bash").arg(tree.join(HARNESS)).arg(&harness)
        .stdout(std::fs::File::create(dir.join("harness-build.log"))?).stderr(std::fs::File::create(dir.join("harness-build.err"))?)
        .status().with_context(|| format!("building the harness ({HARNESS})"))?;
    if !build.success() {
        bail!("the client boot harness did not build ({build}; {})", dir.join("harness-build.err").display());
    }
    let request = json!({"format": 1, "kind": "registry-client-boot-request", "side": "client", "exeSha256": client_sha, "regmapDigest": regmap_digest,
                         "archive": archive, "refl": refl, "regmap": tree.join("regmap/common"), "resources": manifest["resources"]});
    let req = dir.join("request.json");
    super::ids::write_whole(&req, &(serde_json::to_string_pretty(&request)? + "\n"))?;
    let proof = dir.join("client-boot.json");
    let run = std::process::Command::new(&harness).arg(&req).arg(&proof).env("ASAN_OPTIONS", "detect_leaks=0")
        .stdout(std::fs::File::create(dir.join("harness.log"))?).stderr(std::fs::File::create(dir.join("harness.err"))?)
        .status().context("running the client boot harness")?;
    if !run.success() || !proof.is_file() {
        bail!("the client boot harness refused ({run}; {})", dir.join("harness.err").display());
    }
    Ok(proof)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::regproof::regmap::tests::sample;

    const CLIENT: &str = "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc";

    /// plans.cap (a boot row of a single-free array registry) made client-local; gadgets.size client-local too, but live
    fn map() -> RegMap {
        let mut m = sample();
        for (reg, field) in [("plans", "cap"), ("gadgets", "size")] {
            let r = m.get_mut(reg).unwrap().rows.get_mut(field).unwrap();
            r.side = "client".into();
            r.joined_client = "localOnly".into();
        }
        m
    }

    fn archive() -> Archive {
        Archive { index_sha256: "11".repeat(32), resources_sha256: "22".repeat(32), backup: true }
    }

    fn want() -> Expected {
        Expected { client_sha: CLIENT.into(), regmap_digest: crate::regproof::regmap::tests::DIGEST.into(), archive: Some(archive()) }
    }

    fn proof(samples: Value) -> Proof {
        serde_json::from_value(json!({"format": 1, "kind": KIND, "side": "client", "exeSha256": CLIENT, "regmapDigest": crate::regproof::regmap::tests::DIGEST,
                                      "archive": archive(), "samples": samples})).unwrap()
    }

    fn cap(extra: Value) -> Value {
        let b = "ab".repeat(32);
        let mut s = json!({"field": "plans.cap", "entry": "game:p", "element": null, "provenance": PROVENANCE, "read": 3, "probe": 4, "readBack": 4,
                           "rawBefore": [3], "rawAfter": [4], "reverted": true, "bytesBefore": b, "bytesAfter": b, "allowed": [[12, 4]], "touched": [[12, 1]]});
        for (k, v) in extra.as_object().unwrap() {
            s[k] = v.clone();
        }
        s
    }

    #[test]
    fn the_proof_covers_client_local_boot_rows_only() {
        assert_eq!(rows(&map()), BTreeSet::from(["plans.cap".to_string()]), "a live client-local row and shared rows are not its");
        assert!(rows(&sample()).is_empty(), "no client-local row: the proof covers nothing");
    }

    #[test]
    fn a_passing_sample_proves_its_row_with_provenance() {
        let j = judge(&map(), &proof(json!([cap(json!({}))])), &want());
        assert!(j.blockers.is_empty(), "{:?}", j.blockers);
        assert_eq!(j.rows["plans.cap"].state, "ok");
        assert_eq!(j.rows["plans.cap"].provenance.as_deref(), Some(PROVENANCE));
        assert_eq!(j.ok, (1, 1));
        let none = judge(&map(), &proof(json!([])), &want());
        assert_eq!((none.rows["plans.cap"].state.as_str(), none.rows["plans.cap"].provenance.as_deref()), ("unproven", None));
    }

    #[test]
    fn a_sample_that_touched_other_bytes_or_did_not_revert_is_changed() {
        for (extra, word) in [(json!({"touched": [[11, 2]]}), "outside"), (json!({"allowed": []}), "outside"), (json!({"touched": []}), "no bytes"),
                              (json!({"reverted": false}), "reverted"), (json!({"readBack": 3}), "read back"), (json!({"provenance": ""}), "provenance"),
                              (json!({"error": "no such member"}), "error")] {
            let j = judge(&map(), &proof(json!([cap(extra.clone())])), &want());
            let r = &j.rows["plans.cap"];
            assert_eq!(r.state, "changed", "{extra}: {r:?}");
            assert!(r.why.iter().any(|w| w.contains(word)), "{word}: {r:?}");
            assert!(r.provenance.is_none());
        }
    }

    #[test]
    fn another_identity_or_a_shared_row_refuses_the_proof() {
        let cases: Vec<(fn(&mut Proof, &mut Expected), &str)> = vec![
            (|p, _| p.exe_sha256 = "dd".repeat(32), "client exe"),
            (|p, _| p.regmap_digest = "ee".repeat(32), "regmap/common"),
            (|p, _| p.archive.as_mut().unwrap().index_sha256 = "00".repeat(32), "archive"),
            (|p, _| p.archive = None, "names no archive"),
            (|_, w| w.archive = None, "--archive"),
            (|p, _| p.side = "server".into(), "client's"),
            (|p, _| p.samples[0].trip.field = "gadgets.tier".into(), "not a client-local boot row"),
            (|p, _| p.samples[0].trip.field = "gadgets.size".into(), "not a client-local boot row"),
        ];
        for (change, word) in cases {
            let (mut p, mut w) = (proof(json!([cap(json!({}))])), want());
            change(&mut p, &mut w);
            let j = judge(&map(), &p, &w);
            assert!(j.blockers.iter().any(|b| b.contains(word)), "{word}: {:?}", j.blockers);
            assert!(j.rows.is_empty(), "{word}: a refused proof proves nothing");
        }
    }

    #[test]
    fn the_archive_is_the_backup_pair_a_loader_kept_else_the_folders_own() {
        let d = std::env::temp_dir().join(format!("kilnctl-client-boot-archive-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(&d).unwrap();
        std::fs::write(d.join("game.kfc"), "live index").unwrap();
        std::fs::write(d.join("game.kfc_resources"), "live resources").unwrap();
        let sha = |s: &str| kiln_manage::hash::sha256_hex(s.as_bytes());
        assert_eq!(archive_identity(&d).unwrap(), Archive { index_sha256: sha("live index"), resources_sha256: sha("live resources"), backup: false });
        std::fs::write(d.join("game.kfc.bak"), "own index").unwrap();
        assert!(!archive_identity(&d).unwrap().backup, "a backup index alone is not the pair");
        std::fs::write(d.join("game.kfc_resources.bak"), "own resources").unwrap();
        assert_eq!(archive_identity(&d).unwrap(), Archive { index_sha256: sha("own index"), resources_sha256: sha("own resources"), backup: true });
        assert_eq!(std::fs::read_to_string(d.join("game.kfc")).unwrap(), "live index", "only read");
        let _ = std::fs::remove_dir_all(&d);
    }
}
