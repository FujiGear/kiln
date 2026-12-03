//! dev.21: the compat-rules fixtures shared with kiln-core (schema/fixtures/compat-rules/cases.json, run on the C++ side by
//! native/core/tests/test-compat.sh) through the launcher's reader and evaluator: both must give the same results.

use kiln_manage::compat::*;
use std::path::PathBuf;

fn cases() -> serde_json::Value {
    let p = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../schema/fixtures/compat-rules/cases.json");
    serde_json::from_str(&std::fs::read_to_string(p).unwrap()).unwrap()
}

fn strings(v: &serde_json::Value) -> Vec<String> {
    v.as_array().unwrap().iter().map(|s| s.as_str().unwrap().to_string()).collect()
}

fn facts(f: &serde_json::Value) -> Facts {
    Facts { modules: strings(&f["modules"]), engines: strings(&f["engines"]), mods: strings(&f["mods"]), symbols: strings(&f["symbols"]) }
}

#[test]
fn glob_cases() {
    let mut bad = Vec::new();
    for c in cases()["glob"].as_array().unwrap() {
        let (p, n, m) = (c["pattern"].as_str().unwrap(), c["name"].as_str().unwrap(), c["match"].as_bool().unwrap());
        if glob(p, n) != m {
            bad.push(format!("glob {p:?} vs {n:?}: want {m}"));
        }
    }
    assert!(bad.is_empty(), "{}", bad.join("\n"));
}

#[test]
fn parse_cases() {
    let mut bad = Vec::new();
    for c in cases()["parse"].as_array().unwrap() {
        let name = c["name"].as_str().unwrap();
        let text = match &c["input"] {
            serde_json::Value::String(s) => s.clone(),
            v => v.to_string(),
        };
        let (rules, errors) = parse_rules(text.as_bytes(), RuleSource::Kiln);
        let ids: Vec<String> = rules.iter().map(|r| r.rule.id.clone()).collect();
        let want = strings(&c["rules"]);
        if ids != want {
            bad.push(format!("{name}: kept {ids:?}, want {want:?} (errors {errors:?})"));
        }
        // a file-level failure gives no rules and one error; a good file gives one error per dropped rule
        let ok = c["ok"].as_bool().unwrap();
        let dropped = c["dropped"].as_u64().unwrap() as usize;
        // one line per dropped rule, unless the case says otherwise (the rules past the limit give one summary line)
        let problems = c["problems"].as_u64().map_or(dropped, |n| n as usize);
        if ok && errors.len() != problems {
            bad.push(format!("{name}: {} errors, want {problems}: {errors:?}", errors.len()));
        }
        if let Some(last) = c["lastProblem"].as_str()
            && errors.last().map(String::as_str) != Some(last)
        {
            bad.push(format!("{name}: last problem {:?}, want {last:?}", errors.last()));
        }
        if !ok && errors.len() != 1 {
            bad.push(format!("{name}: want one file error, got {errors:?}"));
        }
    }
    assert!(bad.is_empty(), "{}", bad.join("\n"));
}

#[test]
fn merge_cases() {
    let dir = PathBuf::from(env!("CARGO_TARGET_TMPDIR")).join("compat-fixtures-merge");
    let mut bad = Vec::new();
    for (i, c) in cases()["merge"].as_array().unwrap().iter().enumerate() {
        let name = c["name"].as_str().unwrap();
        let case = dir.join(i.to_string());
        let _ = std::fs::remove_dir_all(&case);
        std::fs::create_dir_all(&case).unwrap();
        let mut files = Vec::new();
        for (key, source) in [("shipped", RuleSource::Kiln), ("user", RuleSource::User)] {
            let path = case.join(format!("{key}.json"));
            if !c[key].is_null() {
                std::fs::write(&path, serde_json::json!({"format": 1, "rules": c[key]}).to_string()).unwrap();
            }
            files.push((path, source));
        }
        let (rules, errors) = load_rules(&files);
        let ids: Vec<String> = rules.iter().map(|r| r.rule.id.clone()).collect();
        let want = strings(&c["ids"]);
        if ids != want || !errors.is_empty() {
            bad.push(format!("{name}: {ids:?}, want {want:?} ({errors:?})"));
        }
    }
    let _ = std::fs::remove_dir_all(&dir);
    assert!(bad.is_empty(), "{}", bad.join("\n"));
}

#[test]
fn evaluate_cases() {
    let mut bad = Vec::new();
    for c in cases()["evaluate"].as_array().unwrap() {
        let name = c["name"].as_str().unwrap();
        let text = serde_json::json!({"format": 1, "rules": c["rules"]}).to_string();
        let (rules, errors) = parse_rules(text.as_bytes(), RuleSource::Kiln);
        let f = facts(&c["facts"]);
        let fired: Vec<String> = rules.iter().filter(|r| r.rule.when.iter().all(|m| f.holds(m))).map(|r| r.rule.id.clone()).collect();
        let want = strings(&c["fires"]);
        if fired != want {
            bad.push(format!("{name}: fired {fired:?}, want {want:?} ({errors:?})"));
        }
    }
    assert!(bad.is_empty(), "{}", bad.join("\n"));
}

