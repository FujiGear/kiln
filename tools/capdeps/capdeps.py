#!/usr/bin/env python3
"""capdeps: check the capability dependency manifest (sigdb/capabilities/*.json, sigdb/capabilities/README.md).

    python3 -I tools/capdeps/capdeps.py [--root <repo>] [--caps-json <capabilities.json> ...] [--quiet]

Errors (exit 1), each one line "capdeps: ERROR <file>: <entry>: <what>":
  - a manifest file or entry that breaks the format (schema/capability-deps.schema.json);
  - a class outside 1-4, a class-2 row with a steering hook, a class-1 row with a hook or a write;
  - a "game": false row (always on) that names a game input, a write or a hook on a sigdb symbol, or whose sigdb
    feature lists symbols or constants;
  - a sigdb feature, symbol or constant the entry cites that sigdb does not declare (on the entry's sides; a side's sigdb
    is <side>.json plus its .d as the core loads it, the client's composed from server.d: side_docs);
  - a sigdb-feature entry whose sides leave out a side that declares the feature (the core reports it there too);
  - a regmap row (registry.field) that regmap/common does not have, an engine profile section no profile has;
  - a capability edge to a name with no manifest entry, or a cycle in the capability -> capability edges (sigdb's own
    feature "requires" edges included);
  - an entry whose name is no capability row: not a sigdb feature, not a service, not a core row, and not a string
    literal anywhere in Kiln's native or managed sources;
  - an evidence "<file>:<line>" whose file is missing or shorter than the line.
Warnings (exit 0), "capdeps: WARN ...":
  - a capability row found in the code with no manifest entry: every sigdb feature, every service (#define
    KILN_*_SERVICE), every core row of caps.cpp, every gate name (native/core/gates), and every row-shaped string literal
    in a source that reports capabilities, unless sigdb/capabilities/not-rows.json lists it;
  - with --caps-json: a row a real run wrote with no entry (registry.* and sig/* rows are families);
  - a kiln.types name whose type is in a committed type dump (sigdb/types) without that member.
The last line is "capdeps: OK: ..." or "capdeps: FAILED: ...". Exit 0 ok (warnings allowed), 1 errors, 2 usage.
"""
import argparse
import fnmatch
import glob
import json
import os
import re
import sys

KINDS = ("sigdb-feature", "core", "service", "service-row", "managed-row", "boot-row", "family")
SIDES = ("server", "client")
CONFIDENCE = ("checked", "guess")
HOOK_MODES = ("observe", "steer")
INPUT_KEYS = ("features", "symbols", "constants", "enums", "layouts", "regmap", "engineProfile", "capabilities", "literals")
WRITE_KEYS = ("what", "via", "constants", "layouts", "enums", "literals", "engineProfile", "at")
ENTRY_KEYS = ("kind", "sides", "producer", "class", "game", "inputs", "hooks", "writes", "api", "evidence",
              "confidence", "note", "pattern")
ROW_NAME = re.compile(r"^[A-Za-z0-9._/\-*]{1,96}$")
ROW_LIKE = re.compile(r"^[a-z][a-z0-9_\-]*(\.[a-z0-9_\-]+)+$")
FILE_LIKE = re.compile(r"\.(h|hpp|hxx|c|cc|cpp|cs|inc|json|lock|txt|ini|dll|exe|ttf|kfc|md|toml|yaml|yml|png|py|sh|"
                       r"rs|ledger|saved|verified|program|off|lab)$")
TYPE_NAME = re.compile(r"^[A-Za-z_][\w:<>, ]*(\.[A-Za-z_]\w*|@size)$")
ENUM_NAME = re.compile(r"^[A-Za-z_][\w:<>, ]*\.[A-Za-z_]\w*$")
EVIDENCE = re.compile(r"^(?P<file>[^:\s]+):(?P<line>\d+)(-(?P<end>\d+))?$")
LITERAL = re.compile(r'"([^"\\\n]{2,96})"')
REPORTS = re.compile(r"->report\(|Capabilities\.Report|ReportService\(|ServiceCaps|Capability\s*=\s*\"|"
                     r"const string \w*(Cap|Capability|Row)\w* = \"")
