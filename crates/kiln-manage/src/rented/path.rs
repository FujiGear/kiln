//! Paths on a rented server: relative to its game folder, `/`-separated, never able to leave it. Every name is one that
//! also works on a Windows host (most rented Enshrouded servers run Windows): no `..`, no backslash, no drive or
//! stream colon, no control characters, no name that ends in a dot or a space (Windows drops it), no device name.
//! Letter case is kept as given; comparisons that decide what may be written ignore it (a Windows host's `Kiln` is
//! `kiln`).

use crate::{Error, Result};
use serde::{Deserialize, Serialize};

/// A path inside the game folder ("" is the folder itself).
#[derive(Debug, Clone, Default, PartialEq, Eq, PartialOrd, Ord, Hash, Serialize, Deserialize)]
#[serde(try_from = "String", into = "String")]
pub struct RPath(String);

const MAX_PATH: usize = 1024;
const MAX_NAME: usize = 255;

/// Why `name` can't be one segment of a path on the host, or None.
pub fn bad_name(name: &str) -> Option<&'static str> {
    if name.is_empty() {
        return Some("an empty name");
    }
    if name == "." || name == ".." {
        return Some("a '.' or '..' name");
    }
    if name.len() > MAX_NAME {
        return Some("a name longer than 255 bytes");
    }
    if name.chars().any(|c| c.is_control() || "/\\:*?\"<>|".contains(c)) {
        return Some("a character a Windows host does not allow (control, / \\ : * ? \" < > |)");
    }
    if name.ends_with('.') || name.ends_with(' ') {
        return Some("a name ending in a dot or a space");
    }
    let stem = name.split('.').next().unwrap_or("").trim_end().to_ascii_uppercase();
    let device = matches!(stem.as_str(), "CON" | "PRN" | "AUX" | "NUL")
        || (stem.len() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) && stem.as_bytes()[3].is_ascii_digit());
    if device {
        return Some("a Windows device name");
    }
    None
}

impl RPath {
    pub fn root() -> RPath {
        RPath(String::new())
    }

    pub fn new(s: &str) -> Result<RPath> {
        if s.is_empty() {
            return Ok(RPath::root());
        }
        if s.len() > MAX_PATH {
            return Err(Error::invalid(format!("{s:?}: a path longer than {MAX_PATH} bytes")));
        }
        for seg in s.split('/') {
            if let Some(why) = bad_name(seg) {
                return Err(Error::invalid(format!("{s:?} is not a path in the game folder: {why}")));
            }
        }
        Ok(RPath(s.to_string()))
    }

    pub fn is_root(&self) -> bool {
        self.0.is_empty()
    }

    pub fn as_str(&self) -> &str {
        &self.0
    }

    pub fn join(&self, name: &str) -> Result<RPath> {
        if self.0.is_empty() {
            RPath::new(name)
        } else {
            RPath::new(&format!("{}/{name}", self.0))
        }
    }

    /// One entry of this folder by a name a host listed: a single segment (a name with `/` in it is refused, so a hostile
    /// listing can't point into another folder).
    pub fn child(&self, name: &str) -> Result<RPath> {
        if name.contains('/') {
            return Err(Error::invalid(format!("{name:?} is not one name")));
        }
        self.join(name)
    }

    /// The folder it is in (None for the game folder).
    pub fn parent(&self) -> Option<RPath> {
        if self.0.is_empty() {
            return None;
        }
        Some(match self.0.rfind('/') {
            Some(i) => RPath(self.0[..i].to_string()),
            None => RPath::root(),
        })
    }

    /// The last segment ("" for the game folder).
    pub fn name(&self) -> &str {
        self.0.rsplit('/').next().unwrap_or("")
    }

    pub fn segments(&self) -> impl Iterator<Item = &str> {
        self.0.split('/').filter(|s| !s.is_empty())
    }

    pub fn depth(&self) -> usize {
        self.segments().count()
    }

    /// `prefix` or something inside it (segment-wise, letter case ignored).
    pub fn within(&self, prefix: &RPath) -> bool {
        if prefix.is_root() {
            return true;
        }
        let mut a = self.segments();
        for p in prefix.segments() {
            match a.next() {
                Some(s) if s.eq_ignore_ascii_case(p) => {}
                _ => return false,
            }
        }
        true
    }

    /// The path below `prefix` ("kiln/mods/x".strip("kiln") = "mods/x").
    pub fn strip(&self, prefix: &RPath) -> Option<RPath> {
        if !self.within(prefix) {
            return None;
        }
        let rest: Vec<&str> = self.segments().skip(prefix.depth()).collect();
        Some(RPath(rest.join("/")))
    }

