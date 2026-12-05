//! launch::play's flow without Steam: a recording opener, a fake save folder.

use kiln_manage::game::{GameInstall, GameKind, PathMode, Platform};
use kiln_manage::launch::{self, LaunchMode, LaunchRequest};
use kiln_manage::paths::DataDirs;
use kiln_manage::playonce::{self, PlayOnceStatus};
use kiln_manage::saves::SaveDir;
use std::cell::RefCell;
use std::path::PathBuf;

/// A first activation (also an add's first profile) has not published profile.json yet. Play must wait for
/// quick.lock, then read that file, rather than treating the pending profile as the legacy drop-in layout.
#[test]
fn play_waits_for_the_pending_profile_before_asking_steam() {
    use kiln_manage::{profile, quick};
    use std::sync::mpsc;
    use std::time::Duration;

    let root = std::env::temp_dir().join(format!("km-launch-pending-profile-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&root);
    let game = root.join("game");
    std::fs::create_dir_all(game.join("kiln")).unwrap();
    std::fs::write(game.join("enshrouded.exe"), b"MZ").unwrap();
    let dirs = DataDirs::at(root.join("data"));
    let inst = GameInstall {
        id: "g-pending-profile".into(), kind: GameKind::Client, path: game.clone(), exe: "enshrouded.exe".into(),
        app_id: kiln_manage::CLIENT_APP_ID, library: None, platform: Platform::Proton, prefix: None, build_id: None,
        exe_sha256: None, steam_flavor: None, path_mode: PathMode::Copy, source: "manual".into(),
    };
    let p = profile::create(&dirs, "My mods", None).unwrap();
    // Stage a real rendered profile; publish it only when the writer holding quick.lock finishes.
    profile::activate(&dirs, &p.id, &inst).unwrap();
    let published = game.join("kiln/profile.json");
    let staged = root.join("pending.json");
    std::fs::rename(&published, &staged).unwrap();
    for publish in [false, true] {
        let pending = quick::hold(&dirs).unwrap();
        let answer = game.join("kiln/unverified-start.json");
        std::fs::write(&answer, b"other handoff").unwrap();
        let (enter, entered) = mpsc::channel();
        let (open, opened) = mpsc::channel();
        let (d, g) = (dirs.clone(), inst.clone());
        let play = std::thread::spawn(move || {
            enter.send(()).unwrap();
            let req = LaunchRequest { mode: LaunchMode::Profile, profile_id: None, skip_backup: true, unverified_build: None };
            launch::play_with(&d, &g, &req, Some(&[]), &|_| {
                open.send(profile::read_game_profile(&g.path)?.map(|f| f.id)).unwrap();
                // The start keeps the lock until the handoff, not just until refresh_active returns.
                assert!(quick::try_hold(&d)?.is_none());
                Ok(())
            })
        });
        entered.recv().unwrap();
        let early = opened.recv_timeout(Duration::from_millis(200));
        let answer_while_locked = std::fs::read(answer).ok();
        if publish { std::fs::rename(&staged, &published).unwrap(); }
        drop(pending);
        let result = play.join().unwrap();
        assert!(matches!(early, Err(mpsc::RecvTimeoutError::Timeout)), "Steam was asked before activation finished: {early:?}");
        assert_eq!(answer_while_locked.as_deref(), Some(b"other handoff".as_slice()), "queued Play changed another start before taking the lock");
        if publish {
            result.unwrap();
            assert_eq!(opened.recv().unwrap().as_ref(), Some(&p.id));
        } else {
            let error = result.unwrap_err();
            assert_eq!(error.detail.unwrap()["profileNotReady"], true);
            assert!(opened.try_recv().is_err() && launch::last_launch(&dirs, &inst).unwrap().is_none());
        }
    }
    std::fs::remove_dir_all(root).unwrap();
}

/// A pack activation or another window removing the profile cannot change it during handoff.
#[test]
fn profile_changes_wait_for_the_steam_handoff() {
    use kiln_manage::profile;
    use std::sync::mpsc;
    use std::time::Duration;
    let root = std::env::temp_dir().join(format!("km-deactivate-play-{}", std::process::id()));
    let dirs = DataDirs::at(root.join("data"));
    let game = root.join("game");
    std::fs::create_dir_all(game.join("kiln")).unwrap();
    let inst = GameInstall { id: "g-play".into(), kind: GameKind::Client, path: game.clone(), exe: "enshrouded.exe".into(),
        app_id: kiln_manage::CLIENT_APP_ID, library: None, platform: Platform::Proton, prefix: None, build_id: None,
        exe_sha256: None, steam_flavor: None, path_mode: PathMode::Copy, source: "manual".into() };
    let p = profile::create(&dirs, "My mods", None).unwrap();
    profile::activate(&dirs, &p.id, &inst).unwrap();
    let req = LaunchRequest { mode: LaunchMode::Profile, profile_id: Some(p.id), skip_backup: true, unverified_build: None };
    for deactivate in [false, true] {
        let (go, wait) = mpsc::channel();
        let (began, entered) = mpsc::channel();
        let (done, finished) = mpsc::channel();
        std::thread::scope(|scope| {
            let (dirs, inst) = (&dirs, &inst);
            scope.spawn(move || {
                wait.recv().unwrap();
                began.send(()).unwrap();
                if deactivate { profile::deactivate_report_as(dirs, inst, "profile_deactivate").unwrap(); }
                else { profile::activate(dirs, "my-mods", inst).unwrap(); }
                done.send(()).unwrap();
            });
            launch::play_with(dirs, inst, &req, Some(&[]), &|_| {
                go.send(()).unwrap();
                entered.recv().unwrap();
                assert!(matches!(finished.recv_timeout(Duration::from_millis(200)), Err(mpsc::RecvTimeoutError::Timeout)),
                    "profile change overtook the Steam handoff (deactivate={deactivate})");
                Ok(())
            }).unwrap();
        });
    }
    assert!(profile::read_game_profile(&game).unwrap().is_none());
    std::fs::remove_dir_all(root).unwrap();
}

#[test]
fn a_profile_write_failure_refuses_play_instead_of_starting_without_mods() {
    use kiln_manage::profile;
    let root = std::env::temp_dir().join(format!("km-launch-profile-write-error-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&root);
    let game = root.join("game");
    std::fs::create_dir_all(game.join("kiln")).unwrap();
    std::fs::write(game.join("enshrouded.exe"), b"MZ").unwrap();
    let dirs = DataDirs::at(root.join("data"));
    let inst = GameInstall {
        id: "g-profile-write-error".into(), kind: GameKind::Client, path: game.clone(), exe: "enshrouded.exe".into(),
        app_id: kiln_manage::CLIENT_APP_ID, library: None, platform: Platform::Proton, prefix: None, build_id: None,
        exe_sha256: None, steam_flavor: None, path_mode: PathMode::Copy, source: "manual".into(),
    };
    let mut p = profile::create(&dirs, "My mods", None).unwrap();
    let selected = LaunchRequest { mode: LaunchMode::Profile, profile_id: Some(p.id.clone()), skip_backup: true, unverified_build: None };
    let refuse = |req: &LaunchRequest| {
        let e = launch::play_with(&dirs, &inst, req, Some(&[]), &|_| Ok(())).unwrap_err();
        assert!(e.detail.as_ref().is_some_and(|d| d["profileNotReady"] == true), "{e:?}");
        assert!(launch::last_launch(&dirs, &inst).unwrap().is_none());
    };
    // An unsuccessful first write leaves no profile.json. A different profile is no substitute either.
    let obstacle = game.join("kiln/profile.json.tmp");
    std::fs::create_dir(&obstacle).unwrap();
    assert!(profile::activate(&dirs, &p.id, &inst).is_err());
    refuse(&selected);
    std::fs::remove_dir(obstacle).unwrap();
    let other = profile::create(&dirs, "Other", None).unwrap();
    profile::activate(&dirs, &other.id, &inst).unwrap();
    refuse(&selected);
    profile::activate(&dirs, &p.id, &inst).unwrap();
    p.name = "Changed mods".into();
    profile::save(&dirs, &p).unwrap();
    std::fs::create_dir(game.join("kiln/profile.json.tmp")).unwrap();
    let req = LaunchRequest { mode: LaunchMode::Profile, profile_id: None, skip_backup: true, unverified_build: None };
    let e = launch::play_with(&dirs, &inst, &req, Some(&[]), &|_| panic!("Steam must not be asked after a failed write")).unwrap_err();
    assert!(e.message.contains("cannot be applied"), "{e}");
    assert_eq!(e.detail.unwrap()["profileNotReady"], true);
    assert_eq!(profile::read_game_profile(&game).unwrap().unwrap().name.as_deref(), Some("My mods"));
    assert!(launch::last_launch(&dirs, &inst).unwrap().is_none());
    std::fs::remove_dir_all(&root).unwrap();
}

#[test]
fn modes_write_play_once_backup_on_change_and_open_steam() {
    let root = std::env::temp_dir().join(format!("km-launch-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&root);
    let game = root.join("game");
    std::fs::create_dir_all(game.join("kiln/mods/hello")).unwrap();
    std::fs::write(game.join("enshrouded.exe"), b"MZ").unwrap();
    std::fs::write(game.join("kiln/mods/hello/kiln.mod.json"), br#"{"id":"hello","version":"1.0.0","apiVersion":"0.2","entryAssembly":"H.dll"}"#).unwrap();
    let saves_dir = root.join("remote");
    std::fs::create_dir_all(&saves_dir).unwrap();
    std::fs::write(saves_dir.join("3ad85aea"), b"world").unwrap();
    let saves = vec![SaveDir { label: "steam-1".into(), path: saves_dir.clone(), steam_id: Some("1".into()), recursive: false }];
    let dirs = DataDirs::at(root.join("data"));
    let inst = GameInstall {
        id: "g-launch".into(), kind: GameKind::Client, path: game.clone(), exe: "enshrouded.exe".into(),
        app_id: kiln_manage::CLIENT_APP_ID, library: None, platform: Platform::Proton, prefix: None, build_id: None,
        exe_sha256: None, steam_flavor: None, path_mode: PathMode::Copy, source: "manual".into(),
    };
    let opened: RefCell<Vec<String>> = RefCell::new(Vec::new());
    let opener = |u: &str| {
        opened.borrow_mut().push(u.to_string());
        Ok(())
    };
    let req = |mode| LaunchRequest { mode, profile_id: None, skip_backup: false, unverified_build: None };
    // the first launch backs up (no previous fingerprint), writes no flag in mode profile
    let r = launch::play_with(&dirs, &inst, &req(LaunchMode::Profile), Some(&saves), &opener).unwrap();
    assert_eq!(r.uri, "steam://rungameid/1203620");
    assert!(r.nonce.is_none() && r.backup.is_some());
    assert!(playonce::pending(&game).unwrap().is_none());
    // the same mod set again: no backup
    assert!(launch::play_with(&dirs, &inst, &req(LaunchMode::Profile), Some(&saves), &opener).unwrap().backup.is_none());
    // vanilla: another (empty) mod set -> a backup and a play-once flag the proxy accepts
    let v = launch::play_with(&dirs, &inst, &req(LaunchMode::Vanilla), Some(&saves), &opener).unwrap();
    assert!(v.backup.is_some());
    let bytes = std::fs::read(game.join("kiln/play-once.ini")).unwrap();
    let d = playonce::decide_detail(&bytes, kiln_manage::util::now_unix(), false, true);
    assert_eq!(d.status, PlayOnceStatus::Vanilla);
    assert_eq!(d.flag.unwrap().nonce, v.nonce.clone().unwrap());
    // no-mods has the same (empty) fingerprint as vanilla, and still backs up (0.2.0-dev.32.8): a start without Kiln's
    // mods always does (tests/launch_without_mods.rs)
    let n = launch::play_with(&dirs, &inst, &req(LaunchMode::NoMods), Some(&saves), &opener).unwrap();
    assert_eq!(n.backup.and_then(|b| b.without_mods), Some(kiln_manage::saves::WithoutMods::NoMods));
    // skip_backup and mode once without a profile
    assert!(launch::play_with(&dirs, &inst, &LaunchRequest { mode: LaunchMode::Profile, profile_id: None, skip_backup: true, unverified_build: None },
        Some(&saves), &opener).unwrap().backup.is_none());
    assert!(launch::play_with(&dirs, &inst, &req(LaunchMode::Once), Some(&saves), &opener).is_err());
    assert_eq!(opened.borrow().len(), 5);
    assert!(kiln_manage::saves::backups(&dirs, &inst).unwrap().len() >= 2);
    // a failed opener leaves no flag behind
    let fail = |_: &str| Err(kiln_manage::Error::new(kiln_manage::ErrorCode::Unsupported, "no desktop"));
    assert!(launch::play_with(&dirs, &inst, &req(LaunchMode::Vanilla), Some(&saves), &fail).is_err());
    assert!(playonce::pending(&game).unwrap().is_none());
    let _ = std::fs::remove_dir_all(&root);
    let _: PathBuf = root;
}

/// A cook of the game holds its lock (state::lock_game, kiln_manage::cook::cook_due) while it writes mods' files. A
/// start with mods waits for it a moment, then is refused with a sentence that says why, and Steam is not asked: the
/// game never starts while a cook writes its mods. A vanilla start loads no mod and is not held back. Once the cook
/// ended, the start goes through, and holds the lock itself until Steam was asked.
#[test]
fn a_start_with_mods_never_overlaps_a_cook_of_the_game() {
    let root = std::env::temp_dir().join(format!("km-launch-lock-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&root);
    let game = root.join("game");
    std::fs::create_dir_all(game.join("kiln")).unwrap();
    std::fs::write(game.join("enshrouded.exe"), b"MZ").unwrap();
    let dirs = DataDirs::at(root.join("data"));
    let inst = GameInstall {
        id: "g-lock".into(), kind: GameKind::Client, path: game.clone(), exe: "enshrouded.exe".into(),
        app_id: kiln_manage::CLIENT_APP_ID, library: None, platform: Platform::Proton, prefix: None, build_id: None,
        exe_sha256: None, steam_flavor: None, path_mode: PathMode::Copy, source: "manual".into(),
    };
    let opened: RefCell<Vec<String>> = RefCell::new(Vec::new());
    let opener = |u: &str| {
        opened.borrow_mut().push(u.to_string());
        Ok(())
    };
    let req = |mode| LaunchRequest { mode, profile_id: None, skip_backup: true, unverified_build: None };
    let cooking = kiln_manage::state::lock_game(&game, std::time::Duration::ZERO, &|| false).unwrap().expect("a game with Kiln");
    let t = std::time::Instant::now();
    let e = launch::play_with(&dirs, &inst, &req(LaunchMode::Profile), Some(&[]), &opener).unwrap_err();
    assert_eq!(e.code, kiln_manage::ErrorCode::Busy, "{e}");
    assert!(e.message.contains("cooking"), "{}", e.message);
    assert!(t.elapsed() >= std::time::Duration::from_secs(4), "it waited for the cook a moment");
    assert!(opened.borrow().is_empty(), "Steam was not asked");
    launch::play_with(&dirs, &inst, &req(LaunchMode::Vanilla), Some(&[]), &opener).unwrap();
    assert_eq!(opened.borrow().len(), 1);
    drop(cooking);
    launch::play_with(&dirs, &inst, &req(LaunchMode::Profile), Some(&[]), &|uri| {
        // Repair uses install_report too. It must refuse before even verifying the bundle during this handoff.
        let e = kiln_manage::install::install_report(&dirs, &inst, &root.join("missing-bundle"),
            &Default::default(), &mut kiln_manage::task::NoProgress).unwrap_err();
        assert_eq!(e.code, kiln_manage::ErrorCode::Busy, "repair bypassed the Play lock: {e}");
        opener(uri)
    }).unwrap();
    assert_eq!(opened.borrow().len(), 2);
    // a start was just made: "Cook again" is refused for a while (kiln_manage::cook::AFTER_START)
    assert!(launch::started_within(&dirs, &inst, std::time::Duration::from_secs(120)));
    // and so is Play's own cook (a second launcher, a second press): Play goes on without it
    #[cfg(feature = "cooktools")]
    for only in [None, Some("blades")] {
        let e = kiln_manage::cook::cook_due(&dirs, &inst, only, &kiln_manage::cooktools::Locate::default(), &mut |_, _, _, _| {}, &|| false).unwrap_err();
        assert_eq!(e.code, kiln_manage::ErrorCode::GameRunning, "{only:?}: {e}");
    }
    let _ = std::fs::remove_dir_all(&root);
}

/// The player's Continue on the launcher's unverified-build question (`LaunchRequest.unverified_build`, sent by
/// launcher/src/shell/sfiWarnings.ts): the start writes `kiln/unverified-start.json` with the exe hash, time and a
/// random nonce carried in that launch's Steam URI or direct command,
/// which the core reads and deletes at that start instead of asking again (native/core/src/config.h
/// `launcher_allowed_unverified`). A start without it removes one an earlier start left; a start without mods writes
/// none; a start that fails at the opener takes it back; a value that is no sha256 refuses the start before anything.
#[test]
fn a_launcher_continue_reaches_the_core_for_that_start_only() {
    let root = std::env::temp_dir().join(format!("km-launch-answer-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&root);
    let game = root.join("game");
    std::fs::create_dir_all(game.join("kiln")).unwrap();
    std::fs::write(game.join("enshrouded.exe"), b"MZ").unwrap();
    let dirs = DataDirs::at(root.join("data"));
    let inst = GameInstall {
        id: "g-answer".into(), kind: GameKind::Client, path: game.clone(), exe: "enshrouded.exe".into(),
        app_id: kiln_manage::CLIENT_APP_ID, library: None, platform: Platform::Proton, prefix: None, build_id: None,
        exe_sha256: None, steam_flavor: None, path_mode: PathMode::Copy, source: "manual".into(),
    };
    let opened: RefCell<Vec<String>> = RefCell::new(Vec::new());
    let opener = |u: &str| {
        opened.borrow_mut().push(u.to_string());
        Ok(())
    };
    let answer = game.join("kiln/unverified-start.json");
    let sha = "0123456789ABCDEF".repeat(4);
    let req = |mode, build: Option<&str>| LaunchRequest { mode, profile_id: None, skip_backup: true, unverified_build: build.map(str::to_string) };
    // Continue pressed: the file names the build (lower case) and is written now
    let before = kiln_manage::util::now_unix();
    launch::play_with(&dirs, &inst, &req(LaunchMode::Profile, Some(&sha)), Some(&[]), &opener).unwrap();
    let v: serde_json::Value = serde_json::from_slice(&std::fs::read(&answer).unwrap()).unwrap();
    assert_eq!(v["build"], sha.to_ascii_lowercase());
    let token = v["nonce"].as_str().expect("approval is bound to a launch nonce");
    assert_eq!(token.len(), 32);
    assert_eq!(opened.borrow()[0], format!("steam://run/1203620//--kiln-unverified-start={token}/"));
    let created = v["created"].as_i64().unwrap();
    assert!(created >= before && created <= kiln_manage::util::now_unix() + 1, "{v}");
    assert_eq!(opened.borrow().len(), 1);
    // the next start without a Continue (a verified build, policy any, or the question not asked): no answer left over
    launch::play_with(&dirs, &inst, &req(LaunchMode::Profile, None), Some(&[]), &opener).unwrap();
    assert!(!answer.exists(), "a start without the player's Continue leaves no answer");
    // a start without mods never carries one (the core loads no mod then anyway)
    std::fs::write(&answer, b"{}").unwrap();
    launch::play_with(&dirs, &inst, &req(LaunchMode::NoMods, Some(&sha)), Some(&[]), &opener).unwrap();
    assert!(!answer.exists(), "no-mods: no answer");
    // the opener failed: the game never started, the answer goes with the flag
    let fail = |_: &str| Err(kiln_manage::Error::new(kiln_manage::ErrorCode::Unsupported, "no desktop"));
    assert!(launch::play_with(&dirs, &inst, &req(LaunchMode::Profile, Some(&sha)), Some(&[]), &fail).is_err());
    assert!(!answer.exists(), "a failed opener leaves no answer");
    // no sha256: refused before anything (no file, Steam not asked)
    let asked = opened.borrow().len();
    for bad in ["01234567", "zz".repeat(32).as_str(), ""] {
        let e = launch::play_with(&dirs, &inst, &req(LaunchMode::Profile, Some(bad)), Some(&[]), &opener).unwrap_err();
        assert_eq!(e.code, kiln_manage::ErrorCode::InvalidArgument, "{bad:?}: {e}");
        assert!(!answer.exists());
    }
    assert_eq!(opened.borrow().len(), asked, "Steam was not asked for a refused start");
    // Failures before the writer (a refused gate or invalid once profile) also clear a prior attempt's answer.
    struct Refuse;
    impl launch::Gate for Refuse {
        fn check(&mut self, _: &launch::GatePoint<'_>) -> kiln_manage::Result<()> {
            Err(kiln_manage::Error::invalid("review gate refused"))
        }
    }
    std::fs::write(&answer, b"stale approval").unwrap();
    assert!(launch::play_gated(&dirs, &inst, &req(LaunchMode::Profile, None), Some(&[]), launch::Starter::Steam(&opener), &mut Refuse).is_err());
    assert!(!answer.exists(), "a gate refusal removes stale consent before the approval writer");
    std::fs::write(&answer, b"stale approval").unwrap();
    assert!(launch::play_with(&dirs, &inst, &req(LaunchMode::Once, None), Some(&[]), &opener).is_err());
    assert!(!answer.exists(), "a missing once profile leaves no stale approval");
    // The direct route carries the very same one-start nonce, without changing the caller's command.
    let cmd = kiln_manage::direct::DirectCommand {
        program: game.join("enshrouded.exe"), args: vec!["--existing".into()], cwd: game.clone(),
        env: vec![], env_remove: vec![], runner: None, prefix: None,
    };
    let go = |actual: &kiln_manage::direct::DirectCommand| {
        let v: serde_json::Value = serde_json::from_slice(&std::fs::read(&answer).unwrap()).unwrap();
        assert_eq!(actual.args, vec!["--existing".to_string(), format!("--kiln-unverified-start={}", v["nonce"].as_str().unwrap())]);
        Ok(())
    };
    launch::play_via(&dirs, &inst, &req(LaunchMode::Profile, Some(&sha)), Some(&[]), launch::Starter::Direct(&cmd, &go)).unwrap();
    assert_eq!(cmd.args, vec!["--existing".to_string()]);
    // the field is camelCase on the wire and left out when empty (a request without it reads as before)
    let wire = serde_json::to_value(req(LaunchMode::Profile, Some(&sha))).unwrap();
    assert_eq!(wire["unverifiedBuild"], sha);
    assert!(serde_json::to_value(req(LaunchMode::Profile, None)).unwrap().get("unverifiedBuild").is_none());
    let old: LaunchRequest = serde_json::from_str(r#"{"mode":"profile"}"#).unwrap();
    assert_eq!(old.unverified_build, None);
    let _ = std::fs::remove_dir_all(&root);
}
