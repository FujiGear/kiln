//! Writes a [`Plan`] to the host, so that a failure at any point leaves the server as it was:
//! 1. **Stage**: every new or changed unit is uploaded next to its place under a `.kiln-up-<r>-<name>` name (resumed
//!    after a broken connection, each file's size checked). Nothing the server reads has changed yet.
//! 2. **Swap**: renames only. A changed unit's old copy goes to `.kiln-old-<r>-<name>`, the staged one takes its place; a
//!    removed unit goes to `.kiln-rm-<r>-<name>`; a switch is one `.disabled` file. Each step is written to the local
//!    journal before it runs; a failed step puts every earlier one back, in reverse.
//! 3. **Clean up**: the parked `.kiln-old-`/`.kiln-rm-` trees are deleted. A host that keeps a file in use (a Windows
//!    server that runs) may refuse: those stay, listed for the player, and go at the next change.
//!
//! A launcher that stopped in the middle (closed, crashed, power) finds the journal at the next connection
//! ([`recover`]): a swap that did not finish is put back, a cleanup is finished.

use super::mirror::Layout;
use super::path::RPath;
use super::plan::{Change, Plan};
use super::transport::{Kind, Session};
use crate::task::Progress;
use crate::{Error, ErrorCode, Result};
use serde::{Deserialize, Serialize};
use std::path::Path;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum Phase {
    Stage,
    Swap,
    Clean,
}

/// One step of the swap, and how it is undone.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase", tag = "step")]
pub enum Step {
    Renamed { from: String, to: String },
    /// `.disabled` created.
    Touched { path: String },
    /// `.disabled` deleted.
    Deleted { path: String },
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Journal {
    pub format: u32,
    pub plan: String,
    pub phase: Phase,
    /// Staged uploads (deleted when the change is put back: a staged unit swapped in and moved back is one of them
    /// again, so the list keeps every name until the push ends).
    pub staged: Vec<String>,
    /// Swap steps done, in order.
    pub done: Vec<Step>,
    /// Old and removed units waiting for the cleanup.
    pub parked: Vec<String>,
    /// The steps may move the game folder's dinput8.dll (a Kiln install): putting them back may too.
    #[serde(default)]
    pub proxy: bool,
}

pub(crate) fn save(layout: &Layout, j: &Journal) -> Result<()> {
    crate::util::write_json_atomic(&layout.journal(), j)
}

/// What the push left on the host that it could not delete (in use there): deleted at the next change.
#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Leftovers {
    pub paths: Vec<String>,
}

fn leftovers_file(layout: &Layout) -> std::path::PathBuf {
    layout.root.join("leftovers.json")
}

pub(crate) fn token() -> Result<String> {
    Ok(crate::hash::hex(&crate::util::random_bytes::<4>()?))
}

/// `<parent>/.kiln-<tag>-<r>-<name>`
fn beside(p: &RPath, tag: &str, r: &str) -> Result<RPath> {
    let parent = p.parent().ok_or_else(|| Error::invalid("no parent"))?;
    let name: String = p.name().chars().take(120).collect();
    parent.join(&format!(".kiln-{tag}-{r}-{name}"))
}

/// Uploads a local file or folder tree to `to` (which does not exist yet).
pub fn upload_tree(s: &mut Session, from: &Path, to: &RPath, progress: &mut dyn Progress) -> Result<u32> {
    let md = std::fs::symlink_metadata(from).map_err(crate::util::io_at(from, "reading"))?;
    if md.file_type().is_symlink() {
        return Err(Error::new(ErrorCode::Refused, format!("{}: links are not uploaded", from.display())));
    }
    if md.is_file() {
        progress.report(None, &format!("uploading {to}"));
        s.upload(from, to)?;
        return Ok(1);
    }
    s.mkdir_all(to)?;
    let mut n = 0;
    let mut entries: Vec<_> = std::fs::read_dir(from).map_err(crate::util::io_at(from, "reading"))?.collect::<std::io::Result<Vec<_>>>()?;
    entries.sort_by_key(|e| e.file_name());
    for e in entries {
        let name = e.file_name().into_string().map_err(|_| Error::invalid("a non-Unicode name"))?;
        n += upload_tree(s, &e.path(), &to.join(&name)?, progress)?;
    }
    Ok(n)
}

