//! `kilnctl build-packs <name>`: data-only build packs (docs/kiln/build-packs.md, since 0.2.0-dev.32.15) of an
//! instance's server: reads the index on frostdev.io, removes the packs Kiln withdrew (or made for another Kiln), and
//! installs the pack for the server exe when the instance's Kiln has no verified record of it
//! (kiln_manage::buildpacks::sync). `kilnctl start` does the same first; a failure there is one line and the start
//! goes on with what is installed. The server itself never fetches anything.

use crate::config::Instance;
use crate::util::Km;
use anyhow::{Context, Result};

/// The server exe's sha256 and the installed Kiln's version; an error (saying why) when the folder has no Kiln.
fn target_of(inst: &Instance) -> Result<(String, String)> {
    let receipt = kiln_manage::install::read_receipt(&inst.dir).km()?
        .with_context(|| format!("{} has no Kiln installed (kilnctl deploy {})", inst.dir.display(), inst.name))?;
    let sha = kiln_manage::filecache::sha256(&inst.exe()).km().with_context(|| format!("reading {}", inst.exe().display()))?;
    Ok((sha.to_ascii_lowercase(), receipt.runtime.version))
}

/// One sync through `transport`; the report's lines printed with `prefix`.
pub fn sync_with(inst: &Instance, transport: &dyn kiln_manage::net::Transport, prefix: &str) -> Result<kiln_manage::buildpacks::SyncReport> {
    let (sha, kiln) = target_of(inst)?;
    let client = kiln_manage::net::Client::new(kiln_manage::buildpacks::policy(), transport, &format!("kilnctl/{}", env!("CARGO_PKG_VERSION")));
    let target = kiln_manage::buildpacks::Target { game: &inst.dir, side: "server", sha256: &sha, kiln: &kiln };
    let r = kiln_manage::buildpacks::sync(&client, &target, &kiln_manage::util::now_rfc3339()).km()?;
    for l in &r.lines {
        println!("{prefix}{l}");
    }
    Ok(r)
}

/// `connect` to reach frostdev.io, the whole exchange at most `total`.
#[cfg(feature = "crucible")]
fn transport(connect: u64, total: u64) -> kiln_manage::net::UreqTransport {
    kiln_manage::net::UreqTransport::with_timeouts(std::time::Duration::from_secs(connect), std::time::Duration::from_secs(total))
}

/// `kilnctl build-packs <name>`: exit 0 when the index was read or none is published yet (an error otherwise).
#[cfg(feature = "crucible")]
pub fn run(inst: &Instance) -> Result<i32> {
    sync_with(inst, &transport(15, 60), "build packs: ")?;
    Ok(0)
}

#[cfg(not(feature = "crucible"))]
pub fn run(_inst: &Instance) -> Result<i32> {
    anyhow::bail!("this kilnctl was built without an https client (feature crucible): it cannot read the build pack index")
}

/// Before a start: one sync with short bounds (5 s to reach frostdev.io, 30 s in all), so an unreachable host holds
/// the start up a few seconds at most; any failure is one line and the start goes on. A folder without Kiln is not
/// asked about. (Unix: kilnctl starts its Wine servers there only.)
#[cfg_attr(not(unix), allow(dead_code))]
pub fn before_start(inst: &Instance) {
    #[cfg(feature = "crucible")]
    if matches!(kiln_manage::install::read_receipt(&inst.dir), Ok(Some(_)))
        && let Err(e) = sync_with(inst, &transport(5, 30), "build packs: ")
    {
        println!("build packs: not checked ({e:#}); starting with what is installed");
    }
    #[cfg(not(feature = "crucible"))]
    let _ = inst;
}

#[cfg(test)]
mod tests {
    use super::*;
    use kiln_manage::net::fake::{FakeTransport, Reply};

    #[test]
    fn a_folder_without_kiln_asks_nothing() {
        let dir = std::env::temp_dir().join(format!("kilnctl-buildpacks-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        let text = format!("dir = {:?}\nprefix = {:?}\nbackup_dir = {:?}\n", dir.display().to_string(), dir.join("pfx").display().to_string(), dir.join("b").display().to_string());
        let inst = crate::config::parse("t", &dir.join("t.toml"), &text, &dir).unwrap();
        let t = FakeTransport::offline();
        let e = sync_with(&inst, &t, "").unwrap_err();
        assert!(format!("{e:#}").contains("no Kiln installed"), "{e:#}");
        assert!(t.requests().is_empty(), "nothing is asked for a folder without Kiln");
        let _ = Reply::status(200);
        let _ = std::fs::remove_dir_all(&dir);
    }
}
