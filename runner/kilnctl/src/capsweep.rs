// SPDX-License-Identifier: MIT
//! The lab gate's capability sweep (docs/kiln/sigport.md, "The lab gate"): the new build's `kiln/state/capabilities.json`
//! from the gate copy against the baseline's, so a feature cannot go off without anyone saying so. On 12-01 (server
//! 27054986) the gate's pass/fail counts were green while the level guard, item options/sockets and ai.target were off;
//! work-69's cap_diff.py found them by hand. This is that comparison, run by every gate.
//!
//! A row counts when, compared with the baseline, it is off on the new build only, lowered (available -> pending),
//! available with its reason gone or changed (digits and hex masked, as the gate masks FAIL lines), or missing. Such a row
//! is explained when the new build's record says so: a `holds` entry (`[{feature, reason}]`, read defensively; it may be
//! absent) or a feature set off in `features`, naming the row itself or a row its reason says it needs (`needs X: ...`).
//! Unexplained rows turn the gate red; explained ones are listed as info.
use serde::{Deserialize, Serialize};
use serde_json::Value;
use std::collections::{BTreeMap, BTreeSet};

/// The capability table, relative to the game folder (docs/kiln/services/caps.md).
pub const CAPS_REL: &str = "kiln/state/capabilities.json";

/// One row of capabilities.json.
#[derive(Debug, Clone, PartialEq, Default)]
pub struct Row {
    pub state: String,
    pub reason: String,
    pub text: String,
    pub source: String,
}

/// A capabilities.json: the exe it was written on and its rows by name.
#[derive(Debug, Clone, Default)]
pub struct Snapshot {
    pub sha256: String,
    pub rows: BTreeMap<String, Row>,
}

pub fn parse(text: &str) -> Result<Snapshot, String> {
    let v: Value = serde_json::from_str(text).map_err(|e| format!("not JSON: {e}"))?;
    let list = v.get("capabilities").and_then(Value::as_array).ok_or("no capabilities list")?;
    let s = |r: &Value, k: &str| r.get(k).and_then(Value::as_str).unwrap_or("").to_string();
    let mut rows = BTreeMap::new();
    for r in list {
        let name = s(r, "name");
        if name.is_empty() {
            continue;
        }
        rows.insert(name, Row { state: s(r, "state"), reason: s(r, "reason"), text: s(r, "reasonText"), source: s(r, "source") });
    }
    let sha256 = v.get("exe").and_then(|e| e.get("sha256")).and_then(Value::as_str).unwrap_or("").to_string();
    Ok(Snapshot { sha256, rows })
}

/// available 2, pending 1, anything else (unavailable, an unknown word) 0.
fn rank(state: &str) -> u8 {
    match state {
        "available" => 2,
        "pending" => 1,
        _ => 0,
    }
}

/// Digit runs to '#', `0x<hex>` to `0x#`: a build number, a count or an offset in a reason is no change of the reason.
/// Masking a masked text changes nothing (a baseline may keep masked kiln.log lines).
pub fn mask(s: &str) -> String {
    let b = s.as_bytes();
    let mut out = String::with_capacity(s.len());
    let mut i = 0;
    let hexish = |c: &u8| c.is_ascii_hexdigit() || *c == b'#';
    while i < b.len() {
        if b[i] == b'0' && matches!(b.get(i + 1), Some(b'x' | b'X')) && b.get(i + 2).is_some_and(hexish) {
            out.push_str("0x#");
            i += 2;
            while i < b.len() && hexish(&b[i]) {
                i += 1;
            }
        } else if b[i].is_ascii_digit() {
            out.push('#');
            while i < b.len() && b[i].is_ascii_digit() {
                i += 1;
            }
        } else {
            let c = s[i..].chars().next().expect("in bounds");
            out.push(c);
            i += c.len_utf8();
        }
    }
    out
}

/// What the build record says is off on purpose.
#[derive(Debug, Clone, Default)]
pub struct Explanations {
    /// `holds: [{feature, reason} | {capability, reason}]` (sigport.md "Holds"), as (name, reason as the core shows it)
    pub holds: Vec<(String, String)>,
    /// features the record has `false`
    pub off: Vec<String>,
}

/// kiln.caps' name rule (caps.cpp name_ok, gates.cpp capability_name): 1 to 96 bytes of `[A-Za-z0-9._/-]`. The core
/// ignores a hold of any other name, so it explains nothing either.
fn cap_name(n: &str) -> bool {
    !n.is_empty() && n.len() <= 96 && n.bytes().all(|c| c.is_ascii_alphanumeric() || matches!(c, b'.' | b'_' | b'/' | b'-'))
}

/// The core's reason for a hold that gives none (native/core/src/config.cpp build_holds).
const NO_REASON: &str = "Kiln keeps it off on this game build (its build record gives no reason)";