STRUCT_KIND = 18  # KilnTypeKind of a struct in the dumps (sigdb/types); its "inner" is its base class
SRC_DIRS = ("native/core/src", "native/core/abi", "native/services", "native/plugins", "managed", "crates/sfi/kiln-sfi/src")
SRC_EXT = (".cpp", ".h", ".hpp", ".inc", ".c", ".cs", ".rs")
SKIP_DIRS = {"tests", "third_party", "bin", "obj", "spikes", "Generated", "examples", "node_modules", "Kiln.TestKit",
             "Kiln.Testing"}


class Report:
    def __init__(self, quiet=False):
        self.errors, self.warns, self.quiet = [], [], quiet

    def error(self, where, what):
        self.errors.append(f"capdeps: ERROR {where}: {what}")

    def warn(self, where, what):
        self.warns.append(f"capdeps: WARN {where}: {what}")


# ---- what the repository declares ----
CAPTURE = re.compile(r"\{([^{}:\s]+):([a-z0-9_]+)\}")


def pattern_captures(node):
    """(name, kind) of every {name:kind} hole in every "pattern" string under a sigdb JSON node."""
    if isinstance(node, dict):
        for k, v in node.items():
            if k == "pattern" and isinstance(v, str):
                yield from ((m.group(1), m.group(2)) for m in CAPTURE.finditer(v))
            else:
                yield from pattern_captures(v)
    elif isinstance(node, list):
        for v in node:
            yield from pattern_captures(v)


SIGDB_SECTIONS = ("symbols", "constants", "features")


def side_docs(root, side):
    """The sigdb documents the core loads on a side: <side>.json and <side>.d as tools/sigport/sides.py composes it. The
    client's .d is server.d with client.d over it: a server.d file without a client.d twin is shared as is, a client.d file
    with "extends" replaces the base's entries of the same name and drops its "remove" lists, one without replaces the
    server.d file whole."""
    base = os.path.join(root, "sigdb/symbols")

    def load(p):
        with open(p, encoding="utf-8") as fh:
            return json.load(fh)

    docs = [load(os.path.join(base, f"{side}.json"))] if os.path.isfile(os.path.join(base, f"{side}.json")) else []
    own = {os.path.basename(p): p for p in glob.glob(os.path.join(base, f"{side}.d/*.json"))}
    shared = {} if side == "server" else {os.path.basename(p): p for p in glob.glob(os.path.join(base, "server.d/*.json"))}
    for name in sorted(set(own) | set(shared)):
        if name not in own:
            docs.append(load(shared[name]))
            continue
        d = load(own[name])
        ext = d.get("extends")
        if ext and os.path.isfile(os.path.join(base, ext)):
            out = load(os.path.join(base, ext))
            for sec in SIGDB_SECTIONS:
                dst = out.setdefault(sec, {})
                dst.update(d.get(sec, {}))
                for k in d.get("remove", {}).get(sec, []):
                    dst.pop(k, None)
            d = out
        docs.append(d)
    return docs


def load_sigdb(root):
    """side -> {"symbols": set, "constants": set, "features": {name: requires}, "uses": {feature: its own names}}, over
    the side's composed documents
    (side_docs: the client's include the shared server.d files).

    A name is declared by a top-level "symbols"/"constants" key, by a {name:kind} capture in a pattern (a rel32 hole
    names a symbol, d8/d16/d32/s32 and the rest a constant: the loader resolves both), or by a feature's own
    "symbols"/"constants" list."""
    out = {}
    for side in SIDES:
        s = {"symbols": set(), "constants": set(), "features": {}, "uses": {}}
        for d in side_docs(root, side):
            s["symbols"].update(d.get("symbols", {}))
            s["constants"].update(d.get("constants", {}))
            for name, kind in pattern_captures(d):
                s["symbols" if kind == "rel32" else "constants"].add(name)
            for k, v in d.get("features", {}).items():
                s["features"].setdefault(k, set()).update(v.get("requires", []))
                s["uses"].setdefault(k, set()).update(v.get("symbols", []), v.get("constants", []))
                s["symbols"].update(v.get("symbols", []))
                s["constants"].update(v.get("constants", []))
        out[side] = s
    return out


