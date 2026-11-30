// SPDX-License-Identifier: MIT
//! The offline client proof (client-only step 3; regmap/README.md "Client records"). A client-local row (schema side client,
//! joinedClient localOnly) is each player's own: no server record covers it, and no game client is ever run for a proof (owner
//! ruling, 2026-11-23). It is proven offline instead: kilnctl copies the client resources the rows' entries are in from the
//! client's own archive (tools/kfc's read-only reader, the `.bak` pair a mod loader kept when it patched the archive, as
//! regmap_check.py reads the game's programs for the client mirror's candidate; copies only under `--out`, the game folder is only
//! read), and a host-native harness (native/services/content/tests/client_offline_host.h; Linux, no Wine, no game process) runs
//! Kiln's own code on them with the client exe's reflected layouts: a boot row through the REAL boot writer, a live row through its
//! conversion lifted out of the live binder (native registry/live_conv.h, the function the binder calls; [`OFFLINE_LIVE_CONVS`]).
//! Per row: read, probe written, read back, the value written back the same way (the bytes must be the base's again), and every
//! byte the probe changed inside the field's own members (a list's: inside its element). A live sample does not cover the stage's
//! mapping gate, the store's layering or the game's runtime registry that names the entry. A client-local live row whose
//! conversion is not lifted stays unproven with that reason ([`not_provable`]). This module makes the harness run ([`produce`]) and
//! judges its proof ([`judge`]): only on the exact client exe, regmap/common and archive the proof records, only for the client-local
//! rows it can prove, each sample through the row's own back-end; a row it proves is `ok` with the provenance `client-offline` in
//! the record (`"provenance": {"<registry>.<field>": "client-offline"}`). Shared rows are never its.
//!
//! The proof (`"kind": "registry-client-offline"`, format 1, written by the harness):
//! ```jsonc
//! { "format": 1, "kind": "registry-client-offline", "side": "client", "exeSha256": "<client exe>", "regmapDigest": "<sha256>",
//!   "archive": { "indexSha256": "<sha256>", "resourcesSha256": "<sha256>", "backup": true },  // the pair the copies came from
//!   "reflSha256": "<the reflection dump's sha256>", "resources": [ { "guid", "type", "part", "sha256" } ],
//!   "samples": [ { "field": "looks.fog.density", "entry": "game:fog", "element": null, "provenance": "client-offline", "backend": "boot",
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

pub const KIND: &str = "registry-client-offline";
/// A row's provenance in a client record when this proof proved it (regmap_check.py accepts it for client-local rows only).
pub const PROVENANCE: &str = "client-offline";
/// The live conversions lifted out of their binders into native registry/live_conv.h (`kOffline`): a client-local live row is
/// proven offline only through one of them (a test keeps the two lists the same).
pub const OFFLINE_LIVE_CONVS: &[&str] = &["unlock"];

/// The reason of a client-local live row whose conversion has no offline-provable function (regmap/README.md: every client-local
/// live conversion is lifted out of its binder into registry/live_conv.h to be provable offline).
pub fn not_lifted(conv: &str) -> String {
    format!("each player's own game applies it live through the {conv} conversion, which is not lifted out of its live binder for the \
             offline client proof yet: it is not proven on this build")
}

/// Why a client-local row cannot be proven offline (a live row whose conversion is not lifted), else None.
pub fn not_provable(row: &regmap::Row) -> Option<String> {
    (row.backend == "live" && !OFFLINE_LIVE_CONVS.contains(&row.conv.as_str())).then(|| not_lifted(&row.conv))
}

/// A boot row, or a live row (not a list's leaf) whose conversion is lifted: the rows the offline proof can prove.
fn offline_route(field: &str, row: &regmap::Row) -> bool {
    row.backend == "boot" || (row.backend == "live" && OFFLINE_LIVE_CONVS.contains(&row.conv.as_str()) && regmap::list_of(field).is_none())
}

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
    /// the back-end the sample went through (boot, live): the row's own
    #[serde(default)]
    pub backend: String,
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
    pub refl_sha256: String,
    #[serde(default)]
    pub samples: Vec<Sample>,
    #[serde(default)]
    pub unsampled: BTreeMap<String, String>,
}

/// A client offline proof; refuses another kind or format.
pub fn parse(text: &str) -> Result<Proof> {
    let p: Proof = serde_json::from_str(text).context("not a client offline proof")?;
    if p.kind != KIND || p.format != 1 {
        bail!("not a {KIND} file of format 1 (kind {:?}, format {})", p.kind, p.format);
    }
    Ok(p)
}

