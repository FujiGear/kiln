//! Drag and drop onto a server's Mods page (Genshi, 0.2.0-dev.31.next): the files a player drops (archives, folders,
//! DLLs) go through the Library's import and kind detection as a drop on the window does, then into this server's
//! folder where its loaders read them: `kiln/mods`, `kiln/native`, and each engine's server folder
//! (engine_mods::server_root). Two steps, so the player sees what goes where before anything in the server changes:
//! [`plan_paths`] imports and says, per mod, where it goes (new, an update, already there, or refused with the reason)
//! and how a running server takes it; [`add`] installs the entries the player confirmed, with the same copy, checks and
//! markers as the Mods page's "Sync from the library" ([`super::control::sync_add`]: an addition, nothing else in the
//! folder is touched). Mods made for the game client only are refused, with the copy a profile can take
//! (`profileEntry`), as are mods for players too (`clients: "mod"`).

use super::control;
use super::instance::ServerInstance;
use super::ServerMod;
use crate::library::{self, ImportReport, LibraryRef, Skipped};
use crate::manifest::{Clients, ModKind, RunSide, Side};
use crate::paths::DataDirs;
use crate::task::Progress;
use crate::{Error, ErrorCode, Result};
use serde::{Deserialize, Serialize};
use std::path::{Path, PathBuf};

/// What happens to one mod of the drop.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum AddAction {
    /// Not on the server yet.
    New,
    /// The launcher put another version there: this one replaces it.
    Update,
    /// This exact copy is there already.
    Same,
    /// Can't go on this server (`reason`).
    Refused,
}