def load_regmap(root):
    rows = set()
    for f in glob.glob(os.path.join(root, "regmap/common/*.json")):
        with open(f, encoding="utf-8") as fh:
            d = json.load(fh)
        reg = d.get("registry") or os.path.splitext(os.path.basename(f))[0]
        rows.add(reg)
        rows.update(f"{reg}.{r}" for r in d.get("rows", {}))
    return rows


def load_engine_sections(root):
    secs = set()
    for f in glob.glob(os.path.join(root, "sigdb/engine/*/*.json")):
        with open(f, encoding="utf-8") as fh:
            secs.update(json.load(fh))
    return secs


def load_types(root):
    """qualified type name -> set of field and enum value names, from the committed type dumps (partial). A struct's
    members include its base classes' (the dump's "inner" of a struct is its base): keen::ecs::Actor.currentState is
    keen::ecs::BaseActor's. A base chain that leaves the dumps makes the type's members unknown (None: no warning)."""
    own, base = {}, {}
    for f in glob.glob(os.path.join(root, "sigdb/types/*/*.json")):
        with open(f, encoding="utf-8") as fh:
            d = json.load(fh)
        for t in d.get("types", []):
            q = t.get("qualifiedName") or t.get("name")
            m = own.setdefault(q, set())
            m.update(x.get("name") for x in t.get("fields", []) or [] if isinstance(x, dict))
            m.update(x.get("name") for x in t.get("values", []) or [] if isinstance(x, dict))
            if t.get("kind") == STRUCT_KIND and isinstance(t.get("inner"), str) and t["inner"]:
                base[q] = t["inner"]
    types = {}
    for q in own:
        members, seen, cur = set(own[q]), {q}, q
        while cur in base:
            cur = base[cur]
            if cur in seen:
                break
            seen.add(cur)
            if cur not in own:
                members = None
                break
            members |= own[cur]
        types[q] = members
    return types


def source_files(root):
    for d in SRC_DIRS:
        for dp, dn, fn in os.walk(os.path.join(root, d)):
            dn[:] = sorted(x for x in dn if x not in SKIP_DIRS and not x.endswith(".Tests"))
            for x in sorted(fn):
                if x.endswith(SRC_EXT) and "_test" not in x and not x.endswith("Tests.cs"):
                    yield os.path.join(dp, x)


def scan_code(root):
    """(every string literal in the sources, row-shaped literals of sources that report capabilities -> first site)"""
    literals, reported = set(), {}
    for f in source_files(root):
        try:
            with open(f, encoding="utf-8", errors="replace") as fh:
                text = fh.read()
        except OSError:
            continue
        lits = LITERAL.findall(text)
        literals.update(lits)
        if REPORTS.search(text):
            for i, ln in enumerate(text.split("\n"), 1):
                for s in LITERAL.findall(ln):
                    if ROW_LIKE.match(s) and not FILE_LIKE.search(s):
                        reported.setdefault(s, f"{os.path.relpath(f, root)}:{i}")
    return literals, reported


def code_rows(root):
    """name -> where, for the rows the code declares outright: services, caps.cpp's core rows, gate names."""
    rows = {}
    for f in sorted(glob.glob(os.path.join(root, "native/**/*.h"), recursive=True)):
        if "/tests/" in f or "third_party" in f:
            continue
        with open(f, encoding="utf-8", errors="replace") as fh:
            t = fh.read()
        for m in re.finditer(r'#define\s+KILN_\w+_SERVICE\s+"([^"]+)"', t):
            rows.setdefault(m.group(1), f"{os.path.relpath(f, root)}:{t.count(chr(10), 0, m.start()) + 1}")
    caps = os.path.join(root, "native/core/src/services/caps.cpp")
    if os.path.isfile(caps):
        with open(caps, encoding="utf-8") as fh:
            t = fh.read()
        pats = [r'set_core_locked\("([^"]+)"', r'kDrainRow\[[^\]]*\]\s*=\s*\{([^}]*)\}', r'for \(const char\* name : \{([^}]*)\}']
        for p in pats:
            for m in re.finditer(p, t):
                for n in re.findall(r'"([^"]+)"', m.group(0)) if "{" in m.group(0) else [m.group(1)]:
                    rows.setdefault(n, f"native/core/src/services/caps.cpp:{t.count(chr(10), 0, m.start()) + 1}")
    for f in sorted(glob.glob(os.path.join(root, "native/core/gates/*.json"))):
        with open(f, encoding="utf-8") as fh:
            t = fh.read()
        for m in re.finditer(r'"name"\s*:\s*"([^"]+)"', t):
            rows.setdefault(m.group(1), f"{os.path.relpath(f, root)}:{t.count(chr(10), 0, m.start()) + 1}")
    return rows


