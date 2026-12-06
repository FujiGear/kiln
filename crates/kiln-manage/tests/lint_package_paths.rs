use kiln_manage::lint::{self, LintOptions, Severity};
use std::path::PathBuf;
struct Source(PathBuf);
impl Drop for Source { fn drop(&mut self) { let _ = std::fs::remove_dir_all(&self.0); } }
fn source(tag: &str, code: &str) -> Source {
    let root = std::env::temp_dir().join(format!("kiln-lint-package-{tag}-{}", std::process::id()));
    std::fs::create_dir_all(&root).unwrap();
    std::fs::write(root.join("kiln.mod.json"), r#"{"id":"package-test","version":"1.0.0","apiVersion":"0.2","license":"MIT"}"#).unwrap();
    std::fs::write(root.join("Mod.cs"), code).unwrap();
    Source(root)
}
fn opts() -> LintOptions { LintOptions { no_catalog: true, ..Default::default() } }

#[test]
fn warns_for_own_folder_file_and_directory_apis_with_source_positions() {
    for (i, code) in [
        "File.ReadAllText(Path.Combine(Context.Info.Directory, \"blocks/a.json\"));",
        "System.IO.Directory.EnumerateFiles(Context.Info.Directory);",
        "using F = System.IO.File; var root = Context.Info.Directory; var path = Path.Combine(root, \"icon.png\"); F.ReadAllBytes(path);",
        "var root = this.Context.Info.Directory; Directory.Exists(root);",
        "File.Copy(Context.DataDirectory + \"/a\", Path.Combine(Context.Info.Directory, \"b\"));",
        "File.ReadAllText($\"{Context.Info.Directory}/blocks/a.json\");",
    ].iter().enumerate() {
        let s = source(&format!("positive-{i}"), &format!("// a comment\n{code}\n"));
        let r = lint::lint_paths(&[s.0.clone()], &opts());
        let warnings: Vec<_> = r.diagnostics.iter().filter(|d| d.code == "KL507").collect();
        assert_eq!(warnings.len(), 1, "{code}: {:?}", r.diagnostics);
        let d = warnings[0];
        assert_eq!(d.severity, Severity::Warning);
        assert_eq!(d.line, 2);
        assert!(d.span.end > d.span.start && d.col > 0);
        assert!(d.file.ends_with("Mod.cs") && r.checked.contains(&d.file));
        assert!(d.message.contains("Context.Files") && d.message.contains("Context.DataDirectory"));
    }
}

#[test]
fn ignores_comments_literals_other_folders_and_reassigned_paths_and_supports_editor_text() {
    let code = r#"
// File.ReadAllText(Context.Info.Directory);
/* Directory.GetFiles(Context.Info.Directory); */
var quoted = "File.ReadAllText(Context.Info.Directory)";
var raw = """File.ReadAllText(Context.Info.Directory)""";
File.ReadAllBytes(Path.Combine(Context.DataDirectory, "state"));
File.WriteAllText("output.txt", Context.Info.Directory);
File.WriteAllText(Path.Combine(Context.DataDirectory, "cache"), "state");
var settings = Path.Combine(Context.Info.Directory, "..", "..", "config", "me.json");
File.WriteAllText(settings, "settings");
var root = Context.Info.Directory;
root = Context.DataDirectory;
Directory.CreateDirectory(root);
Context.Files.ReadAllBytes("icon.png");
"#;
    let s = source("negative", code);
    let path = s.0.join("Mod.cs");
    let r = lint::lint_paths(&[s.0.clone()], &opts());
    assert!(!r.diagnostics.iter().any(|d| d.code == "KL507"), "{:?}", r.diagnostics);
    let r = lint::lint_text(&path, "File.OpenRead(Context.Info.Directory);", &opts());
    assert_eq!(r.diagnostics.iter().filter(|d| d.code == "KL507").count(), 1);
    let r = lint::lint_text(&path, "File.OpenRead(Context.Info.Directory);", &LintOptions { rules_off: vec!["package-file-path".into()], ..opts() });
    assert!(!r.diagnostics.iter().any(|d| d.code == "KL507"));
    assert_eq!(std::fs::read_to_string(path).unwrap(), code); // advisory only, no source rewrite
}

#[test]
fn repeated_interpolated_paths_do_not_rescan_the_rest_of_the_source() {
    let code = r#"File.ReadAllText($"{Path.Combine(Context.Info.Directory, "blocks")}/{name}.json");
"#.repeat(28);
    let s = source("interpolation-scaling", &code);
    let r = lint::lint_paths(&[s.0.clone()], &opts());
    assert_eq!(r.diagnostics.iter().filter(|d| d.code == "KL507").count(), 28);
}

#[test]
fn real_nested_interpolations_do_not_stall_linting() {
    let code = format!("{}\nFile.ReadAllText(Context.Info.Directory);", include_str!("../../../mods/Kiln.Admin/Staging.cs"));
    let s = source("staging-interpolations", &code);
    let r = lint::lint_paths(&[s.0.clone()], &opts());
    assert_eq!(r.diagnostics.iter().filter(|d| d.code == "KL507").count(), 1);
}

#[test]
fn deeply_nested_interpolations_use_one_forward_scan() {
    let code = format!("File.ReadAllText({}Context.Info.Directory{});", "$\"{".repeat(2048), "}\"".repeat(2048));
    let s = source("deep-interpolations", &code);
    let r = lint::lint_text(&s.0.join("Mod.cs"), &code, &opts());
    assert_eq!(r.diagnostics.iter().filter(|d| d.code == "KL507").count(), 1);
}
