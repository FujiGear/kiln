//! Windows lab test of the windowless start; runs under Wine too:
//! `cargo xwin test -p kiln-manage --all-features --target x86_64-pc-windows-msvc --no-run`, then
//! `KILN_TEST_SERVER_DIR='Z:\...\EnshroudedServer' wine <kiln_manage-*.exe> --ignored --nocapture lab_windows`
//! (a scratch prefix; on Xvfb, the window list shows whether a console window opened).
//! Starts the exe with CREATE_NO_WINDOW and its output in the capture file, waits for the world, checks the console,
//! stops it with Ctrl-C into its console.

use super::console::{ConsoleFollower, ConsoleSource};
use super::instance::{InstanceKind, ServerInstance, ServerRunner};
use super::{run, ServerState};
use std::path::PathBuf;

#[test]
#[ignore]
fn lab_windows_windowless() {
    let dir = PathBuf::from(std::env::var("KILN_TEST_SERVER_DIR").expect("KILN_TEST_SERVER_DIR"));
    let inst = ServerInstance {
        id: "win-lab".into(),
        name: "win lab".into(),
        kind: InstanceKind::Local,
        dir: Some(dir.clone()),
        port: 26252,
        query_port: 26252,
        wine: None,
        policy: "any".into(),
        source: "launcher".into(),
        remote: None,
        runner: ServerRunner::Windows,
        prefix: None,
        backup_dir: None,
        kilnctl: None,
        stop_timeout_s: 60,
    };
    let mut cb = |f: Option<f32>, m: &str| println!("[{}] {m}", f.map(|f| format!("{:3.0}%", f * 100.0)).unwrap_or_else(|| "  ? ".into()));
    assert!(run::pid(&inst).is_none(), "stop it first");
    let t0 = std::time::Instant::now();
    let st = run::start(&inst, &mut cb).expect("start");
    println!("started in {:.1} s: {:?} pid {:?}", t0.elapsed().as_secs_f64(), st.state, st.pid);
    assert_eq!(st.state, ServerState::Running);
    let (snap, _) = ConsoleFollower::open(&inst, 5000);
    println!("console {:?} {:?}: {} lines; first {:?}", snap.source, snap.path, snap.lines.len(), snap.lines.first());
    assert_eq!(snap.source, ConsoleSource::Capture);
    assert!(snap.lines.iter().any(|l| l.text.contains(super::game::READY)), "the server's stdout is in the capture file");
    let pid = st.pid.expect("pid");
    let t1 = std::time::Instant::now();
    let st = run::stop(&inst, &mut cb).expect("stop");
    println!("stopped in {:.1} s: {:?}", t1.elapsed().as_secs_f64(), st.state);
    assert_eq!(st.state, ServerState::Stopped);
    assert!(!crate::proc::alive(pid));
    let text = std::fs::read_to_string(super::console::capture_path(&inst).unwrap()).unwrap();
    let tail: Vec<&str> = text.lines().rev().take(400).collect();
    assert!(tail.iter().any(|l| l.contains("exit: Ctrl_C") || l.contains("Close Log file")), "a graceful shutdown in the output");
    println!("shutdown line: {:?}", tail.iter().find(|l| l.contains("exit: Ctrl_C")));
}


fn scratch(what: &str) -> PathBuf {
    std::env::temp_dir().join(format!("kiln-{what}-{}", crate::util::uuid_v4().unwrap()))
}

fn fake_instance(root: &std::path::Path, runner: ServerRunner) -> ServerInstance {
    let dir = root.join("server");
    std::fs::create_dir_all(dir.join("logs")).unwrap();
    std::fs::write(dir.join(super::game::EXE), []).unwrap();
    ServerInstance { id: "local".into(), name: "Fake server".into(), kind: InstanceKind::Local, dir: Some(dir),
        port: 15637, query_port: 15637, wine: None, policy: "any".into(), source: "launcher".into(), remote: None,
        runner, prefix: None, backup_dir: None, kilnctl: None, stop_timeout_s: 90 }
}