# ---- the manifest ----
def load_manifest(root, rep):
    entries = {}  # name -> (file, entry, area)
    files = sorted(glob.glob(os.path.join(root, "sigdb/capabilities/*.json")))
    for f in files:
        base = os.path.basename(f)
        if base == "not-rows.json":
            continue
        rel = os.path.relpath(f, root)
        try:
            with open(f, encoding="utf-8") as fh:
                d = json.load(fh)
        except (OSError, ValueError) as e:
            rep.error(rel, f"not JSON: {e}")
            continue
        if not isinstance(d, dict) or d.get("format") != 1 or not isinstance(d.get("capabilities"), dict):
            rep.error(rel, 'needs {"format": 1, "area": ..., "capabilities": {...}}')
            continue
        extra = set(d) - {"format", "area", "comment", "capabilities"}
        if extra:
            rep.error(rel, f"unknown top-level keys {sorted(extra)}")
        if d.get("area") != base[:-5]:
            rep.error(rel, f'"area" must be the file stem "{base[:-5]}"')
        for name, e in d["capabilities"].items():
            if name in entries:
                rep.error(rel, f"{name}: also in {entries[name][0]}")
                continue
            entries[name] = (rel, e)
    not_rows = {}
    nr = os.path.join(root, "sigdb/capabilities/not-rows.json")
    if os.path.isfile(nr):
        with open(nr, encoding="utf-8") as fh:
            d = json.load(fh)
        not_rows = d.get("notRows", {}) if isinstance(d, dict) else {}
        for k, v in not_rows.items():
            if not isinstance(v, str) or not v.strip():
                rep.error("sigdb/capabilities/not-rows.json", f"{k}: needs a reason")
    return entries, not_rows


def strs(v):
    return isinstance(v, list) and all(isinstance(x, str) and x for x in v)


