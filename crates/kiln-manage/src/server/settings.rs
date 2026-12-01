//! `enshrouded_server.json` (the game's server settings): read with the editor's schema, validated writes. The
//! value ranges are the ones the game reported. Unknown keys are kept as they are. The game
//! rewrites the file while it runs, so writes are refused then. Written with tabs, like the game does.

use super::instance::ServerInstance;
use crate::{Error, ErrorCode, Result};
use serde::{Deserialize, Serialize};
use serde_json::{json, Map, Value};
use std::path::Path;

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ServerSettings {
    pub path: String,
    pub values: serde_json::Value,
    /// The editor's schema: `{gameSettings: [{key, group, label, kind, min?, max?, options?, hint}], presets,
    /// permissions: [{key, field, label}], fields}` (kind: factor | bool | enum | minutes | int; minutes are stored as
    /// nanoseconds).
    #[serde(default)]
    pub schema: serde_json::Value,
    /// The game rewrites the file while it runs: edits are refused then.
    #[serde(default)]
    pub running: bool,
}

fn f(key: &str, group: &str, label: &str, lo: f64, hi: f64, hint: &str) -> Value {
    json!({"key": key, "group": group, "label": label, "kind": "factor", "min": lo, "max": hi, "hint": hint})
}
fn b(key: &str, group: &str, label: &str, hint: &str) -> Value {
    json!({"key": key, "group": group, "label": label, "kind": "bool", "hint": hint})
}
fn e(key: &str, group: &str, label: &str, options: &[&str], hint: &str) -> Value {
    json!({"key": key, "group": group, "label": label, "kind": "enum", "options": options, "hint": hint})
}
fn m(key: &str, group: &str, label: &str, lo: f64, hi: f64, hint: &str) -> Value {
    json!({"key": key, "group": group, "label": label, "kind": "minutes", "min": lo, "max": hi, "hint": hint})
}

/// The game settings the editor offers.
pub fn game_settings() -> Vec<Value> {
    vec![
        f("playerHealthFactor", "Player", "Health", 0.25, 4.0, ""),
        f("playerManaFactor", "Player", "Mana", 0.25, 4.0, ""),
        f("playerStaminaFactor", "Player", "Stamina", 0.25, 4.0, ""),
        f("playerBodyHeatFactor", "Player", "Body heat", 0.5, 2.0, "How long you stay warm in the cold"),
        f("playerDivingTimeFactor", "Player", "Diving time", 0.5, 2.0, ""),
        f("shroudTimeFactor", "Player", "Time in the Shroud", 0.5, 2.0, ""),
        b("enableDurability", "Survival", "Item durability", ""),
        b("enableStarvingDebuff", "Survival", "Starving debuff", ""),
        f("foodBuffDurationFactor", "Survival", "Food buff duration", 0.5, 2.0, ""),
        m("fromHungerToStarving", "Survival", "Hunger to starving", 5.0, 20.0, "Minutes"),
        e("tombstoneMode", "Survival", "On death", &["AddBackpackMaterials", "Everything", "NoTombstone"], "What goes into your tombstone"),
        b("enableGliderTurbulences", "Survival", "Glider turbulence", ""),
        e("weatherFrequency", "World", "Weather", &["Disabled", "Rare", "Normal", "Often"], ""),
        e("randomSpawnerAmount", "World", "Random enemy spawns", &["Few", "Normal", "Many", "Extreme", "Automatic"], ""),
        json!({"key": "flameLevelFogRemoval", "group": "World", "label": "Fog removal flame level", "kind": "int", "min": 0, "max": 20,
               "hint": "Flame level at which Shroud fog lifts"}),
        m("dayTimeDuration", "Time", "Day length", 2.0, 60.0, "Minutes"),
        m("nightTimeDuration", "Time", "Night length", 2.0, 60.0, "Minutes"),
        f("miningDamageFactor", "Rates", "Mining damage", 0.5, 2.0, ""),
        f("plantGrowthSpeedFactor", "Rates", "Plant growth", 0.25, 2.0, ""),
        f("resourceDropStackAmountFactor", "Rates", "Resource drops", 0.25, 2.0, ""),
        f("factoryProductionSpeedFactor", "Rates", "Crafting station speed", 0.25, 2.0, ""),
        f("perkUpgradeRecyclingFactor", "Rates", "Perk recycling refund", 0.0, 1.0, ""),
        f("perkCostFactor", "Rates", "Perk cost", 0.25, 2.0, ""),
        f("experienceCombatFactor", "Rates", "Combat XP", 0.25, 2.0, ""),
        f("experienceMiningFactor", "Rates", "Mining XP", 0.0, 2.0, ""),
        f("experienceExplorationQuestsFactor", "Rates", "Exploration & quest XP", 0.25, 2.0, ""),
        e("aggroPoolAmount", "Enemies", "Simultaneous attackers", &["Few", "Normal", "Many", "Extreme"], ""),
        f("enemyDamageFactor", "Enemies", "Enemy damage", 0.25, 5.0, ""),
        f("enemyHealthFactor", "Enemies", "Enemy health", 0.25, 4.0, ""),
        f("enemyStaminaFactor", "Enemies", "Enemy stamina", 0.5, 2.0, ""),
        f("enemyPerceptionRangeFactor", "Enemies", "Enemy perception", 0.5, 2.0, ""),
        f("bossDamageFactor", "Enemies", "Boss damage", 0.2, 5.0, ""),
        f("bossHealthFactor", "Enemies", "Boss health", 0.2, 5.0, ""),
        f("threatBonus", "Enemies", "Threat bonus", 0.25, 4.0, ""),
        b("pacifyAllEnemies", "Enemies", "Pacify all enemies", "Enemies only fight back"),
        e("curseModifier", "Enemies", "Curse strength", &["Easy", "Normal", "Hard"], ""),
        e("tamingStartleRepercussion", "Other", "Startling a tame", &["KeepProgress", "LoseSomeProgress", "LoseAllProgress"], ""),
        e("fishingDifficulty", "Other", "Fishing difficulty", &["VeryEasy", "Easy", "Normal", "Hard", "VeryHard"], ""),
    ]
}