/// The rows this proof covers: every mapped boot row, and live row with a lifted conversion, of a client-local field (a list's leaf:
/// of a client-local list too) that applies on the client, of a registry whose entries are a resource, a single resource or an
/// array (proof.cpp client_offline_rows).
pub fn rows(map: &RegMap) -> BTreeSet<String> {
    let client = regmap::on_side(map, "client");
    regmap::qualified(&client)
        .into_iter()
        .filter(|(_, f, field, row)| {
            matches!(f.entries.kind.as_str(), "single" | "resource" | "array")
                && row.has_mapping()
                && offline_route(field, row)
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
    pub refl_sha256: String,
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
/// or a sample of a row that is not a client-local row it can prove; else each covered row `ok` (provenance client-offline) where a sample
/// passed every check of the lab's round trip (roundtrip.rs) and changed bytes inside the field's own only, `changed` where a
/// sample failed one, `unproven` without a sample.
pub fn judge(map: &RegMap, p: &Proof, want: &Expected) -> Judged {
    let mut j = Judged::default();
    if p.side != "client" {
        j.blockers.push(format!("the client offline proof is of the {:?} side: it is the game client's", p.side));
    }
    if !p.exe_sha256.eq_ignore_ascii_case(&want.client_sha) {
        j.blockers.push(format!("the client offline proof is of exe {}, not the client exe {}", short(&p.exe_sha256), short(&want.client_sha)));
    }
    if !p.regmap_digest.eq_ignore_ascii_case(&want.regmap_digest) {
        j.blockers.push(format!("the client offline proof was made on another regmap/common ({}, this tree's is {})", short(&p.regmap_digest),
                                short(&want.regmap_digest)));
    }
    if want.refl_sha256.is_empty() || !p.refl_sha256.eq_ignore_ascii_case(&want.refl_sha256) {
        j.blockers.push(format!("the client offline proof is of another reflection dump (reflSha256 {}, this client's is {})",
                                short(&p.refl_sha256), short(&want.refl_sha256)));
    }
    match (&p.archive, &want.archive) {
        (_, None) => j.blockers.push("the client offline proof cannot be tied to an archive: pass --archive (the client's game folder, only read)".into()),
        (None, _) => j.blockers.push("the client offline proof names no archive it copied from".into()),
        (Some(a), Some(b)) if a != b => j.blockers.push(format!(
            "the client offline proof copied from another archive (index {}, resources {}{}) than the client's own (index {}, resources {}{})",
            short(&a.index_sha256), short(&a.resources_sha256), if a.backup { ", the .bak pair" } else { "" }, short(&b.index_sha256),
            short(&b.resources_sha256), if b.backup { ", the .bak pair" } else { "" })),
        _ => {}
    }
    let covered = rows(map);
    for x in &p.samples {
        if !covered.contains(&x.trip.field) {
            j.blockers.push(format!("the client offline proof holds a sample of {}, which is not a client-local row it can prove (side client, joinedClient \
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
            if x.backend != row.backend {
                e.push(format!("{}: the sample went through the {:?} back-end, the row's is {}", x.trip.entry, x.backend, row.backend));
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
            RowVerdict { state: "changed".into(), why: problems.into_iter().map(|w| format!("client offline: {w}")).collect(), reason: None, provenance: None }
        } else if row.state.as_deref() == Some("unproven") {
            // A byte round trip proves storage, not an effective reader (the server lab keeps the same distinction).
            let r = row.reason.clone().unwrap_or_else(|| "when the game reads it is not traced yet".into());
            RowVerdict { state: "unproven".into(), why: vec![format!("regmap/common: unproven ({r})")], reason: Some(r), provenance: None }
        } else if passed {
            RowVerdict { state: "ok".into(), why: vec![format!("client offline proof on the client exe {}", short(&want.client_sha))], reason: None,
                         provenance: Some(PROVENANCE.into()) }
        } else {
            let r = p.unsampled.get(q).cloned().unwrap_or_else(|| "no client offline sample of it on this build".into());
            missing.push(format!("no client offline sample ({r})"));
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
const COPIER: &str = "tools/registrygen/client_offline_resources.py";
const HARNESS: &str = "native/services/content/tests/client_offline_harness.sh";

/// Makes the proof of this client build in `<out>/client-offline/`: the client resources of the rows' entries copied from the
/// archive in `game` (read only), the harness built from the tree and run on them with the client reflection dump `refl`.
/// Returns the proof file. Nothing is written outside `out`; the game folder and the tree are only read. The
/// `client-offline` directory must not exist: an earlier output is kept, never deleted to make room for this proof.
pub fn produce(tree: &Path, out: &Path, game: &Path, refl: &Path, client_sha: &str, regmap_digest: &str, archive: &Archive) -> Result<PathBuf> {
    super::ids::guard(out, tree)?;
    super::ids::guard(out, game).context("the client's archive folder is read-only: put --out outside it")?;
    let dir = out.join("client-offline");
    // A prior output may contain unrelated files (or even the archive). Never remove or follow it.
    std::fs::create_dir(&dir).with_context(|| format!("creating {} (use a fresh --out; existing output is kept)", dir.display()))?;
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
    let harness = dir.join("client-offline-harness");
    let build = std::process::Command::new("bash").arg(tree.join(HARNESS)).arg(&harness)
        .stdout(std::fs::File::create(dir.join("harness-build.log"))?).stderr(std::fs::File::create(dir.join("harness-build.err"))?)
        .status().with_context(|| format!("building the harness ({HARNESS})"))?;
    if !build.success() {
        bail!("the client offline harness did not build ({build}; {})", dir.join("harness-build.err").display());
    }
    let request = json!({"format": 1, "kind": "registry-client-offline-request", "side": "client", "exeSha256": client_sha, "regmapDigest": regmap_digest,
                         "archive": archive, "refl": refl, "regmap": tree.join("regmap/common"), "resources": manifest["resources"]});
    let req = dir.join("request.json");
    super::ids::write_whole(&req, &(serde_json::to_string_pretty(&request)? + "\n"))?;
    let proof = dir.join("client-offline.json");
    let run = std::process::Command::new(&harness).arg(&req).arg(&proof).env("ASAN_OPTIONS", "detect_leaks=0")
        .stdout(std::fs::File::create(dir.join("harness.log"))?).stderr(std::fs::File::create(dir.join("harness.err"))?)
        .status().context("running the client offline harness")?;
    if !run.success() || !proof.is_file() {
        bail!("the client offline harness refused ({run}; {})", dir.join("harness.err").display());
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
        Expected { client_sha: CLIENT.into(), regmap_digest: crate::regproof::regmap::tests::DIGEST.into(), archive: Some(archive()), refl_sha256: "aa".repeat(32) }
    }

    fn proof(samples: Value) -> Proof {
        serde_json::from_value(json!({"format": 1, "kind": KIND, "side": "client", "exeSha256": CLIENT, "regmapDigest": crate::regproof::regmap::tests::DIGEST,
                                      "archive": archive(), "reflSha256": "aa".repeat(32), "samples": samples})).unwrap()
    }

    fn cap(extra: Value) -> Value {
        let b = "ab".repeat(32);
        let mut s = json!({"field": "plans.cap", "entry": "game:p", "element": null, "provenance": PROVENANCE, "backend": "boot", "read": 3, "probe": 4, "readBack": 4,
                           "rawBefore": [3], "rawAfter": [4], "reverted": true, "bytesBefore": b, "bytesAfter": b, "allowed": [[12, 4]], "touched": [[12, 1]]});
        for (k, v) in extra.as_object().unwrap() {
            s[k] = v.clone();
        }
        s
    }

    /// F1: gadgets.tier (a live enum row) made client-local with the lifted `unlock` conversion; gadgets.size client-local, live,
    /// conv int (no lifted conversion)
    fn live_map() -> RegMap {
        let mut m = map();
        let g = m.get_mut("gadgets").unwrap();
        let t = g.rows.get_mut("tier").unwrap();
        t.side = "client".into();
        t.joined_client = "localOnly".into();
        t.conv = "unlock".into();
        t.paths = vec!["knowledgeRequirement".into()];
        m
    }

    fn tier(extra: Value) -> Value {
        let b = "cd".repeat(32);
        let mut s = json!({"field": "gadgets.tier", "entry": "game:a", "element": null, "provenance": PROVENANCE, "backend": "live", "read": "game",
                           "probe": "always", "readBack": "always", "rawBefore": [{"kind": 1}], "rawAfter": [{"kind": 0}], "reverted": true,
                           "bytesBefore": b, "bytesAfter": b, "allowed": [[40, 12]], "touched": [[40, 1]]});
        for (k, v) in extra.as_object().unwrap() {
            s[k] = v.clone();
        }
        s
    }

    #[test]
    fn a_client_local_live_row_is_covered_only_through_a_lifted_conversion() {
        let m = live_map();
        assert_eq!(rows(&m), BTreeSet::from(["plans.cap".to_string(), "gadgets.tier".to_string()]), "the lifted live row joins the boot row");
        let size = &m["gadgets"].rows["size"];
        assert!(not_provable(size).is_some_and(|r| r.contains("int") && r.contains("lifted")), "{:?}", not_provable(size));
        assert!(not_provable(&m["gadgets"].rows["tier"]).is_none() && not_provable(&m["plans"].rows["cap"]).is_none());
        assert!(rows(&sample()).is_empty(), "shared live rows are never covered");
        let j = judge(&m, &proof(json!([cap(json!({})), tier(json!({}))])), &want());
        assert!(j.blockers.is_empty(), "{:?}", j.blockers);
        assert_eq!((j.rows["gadgets.tier"].state.as_str(), j.rows["gadgets.tier"].provenance.as_deref()), ("ok", Some(PROVENANCE)));
        assert_eq!(j.ok, (2, 2));
        // a live sample that touched bytes outside the requirement, or that says another back-end
        for (extra, word) in [(json!({"touched": [[52, 1]]}), "outside"), (json!({"backend": "boot"}), "back-end")] {
            let j = judge(&m, &proof(json!([cap(json!({})), tier(extra.clone())])), &want());
            let r = &j.rows["gadgets.tier"];
            assert_eq!(r.state, "changed", "{extra}: {r:?}");
            assert!(r.why.iter().any(|w| w.contains(word)), "{word}: {r:?}");
        }
        // a sample of the unlifted live row refuses the proof (it covers no such row)
        let mut size = tier(json!({}));
        size["field"] = json!("gadgets.size");
        assert!(judge(&m, &proof(json!([size])), &want()).blockers.iter().any(|b| b.contains("gadgets.size")));
    }

    /// The Rust list of lifted conversions is native registry/live_conv.h's kOffline.
    #[test]
    fn the_offline_live_conversions_are_live_conv_hs() {
        let h = std::fs::read_to_string(Path::new(env!("CARGO_MANIFEST_DIR")).join("../../native/services/content/registry/live_conv.h")).unwrap();
        let line = h.lines().find(|l| l.contains("kOffline[] =")).expect("kOffline in live_conv.h");
        let native: Vec<String> = line.split('"').skip(1).step_by(2).map(str::to_string).collect();
        assert_eq!(native, OFFLINE_LIVE_CONVS.iter().map(|s| s.to_string()).collect::<Vec<_>>());
        assert!(!native.is_empty());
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

    /// A storage round trip cannot establish an effective game reader (fog.height and the two unused difficultyUi lists).
    #[test]
    fn common_unproven_rows_keep_their_reason_even_with_a_passing_sample() {
        let mut m = map();
        let reason = "the game overwrites this value every frame";
        let row = m.get_mut("plans").unwrap().rows.get_mut("cap").unwrap();
        row.state = Some("unproven".into());
        row.reason = Some(reason.into());
        for samples in [json!([cap(json!({}))]), json!([])] {
            let j = judge(&m, &proof(samples), &want());
            assert!(j.blockers.is_empty(), "{:?}", j.blockers);
            let r = &j.rows["plans.cap"];
            assert_eq!(r.state, "unproven", "{r:?}");
            assert_eq!(r.reason.as_deref(), Some(reason));
            assert!(r.provenance.is_none());
            assert_eq!(j.ok, (0, 1));
        }
        // A real storage failure is still changed, not hidden by the missing reader.
        let j = judge(&m, &proof(json!([cap(json!({"touched": [[11, 2]]}))])), &want());
        assert_eq!(j.rows["plans.cap"].state, "changed");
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
            (|p, _| p.samples[0].trip.field = "gadgets.tier".into(), "not a client-local row it can prove"),
            (|p, _| p.samples[0].trip.field = "gadgets.size".into(), "not a client-local row it can prove"),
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
    fn producing_a_proof_never_deletes_an_existing_output() {
        let d = std::env::temp_dir().join(format!("kilnctl-client-offline-keep-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(d.join("client-offline")).unwrap();
        let sentinel = d.join("client-offline/keep");
        std::fs::write(&sentinel, "unchanged").unwrap();
        let result = produce(&d.join("tree"), &d, &d.join("game"), &d.join("refl.json"), CLIENT, &want().regmap_digest, &archive());
        assert!(result.is_err());
        assert_eq!(std::fs::read_to_string(&sentinel).ok().as_deref(), Some("unchanged"), "a failed proof must not delete pre-existing output");
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn the_archive_is_the_backup_pair_a_loader_kept_else_the_folders_own() {
        let d = std::env::temp_dir().join(format!("kilnctl-client-offline-archive-{}", std::process::id()));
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
