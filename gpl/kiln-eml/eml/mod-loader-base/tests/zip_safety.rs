// SPDX-License-Identifier: GPL-3.0-or-later
// kiln-eml: mod archives stay in memory and must satisfy the same safety limits even without Kiln's preflight.
use mod_loader_base::FileSystem;
use std::io::{Read, Write};
use std::sync::atomic::{AtomicUsize, Ordering};
use zip::{CompressionMethod, ZipWriter, write::SimpleFileOptions};

#[path = "fixtures/mod_zips.rs"]
mod mod_zips;
use mod_zips::*;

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

    fn bytes(&self, bytes: &[u8]) -> camino::Utf8PathBuf {
        let path = self.0.join("mod.zip");
        std::fs::write(&path, bytes).unwrap();
        path
    }
}

/// Sets `flags` in the general purpose flags of every local and central header (a test-made zip, no other "PK" runs).
fn set_flags(bytes: &mut [u8], flags: u16) {
    for at in 0..bytes.len().saturating_sub(4) {
        let field = match &bytes[at..at + 4] {
            b"PK\x03\x04" => at + 6,
            b"PK\x01\x02" => at + 8,
            _ => continue,
        };
        let value = u16::from_le_bytes([bytes[field], bytes[field + 1]]) | flags;
        bytes[field..field + 2].copy_from_slice(&value.to_le_bytes());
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
    for name in ["../escape.lua", "src/../../escape.lua", "/escape.lua", "C:/escape.lua", "src\\..\\escape.lua", "./mod.lua",
                 "src/mod.lua\0.txt"] {
        let path = fixture.archive(&[(name, b"malicious")], CompressionMethod::Stored);
        let error = FileSystem::new_zip(&path).expect_err(name).to_string();
        // the reason names the entry, so a player or the mod's author can see what to fix
        assert!(error.starts_with(&format!("unsafe zip entry {name:?}: ")), "{error}");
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
    let error = FileSystem::new_zip(&path).expect_err("accepted an archive symlink").to_string();
    assert_eq!(error, "unsafe zip entry \"src/mod.lua\": a symbolic link");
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

#[test]
fn reads_every_compression_method_eml_0_2_0_read() {
    // EML 0.2.0 read mod zips with zip 4.2.0's default features, and so did Kiln until 0.2.0-dev.32.16: Stored, Deflate,
    // Deflate64, BZip2, XZ and Zstandard (and LZMA in name: zip 4.2.0 failed on 7-Zip's LZMA zips, zip 9 reads them).
    // 7-Zip offers Deflate64, BZip2 and LZMA for .zip.
    let fixture = Fixture::new();
    for (method, hex) in [("Deflate64", SEVENZIP_DEFLATE64), ("Bzip2", SEVENZIP_BZIP2), ("Lzma", SEVENZIP_LZMA),
                          ("Xz", SEVENZIP_XZ), ("Zstd", PYTHON_ZSTD)] {
        let mut fs = FileSystem::new_zip(fixture.bytes(&unhex(hex))).unwrap_or_else(|e| panic!("{method}: {e}"));
        let mut source = String::new();
        fs.read_file("src/mod.lua").unwrap().read_to_string(&mut source).unwrap_or_else(|e| panic!("{method}: {e}"));
        assert!(source.starts_with("return 42\n") && source.len() == 4106, "{method}");
        let mut manifest = String::new();
        fs.read_file("mod.json").unwrap().read_to_string(&mut manifest).unwrap();
        assert_eq!(manifest, r#"{"id":"m","name":"m","version":"1.0.0"}"#, "{method}");
    }
}

#[test]
fn refuses_entries_it_cannot_read_by_name_before_reading_any() {
    let fixture = Fixture::new();
    // PPMd: 7-Zip offers it, EML 0.2.0 never read it. The zip is refused when it is opened, as with zip 4.2.0, not at
    // the first read of a file in it.
    let error = FileSystem::new_zip(fixture.bytes(&unhex(SEVENZIP_PPMD))).unwrap_err().to_string();
    assert_eq!(error, "zip entry \"mod.json\" uses Ppmd compression, which Kiln cannot read: zip the mod again with \
        Deflate (the usual setting)");
    // a password-protected entry: no mod loader has its password
    let mut bytes = std::fs::read(fixture.archive(&[("src/mod.lua", b"return 42")], CompressionMethod::Stored)).unwrap();
    set_flags(&mut bytes, 1);
    let error = FileSystem::new_zip(fixture.bytes(&bytes)).unwrap_err().to_string();
    assert_eq!(error, "zip entry \"src/mod.lua\" is password-protected: zip the mod again without a password");
}

#[test]
fn reads_an_archive_shaped_like_windows_explorers() {
    // made on MS-DOS, directory entries, data descriptors, and an OEM (CP437) name without the UTF-8 flag
    let fixture = Fixture::new();
    let mut fs = FileSystem::new_zip(fixture.bytes(&unhex(EXPLORER_STYLE))).unwrap();
    let names = fs.files().into_iter().collect::<std::io::Result<Vec<_>>>().unwrap();
    assert!(names.iter().any(|p| p == "assets/caf\u{e9}.txt"), "{names:?}");
    assert!(fs.is_directory("src") && fs.is_directory("assets") && fs.is_file("src/mod.lua"));
    let mut text = String::new();
    fs.read_file("assets/caf\u{e9}.txt").unwrap().read_to_string(&mut text).unwrap();
    assert_eq!(text, "hello");
    let mut source = String::new();
    fs.read_file("src/mod.lua").unwrap().read_to_string(&mut source).unwrap();
    assert_eq!(source.len(), 4106);
}

#[test]
fn accepts_names_windows_reserves_on_disk() {
    // Mod zips are read in memory, never extracted, so names Windows cannot create as files are harmless here. EML 0.2.0
    // read them, and so did Kiln before 0.2.0-dev.32.16 (zip 9's enclosed_name refuses them, on Windows only).
    let fixture = Fixture::new();
    let names = ["src/aux.lua", "assets/CON.txt", "src/com1.lua", "assets/notes.", "assets/what?.txt", "assets/a<b>.txt"];
    let entries: Vec<(&str, &[u8])> = names.iter().map(|name| (*name, b"x".as_slice())).collect();
    let mut fs = FileSystem::new_zip(fixture.archive(&entries, CompressionMethod::Deflated)).unwrap();
    for name in names {
        let mut text = String::new();
        fs.read_file(name).unwrap_or_else(|e| panic!("{name}: {e}")).read_to_string(&mut text).unwrap();
        assert_eq!(text, "x", "{name}");
    }
}