pub const PRESETS: &[&str] = &["Default", "Relaxed", "Hard", "Survival", "Custom"];
/// (field in the editor, key in the file, label). The game reads the lowercase keys only (case-sensitive): a group without
/// them gets canEditWorld true and every other right false (the dedicated server's reader, 0x140539ce4 in the
/// 2026-11 build). Kiln up to 0.2.0-dev.32.1 wrote `CanKickBan`..`CanExtendBase` here, which the game never read
/// ([`legacy_key`]: still read, and replaced, when a group is saved).
pub const PERMISSIONS: &[(&str, &str, &str)] = &[
    ("canKickBan", "canKickBan", "Kick & ban"),
    ("canAccessInventories", "canAccessInventories", "Open chests"),
    ("canEditWorld", "canEditWorld", "Edit the world"),
    ("canEditBase", "canEditBase", "Build in bases"),
    ("canExtendBase", "canExtendBase", "Extend bases"),
];

/// The capitalised key older Kiln builds wrote for a right (`canKickBan` -> `CanKickBan`).
fn legacy_key(key: &str) -> String {
    let mut c = key.chars();
    c.next().map(|f| f.to_ascii_uppercase().to_string() + c.as_str()).unwrap_or_default()
}

pub fn schema() -> Value {
    json!({
        "gameSettings": game_settings(),
        "presets": PRESETS,
        "permissions": PERMISSIONS.iter().map(|(k, f, l)| json!({"key": k, "field": f, "label": l})).collect::<Vec<_>>(),
        "fields": {
            "name": {"kind": "string", "max": 64}, "slotCount": {"kind": "int", "min": 1, "max": 16},
            "queryPort": {"kind": "int", "min": 1024, "max": 65535}, "enableVoiceChat": {"kind": "bool"},
            "enableTextChat": {"kind": "bool"}, "voiceChatMode": {"kind": "enum", "options": ["Proximity", "Global"]},
            "gameSettingsPreset": {"kind": "enum", "options": PRESETS},
            "userGroups": {"kind": "groups", "max": 16}, "bannedAccounts": {"kind": "steamIds"}
        }
    })
}

fn need(cond: bool, msg: impl Into<String>) -> Result<()> {
    if cond { Ok(()) } else { Err(Error::invalid(msg)) }
}

fn steam_id(s: &str) -> bool {
    s.len() == 17 && s.bytes().all(|b| b.is_ascii_digit())
}

