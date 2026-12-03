//! (0.2.0-dev.31.31) The launcher as the supervisor of the dedicated servers it starts, while it is open (closing the
//! window quits it, and the servers keep running unsupervised; with "Keep running in the tray when closed" on, 0.2.0-dev.32.9,
//! it keeps supervising from the tray: crate::tray). kiln_manage::server::supervise has the
//! decisions; this is the wiring:
//! - every local Start (and the start of a Restart) goes through [`start`]: a new run id and `KILN_RESTART=launcher` in
//!   the server's environment, so Kiln.Admin can say "restart: supported" while this launcher's heartbeat is fresh;
//! - Stop, Restart, Update the game, Install Kiln and Remove say [`deliberate`] first: no restart after them;
//! - a thread looks at each supervised server every [`EVERY`]: after its run's restart marker, or a crash, it restarts
//!   it after the backoff and within the limit of the server's `supervisor.json` (Web Admin's Server page), SteamCMD
//!   first when asked; the restart is a task (`server_supervise_restart`) like any other, and `kiln://server` follows;
//! - at the start it takes over the servers its earlier run started that still run (0.2.0-dev.32.14: their run record
//!   names the process by pid, program and start, kiln_manage::server::adopt; a 32.13 launcher's state file still
//!   counts), and [`leaving`] makes sure of that record before a self-update or a quit.
//! Remote servers are not supervised here (their own machine's kilnctl is).

use crate::commands::app::{launcher_log, spawn_task};
use crate::events::{ServerEvent, SERVER};
use kiln_manage::server::instance::{self, ServerInstance, ServerRunner};
use kiln_manage::server::supervise::{self, Action, Supervised};
use kiln_manage::server::ServerStatus;
use kiln_manage::task::Progress;
use kiln_manage::Error;
use std::collections::HashMap;
use std::sync::{LazyLock, Mutex};
use std::time::Duration;
use tauri::{AppHandle, Emitter};

/// How often the thread looks at each supervised server.
pub const EVERY: Duration = Duration::from_secs(3);
pub const VIA: &str = "launcher";

static WATCHED: LazyLock<Mutex<HashMap<String, Supervised>>> = LazyLock::new(|| Mutex::new(HashMap::new()));

fn watched() -> std::sync::MutexGuard<'static, HashMap<String, Supervised>> {
    WATCHED.lock().unwrap_or_else(|e| e.into_inner())
}

/// A server this launcher can supervise: on this machine.
pub fn supervisable(inst: &ServerInstance) -> bool {
    inst.runner != ServerRunner::Remote && inst.dir.is_some()
}

/// A start through the launcher (Start, the start of Restart, the start after an update or a Kiln install): this run's
/// id in the server's environment, then the start; the thread watches it from now on.
pub fn start(inst: &ServerInstance, progress: &mut dyn Progress) -> Result<ServerStatus, Error> {
    if supervisable(inst) {
        let mut w = watched();
        let s = w.entry(inst.id.clone()).or_insert_with(|| Supervised::new(inst.clone(), VIA));
        s.instance = inst.clone();
        s.begin_run();
        s.watch.user_started(kiln_manage::util::now_unix());
    }
    kiln_manage::server::run::start(inst, progress)
}

/// A stop on purpose: whatever the exit looks like, no restart follows, and a pending one is called off.
pub fn deliberate(server_id: &str) {
    let now = kiln_manage::util::now_unix();
    if let Some(s) = watched().get_mut(server_id) {
        s.watch.deliberate(now);
        let cfg = s.config();
        s.beat(now, &cfg, None);
    }
}

/// Stop: [`deliberate`], then the stop.
pub fn stop(inst: &ServerInstance, progress: &mut dyn Progress) -> Result<ServerStatus, Error> {
    deliberate(&inst.id);
    let r = kiln_manage::server::run::stop(inst, progress);
    // refused or timed out while the server still runs: its next exit counts again
    if r.is_err() && kiln_manage::server::run::pid(inst).is_some()
        && let Some(s) = watched().get_mut(&inst.id)
    {
        s.watch.stop_failed(kiln_manage::util::now_unix());
    }
    r
}

/// Restart: a stop on purpose, then a supervised start.
pub fn restart(inst: &ServerInstance, progress: &mut dyn Progress) -> Result<ServerStatus, Error> {
    progress.stage("stopping");
    stop(inst, &mut instance::Scaled { inner: progress, from: 0.0, to: 0.4 })?;
    start(inst, &mut instance::Scaled { inner: progress, from: 0.4, to: 1.0 })
}

/// A removed server: no more watching, no more supervised starts of its folder.
pub fn forget(server_id: &str) {
    deliberate(server_id);
    if let Some(s) = watched().remove(server_id)
        && let Some(d) = s.instance.dir.as_deref()
    {
        supervise::end_runs(d);
    }
}

