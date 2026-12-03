// SPDX-License-Identifier: GPL-3.0-or-later
// kiln-eml: mod archives stay in memory and must satisfy the same safety limits even without Kiln's preflight.
use mod_loader_base::FileSystem;
use std::io::{Read, Write};
use std::sync::atomic::{AtomicUsize, Ordering};
use zip::{CompressionMethod, ZipWriter, write::SimpleFileOptions};

struct Fixture(camino::Utf8PathBuf);

impl Fixture {
    fn new() -> Self {
        static NEXT: AtomicUsize = AtomicUsize::new(0);
        let root = std::env::temp_dir().join(format!("kiln-eml-zip-{}-{}", std::process::id(), NEXT.fetch_add(1, Ordering::Relaxed)));
        std::fs::create_dir(&root).unwrap();
        Self(camino::Utf8PathBuf::from_path_buf(root).unwrap())
    }

    fn archive(&self, entries: &[(&str, &[u8])], compression: CompressionMethod) -> camino::Utf8PathBuf {
        let path = self.0.join("mod.zip");
        let mut zip = ZipWriter::new(std::fs::File::create(&path).unwrap());
        for (name, bytes) in entries {
            zip.start_file(*name, SimpleFileOptions::default().compression_method(compression)).unwrap();
            zip.write_all(bytes).unwrap();
        }
        zip.finish().unwrap();
        path
    }
}

impl Drop for Fixture {
    fn drop(&mut self) {
        std::fs::remove_dir_all(&self.0).unwrap();
    }
}

#[test]
fn rejects_traversal_entries_without_writing_outside_the_archive() {
    let fixture = Fixture::new();
    let sentinel = fixture.0.join("escape.lua");
    std::fs::write(&sentinel, "unchanged").unwrap();
    for name in ["../escape.lua", "src/../../escape.lua", "/escape.lua", "C:/escape.lua", "src\\..\\escape.lua"] {
        let path = fixture.archive(&[(name, b"malicious")], CompressionMethod::Stored);
        assert!(FileSystem::new_zip(&path).is_err(), "accepted unsafe entry {name}");
        assert_eq!(std::fs::read_to_string(&sentinel).unwrap(), "unchanged");
    }
}

#[test]
fn rejects_symlink_entries() {
    let fixture = Fixture::new();
    let path = fixture.0.join("mod.zip");
    let mut zip = ZipWriter::new(std::fs::File::create(&path).unwrap());
    zip.add_symlink("src/mod.lua", "../../outside.lua", SimpleFileOptions::default()).unwrap();
    zip.finish().unwrap();
    assert!(FileSystem::new_zip(&path).is_err(), "accepted an archive symlink");
    assert!(!fixture.0.join("src").exists(), "archive entries must never be extracted");
}

#[test]
fn rejects_archives_over_the_uncompressed_size_limit() {
    let fixture = Fixture::new();
    let path = fixture.archive(&[("large.bin", b"x")], CompressionMethod::Stored);
    // A forged size exercises the limit without allocating or decompressing half a GiB.
    let mut bytes = std::fs::read(&path).unwrap();
    let central = bytes.windows(4).position(|b| b == b"PK\x01\x02").unwrap();
    let size = (512u32 * 1024 * 1024 + 1).to_le_bytes();
    bytes[22..26].copy_from_slice(&size);
    bytes[central + 24..central + 28].copy_from_slice(&size);
    std::fs::write(&path, bytes).unwrap();
    let error = FileSystem::new_zip(&path).unwrap_err();
    assert!(error.to_string().contains("512 MiB"), "{error}");
}

#[test]
fn reads_stored_and_deflated_mods_in_memory() {
    let fixture = Fixture::new();
    for compression in [CompressionMethod::Stored, CompressionMethod::Deflated] {
        let path = fixture.archive(&[("mod.json", b"{}"), ("src/mod.lua", b"return 42"), ("assets/caf\u{e9}.txt", b"hello")], compression);
        let mut fs = FileSystem::new_zip(&path).unwrap();
        let names = fs.files().into_iter().collect::<std::io::Result<Vec<_>>>().unwrap();
        assert_eq!(names.len(), 3);
        assert!(names.iter().any(|p| p == "assets/caf\u{e9}.txt"));
        assert!(fs.is_file("src/mod.lua"));
        assert!(fs.is_directory("src"));
        assert!(fs.read_directory("src").unwrap().into_iter().any(|p| p.unwrap() == "src/mod.lua"));
        let mut source = String::new();
        fs.read_file("src/mod.lua").unwrap().read_to_string(&mut source).unwrap();
        assert_eq!(source, "return 42");
        assert!(!fixture.0.join("src").exists(), "archive entries must never be extracted");
    }
}