    /// The same path on this PC under `root`.
    pub fn on(&self, root: &std::path::Path) -> std::path::PathBuf {
        let mut p = root.to_path_buf();
        for s in self.segments() {
            p.push(s);
        }
        p
    }

    /// A path inside the game folder whose first segments are `self`, for a local path under `root`.
    pub fn of_local(root: &std::path::Path, p: &std::path::Path) -> Result<RPath> {
        let rel = p.strip_prefix(root).map_err(|_| Error::invalid(format!("{} is not under {}", p.display(), root.display())))?;
        let mut parts = Vec::new();
        for c in rel.components() {
            match c {
                std::path::Component::Normal(s) => parts.push(s.to_str().ok_or_else(|| Error::invalid("a non-Unicode name"))?.to_string()),
                _ => return Err(Error::invalid(format!("{} is not a plain path", p.display()))),
            }
        }
        RPath::new(&parts.join("/"))
    }
}

impl TryFrom<String> for RPath {
    type Error = Error;
    fn try_from(s: String) -> Result<RPath> {
        RPath::new(&s)
    }
}

impl From<RPath> for String {
    fn from(p: RPath) -> String {
        p.0
    }
}

impl std::fmt::Display for RPath {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        if self.0.is_empty() { f.write_str("(game folder)") } else { f.write_str(&self.0) }
    }
}

pub use crate::server::rented::check_base;

/// The absolute remote path of `rel` under the resolved base (`/` separated, no trailing slash except the root).
pub fn absolute(base: &str, rel: &RPath) -> String {
    let b = base.trim_end_matches('/');
    if rel.is_root() {
        return if b.is_empty() { "/".into() } else { b.into() };
    }
    format!("{b}/{}", rel.as_str())
}

/// The base made absolute: `dir` when it starts with `/`, else under `login` (the folder the login starts in).
pub fn resolve_base(dir: &str, login: &str) -> String {
    let segs = |s: &str| s.split('/').filter(|x| !x.is_empty() && *x != ".").map(str::to_string).collect::<Vec<_>>();
    let parts = if dir.starts_with('/') { segs(dir) } else { [segs(login), segs(dir)].concat() };
    format!("/{}", parts.join("/"))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn names_a_windows_host_would_alias_or_escape_are_refused() {
        for bad in ["..", "kiln/../etc", "a\\b", "c:", "kiln/mods/x.", "kiln/mods/x ", "con", "kiln/NUL.txt", "com1", "a//b", "/abs", "a\nb"] {
            assert!(RPath::new(bad).is_err(), "{bad:?}");
        }
        for good in ["kiln", "kiln/mods/night-owl", "mods/Hoarders Helper", "kiln/mods/.kiln-source.json", "console", "com10"] {
            assert!(RPath::new(good).is_ok(), "{good:?}");
        }
        let p = RPath::new("kiln/mods/x/kiln.mod.json").unwrap();
        assert_eq!(p.parent().unwrap().as_str(), "kiln/mods/x");
        assert_eq!(p.name(), "kiln.mod.json");
        assert!(p.within(&RPath::new("KILN/Mods").unwrap()));
        assert!(!p.within(&RPath::new("kiln/mod").unwrap()));
        assert_eq!(p.strip(&RPath::new("kiln").unwrap()).unwrap().as_str(), "mods/x/kiln.mod.json");
        assert_eq!(RPath::new("dinput8.dll").unwrap().parent().unwrap(), RPath::root());
        // a listed name is one segment
        assert!(RPath::new("kiln/mods").unwrap().child("x/../../etc").is_err());
        assert!(RPath::new("kiln/mods").unwrap().child("night-owl/kiln.mod.json").is_err());
        assert_eq!(RPath::new("kiln/mods").unwrap().child("night-owl").unwrap().as_str(), "kiln/mods/night-owl");
    }

    #[test]
    fn bases_resolve_against_the_login_folder() {
        assert_eq!(resolve_base("/", "/home/container"), "/");
        assert_eq!(resolve_base("", "/home/container"), "/home/container");
        assert_eq!(resolve_base("enshrouded", "/"), "/enshrouded");
        assert_eq!(resolve_base("./srv/e/", "/home/u"), "/home/u/srv/e");
        assert_eq!(absolute("/", &RPath::new("kiln/mods").unwrap()), "/kiln/mods");
        assert_eq!(absolute("/srv/e", &RPath::root()), "/srv/e");
        assert!(check_base("/srv/../etc").is_err());
        assert!(check_base("C:/game").is_err());
        assert!(check_base("/154.12.3.4_2456/").is_ok());
    }
}
