//! A server folder on this PC (or one a network share or a mount puts here) as a [`Transport`]: the same push, plan and
//! rules as a rented host, on plain files. Tests run the whole flow against it.

use super::path::RPath;
use super::transport::{Entry, Kind, Transport};
use crate::{Error, ErrorCode, Result};
use std::io::{Read, Seek, SeekFrom, Write};
use std::path::PathBuf;

pub struct LocalFs {
    root: PathBuf,
}

impl LocalFs {
    pub fn new(root: PathBuf) -> LocalFs {
        LocalFs { root }
    }
}

fn io(p: &RPath, what: &str) -> impl FnOnce(std::io::Error) -> Error {
    let p = p.to_string();
    let what = what.to_string();
    move |e| {
        let code = match e.kind() {
            std::io::ErrorKind::NotFound => ErrorCode::NotFound,
            std::io::ErrorKind::AlreadyExists => ErrorCode::AlreadyExists,
            std::io::ErrorKind::PermissionDenied => ErrorCode::Permission,
            _ => ErrorCode::Io,
        };
        Error::new(code, format!("{what} {p}: {e}"))
    }
}

fn entry_of(name: String, md: &std::fs::Metadata) -> Entry {
    let kind = if md.file_type().is_symlink() { Kind::Link } else if md.is_dir() { Kind::Dir } else if md.is_file() { Kind::File } else { Kind::Other };
    Entry { name, kind, size: if md.is_file() { md.len() } else { 0 }, mtime: md.modified().ok().map(crate::util::unix) }
}

impl Transport for LocalFs {
    fn describe(&self) -> String {
        format!("folder {}", self.root.display())
    }

    fn list(&mut self, dir: &RPath) -> Result<Option<Vec<Entry>>> {
        let d = dir.on(&self.root);
        let rd = match std::fs::read_dir(&d) {
            Ok(rd) => rd,
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => return Ok(None),
            Err(e) => return Err(io(dir, "listing")(e)),
        };
        let mut out = Vec::new();
        for e in rd {
            let e = e.map_err(io(dir, "listing"))?;
            let Ok(name) = e.file_name().into_string() else { continue };
            let md = std::fs::symlink_metadata(e.path()).map_err(io(dir, "listing"))?;
            out.push(entry_of(name, &md));
        }
        out.sort_by(|a, b| a.name.cmp(&b.name));
        Ok(Some(out))
    }

    fn stat(&mut self, p: &RPath) -> Result<Option<Entry>> {
        match std::fs::symlink_metadata(p.on(&self.root)) {
            Ok(md) => Ok(Some(entry_of(p.name().to_string(), &md))),
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(None),
            Err(e) => Err(io(p, "reading")(e)),
        }
    }

    fn get(&mut self, p: &RPath, offset: u64, to: &mut dyn Write) -> Result<u64> {
        let mut f = std::fs::File::open(p.on(&self.root)).map_err(io(p, "reading"))?;
        f.seek(SeekFrom::Start(offset)).map_err(io(p, "reading"))?;
        std::io::copy(&mut f, to).map_err(io(p, "reading"))
    }

    fn put(&mut self, p: &RPath, offset: u64, from: &mut dyn Read) -> Result<u64> {
        let path = p.on(&self.root);
        let mut f = if offset > 0 {
            let mut f = std::fs::OpenOptions::new().write(true).open(&path).map_err(io(p, "writing"))?;
            f.set_len(offset).map_err(io(p, "writing"))?;
            f.seek(SeekFrom::Start(offset)).map_err(io(p, "writing"))?;
            f
        } else {
            std::fs::File::create(&path).map_err(io(p, "writing"))?
        };
        let n = std::io::copy(from, &mut f).map_err(io(p, "writing"))?;
        f.sync_all().ok();
        Ok(n)
    }

    fn mkdir(&mut self, p: &RPath) -> Result<()> {
        std::fs::create_dir(p.on(&self.root)).map_err(io(p, "creating"))
    }

    fn rename(&mut self, from: &RPath, to: &RPath) -> Result<()> {
        let t = to.on(&self.root);
        if std::fs::symlink_metadata(&t).is_ok() {
            return Err(Error::new(ErrorCode::AlreadyExists, format!("{to} exists")));
        }
        std::fs::rename(from.on(&self.root), t).map_err(io(from, "moving"))
    }

    fn remove_file(&mut self, p: &RPath) -> Result<()> {
        std::fs::remove_file(p.on(&self.root)).map_err(io(p, "deleting"))
    }

    fn remove_dir(&mut self, p: &RPath) -> Result<()> {
        std::fs::remove_dir(p.on(&self.root)).map_err(io(p, "deleting"))
    }

    fn reconnect(&mut self) -> Result<()> {
        Ok(())
    }
}