/// Puts one step back, from what the host has now: a step that never ran (the launcher stopped between writing the
/// journal and the step, or the host refused it) or that was put back already is left as it is, so every step can be
/// put back again after any interruption.
fn undo(s: &mut Session, step: &Step) -> Result<()> {
    match step {
        Step::Renamed { from, to } => {
            let (f, t) = (RPath::new(from)?, RPath::new(to)?);
            match (s.stat(&f)?.is_some(), s.stat(&t)?.is_some()) {
                (false, true) => s.rename(&t, &f),
                // never moved, or moved back already
                (true, false) => Ok(()),
                (true, true) => Err(Error::new(ErrorCode::Conflict, format!("both {f} and {t} are on the server: put back by hand"))),
                // neither: nothing is left to move back
                (false, false) => Ok(()),
            }
        }
        Step::Touched { path } => {
            let p = RPath::new(path)?;
            if s.stat(&p)?.is_some() { s.remove_file(&p) } else { Ok(()) }
        }
        Step::Deleted { path } => {
            let p = RPath::new(path)?;
            if s.stat(&p)?.is_none() { s.touch(&p) } else { Ok(()) }
        }
    }
}

/// Puts the swap back (every done step, in reverse), then deletes what was staged. Ok(false) when a step could not be
/// put back (the journal stays for the next try).
pub(crate) fn roll_back(s: &mut Session, layout: &Layout, j: &mut Journal, progress: &mut dyn Progress) -> Result<bool> {
    s.allow_proxy(j.proxy);
    let r = roll_back_steps(s, layout, j, progress);
    s.allow_proxy(false);
    r
}

fn roll_back_steps(s: &mut Session, layout: &Layout, j: &mut Journal, progress: &mut dyn Progress) -> Result<bool> {
    while let Some(step) = j.done.last().cloned() {
        if let Err(e) = undo(s, &step) {
            progress.report(None, &format!("could not put back {step:?}: {}", e.message));
            save(layout, j)?;
            return Ok(false);
        }
        j.done.pop();
        save(layout, j)?;
    }
    for st in j.staged.clone() {
        let p = RPath::new(&st)?;
        if let Err(e) = s.remove_tree(&p) {
            progress.report(None, &format!("could not delete the staged {st}: {}", e.message));
        }
    }
    let _ = std::fs::remove_file(layout.journal());
    Ok(true)
}

pub(crate) fn clean(s: &mut Session, layout: &Layout, j: &mut Journal, progress: &mut dyn Progress) -> Result<Vec<String>> {
    j.phase = Phase::Clean;
    save(layout, j)?;
    let mut left: Vec<String> = crate::util::read_json::<Leftovers>(&leftovers_file(layout))?.map(|l| l.paths).unwrap_or_default();
    left.extend(j.parked.iter().cloned());
    left.sort();
    left.dedup();
    let mut still = Vec::new();
    for p in left {
        match RPath::new(&p).and_then(|rp| s.remove_tree(&rp)) {
            Ok(()) => {}
            Err(e) if e.code == ErrorCode::Refused => {} // never a parked name: dropped from the list
            Err(e) => {
                progress.report(None, &format!("{p} stays on the server for now ({})", e.message));
                still.push(p);
            }
        }
    }
    crate::util::write_json_atomic(&leftovers_file(layout), &Leftovers { paths: still.clone() })?;
    let _ = std::fs::remove_file(layout.journal());
    Ok(still)
}

/// Finishes or puts back what an earlier push left in the journal.
pub fn recover(s: &mut Session, layout: &Layout, progress: &mut dyn Progress) -> Result<()> {
    let Some(mut j) = crate::util::read_json::<Journal>(&layout.journal())? else { return Ok(()) };
    match j.phase {
        Phase::Stage | Phase::Swap => {
            progress.report(None, "an earlier change did not finish: putting the server back as it was");
            if !roll_back(s, layout, &mut j, progress)? {
                return Err(Error::new(ErrorCode::Conflict, "An earlier change to this server did not finish and could not be put back yet. Try again."));
            }
        }
        Phase::Clean => {
            clean(s, layout, &mut j, progress)?;
        }
    }
    Ok(())
}

/// A rename written to the journal before it runs (and taken out again when the host refused it).
/// The step stays in the journal whatever the answer: a rename whose answer was lost may have happened, and putting it
/// back ([`undo`]) looks at the host first.
pub(crate) fn journaled_rename(s: &mut Session, layout: &Layout, j: &mut Journal, from: &RPath, to: &RPath) -> Result<()> {
    j.done.push(Step::Renamed { from: from.as_str().into(), to: to.as_str().into() });
    save(layout, j)?;
    s.rename(from, to)
}

/// What the push did.
#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Pushed {
    pub uploaded: u32,
    /// Parked trees the host kept (in use): deleted at the next change.
    pub leftovers: Vec<String>,
}