/// The SteamCMD the launcher runs (Settings > Game & Kiln; empty: `steamcmd` on PATH). A saved path that no longer
/// checks out is still used, so an update says what is wrong instead of running another SteamCMD.
pub fn apply_steamcmd(path: Option<&str>) {
    let p = path.map(str::trim).filter(|p| !p.is_empty());
    if let Some(p) = p
        && let Err(e) = kiln_manage::server::steamcmd::check_program(p)
    {
        launcher_log("server", &format!("the SteamCMD location in the settings: {}", e.message));
    }
    kiln_manage::server::steamcmd::set_program(p.map(|p| kiln_manage::server::steamcmd::check_program(p).unwrap_or_else(|_| p.into())));
}

/// The thread (after the data folder's gate): takes over this launcher's servers that still run, then looks every
/// [`EVERY`].
pub fn begin(app: AppHandle) {
    std::thread::Builder::new()
        .name("kiln-supervise".into())
        .spawn(move || {
            adopt_running();
            loop {
                std::thread::sleep(EVERY);
                tick(&app);
            }
        })
        .map_err(|e| launcher_log("server", &format!("the server supervisor did not start: {e}")))
        .ok();
}

/// (0.2.0-dev.32.14) The launcher goes (a self-update's restart or installer, a quit): each server it supervises that
/// runs keeps a run record naming its process, so the next launcher takes it back with console, status and stop
/// instead of finding a server it cannot manage (Supervised::leaving).
pub fn leaving() {
    for s in watched().values() {
        match s.leaving() {
            Ok(Some(pid)) => launcher_log("server", &format!("{}: keeps running (pid {pid}); the next launcher takes it back", s.instance.id)),
            Ok(None) => {}
            Err(e) => launcher_log("server", &format!("{}: its run could not be recorded for the next launcher: {}", s.instance.id, e.message)),
        }
    }
}

fn adopt_running() {
    let now = kiln_manage::util::now_unix();
    let Ok(list) = instance::list() else { return };
    for inst in list.into_iter().filter(supervisable) {
        let mut s = Supervised::new(inst.clone(), VIA);
        if s.adopt(now) {
            launcher_log("server", &format!("{}: supervising it again (it kept running while the launcher was closed)", inst.id));
            watched().insert(inst.id.clone(), s);
        }
    }
}

