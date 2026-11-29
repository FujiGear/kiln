// SPDX-License-Identifier: MIT
//! Shared by the kiln mcp tests: the fixture bundle, a private data folder, a zip of the fixture.
#![allow(dead_code)]

use std::io::Write;
use std::path::{Path, PathBuf};

pub fn kiln() -> &'static str {
    env!("CARGO_BIN_EXE_kiln")
}

pub fn fixture() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("tests/mcp-fixture")
}

/// A fresh folder under the target dir (never /tmp): removed when the value drops.
pub struct Scratch(pub PathBuf);

impl Scratch {
    pub fn new(name: &str) -> Scratch {
        let base = std::env::var_os("CARGO_TARGET_TMPDIR").map(PathBuf::from).unwrap_or_else(std::env::temp_dir);
        let p = base.join(format!("mcp-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&p);
        std::fs::create_dir_all(&p).unwrap();
        Scratch(p)
    }
}

impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}

/// The fixture as a zip, with `bundle.json`'s Kiln version replaced.
pub fn zip_fixture(out: &Path, kiln: &str) {
    let f = std::fs::File::create(out).unwrap();
    let mut w = zip::ZipWriter::new(f);
    let opts = zip::write::SimpleFileOptions::default();
    let root = fixture();
    let mut stack = vec![root.clone()];
    while let Some(d) = stack.pop() {
        for e in std::fs::read_dir(&d).unwrap().flatten() {
            let p = e.path();
            if p.is_dir() {
                stack.push(p);
                continue;
            }
            let rel = p.strip_prefix(&root).unwrap().to_string_lossy().replace('\\', "/");
            let mut bytes = std::fs::read(&p).unwrap();
            if rel == "bundle.json" {
                bytes = String::from_utf8(bytes).unwrap().replace("0.2.0-dev.31.30", kiln).into_bytes();
            }
            w.start_file(rel, opts).unwrap();
            w.write_all(&bytes).unwrap();
        }
    }
    w.finish().unwrap();
}