#[test]
fn a_previous_runs_game_log_does_not_trigger_a_kiln_warning() {
    let root = scratch("stale-world");
    let instance = fake_instance(&root, ServerRunner::Windows);
    let dir = instance.dir.as_ref().unwrap();
    let log = dir.join("logs").join(super::game::LOG);
    let start = std::time::SystemTime::now() - std::time::Duration::from_secs(30);
    std::fs::write(&log, super::game::READY).unwrap();
    std::fs::File::options().write(true).open(&log).unwrap().set_modified(start - std::time::Duration::from_secs(600)).unwrap();
    let stale = run::world_runs(&instance, dir, Some(start));
    std::fs::File::options().write(true).open(&log).unwrap().set_modified(std::time::SystemTime::now()).unwrap();
    let fresh = run::world_runs(&instance, dir, Some(start));
    std::fs::remove_dir_all(root).unwrap();
    assert!(!stale, "the previous run's game log must not trigger an immediate Kiln warning");
    assert!(fresh);
}

#[cfg(windows)]
#[test]
fn intentionally_disabled_kiln_has_no_repair_warning() {
    let root = scratch("disabled-kiln");
    std::fs::create_dir_all(&root).unwrap();
    let out = std::process::Command::new(std::env::current_exe().unwrap())
        .args(["--exact", "server::tests_windows::disabled_server_helper", "--ignored", "--nocapture"])
        .env("KILN_DISABLED_CASE", "manager").env("KILN_DISABLE", "1")
        .env("KILN_DATA_DIR", root.join("data")).env("KILN_DISABLED_ROOT", &root).output().unwrap();
    let _ = std::fs::remove_dir_all(&root);
    assert!(out.status.success(), "{}\n{}", String::from_utf8_lossy(&out.stdout), String::from_utf8_lossy(&out.stderr));
}

#[cfg(windows)]
#[test]
#[ignore]
fn disabled_server_helper() {
    let Ok(role) = std::env::var("KILN_DISABLED_CASE") else { return };
    if role == "server" {
        // Stand-in process only: no game or Kiln DLL is run. The manager ends this exact process.
        std::thread::sleep(std::time::Duration::from_secs(15));
        return;
    }
    let root = PathBuf::from(std::env::var_os("KILN_DISABLED_ROOT").unwrap());
    let inst = fake_instance(&root, ServerRunner::Windows);
    let dir = inst.dir.as_ref().unwrap();
    std::fs::copy(std::env::current_exe().unwrap(), dir.join(super::game::EXE)).unwrap();
    std::fs::create_dir_all(dir.join("kiln")).unwrap();
    std::fs::write(dir.join("kiln/.install.json"), serde_json::json!({
        "format": 1, "installId": "4b8e2c1a-0000-4000-8000-000000000001", "installed": "2026-11-06T12:00:00Z",
        "runtime": { "version": "0.2.0-dev.32.17", "components": ["core"] }, "side": "server", "files": []
    }).to_string()).unwrap();
    let mut child = std::process::Command::new(dir.join(super::game::EXE))
        .args(["--exact", "server::tests_windows::disabled_server_helper", "--ignored"])
        .env("KILN_DISABLED_CASE", "server").stdout(std::process::Stdio::null()).spawn().unwrap();
    super::adopt::record_start(&inst, child.id()).unwrap();
    // A later launcher may have another environment: the run record must retain this start's intent.
    // This is an isolated helper process with only this test running.
    unsafe { std::env::remove_var("KILN_DISABLE") };
    std::fs::write(dir.join("logs").join(super::game::LOG), super::game::READY).unwrap();
    let status = run::status(&inst);
    child.kill().unwrap();
    child.wait().unwrap();
    let status = status.unwrap();
    assert_eq!(status.pid, Some(child.id()));
    assert!(status.kiln_silent.is_none(), "KILN_DISABLE=1 is intentional, not a broken install: {:?}", status.kiln_silent);
}