def check_entry(name, e, where, ctx, rep):
    w = f"{where}: {name}"
    if not isinstance(e, dict):
        rep.error(w, "an entry is an object")
        return
    unknown = set(e) - set(ENTRY_KEYS)
    if unknown:
        rep.error(w, f"unknown keys {sorted(unknown)}")
    kind = e.get("kind")
    if kind not in KINDS:
        rep.error(w, f"kind must be one of {list(KINDS)}")
    if not ROW_NAME.match(name) or ("*" in name) != (kind == "family"):
        rep.error(w, "a row name is 1-96 bytes of [A-Za-z0-9._/-]; only a family's name has a '*'")
    sides = e.get("sides")
    if not strs(sides) or not sides or any(s not in SIDES for s in sides) or len(set(sides)) != len(sides):
        rep.error(w, 'sides: a non-empty list of "server", "client"')
        sides = list(SIDES)
    if not isinstance(e.get("producer"), str) or not e.get("producer"):
        rep.error(w, "producer: the service (or core) whose code decides the row")
    cls = e.get("class")
    if cls not in (1, 2, 3, 4) or isinstance(cls, bool):
        rep.error(w, "class must be 1 (read), 2 (observe hook), 3 (write or steering), 4 (layout-dependent write)")
    if "game" in e and not isinstance(e["game"], bool):
        rep.error(w, "game: true or false")
    if e.get("confidence") not in CONFIDENCE:
        rep.error(w, f"confidence must be one of {list(CONFIDENCE)}")
    if e.get("confidence") == "guess" and not (isinstance(e.get("note"), str) and e["note"].strip()):
        rep.error(w, 'confidence "guess" needs a note saying what is not known')
    for k in ("api", "evidence"):
        if k in e and not strs(e[k]):
            rep.error(w, f"{k}: a list of strings")
    if "note" in e and not isinstance(e["note"], str):
        rep.error(w, "note: a string")
    if e.get("confidence") == "checked" and not e.get("evidence"):
        rep.error(w, 'confidence "checked" needs evidence (file:line a reviewer can open)')
    for ev in e.get("evidence", []) if strs(e.get("evidence", [])) else []:
        check_evidence(w, ev, ctx, rep)
    if kind == "family" and not (isinstance(e.get("pattern"), str) and e["pattern"]):
        rep.error(w, "a family needs a pattern (fnmatch over row names)")

    # inputs
    inp = e.get("inputs", {})
    if not isinstance(inp, dict) or set(inp) - set(INPUT_KEYS) or any(not strs(v) for v in inp.values()):
        rep.error(w, f"inputs: an object of string lists, keys {list(INPUT_KEYS)}")
        inp = {}
    feats = list(inp.get("features", []))
    if kind == "sigdb-feature":
        for s in sides:
            if name not in ctx["sigdb"][s]["features"]:
                rep.error(w, f"no sigdb feature of this name on the {s} side")
        for s in SIDES:  # the core reports a feature's verdict on every side that declares it
            if s not in sides and name in ctx["sigdb"][s]["features"]:
                rep.error(w, f"sigdb declares this feature on the {s} side too: sides must name it")
    check_sigdb(w, sides, feats, inp.get("symbols", []), inp.get("constants", []), ctx, rep)
    for r in inp.get("regmap", []):
        if r not in ctx["regmap"]:
            rep.error(w, f"regmap row {r}: not in regmap/common")
    for s in inp.get("engineProfile", []):
        if s not in ctx["engine"]:
            rep.error(w, f"engine profile section {s}: no profile in sigdb/engine has it")
    for t in inp.get("layouts", []):
        check_type(w, t, TYPE_NAME, "layout", ctx, rep)
    for t in inp.get("enums", []):
        check_type(w, t, ENUM_NAME, "enum", ctx, rep)
    for lit in inp.get("literals", []):
        check_literal(w, lit, ctx, rep)

    # hooks and writes
    hooks = e.get("hooks", [])
    if not isinstance(hooks, list) or any(not isinstance(h, dict) or set(h) - {"symbol", "site", "mode", "at"} or
                                          h.get("mode") not in HOOK_MODES or
                                          ("symbol" in h) == ("site" in h) or
                                          not isinstance(h.get("symbol", h.get("site")), str)
                                          for h in hooks):
        rep.error(w, 'hooks: a list of {"symbol": <sigdb symbol> | "site": <a target sigdb does not name>, '
                     '"mode": "observe"|"steer", "at": "<file:line>"}')
        hooks = []
    check_sigdb(w, sides, [], [h["symbol"] for h in hooks if "symbol" in h], [], ctx, rep)
    for h in hooks:
        if "at" in h:
            check_evidence(w, h["at"], ctx, rep)
    writes = e.get("writes", [])
    if not isinstance(writes, list) or any(not isinstance(x, dict) or set(x) - set(WRITE_KEYS) or
                                           not isinstance(x.get("what"), str) or
                                           any(k in x and not strs(x[k]) for k in WRITE_KEYS[1:-1])
                                           for x in writes):
        rep.error(w, f"writes: a list of objects with a \"what\" and string lists {list(WRITE_KEYS[1:-1])}")
        writes = []
    for x in writes:
        check_sigdb(w, sides, [], x.get("via", []), x.get("constants", []), ctx, rep)
        for t in x.get("layouts", []):
            check_type(w, t, TYPE_NAME, "layout", ctx, rep)
        for t in x.get("enums", []):
            check_type(w, t, ENUM_NAME, "enum", ctx, rep)
        if "at" in x:
            check_evidence(w, x["at"], ctx, rep)
        for lit in x.get("literals", []):
            check_literal(w, lit, ctx, rep)
        for section in x.get("engineProfile", []):
            if section not in ctx["engine"]:
                rep.error(w, f"engine profile section {section}: no profile in sigdb/engine has it")
    if e.get("game") is False:  # always on (no proof level applies), so nothing of the game may hide behind it
        named = [k for k in INPUT_KEYS if k != "capabilities" and inp.get(k)]
        if kind == "sigdb-feature" and any(ctx["sigdb"][s]["uses"].get(name) for s in SIDES):
            named.append("its sigdb feature's symbols or constants")
        if writes:
            named.append("writes")
        if any("symbol" in h for h in hooks):
            named.append("a hook on a sigdb symbol")
        if named:
            rep.error(w, f"game false (always on) but it names game inputs: {', '.join(named)}")
    if cls == 1 and (hooks or writes):
        rep.error(w, "class 1 (read) has no hooks and no writes")
    if cls == 2 and (writes or any(h["mode"] != "observe" for h in hooks)):
        rep.error(w, "class 2 (observe hook) has only observe hooks and no writes")
    if cls == 2 and not hooks:
        rep.error(w, "class 2 (observe hook) names its hooks")
    if cls in (3, 4) and e.get("confidence") == "checked" and not writes and not any(h["mode"] == "steer" for h in hooks):
        rep.error(w, "a checked class 3/4 row names its writes or its steering hooks")
    if cls == 4 and e.get("confidence") == "checked" and not any(x.get("constants") or x.get("layouts") or
                                                               x.get("literals") or x.get("engineProfile") for x in writes):
        rep.error(w, "a checked class 4 row names the layout (constants, layouts, engineProfile or literals) its writes go through")
    return inp.get("capabilities", []), feats