/// Merges an edit onto the current config (validated). Unknown keys are kept.
pub fn validate(new: &Value, old: &Value) -> Result<Value> {
    let new = new.as_object().ok_or_else(|| Error::invalid("Config must be an object."))?;
    let mut out = old.clone();
    if !out.is_object() {
        out = json!({});
    }
    let o = out.as_object_mut().unwrap();
    if let Some(v) = new.get("name") {
        let s = v.as_str().map(str::trim).unwrap_or("");
        need(!s.is_empty() && s.chars().count() <= 64, "Server name: 1 to 64 characters.")?;
        o.insert("name".into(), json!(s));
    }
    if let Some(v) = new.get("slotCount") {
        need(v.as_i64().is_some_and(|n| (1..=16).contains(&n)) && v.is_i64(), "Player slots: 1 to 16.")?;
        o.insert("slotCount".into(), v.clone());
    }
    if let Some(v) = new.get("queryPort") {
        need(v.as_i64().is_some_and(|n| (1024..=65535).contains(&n)) && v.is_i64(), "Query port: 1024 to 65535.")?;
        o.insert("queryPort".into(), v.clone());
    }
    for key in ["enableVoiceChat", "enableTextChat"] {
        if let Some(v) = new.get(key) {
            need(v.is_boolean(), format!("{key} must be true or false."))?;
            o.insert(key.into(), v.clone());
        }
    }
    if let Some(v) = new.get("voiceChatMode") {
        need(matches!(v.as_str(), Some("Proximity" | "Global")), "Voice chat mode: Proximity or Global.")?;
        o.insert("voiceChatMode".into(), v.clone());
    }
    if let Some(v) = new.get("gameSettingsPreset") {
        need(v.as_str().is_some_and(|p| PRESETS.contains(&p)), "Unknown difficulty preset.")?;
        o.insert("gameSettingsPreset".into(), v.clone());
    }
    if let Some(gs) = new.get("gameSettings") {
        let gs = gs.as_object().ok_or_else(|| Error::invalid("gameSettings must be an object."))?;
        let cur = o.entry("gameSettings").or_insert_with(|| json!({}));
        if !cur.is_object() {
            *cur = json!({});
        }
        let cur = cur.as_object_mut().unwrap();
        for spec in game_settings() {
            let k = spec["key"].as_str().unwrap();
            let Some(v) = gs.get(k) else { continue };
            let label = spec["label"].as_str().unwrap();
            let (lo, hi) = (spec["min"].as_f64().unwrap_or(0.0), spec["max"].as_f64().unwrap_or(0.0));
            let v = match spec["kind"].as_str().unwrap() {
                "bool" => {
                    need(v.is_boolean(), format!("{label}: on or off."))?;
                    v.clone()
                }
                "enum" => {
                    let ok = spec["options"].as_array().unwrap().iter().any(|x| x == v) || cur.get(k) == Some(v);
                    need(ok, format!("{label}: unknown option."))?;
                    v.clone()
                }
                "minutes" => {
                    let ok = v.is_i64() || v.is_u64();
                    let n = v.as_f64().unwrap_or(-1.0);
                    need(ok && lo * 60e9 <= n && n <= hi * 60e9, format!("{label}: {lo} to {hi} minutes."))?;
                    v.clone()
                }
                "int" => {
                    need(v.is_i64() && v.as_f64().is_some_and(|n| lo <= n && n <= hi), format!("{label}: {lo} to {hi}."))?;
                    v.clone()
                }
                _ => {
                    let n = v.as_f64().filter(|_| v.is_number()).unwrap_or(f64::NAN);
                    need(lo <= n && n <= hi, format!("{label}: {lo} to {hi}."))?;
                    let r = (n * 1000.0).round() / 1000.0;
                    if r.fract() == 0.0 { json!(r as i64) } else { json!(r) }
                }
            };
            cur.insert(k.into(), v);
        }
    }
    if let Some(groups) = new.get("userGroups") {
        let groups = groups.as_array().filter(|g| (1..=16).contains(&g.len())).ok_or_else(|| Error::invalid("1 to 16 user groups."))?;
        let slots = o.get("slotCount").and_then(|v| v.as_i64()).unwrap_or(16);
        let old_groups: Map<String, Value> = o
            .get("userGroups")
            .and_then(|g| g.as_array())
            .map(|a| a.iter().filter_map(|g| Some((g.get("name")?.as_str()?.to_string(), g.clone()))).collect())
            .unwrap_or_default();
        let mut names = std::collections::HashSet::new();
        let mut result = Vec::new();
        for g in groups {
            let g = g.as_object().ok_or_else(|| Error::invalid("Bad user group."))?;
            let name = g.get("name").and_then(|n| n.as_str()).map(str::trim).unwrap_or("");
            need(!name.is_empty() && name.chars().count() <= 32, "Group names: 1 to 32 characters.")?;
            need(names.insert(name.to_lowercase()), format!("Duplicate group name {name}."))?;
            // A group is matched by name (originalName after a rename), never by position. Of an existing group only
            // what the edit carries changes: a right, the password or the reserved slots it leaves out stay as the
            // file has them (never a default). A new group gets what the editor shows for it: every right off.
            let original = g.get("originalName").and_then(|n| n.as_str()).unwrap_or(name);
            let old = old_groups.get(original).and_then(|v| v.as_object());
            let is_new = old.is_none();
            let mut base = old.cloned().unwrap_or_default();
            base.insert("name".into(), json!(name));
            match g.get("password") {
                Some(p) => {
                    let pw = p.as_str().unwrap_or("");
                    need(pw.chars().count() <= 64 && !pw.chars().any(|c| "\"\\\n\r\t".contains(c)), format!("{name}: password up to 64 characters, no quotes, backslashes or tabs."))?;
                    base.insert("password".into(), json!(pw));
                }
                None if is_new => {
                    base.insert("password".into(), json!(""));
                }
                None => {}
            }
            for (key, file_key, label) in PERMISSIONS {
                let legacy = legacy_key(key);
                let sent = g.get(*key).or_else(|| g.get(*file_key)).or_else(|| g.get(&legacy)).cloned();
                let kept = base.get(*file_key).or_else(|| base.get(&legacy)).cloned();
                let Some(v) = sent.or(kept).or(is_new.then_some(json!(false))) else { continue };
                need(v.is_boolean(), format!("{name}: {label} must be on or off."))?;
                base.remove(&legacy);
                base.insert((*file_key).into(), v);
            }
            match g.get("reservedSlots") {
                Some(rs) => {
                    need(rs.as_i64().is_some_and(|n| (0..=slots).contains(&n)), format!("{name}: reserved slots out of range."))?;
                    base.insert("reservedSlots".into(), rs.clone());
                }
                None if is_new => {
                    base.insert("reservedSlots".into(), json!(0));
                }
                None => {}
            }
            result.push(Value::Object(base));
        }
        let pws: Vec<&str> = result.iter().filter_map(|g| g["password"].as_str()).filter(|p| !p.is_empty()).collect();
        let unique: std::collections::HashSet<&&str> = pws.iter().collect();
        need(pws.len() == unique.len(), "Each group needs its own password: the server picks the group from the password a player types.")?;
        o.insert("userGroups".into(), Value::Array(result));
    }
    if let Some(bans) = new.get("bannedAccounts") {
        let bans = bans.as_array().ok_or_else(|| Error::invalid("Bans must be 17-digit SteamID64 numbers."))?;
        let mut v: Vec<String> = Vec::new();
        for b in bans {
            let s = b.as_str().map(str::trim).unwrap_or("");
            need(steam_id(s), "Bans must be 17-digit SteamID64 numbers.")?;
            v.push(s.to_string());
        }
        v.sort();
        v.dedup();
        o.insert("bannedAccounts".into(), json!(v));
    }
    Ok(out)
}