impl Explanations {
    /// From a build record; anything missing or of another shape is simply no explanation. Never looser than the core
    /// (config.cpp build_holds): a name it would ignore explains nothing, and the shapes it takes with a warning (a bare
    /// string, an entry with both keys) explain nothing here, so the gate stays red until the record is written right.
    pub fn from_record(record: &Value) -> Self {
        let mut e = Explanations::default();
        for h in record.get("holds").and_then(Value::as_array).into_iter().flatten() {
            // {feature, reason} names a sigdb feature, {capability, reason} a capability row (exactly one of the two);
            // matched alike. Any other shape explains nothing.
            let (f, c) = (h.get("feature").and_then(Value::as_str), h.get("capability").and_then(Value::as_str));
            let f = match (f, c) {
                (Some(f), None) | (None, Some(f)) => f,
                _ => continue,
            };
            if !cap_name(f) {
                continue;
            }
            // as the core shows it: the reason as written, or its default when there is none
            let why = h.get("reason").and_then(Value::as_str).filter(|r| !r.trim().is_empty()).unwrap_or(NO_REASON);
            e.holds.push((f.to_string(), why.to_string()));
        }
        for (f, v) in record.get("features").and_then(Value::as_object).into_iter().flatten() {
            if v == &Value::Bool(false) && cap_name(f) {
                e.off.push(f.clone());
            }
        }
        e
    }

    /// The record's word for this row: a hold or an off feature that is the row itself (the core holds exact names, so a
    /// hold of `items.gear` says nothing about `items.gear.armor`), or that the row's new reason says it needs (`needs
    /// gems.craft: ...`, the form kiln.caps' helpers write); a hold also when the reason carries the core's held text
    /// for it (`game test pending: <its reason> (held on this game build)`, a dependent that passes the row on). A row
    /// that merely names the feature (`a server sends markers (markers.send)`) is not explained by it.
    pub fn explain(&self, name: &str, text: &str) -> Option<String> {
        for (f, why) in &self.holds {
            if f == name || needs(text, f) || text.contains(&format!("{HELD_TEXT}{why}{HELD_TAIL}")) {
                return Some(format!("held in the build record ({f}: {why})"));
            }
        }
        for f in &self.off {
            if f == name || needs(text, f) {
                return Some(format!("off in the build record ({f})"));
            }
        }
        None
    }
}

/// The first 12 characters of an exe's sha256 as a file gave it (never splits a character of a malformed one).
pub fn short(sha: &str) -> String {
    sha.chars().take(12).collect()
}

/// Why a server build record cannot explain anything on exe `sha`, or None when it can (or there is none: Null). The
/// core applies a record's holds only when its `sha256` is that exe and its `side`, if given, is server
/// (native/core/src/config.cpp build_holds); its `features` are of that exe too.
pub fn record_problem(record: &Value, sha: &str) -> Option<String> {
    if record.is_null() {
        return None;
    }
    let Some(o) = record.as_object() else { return Some("the build record is no JSON object".into()) };
    match o.get("sha256").and_then(Value::as_str) {
        Some(s) if s == sha => {}
        Some(s) => return Some(format!("the build record names another exe ({})", short(s))),
        None => return Some("the build record names no exe (no sha256)".into()),
    }
    match o.get("side") {
        None => None,
        Some(s) if s.as_str() == Some("server") => None,
        Some(s) => Some(format!("the build record is for side {s}, not server")),
    }
}

/// The core's text of a row the build record holds (native/core/src/gates.h kBuildHoldText + reason + kBuildHoldTail).
const HELD_TEXT: &str = "game test pending: ";
const HELD_TAIL: &str = " (held on this game build)";

fn ident(c: u8) -> bool {
    c.is_ascii_alphanumeric() || c == b'_' || c == b'-'
}

/// `text` says it needs `name` as a whole name: `needs gems.craft: ...` (not `needs gems.crafting`, not a text that only
/// names it). A chain (`needs abilities.natives: needs gems.craft: ...`) needs each.
fn needs(text: &str, name: &str) -> bool {
    if name.is_empty() {
        return false;
    }
    let t = text.as_bytes();
    let mut from = 0;
    while let Some(i) = text[from..].find(name).map(|i| i + from) {
        let j = i + name.len();
        let after = j >= t.len() || !(ident(t[j]) || ((t[j] == b'.' || t[j] == b'/') && t.get(j + 1).is_some_and(|c| ident(*c))));
        if after && text[..i].ends_with("needs ") {
            return true;
        }
        from = i + name.len();
    }
    false
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "kebab-case")]
pub enum Kind {
    /// available or pending on the baseline, unavailable on the new build
    Off,
    /// available on the baseline, pending on the new build
    Lowered,
    /// available on both, the reason code or (masked) text changed or is gone
    Reason,
    /// the row is not in the new build's table at all
    Missing,
    /// a row only the new build has, and it is not available (info: no feature of the baseline went off)
    New,
}

impl Kind {
    fn word(self) -> &'static str {
        match self {
            Kind::Off => "off",
            Kind::Lowered => "lowered",
            Kind::Reason => "reason",
            Kind::Missing => "missing",
            Kind::New => "new",
        }
    }
}

/// One row that changed.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Change {
    pub name: String,
    pub kind: Kind,
    pub old_state: String,
    /// "" when the row is missing
    pub new_state: String,
    /// the new build's reason code and text (the old one's for a missing row)
    pub reason: String,
    pub reason_text: String,
    /// the baseline's reason text (shown for `reason` changes)
    #[serde(default, skip_serializing_if = "String::is_empty")]
    pub old_reason_text: String,
    pub source: String,
    /// None: unexplained, and the gate is red
    pub explained_by: Option<String>,
}

