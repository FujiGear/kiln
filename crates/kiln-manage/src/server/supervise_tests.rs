//! The supervisor's decisions (supervise.rs): restarts on the marker and after crashes with a backoff and a limit that
//! count both, never after a deliberate stop, a failed start of somebody else is no crash, and the settings file.

use super::*;
use crate::server::run::RestartRequest;

const T0: i64 = 1_800_000_000;

fn cfg() -> SupervisorConfig {
    SupervisorConfig::default()
}

fn up(w: &mut Watch, now: i64, pid: u32) {
    w.running(now, pid, false);
    w.running(now + 1, pid, true);
}

fn crash() -> ExitSeen {
    ExitSeen { crash_report: Some("kiln/crash-reports/crash-1.txt".into()), ..Default::default() }
}

fn marker(update: bool) -> ExitSeen {
    ExitSeen { marker: Some(RestartRequest { by: "Kilnwarden schedule".into(), update }), ..Default::default() }
}

#[test]
fn a_crash_restarts_after_the_backoff_and_links_the_crash_report() {
    let mut w = Watch::new();
    up(&mut w, T0, 100);
    w.exited(T0 + 60, &crash(), &cfg());
    assert_eq!(w.phase, Phase::Waiting { due: T0 + 70, update: false, reason: "the server process ended without a stop".into() });
    let e = w.last_exit.clone().unwrap();
    assert_eq!(e.kind, ExitKind::Crash);
    assert_eq!(e.report.as_deref(), Some("kiln/crash-reports/crash-1.txt"));
    assert_eq!(w.due(T0 + 69), None, "not before the backoff");
    assert_eq!(w.due(T0 + 70), Some(Action::Restart { update: false, reason: "the server process ended without a stop".into() }));
    assert_eq!(w.phase, Phase::Restarting);
    assert_eq!(w.restarts_in_window(T0 + 70, &cfg()), 1);
}

#[test]
fn the_limit_and_the_backoff_count_every_restart_then_it_gives_up() {
    let c = cfg();
    let mut w = Watch::new();
    up(&mut w, T0, 1);
    let mut now = T0 + 30;
    for (i, wait) in [10, 30, 60].into_iter().enumerate() {
        w.exited(now, &crash(), &c);
        assert!(matches!(w.phase, Phase::Waiting { due, .. } if due == now + wait), "restart {} waits {wait} s: {:?}", i + 1, w.phase);
        now += wait;
        assert!(w.due(now).is_some());
        w.restarted(now, Ok(()), &c);
        assert_eq!(w.phase, Phase::Running);
        w.running(now + 1, 10 + i as u32, true);
        now += 5;
    }
    // the fourth crash within 10 minutes: no more
    w.exited(now, &crash(), &c);
    let Phase::GaveUp { reason } = w.phase.clone() else { panic!("{:?}", w.phase) };
    assert!(reason.contains("3 times in 10 minutes"), "{reason}");
    assert_eq!(w.due(now + 3600), None);
    assert_eq!(w.state(now, "launcher", Some("r"), &c, None, "steamcmd").gave_up.as_deref(), Some(reason.as_str()));
    // a start by hand ends the give-up and the window starts over
    w.running(now + 100, 50, false);
    assert_eq!(w.phase, Phase::Running);
    assert_eq!(w.restarts_in_window(now + 100, &c), 0);
}

#[test]
fn marker_restarts_count_toward_the_same_limit_and_wait_the_backoff() {
    let c = cfg();
    let mut w = Watch::new();
    up(&mut w, T0, 1);
    let mut now = T0 + 10;
    for n in 0..3 {
        w.exited(now, &marker(false), &c);
        assert!(matches!(w.phase, Phase::Waiting { .. }), "marker restart {n}: {:?}", w.phase);
        assert_eq!(w.last_exit.as_ref().unwrap().kind, ExitKind::Restart);
        now += 60;
        assert!(w.due(now).is_some());
        w.restarted(now, Ok(()), &c);
        now += 1;
    }
    w.exited(now, &marker(false), &c);
    assert!(matches!(w.phase, Phase::GaveUp { .. }), "a fourth restart in 10 minutes is refused, marker or not: {:?}", w.phase);
    // the window slides: restarts older than 10 minutes no longer count
    let mut w = Watch::new();
    up(&mut w, T0, 1);
    let mut now = T0;
    for _ in 0..3 {
        w.exited(now, &marker(false), &c);
        now += 300;
        w.due(now).unwrap();
        w.restarted(now, Ok(()), &c);
    }
    w.exited(now + 1, &marker(false), &c);
    assert!(matches!(w.phase, Phase::Waiting { .. }), "the first restart is more than 10 minutes old: {:?}", w.phase);
}