/// JSON with tab indentation (the game's own style), trailing newline.
pub fn render(v: &Value) -> Result<String> {
    let mut buf = Vec::new();
    let fmt = serde_json::ser::PrettyFormatter::with_indent(b"\t");
    let mut ser = serde_json::Serializer::with_formatter(&mut buf, fmt);
    v.serialize(&mut ser)?;
    buf.push(b'\n');
    String::from_utf8(buf).map_err(|e| Error::new(ErrorCode::Internal, e.to_string()))
}

fn read_value(path: &Path) -> Result<Value> {
    let text = std::fs::read_to_string(path).map_err(crate::util::io_at(path, "reading"))?;
    crate::admin::parse_jsonc(&text).map_err(|e| Error::new(ErrorCode::Parse, format!("{}: {}", path.display(), e.message)))
}

pub fn read(instance: &ServerInstance) -> Result<ServerSettings> {
    let path = instance.local_dir()?.join(super::game::CONFIG);
    let values = read_value(&path)?;
    let running = super::run::status(instance).map(|s| s.pid.is_some()).unwrap_or(false);
    Ok(ServerSettings { path: path.display().to_string(), values, schema: schema(), running })
}

/// Validates and writes an edit (merged onto the current file). Refuses while the server runs.
pub fn write(instance: &ServerInstance, values: &serde_json::Value) -> Result<ServerSettings> {
    if super::run::status(instance)?.pid.is_some() {
        return Err(Error::new(ErrorCode::Conflict, "The server is running and rewrites this file: stop it first."));
    }
    let path = instance.local_dir()?.join(super::game::CONFIG);
    edit_file(&path, values)?;
    read(instance)
}