def check_literal(w, lit, ctx, rep):
    m = re.match(r"^(\S+:\d+(-\d+)?) \S", lit)
    if not m:
        rep.error(w, f'literal "{lit}": "<file>:<line> <the game value compiled in>"')
    else:
        check_evidence(w, m.group(1), ctx, rep)


def check_evidence(w, ev, ctx, rep):
    m = EVIDENCE.match(ev) if isinstance(ev, str) else None
    if not m:
        rep.error(w, f'evidence "{ev}": "<repo path>:<line>" or "<repo path>:<line>-<line>"')
        return
    lines = ctx["linecount"](m.group("file"))
    if lines is None:
        rep.error(w, f"evidence {ev}: no such file")
    elif int(m.group("end") or m.group("line")) > lines or int(m.group("line")) < 1:
        rep.error(w, f"evidence {ev}: the file has {lines} lines")


def check_sigdb(w, sides, feats, syms, consts, ctx, rep):
    for kind, names in (("features", feats), ("symbols", syms), ("constants", consts)):
        for n in names:
            have = [s for s in sides if (n in ctx["sigdb"][s]["features"] if kind == "features"
                                         else n in ctx["sigdb"][s][kind])]
            if not have:
                rep.error(w, f"sigdb {kind[:-1]} {n}: not declared on {'/'.join(sides)}")


def check_type(w, t, pat, what, ctx, rep):
    if not pat.match(t):
        rep.error(w, f'kiln.types {what} "{t}": "<qualified type>.<member>"' + (' or "<type>@size"' if what == "layout" else ""))
        return
    typ, _, member = t.rpartition("@" if t.endswith("@size") else ".")
    known = ctx["types"].get(typ)
    if known is not None and member != "size" and member not in known:  # None: not dumped, or a base outside the dumps
        rep.warn(w, f"kiln.types {what} {t}: the committed type dump of {typ} has no member {member}")


def find_cycle(graph):
    color, stack = {}, []

    def visit(n):
        color[n] = 1
        stack.append(n)
        for m in sorted(graph.get(n, ())):
            if color.get(m) == 1:
                return stack[stack.index(m):] + [m]
            if m not in color:
                c = visit(m)
                if c:
                    return c
        stack.pop()
        color[n] = 2
        return None

    for n in sorted(graph):
        if n not in color:
            c = visit(n)
            if c:
                return c
    return None