/// Writes `plan` from `work` (the mirror after the change). The host must still have what the plan was made from.
pub fn push(s: &mut Session, layout: &Layout, plan: &Plan, work: &Path, progress: &mut dyn Progress) -> Result<Pushed> {
    recover(s, layout, progress)?;
    let now = super::mirror::fingerprint(s, &plan.places())?;
    if now != plan.base {
        return Err(Error::new(ErrorCode::Conflict, "The server's files changed since this plan was made (someone else, or the host). Review the change again."));
    }
    let r = token()?;
    let mut j = Journal { format: 1, plan: plan.id.clone(), phase: Phase::Stage, staged: Vec::new(), done: Vec::new(), parked: Vec::new(), proxy: false };
    save(layout, &j)?;
    let mut uploaded = 0;
    // 1. stage
    let staged = (|| -> Result<Vec<(RPath, RPath)>> {
        let mut out = Vec::new();
        for c in &plan.changes {
            if let Change::Add { path, .. } | Change::Replace { path, .. } = c {
                let p = RPath::new(path)?;
                let up = beside(&p, "up", &r)?;
                j.staged.push(up.as_str().to_string());
                save(layout, &j)?;
                s.mkdir_all(&p.parent().unwrap_or_default())?;
                if p.as_str() == super::mirror::ENGINE_RECEIPT {
                    // the host gets no path of this PC
                    let src = p.on(work);
                    let neutral = super::mirror::receipt_to_host(&std::fs::read(&src).map_err(crate::util::io_at(&src, "reading"))?, work)?;
                    let tmp = layout.root.join("engine-receipt.up.json");
                    crate::util::write_atomic(&tmp, &neutral)?;
                    let r = upload_tree(s, &tmp, &up, progress);
                    let _ = std::fs::remove_file(&tmp);
                    uploaded += r?;
                } else {
                    uploaded += upload_tree(s, &p.on(work), &up, progress)?;
                }
                out.push((p, up));
            }
        }
        Ok(out)
    })();
    let staged = match staged {
        Ok(v) => v,
        Err(e) => {
            roll_back(s, layout, &mut j, progress)?;
            return Err(e);
        }
    };
    // 2. swap
    j.phase = Phase::Swap;
    save(layout, &j)?;
    let swapped = (|| -> Result<()> {
        let renamed = |s: &mut Session, j: &mut Journal, from: &RPath, to: &RPath| journaled_rename(s, layout, j, from, to);
        for c in &plan.changes {
            progress.report(None, &format!("{c:?}"));
            match c {
                Change::Remove { path, .. } => {
                    let p = RPath::new(path)?;
                    let rm = beside(&p, "rm", &r)?;
                    renamed(s, &mut j, &p, &rm)?;
                    j.parked.push(rm.as_str().into());
                }
                Change::Move { from, to } => {
                    let (f, t) = (RPath::new(from)?, RPath::new(to)?);
                    s.mkdir_all(&t.parent().unwrap_or_default())?;
                    renamed(s, &mut j, &f, &t)?;
                }
                Change::SwitchOff { path } => {
                    let flag = RPath::new(path)?.join(".disabled")?;
                    j.done.push(Step::Touched { path: flag.as_str().into() });
                    save(layout, &j)?;
                    s.touch(&flag)?;
                }
                Change::SwitchOn { path } => {
                    let flag = RPath::new(path)?.join(".disabled")?;
                    j.done.push(Step::Deleted { path: flag.as_str().into() });
                    save(layout, &j)?;
                    s.remove_file(&flag)?;
                }
                Change::Replace { path, .. } => {
                    let p = RPath::new(path)?;
                    let up = &staged.iter().find(|(x, _)| *x == p).expect("staged").1;
                    let old = beside(&p, "old", &r)?;
                    renamed(s, &mut j, &p, &old)?;
                    j.parked.push(old.as_str().into());
                    renamed(s, &mut j, up, &p)?;
                }
                Change::Add { path, .. } => {
                    let p = RPath::new(path)?;
                    let up = &staged.iter().find(|(x, _)| *x == p).expect("staged").1;
                    if s.stat(&p)?.is_some() {
                        return Err(Error::new(ErrorCode::Conflict, format!("{p} appeared on the server meanwhile")));
                    }
                    renamed(s, &mut j, up, &p)?;
                }
            }
            save(layout, &j)?;
        }
        Ok(())
    })();
    if let Err(e) = swapped {
        let back = roll_back(s, layout, &mut j, progress)?;
        let how = if back { "Nothing on the server changed: every step was put back." } else { "Some steps could not be put back yet; the next connection tries again." };
        return Err(Error::new(e.code, format!("{} {how}", e.message)).with_detail(serde_json::json!({ "putBack": back })));
    }
    // 3. clean up
    let leftovers = clean(s, layout, &mut j, progress)?;
    Ok(Pushed { uploaded, leftovers })
}

/// The kind of what is at `p` on the host (None: nothing).
pub fn kind_at(s: &mut Session, p: &RPath) -> Result<Option<Kind>> {
    Ok(s.stat(p)?.map(|e| e.kind))
}
