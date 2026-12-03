#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Data-only build packs: what a new game build needs that is data, shipped without a Kiln release
(docs/kiln/build-packs.md).

A pack is a zip of JSON files and nothing else:

  kiln-pack.json                              the manifest: id, created, Kiln version range, builds, every file's sha256
  sigdb/builds/<side>/<exe sha256>.json       the build record (verified, note, holds, qualified, ...)   required
  sigdb/overlay/<side>.json                   the definitions overlay: what the pack's tree defines differently from
                                              the release it targets (sides.py's overlay rules)          when they differ
  regmap/<side>/<exe sha256>.json             the regmap record (kiln.content's registry proof)          when there is one
  sigdb/engine/<side>/<steam build>.json      the engine profile (kiln.engine + ShroudForge; the installer   when there is
                                              lands it in their catalogs where they have none of the exe)  one, not the base's
  sigdb/types|typealias|programs/<side>/<exe sha256>.json   the type dump, alias table and program catalog: inputs
                                              of the compiled Kiln.Game variants; carried, read by no runtime yet

    python3 -I tools/packs/buildpack.py build --exe server:<sha256> --exe client:<sha256> --base <git ref> \
        --kiln-min 0.2.0-dev.32.15 --kiln-max 0.2.0-dev.32.15 --out <dir> [--ref <git ref>] [--created <RFC 3339>]
    python3 -I tools/packs/buildpack.py validate <pack.zip> [--entry <entry.json>] [--kiln <version>]
    python3 -I tools/packs/buildpack.py index add <index.json> <entry.json>...
    python3 -I tools/packs/buildpack.py index withdraw <index.json> <id> --reason "<why, for players>"
    python3 -I tools/packs/buildpack.py index check <index.json> [--packs <dir>]

`build` writes <out>/<id>.zip and <out>/<id>.entry.json (the pack's index entry). Same tree, base and arguments
(--created included) give the same bytes. `validate` is the static check of a pack (and its entry); `index` keeps the
index the launcher and kilnctl read (tools/packs/publish.sh puts packs and index on frostdev.io). Exit status: 0 ok,
1 a check failed, 2 bad arguments or input.
"""
import argparse
import copy
import datetime
import hashlib
import io
import json
import os
import re
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
sys.path.insert(0, str(REPO / "tools" / "sigport"))
from sides import DESCRIPTOR_SECTIONS, SECTIONS, merged  # noqa: E402

FORMAT = 1
MANIFEST = "kiln-pack.json"
SIDES = ("server", "client")
# part -> path in the pack (and in the repository tree); {side}, {sha} (exe sha256), {build} (Steam build id)
PARTS = {
    "record": "sigdb/builds/{side}/{sha}.json",
    "regmap": "regmap/{side}/{sha}.json",
    "engine": "sigdb/engine/{side}/{build}.json",
    "types": "sigdb/types/{side}/{sha}.json",
    "typealias": "sigdb/typealias/{side}/{sha}.json",
    "programs": "sigdb/programs/{side}/{sha}.json",
}
OVERLAY = "sigdb/overlay/{side}.json"
# parts no runtime reads yet (the compiled Kiln.Game variants are built from them; a pack cannot carry a DLL)
INERT = ("types", "typealias", "programs")
# every path a pack may hold; anything else is refused (by validate here, by the launcher's install and by the core)
PATH = re.compile(r"kiln-pack\.json|sigdb/overlay/(server|client)\.json|sigdb/engine/(server|client)/[1-9][0-9]{0,11}\.json|"
                  r"(sigdb/(builds|types|typealias|programs)|regmap)/(server|client)/[0-9a-f]{64}\.json")
ID = re.compile(r"[A-Za-z0-9][A-Za-z0-9._-]{0,95}")
SHA = re.compile(r"[0-9a-f]{64}")
SEMVER = re.compile(r"(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)(?:-([0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*))?")
CREATED = re.compile(r"\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ")
MAX_FILE = 16 << 20         # one file in a pack
MAX_PACK = 64 << 20         # all files of a pack, unpacked
MAX_FILES = 64
ZIP_TIME = (1980, 1, 1, 0, 0, 0)
# what the core reads of a definition (sigdb.cpp Resolver::load): a change elsewhere is text for people
CORE_KEYS = {
    "symbols": ("find", "sig"),
    "constants": ("value", "min_votes"),
    "features": ("symbols", "constants", "qualification"),
}
FIND_KEYS = ("pattern", "offset", "scope")
QUAL_NAME = re.compile(r"[A-Za-z0-9._-]{1,96}")
QUAL_VALUE = re.compile(r"[A-Za-z0-9._:/-]{1,256}")
LEVELS = ("static", "lab", "seen")


class PackError(Exception):
    """Bad input (exit 2)."""


# ---------------------------------------------------------------- versions

def semver_key(v):
    """A sort key of a semantic version (pre-release identifiers compared as semver says; build metadata is refused)."""
    m = SEMVER.fullmatch(v or "")
    if not m:
        raise PackError(f"{v!r} is not a semantic version (X.Y.Z or X.Y.Z-pre.release)")
    core = tuple(int(x) for x in m.group(1, 2, 3))
    pre = m.group(4)
    if pre is None:
        return core + ((1,),)          # a release sorts after each of its pre-releases
    ids = tuple((0, int(p), "") if p.isdigit() else (1, 0, p) for p in pre.split("."))
    return core + ((0,) + ids,)


def in_range(version, lo, hi):
    return semver_key(lo) <= semver_key(version) <= semver_key(hi)


# ---------------------------------------------------------------- reading a tree

class Tree:
    """Files of a repository tree: a folder (the working tree) or a git commit (read with git, never checked out)."""

    def __init__(self, root=REPO, ref=None):
        self.root, self.ref = Path(root), ref
        self._tmp = None

    def label(self):
        return f"{self.ref} ({self.commit()[:12]})" if self.ref else str(self.root)

    def commit(self):
        try:
            return subprocess.run(["git", "-C", str(self.root), "rev-parse", f"{self.ref or 'HEAD'}^{{commit}}"],
                                  capture_output=True, text=True, check=True).stdout.strip()
        except (OSError, subprocess.CalledProcessError):
            return ""

    def read(self, rel):
        """Bytes of `rel`, or None when the tree has no such file."""
        if self.ref is None:
            p = self.root / rel
            return p.read_bytes() if p.is_file() else None
        r = subprocess.run(["git", "-C", str(self.root), "show", f"{self.ref}:{rel}"], capture_output=True)
        return r.stdout if r.returncode == 0 else None

    def symbols_dir(self):
        """A folder holding the tree's sigdb/symbols (a temporary export for a commit)."""
        if self.ref is None:
            return self.root / "sigdb" / "symbols"
        if self._tmp is None:
            self._tmp = tempfile.TemporaryDirectory(prefix="kiln-pack-")
            arc = subprocess.run(["git", "-C", str(self.root), "archive", self.ref, "sigdb/symbols"], capture_output=True)
            if arc.returncode != 0:
                raise PackError(f"{self.ref}: git archive sigdb/symbols failed: {arc.stderr.decode(errors='replace').strip()}")
            import tarfile
            with tarfile.open(fileobj=io.BytesIO(arc.stdout)) as t:
                for m in t.getmembers():
                    if not (m.isfile() or m.isdir()) or m.name.startswith("/") or ".." in Path(m.name).parts:
                        raise PackError(f"{self.ref}: unexpected archive member {m.name}")
                t.extractall(self._tmp.name)
        return Path(self._tmp.name) / "sigdb" / "symbols"

    def definitions(self, side):
        """<side>.json + its composed .d set, merged as the core loads them (sides.py merged)."""
        d = self.symbols_dir() / f"{side}.json"
        if not d.is_file():
            raise PackError(f"{self.label()}: no sigdb/symbols/{side}.json")
        return merged(d)


# ---------------------------------------------------------------- the definitions overlay

def core_view(section, entry):
    """The part of a definition the core reads (CORE_KEYS); the rest is text for people."""
    if section in DESCRIPTOR_SECTIONS or not isinstance(entry, dict):
        return entry
    out = {k: entry[k] for k in CORE_KEYS[section] if k in entry}
    if section == "symbols" and isinstance(out.get("find"), list):
        out["find"] = [{k: f[k] for k in FIND_KEYS if k in f} if isinstance(f, dict) else f for f in out["find"]]
    if section == "features" and isinstance(out.get("qualification"), dict):
        q = out["qualification"]
        keep = {}
        if "builds" in q:
            keep["builds"] = [{k: b[k] for k in ("exe_sha256", "steam_build", "constants") if k in b}
                              if isinstance(b, dict) else b for b in q["builds"]]
        elif "exe_sha256" in q:
            keep = {k: q[k] for k in ("exe_sha256", "steam_build") if k in q}
        out["qualification"] = keep
    return out


def change_kind(section, old, new):
    """How a definition the pack's tree changed differs, as the core sees it: 'text' (nothing the core reads),
    'strategies' (the same strategies, more appended), 'qualification' (a feature's measured builds, more appended),
    or 'changed' (anything else: a reviewer reads it)."""
    a, b = core_view(section, old), core_view(section, new)
    if a == b:
        return "text"
    if section == "symbols" and isinstance(a, dict) and isinstance(b, dict):
        fa, fb = a.get("find", []), b.get("find", [])
        if ({k: v for k, v in a.items() if k != "find"} == {k: v for k, v in b.items() if k != "find"} and
                isinstance(fa, list) and isinstance(fb, list) and len(fb) > len(fa) and fb[:len(fa)] == fa):
            return "strategies"
    if section == "features" and isinstance(a, dict) and isinstance(b, dict):
        qa, qb = a.get("qualification", {}), b.get("qualification", {})
        if ({k: v for k, v in a.items() if k != "qualification"} == {k: v for k, v in b.items() if k != "qualification"}
                and isinstance(qa.get("builds", []), list) and isinstance(qb.get("builds"), list)):
            ba, bb = qa.get("builds", [qa] if qa else []), qb["builds"]
            if len(bb) > len(ba) and all(x in bb for x in ba):
                return "qualification"
    return "changed"


def make_overlay(base, tree, side):
    """(overlay doc or None, summary) of `tree`'s merged definitions over `base`'s, for `side`. base + overlay gives
    what the core reads of tree (text-only changes are left out). Names `tree` dropped go to "remove"."""
    doc = {"format": 1, "overlay": 1, "side": side,
           "comment": "Kiln build pack: definitions over the release's (docs/kiln/build-packs.md)"}
    summary = {}
    remove = {}
    for section in SECTIONS + DESCRIPTOR_SECTIONS:
        b, t = base.get(section, {}) or {}, tree.get(section, {}) or {}
        kinds = {}
        out = {}
        for name in sorted(t):
            if name not in b:
                kind = "new"
            else:
                kind = change_kind(section, b[name], t[name])
                if kind == "text":
                    continue
            out[name] = copy.deepcopy(t[name])
            kinds[kind] = kinds.get(kind, 0) + 1
        gone = sorted(set(b) - set(t))
        if gone:
            remove[section] = gone
            kinds["removed"] = len(gone)
        if out:
            doc[section] = out
        if kinds:
            summary[section] = dict(sorted(kinds.items()))
    if remove:
        doc["remove"] = remove
    if not summary:
        return None, {}
    return doc, summary


def overlay_changed_names(base, tree):
    """{section: [names]} whose change kind is 'changed' (what a reviewer must read before publishing)."""
    out = {}
    for section in SECTIONS + DESCRIPTOR_SECTIONS:
        b, t = base.get(section, {}) or {}, tree.get(section, {}) or {}
        names = [n for n in sorted(t) if n in b and change_kind(section, b[n], t[n]) == "changed"]
        if names:
            out[section] = names
    return out


def apply_overlay(base, over):
    """base merged definitions + an overlay doc -> merged definitions (what the core loads with the pack active)."""
    out = copy.deepcopy(base)
    for section in SECTIONS + DESCRIPTOR_SECTIONS:
        dst = out.setdefault(section, {})
        for k, v in (over.get(section) or {}).items():
            dst[k] = copy.deepcopy(v)
        for k in (over.get("remove") or {}).get(section, []):
            dst.pop(k, None)
    return out


# ---------------------------------------------------------------- building

def canonical(doc):
    """The bytes a pack stores for a JSON document it writes itself (its manifest, an overlay, an entry)."""
    return (json.dumps(doc, indent=2, ensure_ascii=False) + "\n").encode("utf-8")


def sha256(b):
    return hashlib.sha256(b).hexdigest()


def now_utc():
    epoch = os.environ.get("SOURCE_DATE_EPOCH")
    t = datetime.datetime.fromtimestamp(int(epoch), datetime.timezone.utc) if epoch else datetime.datetime.now(datetime.timezone.utc)
    return t.strftime("%Y-%m-%dT%H:%M:%SZ")


def default_id(kiln_min, builds, created):
    steam = "-".join(str(b["steam_build"]) if b.get("steam_build") else b["sha256"][:12]
                     for b in sorted(builds, key=lambda b: (b["side"], b["sha256"])))
    stamp = created.replace("-", "").replace(":", "")
    return f"{kiln_min}_{steam}_{stamp}"


def find_side(tree, sha):
    sides = [s for s in SIDES if tree.read(PARTS["record"].format(side=s, sha=sha)) is not None]
    if len(sides) != 1:
        raise PackError(f"exe {sha}: {'no build record' if not sides else 'a record on both sides'} in {tree.label()}; "
                        "name it as <side>:<sha256>")
    return sides[0]


def parse_exe(spec, tree):
    side, colon, sha = spec.rpartition(":")
    sha = sha.lower()
    if not SHA.fullmatch(sha):
        raise PackError(f"--exe {spec}: not [server:|client:]<exe sha256>")
    if colon and side not in SIDES:
        raise PackError(f"--exe {spec}: side {side!r} is not server or client")
    return (side if colon else find_side(tree, sha)), sha


def zip_bytes(files):
    """A deterministic zip of {path: bytes} (sorted, fixed times and modes, deflate level 9)."""
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        for path in sorted(files):
            info = zipfile.ZipInfo(path, date_time=ZIP_TIME)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.create_system = 3
            info.external_attr = (0o100644 << 16)
            z.writestr(info, files[path], compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
    return buf.getvalue()


def build(tree, exes, kiln_min, kiln_max, base=None, created=None, pack_id=None, inert=True, log=print):
    """(id, zip bytes, entry dict, manifest dict) of a pack for `exes` [(side, sha)] from `tree`."""
    if not exes:
        raise PackError("no --exe: a pack covers one or more game exes")
    if len({sha for _s, sha in exes}) != len(exes):
        raise PackError("an exe is named twice")
    semver_key(kiln_min), semver_key(kiln_max)
    if semver_key(kiln_min) > semver_key(kiln_max):
        raise PackError(f"--kiln-min {kiln_min} is above --kiln-max {kiln_max}")
    created = created or now_utc()
    if not CREATED.fullmatch(created):
        raise PackError(f"--created {created}: not YYYY-MM-DDTHH:MM:SSZ (UTC)")
    files, entries, builds = {}, [], []

    def add(part, path, data, side, sha=None, build=None):
        files[path] = data
        e = {"path": path, "part": part, "side": side, "sha256": sha256(data), "size": len(data)}
        if sha:
            e["exe"] = sha
        if build:
            e["steam_build"] = build
        entries.append(e)

    for side, sha in sorted(exes):
        rel = PARTS["record"].format(side=side, sha=sha)
        raw = tree.read(rel)
        if raw is None:
            raise PackError(f"{tree.label()} has no {rel}")
        rec = json.loads(raw)
        if rec.get("sha256") != sha or rec.get("side", side) != side:
            raise PackError(f"{rel} names another exe or side")
        if rec.get("record") != 2:
            raise PackError(f"{rel} is not a format-2 record (tools/sigport/build_record.py --refresh)")
        steam = rec.get("steam_build")
        b = {"side": side, "sha256": sha, "verified": rec.get("verified") is True}
        if isinstance(steam, int):
            b["steam_build"] = steam
        if isinstance(rec.get("svn"), int):
            b["svn"] = rec["svn"]
        builds.append(b)
        if not b["verified"]:
            log(f"warning: {rel} is not verified: the pack carries its holds and qualifications, the game asks as before")
        add("record", rel, raw, side, sha=sha)
        for part in ("regmap",) + (INERT if inert else ()):
            p = PARTS[part].format(side=side, sha=sha)
            data = tree.read(p)
            if data is not None:
                add(part, p, data, side, sha=sha)
        if isinstance(steam, int):
            p = PARTS["engine"].format(side=side, build=steam)
            data = tree.read(p)
            if data is not None:
                prof = json.loads(data)
                had = base.read(p) if base is not None else None
                if (prof.get("image") or {}).get("sha256") != sha:
                    log(f"warning: {p} is the profile of another exe; left out")
                elif had == data:
                    log(f"{p}: the base ships it already, byte for byte; left out")
                else:
                    if had is not None and ((json.loads(had).get("image") or {}).get("sha256") == sha):
                        log(f"warning: {p}: the base ships another profile of this exe; where Kiln has its own, the "
                            "installer keeps the pack's kept aside (a pack never adds a second profile of an exe)")
                    add("engine", p, data, side, sha=sha, build=steam)
    overlay = {}
    changed = {}
    if base is not None:
        for side in sorted({s for s, _ in exes}):
            b, t = base.definitions(side), tree.definitions(side)
            doc, summary = make_overlay(b, t, side)
            bad = measured_problems(b, t, [sha for s, sha in exes if s == side])
            if bad:
                raise PackError(f"{side} definitions: " + "; ".join(bad))
            if doc is not None:
                problems = overlay_problems(doc, side)
                if problems:
                    raise PackError(f"the {side} overlay would not load: " + "; ".join(problems))
                add("overlay", OVERLAY.format(side=side), canonical(doc), side)
                overlay[side] = summary
                c = overlay_changed_names(b, t)
                if c:
                    changed[side] = c
    for e in entries:
        if e["size"] > MAX_FILE:
            raise PackError(f"{e['path']}: {e['size']} bytes, over the {MAX_FILE}-byte bound of one file")
    entries.sort(key=lambda e: e["path"])
    pack_id = pack_id or default_id(kiln_min, builds, created)
    if not ID.fullmatch(pack_id):
        raise PackError(f"--id {pack_id}: 1 to 96 bytes of A-Z a-z 0-9 . _ - (a letter or digit first)")
    present = {e["part"] for e in entries}
    manifest = {
        "format": FORMAT,
        "id": pack_id,
        "created": created,
        "kiln": {"min": kiln_min, "max": kiln_max},
        "source": {"tree": tree.commit() or str(tree.root), **({"base": base.commit() or str(base.root)} if base else {})},
        "builds": sorted(builds, key=lambda b: (b["side"], b["sha256"])),
        "parts": {p: p in present for p in ("record", "overlay", "regmap", "engine") + INERT},
        "overlay": overlay,
        "files": entries,
    }
    if changed:
        manifest["review"] = changed
    files[MANIFEST] = canonical(manifest)
    if sum(len(v) for v in files.values()) > MAX_PACK:
        raise PackError(f"the pack is over {MAX_PACK} bytes unpacked")
    data = zip_bytes(files)
    entry = {
        "id": pack_id,
        "file": f"{pack_id}.zip",
        "sha256": sha256(data),
        "size": len(data),
        "manifest_sha256": sha256(files[MANIFEST]),
        "created": created,
        "kiln": manifest["kiln"],
        "builds": [{k: b[k] for k in ("side", "sha256", "steam_build") if k in b} for b in manifest["builds"]],
        "withdrawn": False,
    }
    return pack_id, data, entry, manifest


# ---------------------------------------------------------------- validating

def record_problems(rec, side, sha):
    """The core's own rules for a record's identity, verified bit, holds and qualified (config.cpp)."""
    out = []
    if not isinstance(rec, dict):
        return ["not a JSON object"]
    if rec.get("sha256") != sha:
        out.append(f"sha256 is {rec.get('sha256')!r}, not the exe {sha}")
    if "side" in rec and rec["side"] != side:
        out.append(f"side is {rec['side']!r}, not {side}")
    if rec.get("record") != 2:
        out.append("not a format-2 record")
    if not isinstance(rec.get("verified"), bool):
        out.append("verified is not true or false")
    holds = rec.get("holds", [])
    if not isinstance(holds, list):
        out.append("holds is not a list")
    else:
        seen = set()
        for i, h in enumerate(holds):
            kinds = [k for k in ("feature", "capability") if isinstance(h, dict) and k in h]
            if len(kinds) != 1 or not isinstance(h[kinds[0]], str) or not h[kinds[0]]:
                out.append(f"holds[{i}] names not exactly one feature or capability")
                continue
            if not isinstance(h.get("reason"), str) or not h["reason"].strip():
                out.append(f"holds[{i}] ({h[kinds[0]]}) gives no reason")
            if h[kinds[0]] in seen:
                out.append(f"holds[{i}] holds {h[kinds[0]]} twice")
            seen.add(h[kinds[0]])
    q = rec.get("qualified", {})
    if not isinstance(q, dict):
        out.append("qualified is not an object")
    else:
        for name, e in q.items():
            if not QUAL_NAME.fullmatch(name):
                out.append(f"qualified {name!r}: not a qualification name")
            elif not isinstance(e, dict) or e.get("level") not in LEVELS:
                out.append(f"qualified {name}: no level static, lab or seen")
            elif "with" in e and not (isinstance(e["with"], list) and
                                       all(isinstance(v, str) and QUAL_VALUE.fullmatch(v) for v in e["with"])):
                out.append(f"qualified {name}: with is not a list of values")
    return out


PROVEN_BY = ("lab", "mirror", "carry")


def regmap_problems(doc, side, sha):
    """A pack's regmap record (kiln.content regmap.cpp record_rank): of this exe, verified or not, proven by a lab, a
    client mirror or a carry (pr-b5), and never one that says it was marked on a server (markedLocally: a pack's was
    proven elsewhere; the core does not choose such a pack)."""
    out = []
    if doc.get("regmap") != 1 or doc.get("side") != side or doc.get("exeSha256") != sha:
        out.append(f"not the regmap record of {side} exe {sha[:12]}")
    if not isinstance(doc.get("verified"), bool):
        out.append("verified is not true or false")
    if "provenBy" in doc and doc["provenBy"] not in PROVEN_BY:
        out.append(f"provenBy {doc['provenBy']!r} is none of {', '.join(PROVEN_BY)}")
    if doc.get("verified") is True and "provenBy" not in doc:
        out.append("a verified record without provenBy (kilnctl regproof writes it)")
    if "markedLocally" in doc:
        out.append("markedLocally: a record marked on a server is that server's, never a pack's")
    return out


PATTERN_TOKEN = re.compile(r"\{[^}:]+:(?:d8|d16|d32|s32|rel32)\}|\?\?|\?|[0-9A-Fa-f]{2}")


def overlay_problems(doc, side):
    """Structure of an overlay (what sigdb.cpp's overlay load refuses)."""
    out = []
    if not isinstance(doc, dict) or doc.get("format") != 1 or doc.get("overlay") != 1:
        return ["not a definitions overlay (format 1, overlay 1)"]
    if doc.get("side") != side:
        out.append(f"side is {doc.get('side')!r}, not {side}")
    for section in SECTIONS + DESCRIPTOR_SECTIONS:
        sec = doc.get(section, {})
        if not isinstance(sec, dict):
            out.append(f"{section} is not an object")
            continue
        for name, e in sec.items():
            if section == "symbols":
                if not isinstance(e, dict) or (not isinstance(e.get("find"), list) and "sig" not in e):
                    out.append(f"symbol {name}: no find list")
                    continue
                for i, f in enumerate(e.get("find", [])):
                    pat = f.get("pattern") if isinstance(f, dict) else None
                    if not isinstance(pat, str) or not PATTERN_TOKEN.search(pat) or \
                            re.sub(r"\s+", "", PATTERN_TOKEN.sub("", pat)) != "":
                        out.append(f"symbol {name}: find[{i}] is not a byte pattern")
            elif section == "features":
                if not isinstance(e, dict) or not all(isinstance(e.get(k, []), list) for k in ("symbols", "constants")):
                    out.append(f"feature {name}: symbols and constants are not lists")
                    continue
                if "qualification" in e:
                    exes = qualification_exes(e["qualification"])
                    if not exes:
                        out.append(f"feature {name}: its qualification is not a list of measured builds")
                    elif len(set(exes)) != len(exes):
                        out.append(f"feature {name}: its qualification lists an exe twice")
            elif section == "constants":
                if not isinstance(e, dict):
                    out.append(f"constant {name}: not an object")
            elif not isinstance(e, dict):
                out.append(f"{section[:-1]} {name}: not an object")
    rem = doc.get("remove", {})
    if not isinstance(rem, dict) or not all(k in SECTIONS + DESCRIPTOR_SECTIONS and isinstance(v, list) and
                                            all(isinstance(n, str) for n in v) for k, v in rem.items()):
        out.append("remove is not {section: [names]}")
    return out


class _Twice(ValueError):
    pass


def _unique(pairs):
    """object_pairs_hook: a key given twice in one object is refused (JSON keeps the last; the core refuses a pack whose
    record, regmap record or overlay does that, and pr-q6's "a qualified name given twice qualifies nothing" must not
    become "the last one qualifies" through a pack)."""
    seen = set()
    for k, _v in pairs:
        if k in seen:
            raise _Twice(f"the key {k!r} is given twice in one object")
        seen.add(k)
    return dict(pairs)


def loads_unique(text):
    return json.loads(text, object_pairs_hook=_unique)


def qualification_exes(q):
    """The exe_sha256 of each measured build of a feature's qualification ([] when it does not read, as the core)."""
    builds = q.get("builds") if isinstance(q, dict) and "builds" in q else [q]
    if not isinstance(builds, list) or not all(isinstance(b, dict) and isinstance(b.get("exe_sha256"), str) and
                                               SHA.fullmatch(b["exe_sha256"]) for b in builds):
        return []
    return [b["exe_sha256"] for b in builds]


def measured_on(defn, exe):
    """{constant: value} a feature definition measured on `exe` (its qualification's entry), None when it lists no such
    entry (the last entry, as the core judges)."""
    q = defn.get("qualification") if isinstance(defn, dict) else None
    builds = (q.get("builds") if "builds" in q else [q]) if isinstance(q, dict) else []
    got = None
    for b in builds if isinstance(builds, list) else []:
        if isinstance(b, dict) and b.get("exe_sha256") == exe:
            got = dict(b.get("constants") or {})
    return got


def measured_problems(base, tree, exes):
    """pr-q6: a record never overrides a value the definition measured on the same exe. A pack's overlay must keep every
    value the base's definitions measured on the pack's exes (sigdb.cpp load_overlay refuses it otherwise)."""
    out = []
    bf, tf = base.get("features", {}) or {}, tree.get("features", {}) or {}
    for name in sorted(bf):
        for exe in exes:
            before = measured_on(bf[name], exe)
            if before is not None and measured_on(tf.get(name), exe) != before:
                out.append(f"feature {name}: the tree changes or drops the values the release's definition measured on "
                           f"exe {exe[:12]}")
    return out


def json_doc(data, path, problems):
    if data[:2] in (b"MZ", b"\x7fE", b"#!") or b"\x00" in data:
        problems.append(f"{path}: not text (an executable or binary file)")
        return None
    try:
        return loads_unique(data.decode("utf-8"))
    except _Twice as e:
        problems.append(f"{path}: {e}")
        return None
    except (UnicodeDecodeError, ValueError) as e:
        problems.append(f"{path}: not UTF-8 JSON ({e})")
        return None


def read_zip(data):
    """{path: bytes} of a pack's zip, refusing what an install must refuse. Raises PackError."""
    try:
        z = zipfile.ZipFile(io.BytesIO(data))
    except zipfile.BadZipFile as e:
        raise PackError(f"not a zip: {e}")
    files, total = {}, 0
    infos = z.infolist()
    if len(infos) > MAX_FILES:
        raise PackError(f"{len(infos)} entries, over {MAX_FILES}")
    for info in infos:
        name = info.filename
        if not PATH.fullmatch(name):
            raise PackError(f"{name}: no path a pack may hold")
        if name in files:
            raise PackError(f"{name}: twice in the zip")
        if info.flag_bits & 0x1:
            raise PackError(f"{name}: encrypted")
        if info.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
            raise PackError(f"{name}: compression {info.compress_type} (stored or deflate only)")
        mode = info.external_attr >> 16
        if mode and (mode & 0o170000) not in (0, 0o100000):
            raise PackError(f"{name}: not a regular file (a link or a device)")
        if info.file_size > MAX_FILE:
            raise PackError(f"{name}: {info.file_size} bytes, over {MAX_FILE}")
        total += info.file_size
        if total > MAX_PACK:
            raise PackError(f"over {MAX_PACK} bytes unpacked")
        b = z.read(info)
        if len(b) != info.file_size:
            raise PackError(f"{name}: the size it unpacks to is not the size it declares")
        files[name] = b
    return files


EXE = {"server": "enshrouded_server.exe", "client": "enshrouded.exe"}


def engine_problems(doc, side):
    """an engine profile as kiln.engine's catalog (native/services/engine/profiles.cpp) and ShroudForge's match it to the
    running exe: its identity is read first, and a profile of this exe that does not read holds the whole catalog"""
    out = []
    pid = doc.get("id")
    if not isinstance(pid, str) or not pid:
        out.append("the profile has no id")
    elif pid.startswith("beta_"):
        out.append("a beta profile (the catalogs skip those)")
    if doc.get("target") != EXE.get(side):
        out.append(f"target is not {EXE.get(side, 'the exe of side ' + str(side))}")
    img = doc.get("image") if isinstance(doc.get("image"), dict) else {}
    for k in ("timestamp", "size"):
        v = img.get(k)
        if isinstance(v, bool) or not isinstance(v, int) or not 0 <= v <= 0xFFFFFFFF:
            out.append(f"image.{k} is not a 32-bit count")
    return out


def validate(data, entry=None, kiln=None):
    """[problem] of a pack's zip bytes (and of its index entry, and for a running Kiln version)."""
    problems = []
    try:
        files = read_zip(data)
    except PackError as e:
        return [str(e)]
    if MANIFEST not in files:
        return [f"no {MANIFEST}"]
    m = json_doc(files[MANIFEST], MANIFEST, problems)
    if not isinstance(m, dict):
        return problems or [f"{MANIFEST} is not an object"]
    if m.get("format") != FORMAT:
        problems.append(f"{MANIFEST}: format {m.get('format')!r} is not {FORMAT}")
    if not isinstance(m.get("id"), str) or not ID.fullmatch(m["id"]):
        problems.append(f"{MANIFEST}: id {m.get('id')!r} is not 1 to 96 bytes of A-Z a-z 0-9 . _ -")
    if not isinstance(m.get("created"), str) or not CREATED.fullmatch(m["created"]):
        problems.append(f"{MANIFEST}: created {m.get('created')!r} is not YYYY-MM-DDTHH:MM:SSZ")
    k = m.get("kiln") if isinstance(m.get("kiln"), dict) else {}
    try:
        if semver_key(k.get("min")) > semver_key(k.get("max")):
            problems.append(f"{MANIFEST}: kiln.min {k.get('min')} is above kiln.max {k.get('max')}")
        elif kiln and not in_range(kiln, k["min"], k["max"]):
            problems.append(f"Kiln {kiln} is outside the pack's range {k['min']} .. {k['max']}")
    except PackError as e:
        problems.append(f"{MANIFEST}: kiln: {e}")
    builds = m.get("builds")
    if not isinstance(builds, list) or not builds:
        problems.append(f"{MANIFEST}: builds is not a non-empty list")
        builds = []
    listed = {}
    for e in m.get("files", []) if isinstance(m.get("files"), list) else []:
        p = e.get("path") if isinstance(e, dict) else None
        if not isinstance(p, str) or p in listed or p == MANIFEST:
            problems.append(f"{MANIFEST}: a files entry with no path, the manifest's, or one listed twice ({p!r})")
            continue
        listed[p] = e
    if not isinstance(m.get("files"), list):
        problems.append(f"{MANIFEST}: files is not a list")
    for p in sorted(set(files) - {MANIFEST} - set(listed)):
        problems.append(f"{p}: in the zip, not in the manifest")
    for p, e in sorted(listed.items()):
        if p not in files:
            problems.append(f"{p}: in the manifest, not in the zip")
            continue
        if e.get("sha256") != sha256(files[p]) or e.get("size") != len(files[p]):
            problems.append(f"{p}: sha256 or size is not the manifest's")
    docs = {p: json_doc(files[p], p, problems) for p in sorted(listed) if p in files}
    seen = set()
    for b in builds:
        side, sha = (b.get("side"), b.get("sha256")) if isinstance(b, dict) else (None, None)
        if side not in SIDES or not isinstance(sha, str) or not SHA.fullmatch(sha):
            problems.append(f"{MANIFEST}: a build {b!r} without a side and an exe sha256")
            continue
        if sha in seen:
            problems.append(f"{MANIFEST}: exe {sha} named twice")
        seen.add(sha)
        rel = PARTS["record"].format(side=side, sha=sha)
        if rel not in docs:
            problems.append(f"{rel}: the build's record is missing")
            continue
        problems += [f"{rel}: {p}" for p in record_problems(docs[rel], side, sha)]
        if docs[rel] is not None and isinstance(docs[rel], dict) and bool(docs[rel].get("verified")) != b.get("verified"):
            problems.append(f"{MANIFEST}: build {sha[:12]} verified is not its record's")
    profiled = {}
    for p, doc in docs.items():
        if doc is None or not isinstance(doc, dict):
            continue
        e = listed[p]
        parts = p.split("/")
        side = parts[-2] if parts[0] != "sigdb" or parts[1] != "overlay" else parts[-1][:-5]
        if side not in {b.get("side") for b in builds if isinstance(b, dict)}:
            problems.append(f"{p}: no build of the pack is on side {side}")
        if e.get("part") == "overlay" or parts[:2] == ["sigdb", "overlay"]:
            problems += [f"{p}: {x}" for x in overlay_problems(doc, side)]
        elif parts[0] == "regmap":
            problems += [f"{p}: {x}" for x in regmap_problems(doc, side, parts[-1][:-5])]
        elif parts[:2] == ["sigdb", "engine"]:
            img = doc.get("image") if isinstance(doc.get("image"), dict) else {}
            if img.get("sha256") not in seen or e.get("exe") != img.get("sha256"):
                problems.append(f"{p}: the profile's image.sha256 is no exe of the pack")
            problems += [f"{p}: {x}" for x in engine_problems(doc, side)]
            if img.get("sha256") in profiled:
                problems.append(f"{p}: two engine profiles of exe {str(img.get('sha256'))[:12]} ({profiled[img.get('sha256')]} and this)")
            profiled.setdefault(img.get("sha256"), p)
        elif parts[1] in INERT:
            if doc.get("exe_sha256") != parts[-1][:-5] or doc.get("side") != side:
                problems.append(f"{p}: names another exe or side")
        if parts[-1][:-5] not in seen and SHA.fullmatch(parts[-1][:-5]):
            problems.append(f"{p}: exe {parts[-1][:12]} is no build of the pack")
    if entry is not None:
        problems += entry_problems(entry)
        if entry.get("sha256") != sha256(data) or entry.get("size") != len(data):
            problems.append("entry: sha256 or size is not the zip's")
        if entry.get("manifest_sha256") != sha256(files[MANIFEST]):
            problems.append("entry: manifest_sha256 is not the manifest's")
        if entry.get("id") != m.get("id") or entry.get("kiln") != m.get("kiln") or entry.get("created") != m.get("created"):
            problems.append("entry: id, kiln or created is not the manifest's")
        want = sorted((b.get("side"), b.get("sha256")) for b in builds if isinstance(b, dict))
        got = sorted((b.get("side"), b.get("sha256")) for b in entry.get("builds", []) if isinstance(b, dict))
        if want != got:
            problems.append("entry: builds are not the manifest's")
    return problems


# ---------------------------------------------------------------- the index

INDEX_KEYS = ("id", "file", "sha256", "size", "manifest_sha256", "created", "kiln", "builds", "withdrawn", "reason")


def entry_problems(e):
    out = []
    if not isinstance(e, dict):
        return ["an entry that is not an object"]
    tag = f"entry {e.get('id')!r}"
    out += [f"{tag}: unknown key {k}" for k in sorted(set(e) - set(INDEX_KEYS))]
    if not isinstance(e.get("id"), str) or not ID.fullmatch(e["id"]):
        out.append(f"{tag}: id is not 1 to 96 bytes of A-Z a-z 0-9 . _ -")
    if e.get("file") != f"{e.get('id')}.zip":
        out.append(f"{tag}: file is not <id>.zip")
    for k in ("sha256", "manifest_sha256"):
        if not isinstance(e.get(k), str) or not SHA.fullmatch(e[k]):
            out.append(f"{tag}: {k} is not a sha256")
    if not isinstance(e.get("size"), int) or not 0 < e["size"] <= MAX_PACK:
        out.append(f"{tag}: size is not 1 .. {MAX_PACK}")
    if not isinstance(e.get("created"), str) or not CREATED.fullmatch(e["created"]):
        out.append(f"{tag}: created is not YYYY-MM-DDTHH:MM:SSZ")
    k = e.get("kiln") if isinstance(e.get("kiln"), dict) else {}
    try:
        if semver_key(k.get("min")) > semver_key(k.get("max")):
            out.append(f"{tag}: kiln.min is above kiln.max")
    except PackError as x:
        out.append(f"{tag}: kiln: {x}")
    b = e.get("builds")
    if not isinstance(b, list) or not b or not all(isinstance(x, dict) and x.get("side") in SIDES and
                                                    isinstance(x.get("sha256"), str) and SHA.fullmatch(x["sha256"])
                                                    for x in b):
        out.append(f"{tag}: builds is not a list of {{side, sha256}}")
    if not isinstance(e.get("withdrawn"), bool):
        out.append(f"{tag}: withdrawn is not true or false")
    elif e["withdrawn"] and not (isinstance(e.get("reason"), str) and e["reason"].strip()):
        out.append(f"{tag}: withdrawn without a reason (players read it)")
    return out


def load_index(path):
    p = Path(path)
    if not p.exists():
        return {"format": FORMAT, "updated": now_utc(), "packs": []}
    doc = json.loads(p.read_text(encoding="utf-8"))
    if not isinstance(doc, dict) or doc.get("format") != FORMAT or not isinstance(doc.get("packs"), list):
        raise PackError(f"{path}: not a pack index (format {FORMAT}, packs [])")
    return doc


def index_problems(doc, packs_dir=None):
    out = []
    if not isinstance(doc, dict) or doc.get("format") != FORMAT or not isinstance(doc.get("packs"), list):
        return [f"not a pack index (format {FORMAT}, packs [])"]
    if not isinstance(doc.get("updated"), str) or not CREATED.fullmatch(doc["updated"]):
        out.append("updated is not YYYY-MM-DDTHH:MM:SSZ")
    ids = set()
    for e in doc["packs"]:
        out += entry_problems(e)
        if isinstance(e, dict):
            if e.get("id") in ids:
                out.append(f"entry {e.get('id')!r}: listed twice")
            ids.add(e.get("id"))
            if packs_dir is not None and not e.get("withdrawn"):
                f = Path(packs_dir) / str(e.get("file"))
                if not f.is_file():
                    out.append(f"entry {e.get('id')!r}: {f} is missing")
                else:
                    out += [f"{f.name}: {p}" for p in validate(f.read_bytes(), entry=e)]
    return out


def write_index(path, doc):
    doc["updated"] = now_utc()
    tmp = Path(str(path) + ".tmp")
    tmp.write_bytes(canonical(doc))
    os.replace(tmp, path)


# ---------------------------------------------------------------- command line

def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build", help="build a pack from a repository tree")
    b.add_argument("--exe", action="append", default=[], help="[server:|client:]<exe sha256> (repeat)")
    b.add_argument("--repo", default=str(REPO), help="the repository (default: this one)")
    b.add_argument("--ref", help="read the tree at this commit (default: the working tree)")
    b.add_argument("--base", help="the commit of the release the pack is for: the overlay is the tree's definitions over its")
    b.add_argument("--kiln-min", required=True)
    b.add_argument("--kiln-max", required=True)
    b.add_argument("--created", help="YYYY-MM-DDTHH:MM:SSZ (default: now, or SOURCE_DATE_EPOCH)")
    b.add_argument("--id")
    b.add_argument("--no-inert", action="store_true", help="leave out the type dump, alias table and program catalog")
    b.add_argument("--out", required=True)
    v = sub.add_parser("validate", help="the static check of a pack")
    v.add_argument("pack")
    v.add_argument("--entry", help="its index entry (<id>.entry.json, or an index.json holding it)")
    v.add_argument("--kiln", help="a running Kiln version the pack must accept")
    ix = sub.add_parser("index", help="the pack index")
    isub = ix.add_subparsers(dest="icmd", required=True)
    ia = isub.add_parser("add")
    ia.add_argument("index")
    ia.add_argument("entries", nargs="+")
    iw = isub.add_parser("withdraw")
    iw.add_argument("index")
    iw.add_argument("id")
    iw.add_argument("--reason", required=True)
    ic = isub.add_parser("check")
    ic.add_argument("index")
    ic.add_argument("--packs", help="the folder of the pack zips (each listed, not withdrawn pack is validated)")
    a = ap.parse_args(argv)
    try:
        if a.cmd == "build":
            tree = Tree(a.repo, a.ref)
            base = Tree(a.repo, a.base) if a.base else None
            exes = [parse_exe(s, tree) for s in a.exe]
            pack_id, data, entry, manifest = build(tree, exes, a.kiln_min, a.kiln_max, base=base, created=a.created,
                                                   pack_id=a.id, inert=not a.no_inert)
            problems = validate(data, entry=entry)
            if problems:
                for p in problems:
                    print(f"FAIL  {p}")
                return 1
            out = Path(a.out)
            out.mkdir(parents=True, exist_ok=True)
            (out / f"{pack_id}.zip").write_bytes(data)
            (out / f"{pack_id}.entry.json").write_bytes(canonical(entry))
            print(f"pack {pack_id}: {len(data)} bytes, sha256 {entry['sha256']}")
            for bl in manifest["builds"]:
                print(f"  {bl['side']} {bl['sha256'][:12]} steam build {bl.get('steam_build', '?')}"
                      f"{'' if bl['verified'] else ' (record NOT verified)'}")
            print("  parts: " + ", ".join(p for p, on in manifest["parts"].items() if on) +
                  ("; not carried: " + ", ".join(p for p, on in manifest["parts"].items() if not on)
                   if not all(manifest["parts"].values()) else ""))
            for side, s in manifest["overlay"].items():
                print(f"  overlay {side}: " + "; ".join(f"{sec} " + ", ".join(f"{n} {k}" for k, n in kinds.items())
                                                      for sec, kinds in s.items()))
            for side, c in manifest.get("review", {}).items():
                for sec, names in c.items():
                    print(f"  review {side} {sec} changed: {', '.join(names)}")
            return 0
        if a.cmd == "validate":
            data = Path(a.pack).read_bytes()
            entry = None
            if a.entry:
                doc = json.loads(Path(a.entry).read_text(encoding="utf-8"))
                if isinstance(doc, dict) and "packs" in doc:
                    m = json.loads(read_zip(data)[MANIFEST])
                    entry = next((e for e in doc["packs"] if isinstance(e, dict) and e.get("id") == m.get("id")), None)
                    if entry is None:
                        print(f"FAIL  the index {a.entry} has no entry {m.get('id')!r}")
                        return 1
                else:
                    entry = doc
            problems = validate(data, entry=entry, kiln=a.kiln)
            for p in problems:
                print(f"FAIL  {p}")
            print(f"{'ok' if not problems else 'FAIL'}: {a.pack}")
            return 1 if problems else 0
        if a.cmd == "index":
            if a.icmd == "check":
                problems = index_problems(load_index(a.index), a.packs)
                for p in problems:
                    print(f"FAIL  {p}")
                print(f"{'ok' if not problems else 'FAIL'}: {a.index}")
                return 1 if problems else 0
            doc = load_index(a.index)
            if a.icmd == "add":
                for f in a.entries:
                    e = json.loads(Path(f).read_text(encoding="utf-8"))
                    bad = entry_problems(e)
                    if bad:
                        raise PackError(f"{f}: " + "; ".join(bad))
                    if any(x.get("id") == e["id"] for x in doc["packs"]):
                        raise PackError(f"{f}: the index has a pack {e['id']} already (a pack is never replaced: build "
                                        "a new one, withdraw the old)")
                    doc["packs"].append(e)
                    print(f"added {e['id']}")
            elif a.icmd == "withdraw":
                hit = [x for x in doc["packs"] if x.get("id") == a.id]
                if not hit:
                    raise PackError(f"{a.index} has no pack {a.id}")
                if not a.reason.strip():
                    raise PackError("--reason is empty (players read it)")
                hit[0]["withdrawn"] = True
                hit[0]["reason"] = a.reason.strip()
                print(f"withdrawn {a.id}: {a.reason.strip()}")
            bad = index_problems(doc)
            if bad:
                raise PackError("; ".join(bad))
            write_index(a.index, doc)
            return 0
    except PackError as e:
        print(f"buildpack: {e}", file=sys.stderr)
        return 2
    return 2


if __name__ == "__main__":
    sys.exit(main())