#[test]
fn native_first_pass_rule_is_validated_without_changing_chain_entries() {
    let good = serde_json::json!({"format":1,"rules":[{
        "id":"doors", "action":"defer", "subject":{"mod":"native:auto-doors"},
        "when":[{"mod":"shroudtopia:item-skill-text"}],
        "target":{"mod":"shroudtopia:item-skill-text"}, "max_wait_ms":30000
    }]});
    let (rules, errors) = parse_rules(good.to_string().as_bytes(), RuleSource::Kiln);
    assert!(errors.is_empty(), "{errors:?}");
    assert_eq!(rules.len(), 1);
    let facts = Facts { mods: vec!["shroudtopia:item-skill-text".into()], ..Facts::default() };
    let entries = vec![PlanEntry { path:"powrprof.dll".into(), file:"powrprof.dll".into(), section:Section::Profile, engine:None, mod_id:Some("auto-doors".into()) }];
    let results = evaluate(&rules, &facts, &entries);
    assert!(results.is_empty(), "core wait rules add no launcher rows or chain changes");
    for value in [serde_json::json!(0), serde_json::json!(-1), serde_json::json!(30001), serde_json::json!(1.5), serde_json::json!("30000"), serde_json::Value::Null] {
        let mut bad=good.clone(); bad["rules"][0]["max_wait_ms"]=value;
        let (rules, errors)=parse_rules(bad.to_string().as_bytes(), RuleSource::Kiln);
        assert!(rules.is_empty() && errors.len()==1, "{bad}: {errors:?}");
    }
    for key in ["target", "max_wait_ms"] {
        let mut bad=good.clone();bad["rules"][0].as_object_mut().unwrap().remove(key);
        assert!(parse_rules(bad.to_string().as_bytes(),RuleSource::Kiln).0.is_empty());
    }
    let mut bad=good.clone();bad["rules"][0]["target"]=serde_json::json!({"mod":"emf:item-skill-text"});
    assert!(parse_rules(bad.to_string().as_bytes(),RuleSource::Kiln).0.is_empty());
    let mut bad=good.clone();bad["rules"][0]["action"]=serde_json::json!("warn");bad["rules"][0].as_object_mut().unwrap().remove("target");
    assert!(parse_rules(bad.to_string().as_bytes(),RuleSource::Kiln).0.is_empty());
}

#[test]
fn no_shipped_rule_defers_auto_doors() {
    // 0.2.0-dev.29.5 (inbox 33): started after Shroudtopia's first pass, Auto Doors 1.1.0 did nothing, so the shipped
    // defer rule is gone; the action itself stays for a player's own rules.
    let path = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../native/core/compat-rules.json");
    let (rules, errors) = parse_rules(&std::fs::read(path).unwrap(), RuleSource::Kiln);
    assert!(errors.is_empty(), "{errors:?}");
    assert!(rules.iter().all(|r| !matches!(r.rule.action, RuleAction::Defer)), "a shipped defer rule is back");
}

#[test]
fn original_code_is_host_only_and_never_changes_the_chain() {
    let doc = serde_json::json!({"format":1,"rules":[{
        "id":"original", "action":"original-code", "subject":{"mod":"shroudtopia:item-skill-text"}
    }]});
    let (rules, errors) = parse_rules(doc.to_string().as_bytes(), RuleSource::Kiln);
    assert!(errors.is_empty(), "{errors:?}");
    assert_eq!(rules.len(), 1);
    assert!(evaluate(&rules, &Facts::default(), &[]).is_empty());
    let bytes = serde_json::to_value(&rules[0].rule).unwrap();
    assert_eq!(bytes["action"], "original-code");
}