impl Change {
    pub fn blocking(&self) -> bool {
        self.explained_by.is_none()
    }

    pub fn line(&self) -> String {
        let why = if self.reason_text.is_empty() {
            if self.reason.is_empty() || self.reason == "none" { "no reason given".to_string() } else { self.reason.clone() }
        } else if self.reason.is_empty() || self.reason == "none" {
            self.reason_text.clone()
        } else {
            format!("{}: {}", self.reason, self.reason_text)
        };
        let what = match self.kind {
            Kind::Missing => format!("{} -> no row", self.old_state),
            Kind::Reason => format!("available, reason {:?} -> {:?}", self.old_reason_text, self.reason_text),
            Kind::New => format!("new row, {}", self.new_state),
            _ => format!("{} -> {}", self.old_state, self.new_state),
        };
        let tail = if self.kind == Kind::Reason { String::new() } else { format!(" ({why})") };
        let src = if self.source.is_empty() { String::new() } else { format!(" [{}]", self.source) };
        let by = self.explained_by.as_ref().map(|e| format!("; {e}")).unwrap_or_default();
        format!("{} {}: {what}{tail}{src}{by}", self.kind.word(), self.name)
    }
}

/// The sweep's part of the gate result (`capabilities` in `<sha12>-<time>.json`); its `changes` with kind off, lowered or
/// missing are the build's off list for the notes, each with the record's reason when it has one.
#[derive(Debug, Clone, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Sweep {
    /// false: nothing compared (see `note`); the gate is not red for that alone
    pub compared: bool,
    pub baseline_sha256: String,
    pub sha256: String,
    pub baseline_rows: usize,
    pub rows: usize,
    pub changes: Vec<Change>,
    pub unexplained: usize,
    #[serde(default, skip_serializing_if = "String::is_empty")]
    pub note: String,
    /// The OFFs in kiln.log that only the new build's gate printed: services that switch a part off while its row still
    /// says available, as kiln.content's level guard and kiln.items' options did on 12-01. Each OFF of a line is its own
    /// entry and fails unless the record explains it (the rows' matching, by the name in brackets right after the OFF);
    /// an OFF the baseline printed too (same tag, same words before it, digits masked) is not listed. Until rows come
    /// from the check that gates their code (option C part a).
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub log_off: Vec<LogOff>,
}

/// One OFF in kiln.log only the new build printed.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct LogOff {
    /// the whole line, from its source tag on
    pub line: String,
    /// the tag and the clause of the line that says this OFF (`[service:kiln-content.dll] level guard OFF (content.level_guard)`)
    #[serde(default)]
    pub part: String,
    /// None: unexplained, and the gate is red
    pub explained_by: Option<String>,
}

impl Sweep {
    pub fn not_compared(note: String) -> Self {
        Sweep { note, ..Default::default() }
    }

    pub fn blocking(&self) -> impl Iterator<Item = &Change> {
        self.changes.iter().filter(|c| c.blocking())
    }

    /// The new build's OFFs the baseline's log did not have, each with the record's word for it (`unexplained` counts the
    /// unexplained ones too). Per OFF, not per line: one held name on kiln.content's resolve line must not pass another
    /// OFF on the same line.
    pub fn add_log_off(&mut self, base: &[String], new: &[String], record: &Value) {
        let ex = Explanations::from_record(record);
        let known: BTreeSet<(String, String)> = base.iter().flat_map(|l| off_parts(l)).map(|p| p.key).collect();
        let mut listed = BTreeSet::new();
        for line in new {
            for p in off_parts(line) {
                if known.contains(&p.key) || !listed.insert(p.key.clone()) {
                    continue;
                }
                let explained_by = ex.explain(p.name.as_deref().unwrap_or(""), &p.text);
                self.unexplained += usize::from(explained_by.is_none());
                self.log_off.push(LogOff { line: line.clone(), part: p.text, explained_by });
            }
        }
    }

    /// The gate's red reason, or None.
    pub fn reason(&self) -> Option<String> {
        let mut out = Vec::new();
        let names: Vec<String> = self.blocking().map(|c| format!("{} ({})", c.name, c.kind.word())).collect();
        if !names.is_empty() {
            out.push(format!("capabilities: {} row(s) changed against the baseline and the build record does not say why (a hold \
                              or a feature off): {}", names.len(), names.join(", ")));
        }
        let parts: Vec<&str> = self.log_off.iter().filter(|l| l.explained_by.is_none()).map(|l| l.part.as_str()).collect();
        if !parts.is_empty() {
            out.push(format!("kiln.log: {} OFF(s) only on this build and the build record does not say why: {}", parts.len(),
                parts.join(" | ")));
        }
        (!out.is_empty()).then(|| out.join("; "))
    }