#[test]
fn a_deliberate_stop_never_restarts_and_wins_over_a_marker_and_a_crash() {
    let c = cfg();
    // asked before the exit: the exit is a stop, whatever else it looks like
    for seen in [crash(), marker(true), ExitSeen::default()] {
        let mut w = Watch::new();
        up(&mut w, T0, 7);
        w.deliberate(T0 + 5);
        w.exited(T0 + 9, &seen, &c);
        assert_eq!(w.phase, Phase::Idle, "{seen:?}");
        assert_eq!(w.last_exit.as_ref().unwrap().kind, ExitKind::Stopped);
        assert_eq!(w.due(T0 + 10_000), None);
    }
    // a pending restart is called off by a stop
    let mut w = Watch::new();
    up(&mut w, T0, 7);
    w.exited(T0 + 9, &crash(), &c);
    assert!(matches!(w.phase, Phase::Waiting { .. }));
    w.deliberate(T0 + 10);
    assert_eq!(w.phase, Phase::Idle);
    assert_eq!(w.due(T0 + 10_000), None);
    // a stop during the supervisor's own restart: the restart's failure brings nothing back
    let mut w = Watch::new();
    up(&mut w, T0, 7);
    w.exited(T0 + 9, &crash(), &c);
    w.due(T0 + 20).unwrap();
    w.deliberate(T0 + 21);
    w.restarted(T0 + 25, Err("exited during the start".into()), &c);
    assert_eq!(w.phase, Phase::Idle);
    assert_eq!(w.due(T0 + 10_000), None);
}

#[test]
fn a_stop_from_elsewhere_that_saved_is_no_crash() {
    let mut w = Watch::new();
    up(&mut w, T0, 7);
    w.exited(T0 + 60, &ExitSeen { shutdown_logged: true, crash_report: Some("kiln/crash-reports/old.txt".into()), ..Default::default() }, &cfg());
    assert_eq!(w.phase, Phase::Idle);
    let e = w.last_exit.unwrap();
    assert_eq!(e.kind, ExitKind::Stopped);
    assert_eq!(e.report, None);
}

#[test]
fn a_failed_start_of_somebody_else_is_no_crash_but_a_failed_restart_of_ours_counts() {
    let c = cfg();
    let mut w = Watch::new();
    w.running(T0, 7, false);
    w.exited(T0 + 5, &ExitSeen::default(), &c);
    assert_eq!(w.phase, Phase::Idle);
    assert_eq!(w.last_exit.as_ref().unwrap().kind, ExitKind::FailedStart);
    // our restart's process dies before its world: a crash of that restart, retried within the limit
    let mut w = Watch::new();
    up(&mut w, T0, 7);
    w.exited(T0 + 60, &crash(), &c);
    w.due(T0 + 70).unwrap();
    w.running(T0 + 71, 8, false);
    w.exited(T0 + 80, &ExitSeen::default(), &c);
    assert_eq!(w.last_exit.as_ref().unwrap().kind, ExitKind::Crash);
    assert!(matches!(w.phase, Phase::Waiting { due, .. } if due == T0 + 110), "{:?}", w.phase);
    // a restart task that fails counts too
    w.due(T0 + 110).unwrap();
    w.restarted(T0 + 115, Err("no LoadEcsScene in 600 s".into()), &c);
    assert!(matches!(w.phase, Phase::Waiting { due, .. } if due == T0 + 175), "{:?}", w.phase);
    assert_eq!(w.last_restart.as_ref().map(|o| o.ok), Some(false));
}

#[test]
fn crash_restart_off_still_honours_a_requested_restart() {
    let mut c = cfg();
    c.crash_restart.enabled = false;
    let mut w = Watch::new();
    up(&mut w, T0, 7);
    w.exited(T0 + 60, &crash(), &c);
    assert_eq!(w.phase, Phase::Idle);
    let mut w = Watch::new();
    up(&mut w, T0, 7);
    w.exited(T0 + 60, &marker(false), &c);
    assert!(matches!(w.phase, Phase::Waiting { .. }));
}

