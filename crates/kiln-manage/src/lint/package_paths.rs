//! Advisory C# source check, not a compiler or a sandbox. Track explicit Context.Info.Directory paths and simple
//! local aliases, and warn only on filesystem path arguments. Comments and literal text are not code.
use super::{Diagnostic, Span, codes};
use std::collections::{HashMap, HashSet};

#[derive(Clone)]
struct Token<'a> { text: &'a str, start: usize, end: usize }

#[derive(Clone, Copy)]
struct Literal { delimiter: u8, quotes: usize, verbatim: bool, interpolated: bool }

// A single cursor; nested interpolations suspend their literal rather than recursing or lexing a suffix twice.
fn tokens(text: &str) -> Vec<Token<'_>> {
    let b = text.as_bytes();
    let mut out = Vec::new();
    let mut i = 0;
    let mut literal: Option<Literal> = None;
    let mut suspended: Vec<(Literal, usize)> = Vec::new();
    while i < b.len() {
        if let Some(lit) = literal {
            if lit.quotes >= 3 && b[i] == b'"' {
                let n = b[i..].iter().take_while(|&&c| c == b'"').count();
                i += n.min(lit.quotes);
                if n >= lit.quotes { literal = None; }
            } else if lit.quotes < 3 && b[i] == lit.delimiter {
                if lit.verbatim && b.get(i + 1) == Some(&lit.delimiter) { i += 2; continue; }
                literal = None;
                i += 1;
            } else if lit.quotes < 3 && !lit.verbatim && b[i] == b'\\' { i = (i + 2).min(b.len()); }
            else if lit.interpolated && lit.quotes < 3 && b[i] == b'{' {
                if b.get(i + 1) == Some(&b'{') { i += 2; continue; }
                suspended.push((lit, 0));
                literal = None;
                i += 1;
            } else { i += 1; }
            continue;
        }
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
            // Retain only a leading parent segment, so Path.Combine(modRoot, "..", ..., "config") is not
            // mistaken for a file inside the mod. Other literal content never becomes code tokens.
            if !interpolated && delimiter == b'"' && quotes == 1 && b[quote + 1..].starts_with(b"..")
                && matches!(b.get(quote + 3), Some(b'"' | b'/' | b'\\')) {
                out.push(Token { text: "<parent-segment>", start, end: quote + 3 });
            }
            literal = Some(Literal { delimiter, quotes, verbatim, interpolated });
            i = quote + if quotes >= 3 { quotes } else { 1 };
            continue;
        }
        if quote > i { i = quote; continue; } // consume a prefix once, even in incomplete editor text
        if let Some((lit, depth)) = suspended.last_mut() {
            if b[i] == b'}' {
                if *depth == 0 {
                    literal = Some(*lit);
                    suspended.pop();
                    i += 1;
                    continue;
                }
                *depth -= 1;
            } else if b[i] == b'{' { *depth += 1; }
        }
        if b[i].is_ascii_alphanumeric() || b[i] == b'_' || b[i] >= 128 {
            i += 1;
            while i < b.len() && (b[i].is_ascii_alphanumeric() || b[i] == b'_' || b[i] >= 128) { i += 1; }
        } else if b[i..].starts_with(b"==") || b[i..].starts_with(b"=>") { i += 2; }
        else { i += 1; }
        out.push(Token { text: &text[start..i], start, end: i });
    }
    out
}

fn own_path(ts: &[Token<'_>], paths: &HashSet<String>) -> bool {
    let ascends = |end: usize| ts.get(end).is_some_and(|t| t.text == ",")
        && ts.get(end + 1).is_some_and(|t| t.text == "<parent-segment>");
    ts.windows(5).enumerate().any(|(i, w)| w.iter().map(|t| t.text).eq(["Context", ".", "Info", ".", "Directory"]) && !ascends(i + 5))
        || ts.iter().enumerate().any(|(i, t)| paths.contains(t.text) && !ascends(i + 1))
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