/// Sets `name` and `queryPort` of a config file (server creation).
pub fn set_name_port(path: &Path, name: &str, port: u16) -> Result<()> {
    edit_file(path, &json!({"name": name, "queryPort": port}))
}

fn edit_file(path: &Path, values: &Value) -> Result<()> {
    let text = std::fs::read_to_string(path).map_err(crate::util::io_at(path, "reading"))?;
    let out = apply_edit(&text, values).map_err(|e| match e.code {
        ErrorCode::Parse => Error::new(ErrorCode::Parse, format!("{}: {}", path.display(), e.message)),
        _ => e,
    })?;
    if out != text {
        crate::util::write_atomic(path, out.as_bytes())?;
    }
    Ok(())
}

/// The file text after an edit (validated, merged onto `text`). Only the values that change are spliced into the text:
/// every other byte (the game's layout, key order, numbers like `4.000000`, keys Kiln does not know) stays.
pub fn apply_edit(text: &str, values: &Value) -> Result<String> {
    let old = crate::admin::parse_jsonc(text).map_err(|e| Error::new(ErrorCode::Parse, e.message))?;
    let merged = validate(values, &old)?;
    if merged == old {
        return Ok(text.to_string());
    }
    let mut edits = Vec::new();
    diff(&old, &merged, &mut Vec::new(), &mut edits);
    let mut out = text.strip_prefix('\u{feff}').unwrap_or(text).to_string();
    for (path, v) in &edits {
        let next = match v {
            Some(v) => crate::jsonc::set_value(&out, path, v),
            None => crate::jsonc::remove_value(&out, path),
        };
        match next {
            Ok(t) => out = t,
            // text the splicer cannot take: the whole file, as before
            Err(_) => return render(&merged),
        }
    }
    match crate::admin::parse_jsonc(&out) {
        Ok(v) if v == merged => Ok(if text.starts_with('\u{feff}') { format!("\u{feff}{out}") } else { out }),
        _ => render(&merged),
    }
}

type Edit = (Vec<crate::jsonc::PathSeg>, Option<Value>);