#[test]
fn a_server_systemd_runs_is_left_to_systemd() {
    let mut w = Watch::new();
    up(&mut w, T0, 7);
    w.exited(T0 + 60, &ExitSeen { elsewhere: Some("kiln@lab.service (systemd)".into()), ..crash() }, &cfg());
    assert_eq!(w.phase, Phase::Idle);
    assert_eq!(w.last_exit.unwrap().kind, ExitKind::Elsewhere);
}

#[test]
fn the_update_runs_when_the_marker_or_the_settings_ask() {
    let mut c = cfg();
    let mut w = Watch::new();
    up(&mut w, T0, 7);
    w.exited(T0 + 1, &marker(true), &c);
    assert!(matches!(w.phase, Phase::Waiting { update: true, .. }));
    let mut w = Watch::new();
    up(&mut w, T0, 7);
    w.exited(T0 + 1, &marker(false), &c);
    assert!(matches!(w.phase, Phase::Waiting { update: false, .. }));
    c.update_on_restart = true;
    let mut w = Watch::new();
    up(&mut w, T0, 7);
    w.exited(T0 + 1, &crash(), &c);
    assert!(matches!(w.phase, Phase::Waiting { update: true, .. }), "updateOnRestart covers crash restarts too");
}

#[test]
fn settings_file_defaults_ranges_and_a_bad_file() {
    let dir = std::env::temp_dir().join(format!("km-supervise-cfg-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    let (c, why) = SupervisorConfig::read(&dir);
    assert_eq!((c.clone(), why), (SupervisorConfig::default(), None));
    assert_eq!((c.crash_restart.limit, c.crash_restart.window_minutes, c.crash_restart.backoff_seconds.clone()), (3, 10, vec![10, 30, 60]));
    assert!(c.crash_restart.enabled && !c.update_on_restart);
    std::fs::create_dir_all(admin_dir(&dir)).unwrap();
    std::fs::write(config_path(&dir), r#"{"format":1,"crashRestart":{"enabled":false,"limit":5},"updateOnRestart":true,"steamcmd":"C:\\evil.exe"}"#).unwrap();
    let (c, why) = SupervisorConfig::read(&dir);
    assert_eq!(why, None);
    assert!(!c.crash_restart.enabled && c.update_on_restart);
    assert_eq!((c.crash_restart.limit, c.crash_restart.window_minutes), (5, 10), "a missing key keeps its default");
    for bad in [r#"{"format":1,"crashRestart":{"limit":0}}"#, r#"{"format":1,"crashRestart":{"backoffSeconds":[]}}"#, r#"{"format":2}"#, "not json"] {
        std::fs::write(config_path(&dir), bad).unwrap();
        let (c, why) = SupervisorConfig::read(&dir);
        assert_eq!(c, SupervisorConfig::default(), "{bad}");
        assert!(why.is_some_and(|w| w.contains("using the defaults")), "{bad}");
    }
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn state_file_heartbeat_names_the_run_and_ages() {
    let w = Watch::new();
    let s = w.state(T0, "launcher", Some("run-1"), &cfg(), None, "/opt/steamcmd/steamcmd.sh");
    assert!(heartbeat_fresh(&s, "run-1", T0 + 59));
    assert!(!heartbeat_fresh(&s, "run-1", T0 + 60), "older than HEARTBEAT_FRESH_S");
    assert!(!heartbeat_fresh(&s, "run-2", T0), "another run's");
    assert!(!heartbeat_fresh(&s, "run-1", T0 - 30), "a heartbeat from the future");
    let v = serde_json::to_value(&s).unwrap();
    assert_eq!(v["phase"], "stopped");
    assert_eq!(v["steamcmd"], "/opt/steamcmd/steamcmd.sh");
    assert_eq!(v["crashRestart"]["backoffSeconds"], serde_json::json!([10, 30, 60]));
}

#[test]
fn a_registered_run_puts_its_id_and_supervisor_into_the_start_environment() {
    let dir = std::env::temp_dir().join(format!("km-supervise-env-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    assert!(launch_env(&dir).is_empty(), "nobody registered it: no variables");
    let id = begin_run(&dir, "lab", "launcher");
    assert_eq!(launch_env(&dir), vec![("KILN_RUN_ID".to_string(), id.clone()), ("KILN_RESTART".to_string(), "launcher".to_string())]);
    let id2 = begin_run(&dir, "lab", "launcher");
    assert_ne!(id, id2, "each run has its own id");
    end_runs(&dir);
    assert!(launch_env(&dir).is_empty());
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn the_shutdown_line_and_crash_reports_count_only_since_the_run_started() {
    let dir = std::env::temp_dir().join(format!("km-supervise-logs-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    std::fs::create_dir_all(dir.join("logs")).unwrap();
    std::fs::create_dir_all(dir.join("kiln/logs")).unwrap();
    std::fs::create_dir_all(dir.join("kiln/crash-reports")).unwrap();
    let game = dir.join("logs/enshrouded_server.log");
    let kiln = dir.join("kiln/logs/kiln.log");
    std::fs::write(&game, "[I 00:00:01] [app] Trigger gameflow shutdown, exit: Ctrl_C\n").unwrap();
    std::fs::write(dir.join("kiln/crash-reports/crash-old.txt"), "x").unwrap();
    let later = std::time::SystemTime::now() + std::time::Duration::from_secs(30);
    assert!(!shutdown_logged(&game, &kiln, later), "a log older than the run is another run's");
    assert_eq!(crash_report_since(&dir, later), None);
    let before = std::time::SystemTime::now() - std::time::Duration::from_secs(30);
    assert!(shutdown_logged(&game, &kiln, before));
    assert_eq!(crash_report_since(&dir, before).as_deref(), Some("kiln/crash-reports/crash-old.txt"));
    std::fs::write(&game, "[I 00:00:01] [app] world running\n").unwrap();
    assert!(!shutdown_logged(&game, &kiln, before));
    std::fs::write(&kiln, "[I 00:37:03.987] [host] lifecycle: the game began its shutdown ('[app] Trigger gameflow shutdown, exit: Ctrl_C')\n").unwrap();
    assert!(shutdown_logged(&game, &kiln, before), "Kiln's own line counts too");
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn the_marker_carries_the_update_request() {
    let dir = std::env::temp_dir().join(format!("km-supervise-marker-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    std::fs::create_dir_all(admin_dir(&dir)).unwrap();
    let started = std::time::SystemTime::now() - std::time::Duration::from_secs(5);
    let m = crate::server::run::restart_marker(&dir);
    std::fs::write(&m, r#"{"format":1,"runId":"r1","pid":4,"at":"x","by":"Kilnwarden","message":"","update":true}"#).unwrap();
    assert_eq!(crate::server::run::take_restart_request(&dir, "r1", started), Some(RestartRequest { by: "Kilnwarden".into(), update: true }));
    assert!(!m.exists(), "taken");
    std::fs::write(&m, r#"{"format":1,"runId":"r1","by":"Kiln.Admin"}"#).unwrap();
    assert_eq!(crate::server::run::take_restart_request(&dir, "r1", started), Some(RestartRequest { by: "Kiln.Admin".into(), update: false }));
    std::fs::write(&m, r#"{"format":1,"runId":"other","update":true}"#).unwrap();
    assert_eq!(crate::server::run::take_restart_request(&dir, "r1", started), None, "another run's marker");
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn steamcmd_names_on_each_system() {
    use crate::server::steamcmd::program_name_ok;
    assert!(program_name_ok("steamcmd.exe", true).is_ok());
    assert!(program_name_ok("SteamCMD.EXE", true).is_ok());
    assert!(program_name_ok("steamcmd.sh", true).is_err());
    assert!(program_name_ok("cmd.exe", true).unwrap_err().contains("not SteamCMD"));
    assert!(program_name_ok("steamcmd.sh", false).is_ok());
    assert!(program_name_ok("steamcmd", false).is_ok());
    assert!(program_name_ok("steamcmd.exe", false).unwrap_err().contains("Windows SteamCMD"), "never run under Wine by a setting");
    assert!(program_name_ok("bash", false).is_err());
}

#[test]
fn the_update_before_a_restart_does_not_validate() {
    let a = crate::server::steamcmd::steamcmd_args_with(std::path::Path::new("/srv/x"), false).join(" ");
    assert_eq!(a, "+@sSteamCmdForcePlatformType windows +force_install_dir /srv/x +login anonymous +app_update 2278520 +quit");
    let v = crate::server::steamcmd::steamcmd_args(std::path::Path::new("/srv/x")).join(" ");
    assert!(v.ends_with("+app_update 2278520 validate +quit"), "install and Update the game still validate: {v}");
}

#[cfg(unix)]
#[test]
fn a_steamcmd_location_is_checked_without_running_it() {
    use crate::server::steamcmd::check_program;
    use std::os::unix::fs::PermissionsExt;
    let dir = std::env::temp_dir().join(format!("km-steamcmd-path-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    std::fs::create_dir_all(dir.join("empty")).unwrap();
    let sh = dir.join("steamcmd.sh");
    // a script that would leave a mark if anything ran it
    std::fs::write(&sh, format!("#!/bin/sh\ntouch {}\n", dir.join("ran").display())).unwrap();
    assert!(check_program(sh.to_str().unwrap()).unwrap_err().message.contains("not executable"));
    std::fs::set_permissions(&sh, std::fs::Permissions::from_mode(0o755)).unwrap();
    assert_eq!(check_program(sh.to_str().unwrap()).unwrap(), sh);
    assert_eq!(check_program(&format!("  {}  ", dir.display())).unwrap(), sh, "the folder that holds it");
    assert!(check_program(dir.join("empty").to_str().unwrap()).unwrap_err().message.contains("has no steamcmd.sh or steamcmd"));
    assert!(check_program("steamcmd.sh").unwrap_err().message.contains("absolute"));
    assert!(check_program("").is_err());
    assert_eq!(check_program(dir.join("nope").to_str().unwrap()).unwrap_err().code, crate::ErrorCode::NotFound);
    let exe = dir.join("steamcmd.exe");
    std::fs::write(&exe, b"MZ").unwrap();
    std::fs::set_permissions(&exe, std::fs::Permissions::from_mode(0o755)).unwrap();
    assert!(check_program(exe.to_str().unwrap()).unwrap_err().message.contains("Windows SteamCMD"));
    let other = dir.join("bash");
    std::fs::write(&other, b"#!/bin/sh\n").unwrap();
    std::fs::set_permissions(&other, std::fs::Permissions::from_mode(0o755)).unwrap();
    assert!(check_program(other.to_str().unwrap()).is_err());
    assert!(!dir.join("ran").exists(), "a check never runs the program");
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn the_program_setting_is_what_an_update_runs() {
    use crate::server::steamcmd::{program, program_label, set_program, PROGRAM_TEST};
    let _one = PROGRAM_TEST.lock().unwrap_or_else(|e| e.into_inner());
    set_program(None);
    assert_eq!(program(), std::path::PathBuf::from("steamcmd"));
    assert_eq!(program_label(), "steamcmd (PATH)");
    set_program(Some("/opt/steam/steamcmd.sh".into()));
    assert_eq!(program(), std::path::PathBuf::from("/opt/steam/steamcmd.sh"));
    assert_eq!(program_label(), "/opt/steam/steamcmd.sh");
    set_program(None);
}

/// A server folder with an exe that is never run, as a Windows server (no process of it exists on this machine).
fn folder(tag: &str) -> std::path::PathBuf {
    let dir = std::env::temp_dir().join(format!("km-supervise-{tag}-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    std::fs::create_dir_all(dir.join("logs")).unwrap();
    std::fs::write(dir.join(crate::server::game::EXE), b"not a program").unwrap();
    dir
}

#[test]
fn the_driver_restarts_on_this_runs_marker_and_writes_the_state_file() {
    let dir = folder("drv-marker");
    let mut s = Supervised::new(folder_instance(&dir).unwrap(), "launcher");
    let run = s.begin_run().unwrap();
    let now = crate::util::now_unix();
    s.watch.running(now, 4242, true); // seen running before; the process is gone now
    std::fs::create_dir_all(admin_dir(&dir)).unwrap();
    std::fs::write(crate::server::run::restart_marker(&dir), format!(r#"{{"format":1,"runId":"{run}","by":"Kilnwarden schedule","update":true}}"#)).unwrap();
    assert_eq!(s.poll(now + 1), None, "the backoff first");
    assert!(matches!(s.watch.phase, Phase::Waiting { update: true, .. }), "{:?}", s.watch.phase);
    let st = read_state(&dir).expect("written at once");
    assert_eq!((st.via.as_str(), st.phase.as_str(), st.run_id.as_deref()), ("launcher", "waiting", Some(run.as_str())));
    assert!(st.next_restart.is_some());
    assert_eq!(st.last_exit.as_ref().map(|e| e.kind.clone()), Some(ExitKind::Restart));
    assert!(heartbeat_fresh(&st, &run, now + 2));
    assert_eq!(s.poll(now + 11), Some(Action::Restart { update: true, reason: "restart asked for by Kilnwarden schedule".into() }));
    end_runs(&dir);
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn the_driver_leaves_a_stopped_server_stopped_and_ignores_another_runs_marker() {
    let dir = folder("drv-stop");
    let mut s = Supervised::new(folder_instance(&dir).unwrap(), "supervise");
    s.begin_run().unwrap();
    let now = crate::util::now_unix();
    s.watch.running(now, 4243, true);
    std::fs::create_dir_all(admin_dir(&dir)).unwrap();
    std::fs::write(crate::server::run::restart_marker(&dir), r#"{"format":1,"runId":"an-earlier-run","by":"x"}"#).unwrap();
    std::fs::write(dir.join("logs/enshrouded_server.log"), "[I 01:00:00] [app] Trigger gameflow shutdown, exit: Ctrl_C\n").unwrap();
    assert_eq!(s.poll(now + 1), None);
    assert_eq!(s.watch.phase, Phase::Idle);
    assert_eq!(s.watch.last_exit.as_ref().unwrap().kind, ExitKind::Stopped);
    assert!(!crate::server::run::restart_marker(&dir).exists(), "a stale marker is taken and dropped");
    assert_eq!(s.poll(now + 100_000), None, "nothing later either");
    assert_eq!(read_state(&dir).unwrap().phase, "stopped");
    end_runs(&dir);
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn the_driver_adopts_only_its_own_running_server() {
    let dir = folder("drv-adopt");
    let mut s = Supervised::new(folder_instance(&dir).unwrap(), "launcher");
    assert!(!s.adopt(crate::util::now_unix()), "no state file, no process");
    let st = Watch::new().state(T0, "launcher", Some("r"), &cfg(), None, "steamcmd");
    write_state(&dir, &SupervisorState { pid: Some(1), ..st }).unwrap();
    assert!(!s.adopt(crate::util::now_unix()), "the server does not run here");
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn a_supervised_folder_gets_an_id_from_its_name() {
    let base = std::env::temp_dir().join(format!("km-supervise-ids-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&base);
    let d = base.join("Ember Isles (main)");
    std::fs::create_dir_all(&d).unwrap();
    assert!(folder_instance(&d).unwrap_err().message.contains(crate::server::game::EXE), "no server there");
    std::fs::write(d.join(crate::server::game::EXE), b"x").unwrap();
    let i = folder_instance(&d).unwrap();
    assert_eq!(i.id, "ember-isles--main-");
    assert_eq!(i.runner, crate::server::instance::ServerRunner::Windows);
    assert_eq!(i.name, "Ember Isles (main)");
    let d2 = base.join("_srv");
    std::fs::create_dir_all(&d2).unwrap();
    std::fs::write(d2.join(crate::server::game::EXE), b"x").unwrap();
    assert_eq!(folder_instance(&d2).unwrap().id, "s_srv");
    let _ = std::fs::remove_dir_all(&base);
}

#[test]
fn a_restart_whose_stop_and_start_end_between_two_looks_is_no_crash() {
    let c = cfg();
    let mut w = Watch::new();
    up(&mut w, T0, 7);
    // the launcher's Restart: a stop on purpose, then its own start, before the driver looked again
    w.deliberate(T0 + 1);
    w.user_started(T0 + 2);
    // the driver's next look: no process yet (the start is under way) ...
    w.exited(T0 + 3, &crash(), &c);
    assert_eq!(w.last_exit, None, "the old run's end is not looked at");
    assert_eq!(w.due(T0 + 1000), None);
    // ... then the new process
    w.running(T0 + 6, 8, true);
    assert_eq!(w.phase, Phase::Running);
    assert_eq!(w.pid, Some(8));
}

#[test]
fn a_stop_that_did_not_happen_leaves_the_next_crash_a_crash() {
    let mut w = Watch::new();
    up(&mut w, T0, 7);
    w.deliberate(T0 + 1);
    // refused (players online on a Steam install): the server still runs
    w.stop_failed(T0 + 2);
    w.exited(T0 + 600, &crash(), &cfg());
    assert_eq!(w.last_exit.as_ref().unwrap().kind, ExitKind::Crash);
    assert!(matches!(w.phase, Phase::Waiting { .. }));
}