def run(root, caps_json=(), quiet=False):
    rep = Report(quiet)
    linecache = {}

    def linecount(p):
        if p not in linecache:
            fp = os.path.join(root, p)
            if not os.path.isfile(fp):
                linecache[p] = None
            else:
                with open(fp, encoding="utf-8", errors="replace") as fh:
                    linecache[p] = sum(1 for _ in fh)
        return linecache[p]

    ctx = {"sigdb": load_sigdb(root), "regmap": load_regmap(root), "engine": load_engine_sections(root),
           "types": load_types(root), "linecount": linecount}
    entries, not_rows = load_manifest(root, rep)
    literals, reported = scan_code(root)
    declared = code_rows(root)
    features = set(ctx["sigdb"]["server"]["features"]) | set(ctx["sigdb"]["client"]["features"])
    families = {n: e for n, (_, e) in entries.items() if isinstance(e, dict) and e.get("kind") == "family"}

    graph = {}
    for name, (where, e) in sorted(entries.items()):
        r = check_entry(name, e, where, ctx, rep)
        if r is None:
            continue
        caps, feats = r
        if e.get("kind") != "family" and name not in features and name not in declared and name not in literals:
            rep.error(f"{where}: {name}", "no such capability row: not a sigdb feature, service, core row or a string "
                                          "literal in Kiln's sources")
        edges = set(caps) | {f for f in feats if f != name}
        for c in caps:
            if c not in entries and not any(fnmatch.fnmatchcase(c, f.get("pattern", "")) for f in families.values()):
                rep.error(f"{where}: {name}", f"capability {c}: no manifest entry")
        graph.setdefault(name, set()).update(edges)
    for side in SIDES:  # sigdb's own "requires" edges are capability edges too
        for f, req in ctx["sigdb"][side]["features"].items():
            graph.setdefault(f, set()).update(req)
    cyc = find_cycle(graph)
    if cyc:
        rep.error("sigdb/capabilities", "capability cycle: " + " -> ".join(cyc))

    def covered(n):
        return n in entries or n in not_rows or any(fnmatch.fnmatchcase(n, f.get("pattern", "")) for f in families.values())

    missing = {}
    for f in sorted(features):
        missing.setdefault(f, "sigdb feature")
    for n, at in declared.items():
        missing.setdefault(n, at)
    for n, at in reported.items():
        missing.setdefault(n, at)
    for n, at in sorted(missing.items()):
        if not covered(n):
            rep.warn(n, f"capability row with no manifest entry ({at})")
    for path in caps_json:
        with open(path, encoding="utf-8") as fh:
            rows = json.load(fh).get("capabilities", [])
        for r in rows:
            n = r.get("name", "")
            if not covered(n) and not n.startswith("sig/"):
                rep.warn(n, f"row of {os.path.basename(os.path.dirname(os.path.dirname(path)))} "
                            f"(source {r.get('source')}) has no manifest entry")
    for n in sorted(not_rows):
        if n in entries:
            rep.error("sigdb/capabilities/not-rows.json", f"{n}: has a manifest entry too")

    classes = {}
    for _, e in entries.values():
        if isinstance(e, dict) and e.get("class") in (1, 2, 3, 4):
            classes[e["class"]] = classes.get(e["class"], 0) + 1
    out = rep.errors + ([] if quiet else rep.warns)
    for ln in out:
        print(ln)
    summary = (f"{len(entries)} entries (class 1: {classes.get(1, 0)}, 2: {classes.get(2, 0)}, 3: {classes.get(3, 0)}, "
               f"4: {classes.get(4, 0)}), {len(rep.errors)} errors, {len(rep.warns)} warnings")
    print(f"capdeps: {'FAILED' if rep.errors else 'OK'}: {summary}")
    return 1 if rep.errors else 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--root", default=os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
    ap.add_argument("--caps-json", action="append", default=[], help="a capabilities.json a real run wrote")
    ap.add_argument("--quiet", action="store_true", help="errors and the summary only")
    a = ap.parse_args(argv)
    if not os.path.isdir(os.path.join(a.root, "sigdb")):
        print(f"capdeps: {a.root} is not a Kiln repository", file=sys.stderr)
        return 2
    return run(a.root, a.caps_json, a.quiet)


if __name__ == "__main__":
    sys.exit(main())