/// The leaf edits that turn `old` into `new` (None = remove), in an order that keeps later paths valid.
fn diff(old: &Value, new: &Value, path: &mut Vec<crate::jsonc::PathSeg>, out: &mut Vec<Edit>) {
    use crate::jsonc::PathSeg;
    if old == new {
        return;
    }
    match (old, new) {
        (Value::Object(a), Value::Object(b)) => {
            for k in a.keys().filter(|k| !b.contains_key(*k)) {
                out.push(([path.as_slice(), &[PathSeg::Key(k.clone())]].concat(), None));
            }
            for (k, vb) in b {
                path.push(PathSeg::Key(k.clone()));
                match a.get(k) {
                    Some(va) => diff(va, vb, path, out),
                    None => out.push((path.clone(), Some(vb.clone()))),
                }
                path.pop();
            }
        }
        (Value::Array(a), Value::Array(b)) => {
            for (i, (va, vb)) in a.iter().zip(b).enumerate() {
                path.push(PathSeg::Index(i));
                diff(va, vb, path, out);
                path.pop();
            }
            for i in (b.len()..a.len()).rev() {
                out.push(([path.as_slice(), &[PathSeg::Index(i)]].concat(), None));
            }
            for (i, vb) in b.iter().enumerate().skip(a.len()) {
                out.push(([path.as_slice(), &[PathSeg::Index(i)]].concat(), Some(vb.clone())));
            }
        }
        _ => out.push((path.clone(), Some(new.clone()))),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn validation_rules() {
        let old = json!({"name": "A", "slotCount": 4, "unknown": 1, "gameSettings": {"playerHealthFactor": 1, "weatherFrequency": "Normal"},
                         "userGroups": [{"name": "Admin", "password": "x", "CanKickBan": true, "reservedSlots": 0, "extra": 5}]});
        let new = json!({"name": " B ", "gameSettings": {"playerHealthFactor": 1.23456, "dayTimeDuration": 1_800_000_000_000i64, "weatherFrequency": "Rare"},
                         "userGroups": [{"name": "Admins", "originalName": "Admin", "password": "y", "canKickBan": true}], "bannedAccounts": ["76561198000000002", "76561198000000001"]});
        let out = validate(&new, &old).unwrap();
        assert_eq!(out["name"], "B");
        assert_eq!(out["unknown"], 1);
        assert_eq!(out["gameSettings"]["playerHealthFactor"], 1.235);
        assert_eq!(out["gameSettings"]["weatherFrequency"], "Rare");
        assert_eq!(out["userGroups"][0]["extra"], 5, "kept from the renamed group");
        assert_eq!(out["userGroups"][0]["canKickBan"], true, "the game's own key");
        assert!(out["userGroups"][0].get("CanKickBan").is_none(), "the capitalised key older builds wrote is replaced");
        assert_eq!(out["bannedAccounts"], json!(["76561198000000001", "76561198000000002"]));
        assert!(validate(&json!({"slotCount": 17}), &old).is_err());
        assert!(validate(&json!({"gameSettings": {"enemyDamageFactor": 9}}), &old).is_err());
        assert!(validate(&json!({"gameSettings": {"dayTimeDuration": 60}}), &old).is_err(), "minutes are nanoseconds");
        assert!(validate(&json!({"userGroups": [{"name": "a", "password": "p"}, {"name": "b", "password": "p"}]}), &old).is_err());
        let text = render(&out).unwrap();
        assert!(text.contains("\n\t\"name\": \"B\""), "{text}");
    }

    /// A file like the game writes it (tabs, `4.000000`, the game's lowercase keys), an Admin group with every right,
    /// an unknown key in a group and at the top, and a fifth, custom group.
    const GAME_FILE: &str = "{\n\t\"name\": \"Fury\",\n\t\"saveDirectory\": \"./savegame\",\n\t\"logDirectory\": \"./logs\",\n\
        \t\"ip\": \"0.0.0.0\",\n\t\"queryPort\": 15637,\n\t\"slotCount\": 16,\n\t\"tags\": [\n\t],\n\
        \t\"voiceChatMode\": \"Proximity\",\n\t\"enableVoiceChat\": false,\n\t\"enableTextChat\": true,\n\
        \t\"useAlternativeP2P\": true,\n\t\"gameSettingsPreset\": \"Custom\",\n\t\"gameSettings\": {\n\
        \t\t\"playerHealthFactor\": 1,\n\t\t\"playerStaminaFactor\": 4.000000,\n\t\t\"shroudTimeFactor\": 1.650000,\n\
        \t\t\"dayTimeDuration\": 3600000000000\n\t},\n\t\"userGroups\": [\n\
        \t\t{\n\t\t\t\"name\": \"Admin\",\n\t\t\t\"password\": \"adm\",\n\t\t\t\"canKickBan\": true,\n\
        \t\t\t\"canAccessInventories\": true,\n\t\t\t\"canEditWorld\": true,\n\t\t\t\"canEditBase\": true,\n\
        \t\t\t\"canExtendBase\": true,\n\t\t\t\"reservedSlots\": 2,\n\t\t\t\"futureRight\": true\n\t\t},\n\
        \t\t{\n\t\t\t\"name\": \"Friend\",\n\t\t\t\"password\": \"fr\",\n\t\t\t\"canKickBan\": false,\n\
        \t\t\t\"canAccessInventories\": true,\n\t\t\t\"canEditWorld\": true,\n\t\t\t\"canEditBase\": true,\n\
        \t\t\t\"canExtendBase\": false,\n\t\t\t\"reservedSlots\": 0\n\t\t},\n\
        \t\t{\n\t\t\t\"name\": \"Guest\",\n\t\t\t\"password\": \"gu\",\n\t\t\t\"canKickBan\": false,\n\
        \t\t\t\"canAccessInventories\": false,\n\t\t\t\"canEditWorld\": true,\n\t\t\t\"canEditBase\": false,\n\
        \t\t\t\"canExtendBase\": false,\n\t\t\t\"reservedSlots\": 0\n\t\t},\n\
        \t\t{\n\t\t\t\"name\": \"Visitor\",\n\t\t\t\"password\": \"vi\",\n\t\t\t\"canKickBan\": false,\n\
        \t\t\t\"canAccessInventories\": false,\n\t\t\t\"canEditWorld\": false,\n\t\t\t\"canEditBase\": false,\n\
        \t\t\t\"canExtendBase\": false,\n\t\t\t\"reservedSlots\": 0\n\t\t},\n\
        \t\t{\n\t\t\t\"name\": \"Builders\",\n\t\t\t\"password\": \"bu\",\n\t\t\t\"canKickBan\": false,\n\
        \t\t\t\"canAccessInventories\": true,\n\t\t\t\"canEditWorld\": true,\n\t\t\t\"canEditBase\": true,\n\
        \t\t\t\"canExtendBase\": true,\n\t\t\t\"reservedSlots\": 1\n\t\t}\n\t],\n\t\"bannedAccounts\": [\n\t]\n}\n";

    /// The groups the way the launcher's Server settings page sends them: every group as read (spread from the file),
    /// `originalName` added, and a toggled right under both schema names.
    fn page_groups(change: impl Fn(usize, &mut Map<String, Value>)) -> Value {
        let file = crate::admin::parse_jsonc(GAME_FILE).unwrap();
        let mut gs = file["userGroups"].as_array().unwrap().clone();
        for (i, g) in gs.iter_mut().enumerate() {
            let o = g.as_object_mut().unwrap();
            let name = o["name"].clone();
            o.insert("originalName".into(), name);
            change(i, o);
        }
        Value::Array(gs)
    }

    #[test]
    fn untouched_bytes_stay_and_user_groups_keep_the_games_keys() {
        // a game setting only: one value changes, every other byte stays (tabs, 4.000000, key order, the groups)
        let out = apply_edit(GAME_FILE, &json!({"gameSettings": {"playerHealthFactor": 1.5}})).unwrap();
        assert_eq!(out, GAME_FILE.replace("\"playerHealthFactor\": 1,", "\"playerHealthFactor\": 1.5,"));

        // name and port (server creation, set_name_port)
        let out = apply_edit(GAME_FILE, &json!({"name": "Fury 2", "queryPort": 15640})).unwrap();
        assert_eq!(out, GAME_FILE.replace("\"Fury\"", "\"Fury 2\"").replace("15637", "15640"));

        // the page saves the groups after one password changed: only that password changes. Admin keeps every right
        // under the game's own lowercase keys (the game reads those only; a missing canEditWorld becomes true and the
        // other rights false: the "Guest" row BeerdedFury got), its reserved slots and its unknown key.
        let groups = page_groups(|i, g| {
            if i == 1 {
                g.insert("password".into(), json!("fr2"));
            }
        });
        let out = apply_edit(GAME_FILE, &json!({"userGroups": groups})).unwrap();
        assert_eq!(out, GAME_FILE.replace("\"password\": \"fr\"", "\"password\": \"fr2\""));

        // a right toggled on the page (sent under both schema names): only that value changes
        let groups = page_groups(|i, g| {
            if i == 2 {
                for p in schema()["permissions"].as_array().unwrap() {
                    if p["key"] == "canEditBase" {
                        g.insert(p["key"].as_str().unwrap().into(), json!(true));
                        g.insert(p["field"].as_str().unwrap().into(), json!(true));
                    }
                }
            }
        });
        let out = apply_edit(GAME_FILE, &json!({"userGroups": groups})).unwrap();
        let guest = GAME_FILE.find("\"Guest\"").unwrap();
        let mut want = GAME_FILE.to_string();
        let at = guest + want[guest..].find("\"canEditBase\": false").unwrap();
        want.replace_range(at..at + "\"canEditBase\": false".len(), "\"canEditBase\": true");
        assert_eq!(out, want);
    }

    #[test]
    fn a_group_edit_never_writes_rights_it_was_not_given() {
        // a client that sends only name and password: the rights and reserved slots of the file stay
        let mut groups = page_groups(|_, _| {});
        for g in groups.as_array_mut().unwrap() {
            let o = g.as_object_mut().unwrap();
            o.retain(|k, _| matches!(k.as_str(), "name" | "password" | "originalName"));
        }
        let out = apply_edit(GAME_FILE, &json!({"userGroups": groups})).unwrap();
        assert_eq!(out, GAME_FILE);
        // a new group gets what the page shows for it: every right off, no reserved slot
        let mut groups = page_groups(|_, _| {});
        groups.as_array_mut().unwrap().push(json!({"name": "Group 6", "password": "g6", "reservedSlots": 0}));
        let out: Value = serde_json::from_str(&apply_edit(GAME_FILE, &json!({"userGroups": groups})).unwrap()).unwrap();
        let old: Value = serde_json::from_str(GAME_FILE).unwrap();
        assert_eq!(out["userGroups"].as_array().unwrap()[..5], old["userGroups"].as_array().unwrap()[..]);
        assert_eq!(out["userGroups"][5], json!({"name": "Group 6", "password": "g6", "canKickBan": false,
            "canAccessInventories": false, "canEditWorld": false, "canEditBase": false, "canExtendBase": false, "reservedSlots": 0}));
    }

    #[test]
    fn a_single_admin_group_with_its_own_rights_survives_every_write() {
        // BeerdedFury's shape: one group only (no Friend/Guest/Visitor), Admin with every right and 2 reserved slots
        let one = "{\n\t\"name\": \"Fury\",\n\t\"queryPort\": 15637,\n\t\"slotCount\": 4,\n\t\"userGroups\": [\n\t\t{\n\
            \t\t\t\"name\": \"Admin\",\n\t\t\t\"password\": \"adm\",\n\t\t\t\"canKickBan\": true,\n\t\t\t\"canAccessInventories\": true,\n\
            \t\t\t\"canEditWorld\": true,\n\t\t\t\"canEditBase\": true,\n\t\t\t\"canExtendBase\": true,\n\t\t\t\"reservedSlots\": 2\n\
            \t\t}\n\t],\n\t\"bannedAccounts\": [\n\t]\n}\n";
        assert_eq!(apply_edit(one, &json!({"name": "Fury", "queryPort": 15637})).unwrap(), one, "creation path: nothing to change");
        // a new key goes at the end: every byte before it stays
        let out = apply_edit(one, &json!({"gameSettings": {"playerHealthFactor": 2}})).unwrap();
        assert!(out.starts_with(&one[..one.len() - 3]), "{out}");
        assert_eq!(crate::admin::parse_jsonc(&out).unwrap()["gameSettings"], json!({"playerHealthFactor": 2}));
        let mut g = crate::admin::parse_jsonc(one).unwrap()["userGroups"].clone();
        g[0]["originalName"] = json!("Admin");
        assert_eq!(apply_edit(one, &json!({"userGroups": g.clone()})).unwrap(), one, "the page's save of the same group");
        g[0]["password"] = json!("new");
        assert_eq!(apply_edit(one, &json!({"userGroups": g})).unwrap(), one.replace("\"adm\"", "\"new\""));
    }

    #[test]
    fn rights_an_older_kiln_wrote_capitalised_come_back_under_the_games_keys() {
        // dev.32.1 and older wrote CanKickBan..CanExtendBase, which the game does not read
        let old = GAME_FILE.replacen("\"canKickBan\": true,\n\t\t\t\"canAccessInventories\": true,\n\t\t\t\"canEditWorld\": true,\n\t\t\t\"canEditBase\": true,\n\t\t\t\"canExtendBase\": true,",
            "\"CanKickBan\": true,\n\t\t\t\"CanAccessInventories\": true,\n\t\t\t\"CanEditWorld\": true,\n\t\t\t\"CanEditBase\": true,\n\t\t\t\"CanExtendBase\": true,", 1);
        assert_ne!(old, GAME_FILE);
        let groups: Vec<Value> = crate::admin::parse_jsonc(&old).unwrap()["userGroups"].as_array().unwrap().iter()
            .map(|g| { let mut g = g.clone(); g["originalName"] = g["name"].clone(); g }).collect();
        let out: Value = serde_json::from_str(&apply_edit(&old, &json!({"userGroups": groups})).unwrap()).unwrap();
        let admin = out["userGroups"][0].as_object().unwrap();
        for (k, _, _) in PERMISSIONS {
            assert_eq!(admin.get(*k), Some(&json!(true)), "{k}: {admin:?}");
            let cap = format!("C{}", &k[1..]);
            assert!(!admin.contains_key(&cap), "{cap} left behind: {admin:?}");
        }
        assert_eq!(admin["reservedSlots"], 2);
        assert_eq!(admin["futureRight"], true);
    }
}