fn tick(app: &AppHandle) {
    let now = kiln_manage::util::now_unix();
    let due: Vec<(ServerInstance, Action)> = {
        let mut w = watched();
        w.values_mut().filter_map(|s| s.poll(now).map(|a| (s.instance.clone(), a))).collect()
    };
    for (inst, action) in due {
        let Action::Restart { update, reason } = action;
        launcher_log("server", &format!("{}: restarting ({reason}){}", inst.id, if update { ", SteamCMD update first" } else { "" }));
        let (id, a) = (inst.id.clone(), app.clone());
        spawn_task(app, "server_supervise_restart", format!("Restarting {} ({reason})", inst.name), move |p| {
            if let Some(s) = watched().get_mut(&id) {
                s.begin_run();
            }
            let r = supervise::restart_run(&inst, update, p, &mut |o| {
                if let Some(s) = watched().get_mut(&id) {
                    s.watch.last_update = Some(o.clone());
                }
                launcher_log("server", &format!("{}: SteamCMD before the restart: {}", id, o.message));
            });
            let now = kiln_manage::util::now_unix();
            if let Some(s) = watched().get_mut(&id) {
                let cfg = s.config();
                s.watch.restarted(now, r.as_ref().map(|_| ()).map_err(|e| e.message.clone()), &cfg);
                s.beat(now, &cfg, None);
            }
            if let Ok(st) = kiln_manage::server::run::status(&inst) {
                let _ = a.emit(SERVER, ServerEvent { server_id: id.clone(), status: st });
            }
            crate::commands::app::to_value(r?)
        });
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use kiln_manage::server::supervise::{admin_dir, folder_instance, read_state, Phase};
    use kiln_manage::task::NoProgress;

    fn folder(tag: &str) -> std::path::PathBuf {
        let dir = std::env::temp_dir().join(format!("kl-supervise-{tag}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(dir.join("logs")).unwrap();
        std::fs::write(dir.join(kiln_manage::server::game::EXE), b"never run").unwrap();
        dir
    }

    #[test]
    fn a_launcher_start_registers_its_run_and_the_marker_brings_it_back_with_the_update() {
        let dir = folder("start");
        let inst = ServerInstance { id: "kl-start".into(), ..folder_instance(&dir).unwrap() };
        // the start itself can't run here (a Windows server on Linux, an exe that is no program): the run is registered
        let _ = start(&inst, &mut NoProgress);
        let env = supervise::launch_env(&dir);
        assert_eq!(env.iter().find(|(k, _)| k == "KILN_RESTART").map(|(_, v)| v.as_str()), Some("launcher"));
        let run = env.iter().find(|(k, _)| k == "KILN_RUN_ID").map(|(_, v)| v.clone()).unwrap();
        std::fs::create_dir_all(admin_dir(&dir)).unwrap();
        std::fs::write(supervise::config_path(&dir), r#"{"format":1,"updateOnRestart":true}"#).unwrap();
        let now = kiln_manage::util::now_unix();
        {
            let mut w = watched();
            let s = w.get_mut("kl-start").unwrap();
            assert_eq!(s.run_id.as_deref(), Some(run.as_str()));
            s.watch.running(now, 31337, true);
        }
        std::fs::write(kiln_manage::server::run::restart_marker(&dir), format!(r#"{{"format":1,"runId":"{run}","by":"Kilnwarden"}}"#)).unwrap();
        let a = watched().get_mut("kl-start").unwrap().poll(now + 1);
        assert_eq!(a, None, "the backoff first");
        let a = watched().get_mut("kl-start").unwrap().poll(now + 11);
        assert_eq!(a, Some(Action::Restart { update: true, reason: "restart asked for by Kilnwarden".into() }), "updateOnRestart from supervisor.json");
        assert_eq!(read_state(&dir).unwrap().phase, "restarting");
        forget("kl-start");
        assert!(supervise::launch_env(&dir).is_empty());
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn the_launchers_stop_calls_off_a_pending_crash_restart() {
        let dir = folder("stop");
        let inst = ServerInstance { id: "kl-stop".into(), ..folder_instance(&dir).unwrap() };
        let mut s = Supervised::new(inst.clone(), VIA);
        s.begin_run();
        let now = kiln_manage::util::now_unix();
        s.watch.running(now, 31338, true);
        assert_eq!(s.poll(now + 1), None);
        assert!(matches!(s.watch.phase, Phase::Waiting { .. }), "gone without a stop: a crash, {:?}", s.watch.phase);
        watched().insert(inst.id.clone(), s);
        // Stop: the server isn't running, so the stop itself has nothing to do; the pending restart is called off
        stop(&inst, &mut NoProgress).unwrap();
        let a = watched().get_mut("kl-stop").unwrap().poll(now + 3600);
        assert_eq!(a, None);
        assert_eq!(watched().get("kl-stop").unwrap().watch.phase, Phase::Idle);
        assert_eq!(read_state(&dir).unwrap().phase, "stopped");
        forget("kl-stop");
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn remote_servers_are_not_supervised_here() {
        let dir = folder("remote");
        let mut inst = folder_instance(&dir).unwrap();
        assert!(supervisable(&inst));
        inst.runner = ServerRunner::Remote;
        assert!(!supervisable(&inst));
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[cfg(unix)]
    #[test]
    fn the_steamcmd_setting_is_checked_and_kept_as_the_program() {
        use std::os::unix::fs::PermissionsExt;
        let dir = std::env::temp_dir().join(format!("kl-steamcmd-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        let sh = dir.join("steamcmd.sh");
        std::fs::write(&sh, "#!/bin/sh\n").unwrap();
        std::fs::set_permissions(&sh, std::fs::Permissions::from_mode(0o755)).unwrap();
        let mut s = crate::commands::app::LauncherSettings { steamcmd_path: Some(format!(" {} ", dir.display())), ..Default::default() };
        crate::commands::app::check_steamcmd_setting(&mut s).unwrap();
        assert_eq!(s.steamcmd_path.as_deref(), Some(sh.to_str().unwrap()), "the folder becomes its SteamCMD");
        let mut s = crate::commands::app::LauncherSettings { steamcmd_path: Some("  ".into()), ..Default::default() };
        crate::commands::app::check_steamcmd_setting(&mut s).unwrap();
        assert_eq!(s.steamcmd_path, None, "empty: steamcmd on PATH");
        let mut s = crate::commands::app::LauncherSettings { steamcmd_path: Some("/bin/sh".into()), ..Default::default() };
        assert!(crate::commands::app::check_steamcmd_setting(&mut s).is_err(), "not SteamCMD");
        let v = serde_json::to_value(crate::commands::app::LauncherSettings { steamcmd_path: Some(sh.display().to_string()), ..Default::default() }).unwrap();
        assert_eq!(v["steamcmdPath"], sh.display().to_string());
        assert!(serde_json::to_value(crate::commands::app::LauncherSettings::default()).unwrap().get("steamcmdPath").is_none());
        let _ = std::fs::remove_dir_all(&dir);
    }
}
