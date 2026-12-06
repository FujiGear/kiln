//! OS file opens use the same UI drop path: .kiln mods go to the active profile; .kilnpack goes to Crucible's preview.
use kiln_manage::{Error, paths::DataDirs};
use std::{path::Path, sync::Mutex};
static HELD: Mutex<Vec<String>> = Mutex::new(Vec::new());

fn accepted(path: &str) -> bool {
    let p = Path::new(path);
    p.is_absolute() && (kiln_manage::mod_package::is_package(p)
        || p.extension().is_some_and(|s| s.eq_ignore_ascii_case(kiln_manage::modpack::pack::EXTENSION)))
}

/// Exactly one file, never launcher options embedded in an association invocation.
pub fn argument(args: &[String]) -> Result<Option<&str>, ()> {
    match args {
        [_, path] if accepted(path) => Ok(Some(path)),
        [_, flag, path] if flag == "--open-mod" && accepted(path) => Ok(Some(path)),
        _ if args.iter().skip(1).any(|s| s == "--open-mod" || accepted(s)) => Err(()),
        _ => Ok(None),
    }
}
fn inbox(d: &DataDirs) -> std::path::PathBuf { d.root.join("mod-file-inbox") }

/// Finder delivers file URLs to the running process instead of using command-line arguments.
#[cfg(target_os = "macos")]
pub(crate) fn opened(urls: &[tauri::Url]) {
    let mut held = HELD.lock().unwrap();
    for path in urls.iter().filter_map(|url| url.to_file_path().ok()) {
        if let Some(p) = path.to_str().filter(|p| accepted(p)) { held.push(p.into()); }
    }
}

/// Before the data gate: only hand off to a running launcher when its folder explicitly permits it. Otherwise keep
/// the path in memory for this window, as kiln:// links do. No package is opened or code loaded here.
pub fn entry(path: &str) -> bool {
    if let Some(d) = crate::folder::handoff_dirs()
        && matches!(kiln_manage::crucible::links::find_instance(&d), Ok(kiln_manage::crucible::links::Found::Running))
    {
        let dir = inbox(&d);
        let queued = (|| -> Result<(), Error> {
            kiln_manage::engine_mods::refuse_symlink_path(&d.root, &dir)?;
            std::fs::create_dir_all(&dir)?;
            let p = dir.join(format!("{}.json", kiln_manage::util::uuid_v4()?));
            kiln_manage::util::write_atomic_exclusive(&p, &serde_json::to_vec(path)?)
        })();
        if queued.is_ok() { return false; }
    }
    HELD.lock().unwrap().push(path.into());
    true
}

#[tauri::command]
pub async fn mod_package_files() -> Result<Vec<String>, Error> {
    crate::state::blocking(|| {
        let _writing = crate::state::writing();
        let d = crate::state::dirs()?; // nothing is consumed until the data gate is open
        let dir = inbox(&d);
        kiln_manage::engine_mods::refuse_symlink_path(&d.root, &dir)?;
        let mut out = std::mem::take(&mut *HELD.lock().unwrap());
        for e in std::fs::read_dir(dir).into_iter().flatten().flatten() {
            let p = e.path();
            if p.extension().is_none_or(|s| s != "json") { continue; }
            if std::fs::symlink_metadata(&p).is_ok_and(|m| m.is_file() && !m.is_symlink() && m.len() < 65536
                && m.modified().ok().and_then(|t| t.elapsed().ok()).is_some_and(|t| t.as_secs() < 3600))
                && let Ok(Some(path)) = kiln_manage::util::read_json::<String>(&p)
                && accepted(&path)
            { out.push(path); }
            let _ = std::fs::remove_file(p);
        }
        Ok(out)
    }).await
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn file_arguments_keep_mods_and_modpacks_distinct_and_reject_options() {
        let args = |xs: &[&str]| xs.iter().map(|s| s.to_string()).collect::<Vec<_>>();
        let dir = std::env::temp_dir();
        for name in ["a.kiln", "a.KILNPACK"] {
            let file = dir.join(name);
            let p = file.to_str().unwrap();
            assert_eq!(argument(&args(&["kiln", p])), Ok(Some(p)));
            assert_eq!(argument(&args(&["kiln", "--open-mod", p])), Ok(Some(p)));
            assert!(argument(&args(&["kiln", "--open-mod", p, "--selftest"])).is_err());
        }
        assert!(argument(&args(&["kiln", "--open-mod", "/tmp/a.zip"])).is_err());
        assert_ne!(kiln_manage::mod_package::MIME, "application/vnd.kiln.pack+zip");
    }
}