/// How a running server takes a mod that goes in.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum LiveApply {
    /// A Kiln mod: Kiln.Admin loads it (`mod_load`) or loads it again (`mod_reload`) now.
    Hot,
    /// Placed now, loaded at the next start (a new native mod).
    Restart,
    /// Can't be changed while the server runs (engine mods, a native mod's loaded DLL): stop it first.
    Stop,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ServerAddItem {
    /// The Library entry that goes in.
    pub entry: LibraryRef,
    pub name: String,
    pub action: AddAction,
    /// Where it goes in the server folder, `/`-separated (`kiln/mods/night-owl`); None when refused before a place.
    pub to: Option<String>,
    /// The version on the server it replaces (an update).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub replaces: Option<String>,
    /// Why it can't go on this server (refused).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub reason: Option<String>,
    /// Refused because only the game client runs it.
    #[serde(default, skip_serializing_if = "std::ops::Not::not")]
    pub client_only: bool,
    pub side: Option<Side>,
    /// What joining players need (the mod's manifest; engine mods: their kind's default).
    pub clients: Option<Clients>,
    /// The server's copy is switched off: the new one stays off.
    #[serde(default, skip_serializing_if = "std::ops::Not::not")]
    pub stays_off: bool,
    /// While the server runs: how it takes the mod (None: stopped, or nothing goes in).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub live: Option<LiveApply>,
    /// The copy of this drop a game profile takes (the game's copy when the drop holds a game and a server copy): set
    /// for client-only mods and for mods players need (`clients: "mod"`).
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub profile_entry: Option<LibraryRef>,
}

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ServerAddPlan {
    pub items: Vec<ServerAddItem>,
    /// What the import left out, with the reason (as a window drop's).
    pub skipped: Vec<Skipped>,
    /// Lines for the player: what the import did not need, which copy of a two-copy download the server gets.
    pub notes: Vec<String>,
    /// The server runs (a process in its folder).
    pub running: bool,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ServerAddResult {
    /// The confirmed entries as they went in.
    pub items: Vec<ServerAddItem>,
    /// The server's mods afterwards (as `server_mods`).
    pub mods: Vec<ServerMod>,
    /// Kiln.Admin answered: the Kiln mods marked `hot` are loaded now.
    pub live: bool,
}

/// Imports `paths` into the Library and says where each mod would go on this server. Nothing in the server folder
/// changes. A remote server is refused before anything is imported (no folder here).
pub fn plan_paths(dirs: &DataDirs, instance: &ServerInstance, paths: &[PathBuf], progress: &mut dyn Progress) -> Result<ServerAddPlan> {
    let server = instance.local_dir()?.to_path_buf();
    plan_paths_with(dirs, &server, paths, super::run::pid(instance).is_some(), progress)
}

/// [`plan_paths`] for a server folder, its running state given (tests).
pub fn plan_paths_with(dirs: &DataDirs, server: &Path, paths: &[PathBuf], running: bool, progress: &mut dyn Progress) -> Result<ServerAddPlan> {
    if paths.is_empty() {
        return Err(Error::invalid("Nothing to add."));
    }
    // a file a browser still writes, or an antivirus still scans: waited for, as a window drop does
    crate::quick::wait_until_ready(paths, progress)?;
    let mut files = Vec::new();
    let mut skipped = Vec::new();
    for p in paths {
        crate::quick::validate_import_path(p)?;
        if crate::quick::is_modpack(p) {
            skipped.push(Skipped { path: p.display().to_string(), reason: "A modpack is for players' launchers: build this server's modpack on its Modpack page.".into() });
        } else {
            files.push(p.clone());
        }
    }
    let report = if files.is_empty() { ImportReport::default() } else { library::import(dirs, &files, progress)? };
    let mut plan = plan_report(dirs, server, &report, running)?;
    plan.skipped.splice(0..0, skipped);
    Ok(plan)
}

/// The plan for what an import took: one item per mod (kind and id), the copy that fits a server best when the drop
/// holds more than one (a game copy and a dedicated-server copy of one download).
pub fn plan_report(dirs: &DataDirs, server: &Path, report: &ImportReport, running: bool) -> Result<ServerAddPlan> {
    let order: Vec<LibraryRef> = if report.order.is_empty() {
        report.imported.iter().chain(&report.existing).cloned().collect()
    } else {
        report.order.clone()
    };
    let mut groups: Vec<Vec<(LibraryRef, library::ImportRecord)>> = Vec::new();
    for r in order {
        if groups.iter().flatten().any(|(x, _)| *x == r) { continue; }
        let rec = library::record(dirs, &r)?;
        match groups.iter_mut().find(|g| g[0].0.kind == r.kind && g[0].0.id == r.id) {
            Some(g) => g.push((r, rec)),
            None => groups.push(vec![(r, rec)]),
        }
    }
    let copies = control::engine_copies(server)?;
    let mut plan = ServerAddPlan { running, skipped: report.skipped.clone(), notes: report.notes.iter().map(|n| n.text.clone()).collect(), ..Default::default() };
    for g in &groups {
        // the best fit for the side, the later one on a tie (max_by keeps the last of equals)
        let best = |side: RunSide| g.iter().max_by_key(|(_, rec)| library::side_fit(side, rec)).expect("a group has an entry");
        let (chosen, rec) = best(RunSide::Server);
        let mut item = plan_one(server, &copies, chosen, rec, running)?;
        if item.client_only || item.clients == Some(Clients::Mod) {
            let (game, game_rec) = best(RunSide::Client);
            if game_rec.side != Some(Side::Server) {
                item.profile_entry = Some(game.clone());
            }
        }
        if g.len() > 1 && g.iter().any(|(_, rec)| rec.source.as_ref().and_then(|s| s.packaged_for) == Some(RunSide::Client)) {
            plan.notes.push(format!("This drop holds two copies of {} {}: one for the game and one for a dedicated server. \
                The server gets the dedicated server copy; the game copy stays in your Library.", item.name, chosen.version));
        }
        plan.items.push(item);
    }
    Ok(plan)
}

/// The plan for Library entries (what [`add`] checks again before it installs).
pub fn plan_refs(dirs: &DataDirs, server: &Path, refs: &[LibraryRef], running: bool) -> Result<Vec<ServerAddItem>> {
    let copies = control::engine_copies(server)?;
    refs.iter().map(|r| plan_one(server, &copies, r, &library::record(dirs, r)?, running)).collect()
}

/// `kiln/mods/night-owl` for a place in the server folder.
fn rel(server: &Path, p: &Path) -> String {
    p.strip_prefix(server).unwrap_or(p).components().map(|c| c.as_os_str().to_string_lossy()).collect::<Vec<_>>().join("/")
}

fn plan_one(server: &Path, copies: &control::EngineCopies, r: &LibraryRef, rec: &library::ImportRecord, running: bool)
            -> Result<ServerAddItem> {
    let name = rec.name.clone().unwrap_or_else(|| r.id.clone());
    let mut item = ServerAddItem {
        entry: r.clone(), name, action: AddAction::Refused, to: None, replaces: None, reason: None, client_only: false,
        side: rec.side, clients: rec.clients, stays_off: false, live: None, profile_entry: None,
    };
    let refuse = |mut item: ServerAddItem, why: String| { item.reason = Some(why); Ok(item) };
    if !control::server_kinds().any(|k| k == r.kind) {
        let why = match r.kind {
            ModKind::Dllmod => {
                item.client_only = true;
                "A package for Enshrouded ModLoader, which runs in the game client only: a dedicated server does not load it.".to_string()
            }
            ModKind::Xhl => control::root(server, r.kind).err().map(|e| e.message).unwrap_or_default(),
            ModKind::Plugin => "Kiln plugin DLLs are not placed on servers from here.".to_string(),
            ModKind::Emf => "EMF mods are not placed on servers from here.".to_string(),
            k => format!("{} mods are not placed on servers.", k.as_str()),
        };
        return refuse(item, why);
    }
    if rec.side == Some(Side::Client) {
        item.client_only = true;
        let why = if r.kind == ModKind::Native {
            "Made for the game client only (its native.json says side \"client\"; a DLL dropped without a native.json counts as one): a dedicated server does not run it."
        } else {
            "Made for the game client only: a dedicated server does not run it."
        };
        return refuse(item, why.into());
    }
    if !control::folder_ok(&r.id) {
        return refuse(item, format!("Its id {:?} cannot be a folder name.", r.id));
    }
    let root = control::root(server, r.kind)?;
    let mut target = root.join(&r.id);
    if control::loader_folder(server, &target) {
        return refuse(item, format!("{} is the Enshwick loader's own folder.", rel(server, &target)));
    }
    let engine = r.kind.is_engine();
    if engine {
        // a switched-off engine mod stays off: its new version goes where the off copy is
        let off = crate::engine_mods::server_disabled_root(r.kind, server).join(&r.id);
        if off.exists() {
            item.to = Some(rel(server, &off));
            if !control::owned_engine(server, &off, r.kind, copies)? {
                return refuse(item, format!("{} has changes made on the server: it is left as it is.", rel(server, &off)));
            }
            target = off;
            item.stays_off = true;
        }
    }
    item.to = Some(rel(server, &target));
    if target.exists() {
        match control::read_marker(&target) {
            None => return refuse(item, format!("A folder put there by hand has this name ({}): remove or rename it first.", rel(server, &target))),
            Some(m) if m.library.kind != r.kind || m.library.id != r.id =>
                return refuse(item, format!("Another mod has the folder {}.", rel(server, &target))),
            Some(_) if engine && !control::owned_engine(server, &target, r.kind, copies)? =>
                return refuse(item, format!("{} has changes made on the server: it is left as it is.", rel(server, &target))),
            Some(m) if m.library == *r => item.action = AddAction::Same,
            Some(m) => {
                item.action = AddAction::Update;
                item.replaces = Some(m.library.version);
            }
        }
        if !engine && target.join(control::DISABLED).exists() {
            item.stays_off = true;
        }
    } else {
        item.action = AddAction::New;
    }
    if running && matches!(item.action, AddAction::New | AddAction::Update) {
        item.live = if engine {
            Some(LiveApply::Stop)
        } else if item.stays_off {
            None
        } else if r.kind == ModKind::Kiln {
            Some(LiveApply::Hot)
        } else if item.action == AddAction::New {
            Some(LiveApply::Restart)
        } else {
            Some(LiveApply::Stop)
        };
    }
    Ok(item)
}

/// Installs the confirmed entries into the server folder (what [`plan_paths`] said, checked again now): refused as a
/// whole when one of them can't go on this server, or must not change while it runs. Entries already there are left
/// as they are; nothing else in the folder changes. Kiln mods go into a running server at once (Kiln.Admin).
pub fn add(dirs: &DataDirs, instance: &ServerInstance, refs: &[LibraryRef], progress: &mut dyn Progress) -> Result<ServerAddResult> {
    let server = instance.local_dir()?.to_path_buf();
    let running = super::run::pid(instance).is_some();
    let items = checked(dirs, &server, refs, running)?;
    let todo: Vec<LibraryRef> = items.iter().filter(|i| matches!(i.action, AddAction::New | AddAction::Update)).map(|i| i.entry.clone()).collect();
    if todo.is_empty() {
        progress.report(Some(1.0), "every mod is on the server already");
        return Ok(ServerAddResult { items, mods: control::mods(instance)?, live: false });
    }
    let (mods, live) = control::sync_add(dirs, instance, &todo, progress)?;
    Ok(ServerAddResult { items, mods, live: live && running })
}

/// The plan of `refs` as it is now, refused when it can't be installed as a whole.
pub fn checked(dirs: &DataDirs, server: &Path, refs: &[LibraryRef], running: bool) -> Result<Vec<ServerAddItem>> {
    if refs.is_empty() {
        return Err(Error::invalid("Nothing to add."));
    }
    for (i, r) in refs.iter().enumerate() {
        if refs[..i].iter().any(|x| x.kind == r.kind && x.id == r.id) {
            return Err(Error::invalid(format!("{} {} is in the list twice.", r.kind.as_str(), r.id)));
        }
    }
    let items = plan_refs(dirs, server, refs, running)?;
    let refused: Vec<String> = items.iter().filter(|i| i.action == AddAction::Refused)
        .map(|i| format!("{}: {}", i.name, i.reason.as_deref().unwrap_or("refused"))).collect();
    if !refused.is_empty() {
        return Err(Error::new(ErrorCode::Refused, format!("{} mod(s) can't go on this server: {}", refused.len(), refused.join("; "))));
    }
    let stop: Vec<&str> = items.iter().filter(|i| i.live == Some(LiveApply::Stop)).map(|i| i.name.as_str()).collect();
    if !stop.is_empty() {
        return Err(Error::new(ErrorCode::GameRunning, format!("Stop the server first: {} can't change while it runs.", stop.join(", "))));
    }
    Ok(items)
}
