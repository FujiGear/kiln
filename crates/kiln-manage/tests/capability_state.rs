//! Launcher-only read of fixture state; no game process or player folders.
use kiln_manage::state::{BootJson, read_capabilities_for};
use serde_json::{Value, json};
use std::path::PathBuf;
use std::sync::atomic::{AtomicU64, Ordering};

struct Fixture(PathBuf);
impl Fixture {
    fn new() -> Self {
        static N: AtomicU64 = AtomicU64::new(0);
        let p = std::env::temp_dir().join(format!("kiln-capability-state-{}-{}", std::process::id(), N.fetch_add(1, Ordering::Relaxed)));
        std::fs::create_dir_all(p.join("kiln/state")).unwrap();
        Self(p)
    }
    fn put(&self, value: &Value) {
        std::fs::write(self.0.join("kiln/state/capabilities.json"), serde_json::to_vec(value).unwrap()).unwrap();
    }
}
impl Drop for Fixture {
    fn drop(&mut self) { let _ = std::fs::remove_dir_all(&self.0); }
}
fn example(text: &str) -> (BootJson, Value) {
    let v: Value = serde_json::from_str(text).unwrap();
    (serde_json::from_value(v["boot"].clone()).unwrap(), v["capabilities"].clone())
}
const VERIFIED: &str = include_str!("../../../launcher/unit/fixtures/partial-mode/verified.json");

#[test]
fn capability_state_reads_verified_unverified_and_held_fixtures() {
    let dir = Fixture::new();
    for text in [VERIFIED, include_str!("../../../launcher/unit/fixtures/partial-mode/unverified.json"),
        include_str!("../../../launcher/unit/fixtures/partial-mode/holds.json")] {
        let (boot, caps) = example(text);
        dir.put(&caps);
        let got = read_capabilities_for(&dir.0, &boot).unwrap();
        assert_eq!(got.pid, boot.pid);
        assert_eq!(got.capabilities.len(), caps["capabilities"].as_array().unwrap().len());
    }
}

#[test]
fn capability_state_missing_malformed_and_future_format_are_unknown() {
    let dir = Fixture::new();
    let (boot, mut caps) = example(VERIFIED);
    assert!(read_capabilities_for(&dir.0, &boot).is_none());
    std::fs::write(dir.0.join("kiln/state/capabilities.json"), "{").unwrap();
    assert!(read_capabilities_for(&dir.0, &boot).is_none());
    caps["format"] = json!(2);
    dir.put(&caps);
    assert!(read_capabilities_for(&dir.0, &boot).is_none());
}

#[test]
fn capability_state_rejects_another_run_side_exe_and_missing_identity() {
    let dir = Fixture::new();
    let (boot, caps) = example(VERIFIED);
    for (key, value) in [("pid", json!(44)), ("side", json!("server")), ("kiln", json!("old")),
        ("generation", json!(0)), ("written", json!("2026-12-03T15:59:59Z")), ("written", json!("invalid")),
        ("exe", json!({"sha256":"b".repeat(64),"verified":true})), ("exe", json!({"sha256":"a".repeat(64),"verified":false}))] {
        let mut other = caps.clone(); other[key] = value;
        dir.put(&other);
        assert!(read_capabilities_for(&dir.0, &boot).is_none(), "{key}");
    }
    dir.put(&caps);
    let mut no_identity = boot.clone(); no_identity.exe = None;
    assert!(read_capabilities_for(&dir.0, &no_identity).is_none());
    let mut no_time = boot; no_time.written.clear();
    assert!(read_capabilities_for(&dir.0, &no_time).is_none());
}

#[test]
fn capability_state_preserves_unknown_codes_and_rejects_duplicate_names() {
    let dir = Fixture::new();
    let (boot, mut caps) = example(VERIFIED);
    caps["capabilities"][0]["state"] = json!("future");
    caps["capabilities"][0]["reason"] = json!("other-42");
    caps["capabilities"][0]["reasonText"] = json!("A future reason");
    dir.put(&caps);
    assert_eq!(read_capabilities_for(&dir.0, &boot).unwrap().capabilities[0].reason_text, "A future reason");
    let row = caps["capabilities"][0].clone();
    caps["capabilities"].as_array_mut().unwrap().push(row);
    dir.put(&caps);
    assert!(read_capabilities_for(&dir.0, &boot).is_none());
}

#[test]
fn capability_state_read_is_bounded() {
    let dir = Fixture::new();
    let (boot, mut caps) = example(VERIFIED);
    caps["capabilities"][0]["reasonText"] = json!("x".repeat(4 * 1024 * 1024));
    dir.put(&caps);
    assert!(read_capabilities_for(&dir.0, &boot).is_none());
}