    /// The report's text: every change, the unexplained first.
    pub fn lines(&self) -> Vec<String> {
        let mut out = Vec::new();
        if !self.compared {
            out.push(format!("capabilities: not compared: {}", self.note));
            return out;
        }
        let explained = self.changes.len() + self.log_off.len() - self.unexplained;
        out.push(format!(
            "capabilities: {} rows vs {} on the baseline {}: {} unexplained, {} explained (rows and kiln.log OFF lines)",
            self.rows, self.baseline_rows, short(&self.baseline_sha256), self.unexplained, explained
        ));
        if !self.note.is_empty() {
            out.push(format!("  note: {}", self.note));
        }
        for c in self.changes.iter().filter(|c| c.blocking()) {
            out.push(format!("  FAIL {}", c.line()));
        }
        for l in self.log_off.iter().filter(|l| l.explained_by.is_none()) {
            out.push(format!("  FAIL kiln.log, only on this build: {}", l.part));
        }
        for c in self.changes.iter().filter(|c| !c.blocking()) {
            out.push(format!("  info {}", c.line()));
        }
        for l in self.log_off.iter().filter(|l| l.explained_by.is_some()) {
            out.push(format!("  info kiln.log, only on this build: {}; {}", l.part, l.explained_by.as_deref().unwrap_or("")));
        }
        out
    }
}

/// Compares the new build's table with the baseline's. `record` is the new build's record (Null when there is none).
pub fn sweep(base: &Snapshot, new: &Snapshot, record: &Value) -> Sweep {
    let ex = Explanations::from_record(record);
    let mut changes = Vec::new();
    for (name, o) in &base.rows {
        let Some(n) = new.rows.get(name) else {
            // by its name only: the baseline's reason says why the row was there, not why it went
            let explained_by = if rank(&o.state) == 0 { Some("it was off on the baseline too".to_string()) } else { ex.explain(name, "") };
            changes.push(Change {
                name: name.clone(), kind: Kind::Missing, old_state: o.state.clone(), new_state: String::new(), reason: o.reason.clone(),
                reason_text: o.text.clone(), old_reason_text: String::new(), source: o.source.clone(), explained_by,
            });
            continue;
        };
        let kind = if rank(&n.state) < rank(&o.state) {
            if rank(&n.state) == 0 { Kind::Off } else { Kind::Lowered }
        } else if rank(&o.state) == 2 && rank(&n.state) == 2 && (o.reason != n.reason || mask(&o.text) != mask(&n.text)) {
            Kind::Reason
        } else {
            continue;
        };
        changes.push(Change {
            name: name.clone(), kind, old_state: o.state.clone(), new_state: n.state.clone(), reason: n.reason.clone(),
            reason_text: n.text.clone(), old_reason_text: if kind == Kind::Reason { o.text.clone() } else { String::new() },
            source: n.source.clone(), explained_by: ex.explain(name, &n.text),
        });
    }
    for (name, n) in &new.rows {
        if !base.rows.contains_key(name) && rank(&n.state) < 2 {
            changes.push(Change {
                name: name.clone(), kind: Kind::New, old_state: String::new(), new_state: n.state.clone(), reason: n.reason.clone(),
                reason_text: n.text.clone(), old_reason_text: String::new(), source: n.source.clone(),
                explained_by: Some(ex.explain(name, &n.text).unwrap_or_else(|| "not on the baseline".to_string())),
            });
        }
    }
    let unexplained = changes.iter().filter(|c| c.blocking()).count();
    Sweep {
        compared: true,
        baseline_sha256: base.sha256.clone(),
        sha256: new.sha256.clone(),
        baseline_rows: base.rows.len(),
        rows: new.rows.len(),
        changes,
        unexplained,
        note: String::new(),
        log_off: Vec::new(),
    }
}

/// kiln.log lines of Kiln and its services (not mods') that say a part is OFF, from the source tag on (timestamp
/// stripped). Kept as printed: the comparison masks digits itself (`off_parts`), the record's names stay readable.
pub fn log_off_lines(text: &str) -> Vec<String> {
    let mut out = BTreeSet::new();
    for line in text.lines() {
        let line = line.trim_end_matches('\r');
        // "[I 08:36:26.585] [service:kiln-content.dll] ..." -> from the source tag on
        let Some(at) = line.find("] [").map(|i| i + 2).or_else(|| line.starts_with('[').then_some(0)) else { continue };
        let rest = &line[at..];
        if rest.starts_with("[mod:") || !(rest.starts_with("[service:") || rest.starts_with("[kiln]") || rest.starts_with("[plugin:") || rest.starts_with("[early:")) {
            continue;
        }
        if off_word(rest).is_some() {
            out.insert(rest.to_string());
        }
    }
    out.into_iter().collect()
}

/// Byte offset of the first word OFF in `s` (not inside a longer word such as OFFSET).
fn off_word(s: &str) -> Option<usize> {
    let b = s.as_bytes();
    let mut from = 0;
    while let Some(i) = s[from..].find("OFF").map(|i| i + from) {
        let j = i + 3;
        if (i == 0 || !b[i - 1].is_ascii_alphanumeric()) && (j >= b.len() || !b[j].is_ascii_alphanumeric()) {
            return Some(i);
        }
        from = j;
    }
    None
}

/// One OFF of a kiln.log line: a clause of it (split at `,` and `;` outside brackets) that says OFF. One line can hold
/// several (kiln.content's resolve line, kiln.rules' hooks line), and each is judged on its own.
#[derive(Debug, Clone, PartialEq)]
struct OffPart {
    /// what the comparison matches, digits masked: the line's source tag and the clause's text before its OFF
    /// (`[service:kiln-content.dll]`, `level guard`), so a service that starts naming its feature is no new OFF
    key: (String, String),
    /// the tag and the clause as printed
    text: String,
    /// the name in brackets right after that OFF (`OFF (content.level_guard)`), when it is one
    name: Option<String>,
}

