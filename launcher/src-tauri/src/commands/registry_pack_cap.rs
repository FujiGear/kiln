//! Read-only preview of literal level caps, including packs added before the first game start.
//! This is not the registry composer: relative, conditional or conflicting edits defer to its report.
use serde_json::Value;
use std::{fs, io::Read, path::{Path, PathBuf}};

const MAX_BYTES: u64 = 8 * 1024 * 1024;
const MAX_FILES: usize = 1024;

fn document(path: &Path, root: &Path, remaining: &mut u64) -> Option<Value> {
    let path = path.canonicalize().ok()?;
    if !path.starts_with(root) { return None; }
    let meta = fs::metadata(&path).ok()?;
    if !meta.is_file() || meta.len() > *remaining { return None; }
    let file = fs::File::open(path).ok()?;
    let mut bytes = Vec::new();
    file.take(*remaining + 1).read_to_end(&mut bytes).ok()?;
    *remaining = remaining.checked_sub(bytes.len() as u64)?;
    serde_json::from_slice(&bytes).ok()
}

/// `dirs` are the selected install's enabled Kiln folders (including allowed drop-ins).
/// Lookup budgets only bound this preview's work; they never restrict what mods can load.
pub fn read_pack_cap(dirs: &[PathBuf]) -> Option<u32> {
    if dirs.len() > MAX_FILES { return None; }
    let (mut remaining, mut files, mut cap) = (MAX_BYTES, 0, None);
    for dir in dirs {
        if dir.join(".disabled").exists() { continue; }
        if !dir.join("kiln.mod.json").is_file() { continue; }
        let root = dir.canonicalize().ok()?;
        let content = match fs::read_dir(dir.join("content")) {
            Ok(entries) => entries,
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => continue,
            Err(_) => return None,
        };
        for entry in content {
            let path = entry.ok()?.path();
            if !path.extension().is_some_and(|x| x.eq_ignore_ascii_case("json")) { continue; }
            files += 1;
            if files > MAX_FILES { return None; }
            let doc = document(&path, &root, &mut remaining)?;
            if doc.get("format").is_some_and(|v| v.as_u64() != Some(1)) { return None; }
            let Some(registry) = doc.get("registry") else { continue };
            for stage in ["add", "alter", "final"] {
                let Some(edits) = registry.get(stage) else { continue };
                for edit in edits.as_array()? {
                    if edit.get("registry").and_then(Value::as_str) != Some("balance")
                        || edit.get("field").and_then(Value::as_str) != Some("levelCap") { continue; }
                    // Do not guess the result of filters, yield/exclusive, raw paths or relative operations.
                    if stage == "add" || edit.as_object()?.keys().any(|k| !matches!(k.as_str(), "registry" | "select" | "field" | "op")) {
                        return None;
                    }
                    let select = edit.get("select")?;
                    let id = if let Some(id) = select.as_str() { id } else {
                        let object = select.as_object()?;
                        if object.len() != 1 { return None; }
                        object.get("id")?.as_str()?
                    };
                    if !matches!(id, "game:balance" | "*") { return None; }
                    let op = edit.get("op")?;
                    let value = if let Some(object) = op.as_object() {
                        if object.len() != 1 { return None; }
                        object.get("set")?
                    } else { op };
                    let value = value.as_u64().filter(|n| (1..=1000).contains(n))? as u32;
                    // Different writers need the real stage/load order and conflict rules. Identical sets are safe.
                    if cap.is_some_and(|old| old != value) { return None; }
                    cap = Some(value);
                }
            }
        }
    }
    cap
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    struct Pack(PathBuf);
    impl Pack {
        fn new(name: &str) -> Self {
            let root = std::env::temp_dir().join(format!("kiln-editor-cap-{}-{name}", std::process::id()));
            fs::create_dir_all(root.join("content")).unwrap();
            fs::write(root.join("kiln.mod.json"), r#"{"id":"level-pack"}"#).unwrap();
            Self(root)
        }
        fn write(&self, name: &str, edit: Value) {
            fs::write(self.0.join("content").join(name), json!({"format":1,"registry":{"alter":[edit]}}).to_string()).unwrap();
        }
        fn cap(&self) -> Option<u32> { read_pack_cap(std::slice::from_ref(&self.0)) }
    }
    impl Drop for Pack { fn drop(&mut self) { let _ = fs::remove_dir_all(&self.0); } }
    fn edit(cap: Value) -> Value {
        json!({"registry":"balance","select":{"id":"game:balance"},"field":"levelCap","op":cap})
    }

    #[test]
    fn newly_added_generator_pack_needs_no_registry_report() {
        let p = Pack::new("fresh");
        p.write("changes.json", edit(json!(150)));
        assert_eq!(p.cap(), Some(150));
        assert!(!p.0.join("state/registry.json").exists());
        p.write("changes.json", edit(json!(30)));
        assert_eq!(p.cap(), Some(30));
    }

    #[test]
    fn no_pack_unrelated_edits_and_disabled_folders_give_no_cap() {
        assert_eq!(read_pack_cap(&[]), None);
        let p = Pack::new("disabled");
        assert_eq!(p.cap(), None);
        p.write("changes.json", json!({"registry":"items","select":"*","field":"levelCap","op":150}));
        assert_eq!(p.cap(), None);
        p.write("changes.json", edit(json!(150)));
        fs::write(p.0.join(".disabled"), "").unwrap();
        assert_eq!(p.cap(), None);
    }

    #[test]
    fn literal_set_wildcard_and_final_stage_are_supported() {
        let p = Pack::new("final");
        let e = json!({"registry":"balance","select":"*","field":"levelCap","op":{"set":150}});
        fs::write(p.0.join("content/cap.JSON"), json!({"registry":{"final":[e]}}).to_string()).unwrap();
        assert_eq!(p.cap(), Some(150));
    }

    #[test]
    fn ambiguous_or_invalid_edits_defer_to_the_applied_report() {
        let p = Pack::new("ambiguous");
        for op in [json!({"mul":3}), json!({"set":150,"add":1}), json!("150"), json!(0), json!(1001), json!(1.5)] {
            p.write("changes.json", edit(op));
            assert_eq!(p.cap(), None);
        }
        for extra in [json!({"select":{"id":"game:balance","where":{"levelCap":50}}}), json!({"exclusive":true}), json!({"raw":true})] {
            let mut e = edit(json!(150));
            e.as_object_mut().unwrap().extend(extra.as_object().unwrap().clone());
            p.write("changes.json", e);
            assert_eq!(p.cap(), None);
        }
        p.write("changes.json", edit(json!(150)));
        p.write("other.json", edit(json!(90)));
        assert_eq!(p.cap(), None);
        p.write("other.json", edit(json!(150)));
        assert_eq!(p.cap(), Some(150));
        let other = Pack::new("other-mod");
        other.write("changes.json", edit(json!(200)));
        assert_eq!(read_pack_cap(&[p.0.clone(), other.0.clone()]), None);
    }

    #[test]
    fn malformed_and_oversized_files_defer_without_unbounded_reads() {
        let p = Pack::new("invalid");
        fs::write(p.0.join("content/bad.json"), "not json").unwrap();
        assert_eq!(p.cap(), None);
        fs::File::create(p.0.join("content/bad.json")).unwrap().set_len(MAX_BYTES + 1).unwrap();
        assert_eq!(p.cap(), None);
    }

    #[cfg(unix)]
    #[test]
    fn content_cannot_read_outside_the_mod_or_a_special_file() {
        let p = Pack::new("symlink");
        let other = Pack::new("outside");
        other.write("changes.json", edit(json!(999)));
        std::os::unix::fs::symlink(other.0.join("content/changes.json"), p.0.join("content/escape.json")).unwrap();
        assert_eq!(p.cap(), None);
        fs::remove_file(p.0.join("content/escape.json")).unwrap();
        std::os::unix::fs::symlink("/dev/zero", p.0.join("content/device.json")).unwrap();
        assert_eq!(p.cap(), None);
    }
}