#[test]
fn transmog_station_and_building_tools_only_warn_in_both_loading_modes() {
    let path = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../native/core/compat-rules.json");
    let (rules, errors) = parse_rules(&std::fs::read(path).unwrap(), RuleSource::Kiln);
    assert!(errors.is_empty(), "{errors:?}");
    let prefix = "transmog-station-building-tools";
    assert_eq!(rules.iter().filter(|r| r.rule.id.starts_with(prefix)).count(), 2);
    for (modules, mods, want) in [
        (vec!["transmog_station.dll", "BuildingTools.dll"], vec![], vec!["transmog-station-building-tools-ui-text"]),
        (vec!["TRANSMOG_STATION.DLL", "dinput8.dll"], vec!["native:building-tools"], vec!["transmog-station-building-tools-native-ui-text"]),
        (vec!["transmog_station.dll", "dinput8.dll"], vec!["kiln:building-tools"], vec!["transmog-station-building-tools-native-ui-text"]),
        (vec!["transmog_station.dll"], vec![], vec![]),
        (vec!["BuildingTools.dll"], vec!["native:building-tools"], vec![]),
        (vec!["transmog_station.dll", "dinput8.dll"], vec!["native:other-mod"], vec![]),
    ] {
        let facts = Facts {
            modules: modules.iter().map(|s| s.to_string()).collect(),
            mods: mods.iter().map(|s| s.to_string()).collect(),
            ..Facts::default()
        };
        let fired: Vec<_> = evaluate(&rules, &facts, &[]).into_iter().filter(|r| r.id.starts_with(prefix) && r.fired).collect();
        assert_eq!(fired.iter().map(|r| r.id.as_str()).collect::<Vec<_>>(), want, "{facts:?}");
        for r in fired {
            assert_eq!(r.action, RuleAction::Warn);
            assert!(r.applied && r.targets.is_empty() && r.early.is_empty(), "{r:?}");
            assert!(r.message.contains("not through Kiln") && r.message.contains("switch Transmog Station off"));
        }
    }
}

/// 0.2.0-dev.32.3 (HTR's barrel case): the shipped warn rules for another auto loot mod beside Kiln Auto Loot fire for the
/// facts a start gives (the launcher's plan: `<kind word>:<id>` per enabled entry; kiln-core: `kiln:` for Kiln, native and
/// plugin entries, `eml:` for EML ones) and stay quiet without Kiln Auto Loot or the other mod.
#[test]
fn the_shipped_auto_loot_rules_warn_when_two_auto_loot_mods_are_on() {
    let path = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../native/core/compat-rules.json");
    let (rules, errors) = parse_rules(&std::fs::read(path).unwrap(), RuleSource::Kiln);
    assert!(errors.is_empty(), "{errors:?}");
    let fired = |mods: &[&str]| -> Vec<String> {
        let facts = Facts { mods: mods.iter().map(|m| m.to_string()).collect(), engines: vec!["kiln".into()], ..Facts::default() };
        evaluate(&rules, &facts, &[]).into_iter().filter(|r| r.fired && r.applied && r.action == RuleAction::Warn).map(|r| r.id).collect()
    };
    for (mods, want) in [
        (&["kiln:kiln-auto-loot", "native:auto-loot-plus"][..], &["auto-loot-plus-beside-kiln-auto-loot"][..]),
        (&["kiln:kiln-auto-loot", "kiln:auto-loot-plus"][..], &["auto-loot-plus-beside-kiln-auto-loot"][..]),
        (&["kiln:kiln-auto-loot", "eml:auto-loot-plus"][..], &["auto-loot-plus-eml-beside-kiln-auto-loot"][..]),
        (&["kiln:kiln-auto-loot", "native:auto-loot-plus", "eml:auto-loot-plus"][..],
            &["auto-loot-plus-beside-kiln-auto-loot", "auto-loot-plus-eml-beside-kiln-auto-loot"][..]),
        (&["kiln:kiln-auto-loot", "kiln:xhl-auto-loot"][..], &["xhl-auto-loot-beside-kiln-auto-loot"][..]),
        // XHL Auto Loot's own package (EML's dbghelp.dll + mods/XHL-Auto-Loot) imports as the EML mod xhl-auto-loot
        (&["kiln:kiln-auto-loot", "eml:xhl-auto-loot"][..], &["xhl-auto-loot-eml-beside-kiln-auto-loot"][..]),
        (&["kiln:kiln-auto-loot", "xhl:xhl-auto-loot"][..], &["xhl-auto-loot-xhl-beside-kiln-auto-loot"][..]),
        (&["native:auto-loot-plus", "eml:auto-loot-plus", "eml:xhl-auto-loot", "xhl:xhl-auto-loot"][..], &[][..]),
        (&["kiln:kiln-auto-loot"][..], &[][..]),
        (&["kiln:kiln-auto-loot", "emf:auto-loot-plus"][..], &[][..]),
    ] {
        assert_eq!(fired(mods), want, "{mods:?}");
    }
    let ours: Vec<_> = rules.iter().filter(|r| r.rule.id.contains("beside-kiln-auto-loot")).collect();
    assert_eq!(ours.len(), 5);
    for r in ours {
        assert!(r.rule.message.contains("Turn one of them off") && r.rule.subject.is_none(), "{:?}", r.rule);
        // XHL Auto Loot picks up drops on the ground and smashes nothing
        let what = if r.rule.id.starts_with("xhl-") { "both pick up the same things" } else { "both smash and loot the same things" };
        assert!(r.rule.message.contains(what), "{:?}", r.rule);
    }
}
