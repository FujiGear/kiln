//! Advisory C# source check, not a compiler or a sandbox. Track explicit Context.Info.Directory paths and simple
//! local aliases, and warn only on filesystem path arguments. Comments and literal text are not code.
use super::{Diagnostic, Span, codes};
use std::collections::{HashMap, HashSet};

#[derive(Clone)]
struct Token<'a> { text: &'a str, start: usize, end: usize }

fn tokens(text: &str) -> Vec<Token<'_>> { scan(text, 0, false).0 }

fn scan(text: &str, start_at: usize, interpolation: bool) -> (Vec<Token<'_>>, usize) {
    let b = text.as_bytes();
    let mut out = Vec::new();
    let mut i = start_at;
    let mut braces = 0;
    while i < b.len() {
        if b[i].is_ascii_whitespace() { i += 1; continue; }
        if b[i..].starts_with(b"//") {
            while i < b.len() && b[i] != b'\n' { i += 1; }
            continue;
        }
        if b[i..].starts_with(b"/*") {
            i += 2;
            while i < b.len() && !b[i..].starts_with(b"*/") { i += 1; }
            i = (i + 2).min(b.len());
            continue;
        }
        let start = i;
        let mut quote = i;
        while quote < b.len() && matches!(b[quote], b'$' | b'@') { quote += 1; }
        if quote < b.len() && (b[quote] == b'"' || quote == i && b[quote] == b'\'') {
            let delimiter = b[quote];
            let verbatim = b[start..quote].contains(&b'@');
            let interpolated = b[start..quote].contains(&b'$');
            let quotes = b[quote..].iter().take_while(|&&c| c == b'"').count();
            let raw = quotes >= 3;
            i = quote + if raw { quotes } else { 1 };
            while i < b.len() {
                if raw && b[i..].starts_with(&b[quote..quote + quotes]) { i += quotes; break; }
                if !raw && b[i] == delimiter {
                    if verbatim && b.get(i + 1) == Some(&delimiter) { i += 2; continue; }
                    i += 1; break;
                }
                if !raw && !verbatim && b[i] == b'\\' { i = (i + 2).min(b.len()); continue; }
                if interpolated && !raw && b[i] == b'{' {
                    if b.get(i + 1) == Some(&b'{') { i += 2; continue; }
                    // Consume only this expression, not the rest of the file: nested interpolated strings otherwise
                    // repeatedly lex the same suffix. Offsets stay relative to the original source.
                    let (nested, end) = scan(text, i + 1, true);
                    out.extend(nested);
                    i = end;
                    continue;
                }
                i += 1;
            }
            continue;
        }
        if interpolation && b[i] == b'}' {
            if braces == 0 { return (out, i + 1); }
            braces -= 1;
        } else if interpolation && b[i] == b'{' { braces += 1; }
        if b[i].is_ascii_alphanumeric() || b[i] == b'_' || b[i] >= 128 {
            i += 1;
            while i < b.len() && (b[i].is_ascii_alphanumeric() || b[i] == b'_' || b[i] >= 128) { i += 1; }
        } else if b[i..].starts_with(b"==") || b[i..].starts_with(b"=>") { i += 2; }
        else { i += 1; }
        out.push(Token { text: &text[start..i], start, end: i });
    }
    (out, i)
}

fn own_path(ts: &[Token<'_>], paths: &HashSet<String>) -> bool {
    ts.windows(5).any(|w| w.iter().map(|t| t.text).eq(["Context", ".", "Info", ".", "Directory"]))
        || ts.iter().any(|t| paths.contains(t.text))
}

pub(super) fn check(file: &str, text: &str) -> Vec<Diagnostic> {
    let ts = tokens(text);
    let mut apis = HashMap::from([("File", "File"), ("Directory", "Directory")]);
    for w in ts.windows(9) {
        if w[0].text == "using" && w[2].text == "=" && w[3].text == "System" && w[4].text == "."
            && w[5].text == "IO" && w[6].text == "." && matches!(w[7].text, "File" | "Directory") && w[8].text == ";"
        { apis.insert(w[1].text, w[7].text); }
    }
    let mut paths = HashSet::new();
    let mut out = Vec::new();
    for (i, token) in ts.iter().enumerate() {
        if token.text == "}" { paths.clear(); } // no speculative propagation into another method or local scope
        if ts.get(i + 1).is_some_and(|t| t.text == "=") {
            let end = ts[i + 2..].iter().position(|t| t.text == ";").map(|n| i + 2 + n).unwrap_or(ts.len());
            let expr = &ts[i + 2..end];
            // Reading a file returns its contents, not the path passed in: do not taint those results as paths.
            let reads_file = expr.windows(4).any(|w| apis.contains_key(w[0].text) && w[1].text == "." && w[3].text == "(");
            if !reads_file && own_path(expr, &paths) { paths.insert(token.text.to_string()); }
            else { paths.remove(token.text); }
        }
        let Some(api) = apis.get(token.text) else { continue; };
        if ts.get(i + 1).is_none_or(|t| t.text != ".") || ts.get(i + 3).is_none_or(|t| t.text != "(") { continue; }
        let method = ts[i + 2].text;
        let path_count = match (*api, method) {
            ("File", "Replace") => 3,
            (_, "Move" | "Copy" | "CreateSymbolicLink") => 2,
            _ => 1,
        };
        let mut depth = 0;
        let mut arg = i + 4;
        let mut number = 0;
        for j in i + 4..ts.len() {
            let s = ts[j].text;
            if depth == 0 && (s == "," || s == ")") {
                if number < path_count && own_path(&ts[arg..j], &paths) {
                    out.push(Diagnostic::new(file, codes::PACKAGE_FILE_PATH, Span::new(token.start, ts[i + 2].end),
                        "File/Directory access to the mod's own folder will not read a .kiln package: use Context.Files for package-relative reads, and Context.DataDirectory for writable state"));
                    break;
                }
                if s == ")" { break; }
                number += 1;
                arg = j + 1;
            } else if matches!(s, "(" | "[" | "{") { depth += 1; }
            else if matches!(s, ")" | "]" | "}") { depth -= 1; }
        }
    }
    out
}