fn off_parts(line: &str) -> Vec<OffPart> {
    let line = line.trim();
    let (tag, msg) = match line.find(']') {
        Some(i) if line.starts_with('[') => (&line[..=i], &line[i + 1..]),
        _ => ("", line),
    };
    let mut clauses = Vec::new();
    let (mut depth, mut start) = (0usize, 0);
    for (i, c) in msg.char_indices() {
        match c {
            '(' | '[' | '{' => depth += 1,
            ')' | ']' | '}' => depth = depth.saturating_sub(1),
            ',' | ';' if depth == 0 => {
                clauses.push(&msg[start..i]);
                start = i + 1;
            }
            _ => {}
        }
    }
    clauses.push(&msg[start..]);
    let mut out = Vec::new();
    for c in clauses {
        let c = c.trim();
        let Some(at) = off_word(c) else { continue };
        let name = c[at + 3..].trim_start().strip_prefix('(').and_then(|r| r.split_once(')')).map(|(n, _)| n.trim())
            .filter(|n| cap_name(n)).map(str::to_string);
        out.push(OffPart { key: (mask(tag), mask(c[..at].trim())), text: format!("{tag} {c}").trim().to_string(), name });
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    fn fixture(case: &str, side: &str) -> Snapshot {
        let path = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("tests/fixtures/capsweep").join(case).join(format!("{side}.capabilities.json"));
        parse(&std::fs::read_to_string(&path).unwrap_or_else(|e| panic!("{}: {e}", path.display()))).unwrap()
    }

    fn record(case: &str) -> Value {
        let path = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("tests/fixtures/capsweep").join(case).join("record.json");
        serde_json::from_str(&std::fs::read_to_string(path).unwrap()).unwrap()
    }

    fn names(s: &Sweep) -> Vec<(String, Kind)> {
        s.blocking().map(|c| (c.name.clone(), c.kind)).collect()
    }

    /// 12-01, server 27054986: kiln.content's item-level guard off on the new build (its clamp's captures did not fit
    /// ItemInfo). The noise around it (build names and counts in available rows' reasons) is not a change.
    #[test]
    fn level_guard_off_fails_until_the_record_says_why() {
        let (old, new) = (fixture("level-guard", "old"), fixture("level-guard", "new"));
        let s = sweep(&old, &new, &Value::Null);
        assert!(s.compared);
        assert_eq!(names(&s), vec![("content.level_guard".to_string(), Kind::Off)], "{:#?}", s.changes);
        assert!(s.reason().unwrap().contains("content.level_guard (off)"));
        let text = s.lines().join("\n");
        assert!(text.contains("FAIL off content.level_guard: available -> unavailable (symbol-missing: "), "{text}");
        assert!(!text.contains("engine.profile") && !text.contains("types.impact_names"), "masked build names and counts: {text}");
        // the record has the feature off: explained, listed, not red
        let s = sweep(&old, &new, &record("level-guard"));
        assert_eq!(s.unexplained, 0, "{:#?}", s.changes);
        assert!(s.reason().is_none());
        assert_eq!(s.changes[0].explained_by.as_deref(), Some("off in the build record (content.level_guard)"));
        assert!(s.lines().join("\n").contains("info off content.level_guard"));
    }

    /// 12-01: items.pide_options and gems.sockets (sockets use pide's symbols) off together; a hold of pide explains
    /// both (gems.sockets' reason names it); items.give_equip, off on the same build for its own reason, stays red.
    #[test]
    fn pide_and_sockets_off_are_explained_by_one_hold() {
        let (old, new) = (fixture("pide-sockets", "old"), fixture("pide-sockets", "new"));
        let s = sweep(&old, &new, &Value::Null);
        assert_eq!(names(&s), vec![
            ("gems.sockets".to_string(), Kind::Off),
            ("items.give_equip".to_string(), Kind::Off),
            ("items.pide_options".to_string(), Kind::Off),
        ]);
        let s = sweep(&old, &new, &record("pide-sockets"));
        assert_eq!(names(&s), vec![("items.give_equip".to_string(), Kind::Off)], "{:#?}", s.changes);
        let by: BTreeMap<&str, &str> = s.changes.iter().map(|c| (c.name.as_str(), c.explained_by.as_deref().unwrap_or("-"))).collect();
        assert!(by["items.pide_options"].starts_with("held in the build record (items.pide_options: gear options at creation"), "{by:?}");
        assert!(by["gems.sockets"].starts_with("held in the build record (items.pide_options"), "named in its reason: {by:?}");
    }

    /// 12-01: kiln.world's ai.target codec checked DynamicAggro at 0xb20 bytes (the game's is now 0xaf0). The row going
    /// off, and the row not registered at all, both fail; a hold explains either.
    #[test]
    fn ai_target_off_or_missing_fails_and_a_hold_explains_it() {
        let old = fixture("ai-target", "old");
        let s = sweep(&old, &fixture("ai-target", "new"), &Value::Null);
        assert_eq!(names(&s), vec![("gate.ai_target".to_string(), Kind::Off)], "{:#?}", s.changes);
        assert!(s.lines().join("\n").contains("DynamicAggro is 0xaf0 bytes"), "the reason is in the report");
        let s = sweep(&old, &fixture("ai-target", "new-missing"), &Value::Null);
        assert_eq!(names(&s), vec![("gate.ai_target".to_string(), Kind::Missing)]);
        assert!(s.lines().join("\n").contains("FAIL missing gate.ai_target: available -> no row"));
        let s = sweep(&old, &fixture("ai-target", "new-missing"), &record("ai-target"));
        assert_eq!(s.unexplained, 0);
        // the hold is also the off list's reason
        assert!(s.changes[0].explained_by.as_deref().unwrap().contains("Gate ai.target writes and holds are off"));
    }

    #[test]
    fn lowered_and_reason_changes_count_and_masking_ignores_numbers() {
        let row = |state: &str, reason: &str, text: &str| Row { state: state.into(), reason: reason.into(), text: text.into(), source: "sigdb".into() };
        let snap = |rows: Vec<(&str, Row)>| Snapshot { sha256: "a".repeat(64), rows: rows.into_iter().map(|(n, r)| (n.to_string(), r)).collect() };
        let old = snap(vec![
            ("a.low", row("available", "none", "")),
            ("a.text", row("available", "none", "checked against reflection")),
            ("a.code", row("available", "none", "")),
            ("a.num", row("available", "none", "38 of 39 fields at 0xb20 on enshrouded-server-26430253")),
            ("a.offboth", row("unavailable", "wrong-side", "client only")),
            ("a.gone", row("unavailable", "wrong-side", "client only")),
            ("a.up", row("pending", "session", "")),
        ]);
        let new = snap(vec![
            ("a.low", row("pending", "session", "waits for the world")),
            ("a.text", row("available", "none", "")),
            ("a.code", row("available", "faulted", "")),
            ("a.num", row("available", "none", "39 of 39 fields at 0xaf0 on enshrouded-server-27054986")),
            ("a.offboth", row("unavailable", "symbol-missing", "other reason")),
            ("a.up", row("available", "none", "")),
            ("b.added", row("unavailable", "symbol-missing", "new and off")),
        ]);
        let s = sweep(&old, &new, &Value::Null);
        assert_eq!(names(&s), vec![
            ("a.code".to_string(), Kind::Reason),
            ("a.low".to_string(), Kind::Lowered),
            ("a.text".to_string(), Kind::Reason),
        ]);
        let info: Vec<(&str, Kind)> = s.changes.iter().filter(|c| !c.blocking()).map(|c| (c.name.as_str(), c.kind)).collect();
        assert_eq!(info, vec![("a.gone", Kind::Missing), ("b.added", Kind::New)], "an off row going and a new off row are info");
        let text = s.lines().join("\n");
        assert!(text.contains("FAIL reason a.text: available, reason \"checked against reflection\" -> \"\""), "{text}");
        assert!(text.contains("FAIL lowered a.low: available -> pending (session: waits for the world)"), "{text}");
        assert_eq!(mask("0x1b0 x 12, v0.2"), "0x# x #, v#.#");
    }

    #[test]
    fn the_record_is_read_defensively() {
        // names the core ignores (caps' name rule: no blank, no space, at most 96 bytes) explain nothing either
        for r in [json!(null), json!({}), json!({"holds": null}), json!({"holds": "x"}), json!({"holds": [1, "x.y", {"reason": "r"}, {"feature": ""}, {"feature": 3}, {"feature": "a", "capability": "b"}]}),
                  json!({"holds": [{"feature": " items.gear", "reason": "r"}, {"capability": "a b"}, {"feature": "x".repeat(97)}]}),
                  json!({"features": []}), json!({"features": {"x": true, "y": "static", "z": "off", "w": "held", "": false, "a b": false}})] {
            let e = Explanations::from_record(&r);
            assert!(e.holds.is_empty() && e.off.is_empty(), "{r}: {e:?}");
        }
        let e = Explanations::from_record(&json!({"holds": [{"feature": "tools.actions"}, {"feature": "gems.craft", "reason": "  "}, {"capability": "gate.ai_target", "reason": "r "}],
                                                  "features": {"a.b": false, "c": "off"}}));
        // the reason as the core shows it: as written, or the core's default when there is none
        assert_eq!(e.holds, vec![("tools.actions".to_string(), NO_REASON.to_string()), ("gems.craft".to_string(), NO_REASON.to_string()),
                                 ("gate.ai_target".to_string(), "r ".to_string())]);
        assert_eq!(e.off, vec!["a.b".to_string()]);
        assert!(e.explain("y", &format!("needs q: game test pending: {NO_REASON} (held on this game build)")).is_some());
        assert!(e.explain("y", "game test pending: r (held on this game build)").is_none(), "the reason as written, 'r '");
        // nothing explains a log OFF part without a name, whatever the record has
        assert!(Explanations::from_record(&json!({"features": {"": false}})).explain("", "level guard OFF").is_none());
        assert!(e.explain("tools.actions", "").is_some() && e.explain("a.b", "").is_some(), "the row itself");
        assert!(e.explain("tools.actions.add", "").is_none() && e.explain("a.b/c", "").is_none(), "the core holds exact names, no children");
        assert!(e.explain("gems.sources", "needs gems.craft: symbol @gems/GemAction.calls").is_some(), "a row that needs it");
        assert!(e.explain("x", "needs abilities.natives: needs gems.craft: symbol missing").is_some(), "a chain");
        assert!(e.explain("gems.crafting", "").is_none() && e.explain("x", "needs gems.crafts").is_none() && e.explain("x", "needs gems.craft.x").is_none());
        assert!(e.explain("a.bc", "").is_none());
        // a reason that only names it is no explanation (real texts: "a server sends markers (markers.send)")
        assert!(e.explain("x", "symbol-missing; see gems.craft").is_none() && e.explain("x", "gems.craft's clamp moved").is_none());
        assert!(e.explain("x", "(gate.ai_target) needs a world").is_none());
    }

    /// The core holds exact names: on server 27054986's record items.gear and items.gear.armor are both sigdb features,
    /// so a hold of items.gear does not explain items.gear.armor going off for its own reason.
    #[test]
    fn a_hold_explains_its_row_and_its_dependents_not_its_children() {
        let row = |state: &str, reason: &str, text: &str| Row { state: state.into(), reason: reason.into(), text: text.into(), source: "sigdb".into() };
        let snap = |rows: Vec<(&str, Row)>| Snapshot { sha256: "a".repeat(64), rows: rows.into_iter().map(|(n, r)| (n.to_string(), r)).collect() };
        let old = snap(vec![
            ("items.gear", row("available", "none", "")),
            ("items.gear.armor", row("available", "none", "")),
            ("items.gear.read", row("available", "none", "")),
            ("markers.world", row("available", "none", "")),
            ("items.copy", row("available", "none", "")),
            ("items.near", row("available", "none", "")),
            ("gate.ai_target", row("available", "none", "frame markers.send: 0xb20 bytes")),
        ]);
        let why = "the game moved gear rolls; Kiln has not re-checked them";
        let held = format!("game test pending: {why} (held on this game build)");
        let new = snap(vec![
            ("items.gear", row("unavailable", "policy", &held)),
            ("items.gear.armor", row("unavailable", "symbol-missing", "symbol @items/Gear.armor: 0 matches")),
            ("items.gear.read", row("unavailable", "service-missing", &format!("needs items.gear: {held}"))),
            ("markers.world", row("unavailable", "faulted", "its hook failed; a server sends markers (markers.send)")),
            ("items.copy", row("unavailable", "policy", &held)),
            ("items.near", row("unavailable", "faulted", "the game moved gear rolls; Kiln has not re-checked them, and its hook failed")),
        ]);
        let rec = json!({"holds": [{"feature": "items.gear", "reason": why}, {"capability": "markers.send", "reason": "markers wait"}]});
        let s = sweep(&old, &new, &rec);
        assert_eq!(names(&s), vec![
            ("gate.ai_target".to_string(), Kind::Missing),
            ("items.gear.armor".to_string(), Kind::Off),
            ("items.near".to_string(), Kind::Off),
            ("markers.world".to_string(), Kind::Off),
        ], "{:#?}", s.changes);
        let by: BTreeMap<&str, &str> = s.changes.iter().map(|c| (c.name.as_str(), c.explained_by.as_deref().unwrap_or("-"))).collect();
        assert!(by["items.gear"].starts_with("held in the build record (items.gear: "), "{by:?}");
        assert!(by["items.gear.read"].starts_with("held in the build record (items.gear: "), "needs it: {by:?}");
        assert!(by["items.copy"].starts_with("held in the build record (items.gear: "), "passes the held text on: {by:?}");
    }

    #[test]
    fn capabilities_files_parse_defensively() {
        assert!(parse("nope").is_err());
        assert!(parse("{}").is_err());
        let s = parse(r#"{"exe": {"sha256": "ab"}, "capabilities": [{"name": "x", "state": "available"}, {"state": "pending"}, 3]}"#).unwrap();
        assert_eq!(s.sha256, "ab");
        assert_eq!(s.rows.len(), 1);
        assert_eq!(s.rows["x"].reason, "");
    }

    /// kiln.log, 12-01 gate round 3: the lines only the new build printed (level guard, pide, sockets) are listed;
    /// mods' lines and lines both builds print are not.
    #[test]
    fn log_off_lines_only_on_the_new_build() {
        let old = "[I 08:34:34.378] [service:kiln-content.dll] resolved: items on (map +0x38), stack guard available, level guard available\n\
[I 08:34:34.466] [service:kiln-rules.dll] hooks: flight on, player compass OFF, near OFF/OFF\n\
[I 08:34:40.000] [mod:items-test] items-test: OFF switch\n";
        let new = "[I 08:36:26.585] [service:kiln-content.dll] resolved: items on (map +0x38), stack guard available, level guard OFF\n\
[I 08:36:26.611] [service:kiln-items.dll] gear options at creation (KILN_ITEMS_UNLOCK, KILN_ITEMS_GEM_SLOT): OFF (items.pide_options)\n\
[I 08:36:26.611] [service:kiln-items.dll] gem sockets on any gear (GEM_SLOT_ANY, DYE, DURABILITY, gemSlotOverride, socket_roll): OFF (gems.sockets)\n\
[I 08:36:26.673] [service:kiln-rules.dll] hooks: flight on, player compass OFF, near OFF/OFF\r\n\
[I 08:36:40.000] [mod:items-test] items-test: OFF switch other\n";
        let (o, n) = (log_off_lines(old), log_off_lines(new));
        assert_eq!(o.len(), 1, "{o:?}");
        assert_eq!(n.len(), 4, "kept as printed, the mod's line left out: {n:?}");
        // each fails unless the record explains it; a capability-row hold matches like a feature hold
        let mut s = Sweep { compared: true, ..Default::default() };
        s.add_log_off(&o, &n, &json!({"holds": [{"capability": "items.pide_options", "reason": "wait for the ItemInfo port"}],
                                      "features": {"gems.sockets": false}}));
        let parts: Vec<&str> = s.log_off.iter().map(|l| l.part.as_str()).collect();
        assert_eq!(parts, vec![
            "[service:kiln-content.dll] level guard OFF",
            "[service:kiln-items.dll] gear options at creation (KILN_ITEMS_UNLOCK, KILN_ITEMS_GEM_SLOT): OFF (items.pide_options)",
            "[service:kiln-items.dll] gem sockets on any gear (GEM_SLOT_ANY, DYE, DURABILITY, gemSlotOverride, socket_roll): OFF (gems.sockets)",
        ], "only the new OFFs; kiln.rules' OFFs were on the baseline too");
        assert!(s.log_off[0].line.starts_with("[service:kiln-content.dll] resolved: items on (map +0x38)"), "{:?}", s.log_off[0]);
        assert_eq!(s.unexplained, 1, "{:?}", s.log_off);
        let red = s.reason().unwrap();
        assert!(red.starts_with("kiln.log: 1 OFF(s)") && red.contains("level guard OFF") && !red.contains("pide"), "{red}");
        let text = s.lines().join("\n");
        assert!(text.contains("FAIL kiln.log, only on this build: [service:kiln-content.dll] level guard OFF"), "{text}");
        assert!(text.contains("OFF (items.pide_options); held in the build record (items.pide_options: wait for the ItemInfo port)"), "{text}");
        assert!(text.contains("OFF (gems.sockets); off in the build record (gems.sockets)"), "{text}");
        let mut none = Sweep { compared: true, ..Default::default() };
        none.add_log_off(&o, &o, &Value::Null);
        assert!(none.log_off.is_empty() && none.reason().is_none(), "lines on both builds are not listed");
    }

    /// kiln.content's resolve line names every OFF (content.cpp since 0.2.0-dev.32.5) on one line: a hold of one of them
    /// must not pass another. An OFF the baseline printed already (there without its name) is not new; kiln.rules'
    /// unnamed OFFs (`placement OFF (collider OFF, reported OFF)`) are one each, and nothing but a fix explains them.
    #[test]
    fn each_off_on_a_line_needs_its_own_explanation() {
        let old = vec![
            "[service:kiln-content.dll] resolved: reflection on, items OFF (map +0x38, loading flag +0x40), recipes on (map +0x50), drop tables on, stack guard available, level guard available".to_string(),
            "[service:kiln-rules.dll] hooks: flight on, placement on (collider on, reported on), player compass OFF, near OFF/OFF".to_string(),
        ];
        let new = vec![
            "[service:kiln-content.dll] resolved: reflection on, items OFF (content.items) (map +0x48, loading flag +0x50), recipes OFF (content.recipes) (map +0x60), drop tables on, stack guard available, level guard OFF (content.level_guard)".to_string(),
            "[service:kiln-rules.dll] hooks: flight on, placement OFF (collider OFF, reported OFF), player compass OFF, near OFF/OFF".to_string(),
        ];
        let rec = json!({"holds": [{"feature": "content.level_guard", "reason": "waits for the ItemInfo port"}]});
        let mut s = Sweep { compared: true, ..Default::default() };
        s.add_log_off(&old, &new, &rec);
        let got: Vec<(&str, bool)> = s.log_off.iter().map(|l| (l.part.as_str(), l.explained_by.is_some())).collect();
        assert_eq!(got, vec![
            ("[service:kiln-content.dll] recipes OFF (content.recipes) (map +0x60)", false),
            ("[service:kiln-content.dll] level guard OFF (content.level_guard)", true),
            ("[service:kiln-rules.dll] placement OFF (collider OFF, reported OFF)", false),
        ]);
        assert_eq!(s.unexplained, 2);
        let red = s.reason().unwrap();
        assert!(red.contains("recipes OFF (content.recipes)") && red.contains("placement OFF") && !red.contains("level guard"), "{red}");
        // a baseline kept masked (written before lines were kept as printed) compares the same
        let masked: Vec<String> = old.iter().map(|l| mask(l)).collect();
        let mut m = Sweep { compared: true, ..Default::default() };
        m.add_log_off(&masked, &new, &rec);
        assert_eq!(m.log_off, s.log_off);
        assert_eq!(mask(&mask("+0x1b0 v0.2")), mask("+0x1b0 v0.2"));
    }
}
