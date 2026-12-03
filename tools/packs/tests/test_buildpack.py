# SPDX-License-Identifier: MIT
"""buildpack tests: a pack built from a fixture tree (deterministic bytes, manifest, entry), the definitions overlay
(kinds, base + overlay = the tree as the core reads it), the static validator's refusals, the index, and a pack of the
repository's own newest builds.

    python3 -m unittest discover -s tools/packs/tests -v
"""
import copy
import io
import json
import sys
import tempfile
import unittest
import zipfile
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import buildpack as bp  # noqa: E402

SRV = "a" * 64
CLI = "b" * 64
OTHER = "c" * 64

BASE_SERVER = {
    "format": 1, "side": "server",
    "symbols": {
        "core/Step": {"find": [{"pattern": "40 55 53 E8 {core/Callee:rel32}"}]},
        "core/Gone": {"find": [{"pattern": "90 90"}]},
        "core/Text": {"comment": "old words", "find": [{"pattern": "CC CC"}]},
    },
    "constants": {"core/limit": {"value": 3}},
    "features": {
        "core.step": {"symbols": ["core/Step"]},
        "core.measured": {"symbols": ["core/Step"], "qualification": {"side": "server", "level": "static", "builds": [
            {"exe_sha256": OTHER, "steam_build": 1, "constants": {}}]}},
    },
}
SERVER_D = {"format": 1, "side": "server", "symbols": {"svc/Thing": {"find": [{"pattern": "11 22 ?? 33"}]}},
            "features": {"svc.thing": {"symbols": ["svc/Thing"]}}}
CLIENT = {"format": 1, "side": "client", "symbols": {"cl/Draw": {"find": [{"pattern": "AA BB"}]}},
          "features": {"cl.draw": {"symbols": ["cl/Draw"]}}}


def tree_after(base):
    """The tree a port makes of `base`: a strategy appended, a measured build added, a new name, a dropped name, a
    text-only edit and one real change."""
    t = copy.deepcopy(base)
    t["symbols"]["core/Step"]["find"].append({"pattern": "40 55 56 E8 {core/Callee:rel32}", "comment": "new shape"})
    t["features"]["core.measured"]["qualification"]["builds"].append({"exe_sha256": SRV, "steam_build": 2, "constants": {}})
    t["features"]["core.measured"]["qualification"]["runtime_requirement"] = "now names build 2 too"
    t["symbols"]["core/New"] = {"find": [{"pattern": "0F 0B"}]}
    del t["symbols"]["core/Gone"]
    t["symbols"]["core/Text"]["comment"] = "new words"
    t["constants"]["core/limit"] = {"value": 4}
    return t


def record(side, sha, verified=True, **extra):
    r = {"sha256": sha, "side": side, "record": 2, "codeview": "X-1", "pdb": "x.pdb", "steam_build": 2 if side == "server" else 3,
         "svn": 100, "verified": verified, "note": "fixture"}
    r.update(extra)
    return r


def engine_profile(side, sha, pid):
    return {"id": pid, "target": "enshrouded_server.exe" if side == "server" else "enshrouded.exe",
            "image": {"sha256": sha, "size": 4096, "timestamp": 1}}


def write_tree(root, server, client=CLIENT, with_parts=True):
    root = Path(root)
    sym = root / "sigdb" / "symbols"
    (sym / "server.d").mkdir(parents=True)
    (sym / "client.d").mkdir(parents=True)
    (sym / "server.json").write_text(json.dumps(server))
    (sym / "server.d" / "svc.json").write_text(json.dumps(SERVER_D))
    (sym / "client.json").write_text(json.dumps(client))
    for side, sha in (("server", SRV), ("client", CLI)):
        d = root / "sigdb" / "builds" / side
        d.mkdir(parents=True, exist_ok=True)
        holds = [{"feature": "svc.thing", "reason": "not re-checked on this build"}] if side == "server" else []
        rec = record(side, sha, **({"holds": holds} if holds else {}))
        if side == "server":
            rec["qualified"] = {"items.tool_wear_debit": {"level": "lab", "date": "2026-12-03", "evidence": "lab x"}}
        (d / f"{sha}.json").write_text(json.dumps(rec, indent=2) + "\n")
        if with_parts:
            for part in ("types", "typealias", "programs"):
                p = root / "sigdb" / part / side
                p.mkdir(parents=True, exist_ok=True)
                (p / f"{sha}.json").write_text(json.dumps({"schema": 1, "side": side, "exe_sha256": sha}))
            r = root / "regmap" / side
            r.mkdir(parents=True, exist_ok=True)
            (r / f"{sha}.json").write_text(json.dumps({"regmap": 1, "side": side, "exeSha256": sha, "verified": True,
                                                       "provenBy": "lab"}))
            e = root / "sigdb" / "engine" / side
            e.mkdir(parents=True, exist_ok=True)
            build = 2 if side == "server" else 3
            (e / f"{build}.json").write_text(json.dumps(engine_profile(side, sha, f"x-{build}")))
    return root


def quiet(fn, *a, **k):
    out, err = io.StringIO(), io.StringIO()
    with redirect_stdout(out), redirect_stderr(err):
        rc = fn(*a, **k)
    return rc, out.getvalue() + err.getvalue()


class Fixture(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        root = Path(self.tmp.name)
        self.base = bp.Tree(write_tree(root / "base", BASE_SERVER, with_parts=False))
        self.tree = bp.Tree(write_tree(root / "tree", tree_after(BASE_SERVER)))
        self.exes = [("server", SRV), ("client", CLI)]

    def tearDown(self):
        self.tmp.cleanup()

    def make(self, **kw):
        args = dict(base=self.base, created="2026-12-03T15:00:00Z", log=lambda *_: None)
        args.update(kw)
        return bp.build(self.tree, self.exes, "0.2.0-dev.32.14", "0.2.0-dev.32.14", **args)


class BuildTests(Fixture):
    def test_deterministic_bytes_and_entry(self):
        a = self.make()
        b = self.make()
        self.assertEqual(a[1], b[1], "the same tree and arguments give the same zip bytes")
        pack_id, data, entry, manifest = a
        self.assertEqual(pack_id, "0.2.0-dev.32.14_3-2_20261203T150000Z")
        self.assertEqual(entry["sha256"], bp.sha256(data))
        self.assertEqual(entry["size"], len(data))
        self.assertEqual(entry["file"], pack_id + ".zip")
        self.assertFalse(entry["withdrawn"])
        self.assertEqual(entry["kiln"], {"min": "0.2.0-dev.32.14", "max": "0.2.0-dev.32.14"})
        self.assertEqual(bp.validate(data, entry=entry), [])
        names = zipfile.ZipFile(io.BytesIO(data)).namelist()
        self.assertEqual(names, sorted(names))
        self.assertIn(f"sigdb/builds/server/{SRV}.json", names)
        self.assertIn("sigdb/overlay/server.json", names)
        self.assertNotIn("sigdb/overlay/client.json", names, "an unchanged side has no overlay")
        self.assertIn(f"regmap/client/{CLI}.json", names)
        self.assertIn("sigdb/engine/server/2.json", names)
        self.assertEqual(manifest["parts"], {"record": True, "overlay": True, "regmap": True, "engine": True,
                                             "types": True, "typealias": True, "programs": True})
        # a later created time is another pack (another id, other bytes)
        c = self.make(created="2026-12-03T16:00:00Z")
        self.assertNotEqual(c[0], pack_id)

    def test_record_holds_and_qualified_travel_as_they_are(self):
        _id, data, _e, _m = self.make()
        rec = json.loads(zipfile.ZipFile(io.BytesIO(data)).read(f"sigdb/builds/server/{SRV}.json"))
        self.assertEqual(rec["holds"][0]["feature"], "svc.thing")
        self.assertIn("items.tool_wear_debit", rec["qualified"])

    def test_without_inert_parts_and_without_base(self):
        _id, data, _e, m = self.make(inert=False, base=None)
        names = zipfile.ZipFile(io.BytesIO(data)).namelist()
        self.assertFalse(any("/types/" in n or "/typealias/" in n or "/programs/" in n for n in names))
        self.assertFalse(any("overlay" in n for n in names))
        self.assertFalse(m["parts"]["overlay"])
        self.assertEqual(bp.validate(data), [])

    def test_refusals(self):
        with self.assertRaises(bp.PackError):
            bp.build(self.tree, [], "0.2.0-dev.32.14", "0.2.0-dev.32.14")
        with self.assertRaises(bp.PackError):
            bp.build(self.tree, self.exes, "0.2.0-dev.32.15", "0.2.0-dev.32.14")
        with self.assertRaises(bp.PackError):
            bp.build(self.tree, [("server", OTHER)], "0.2.0-dev.32.14", "0.2.0-dev.32.14")
        with self.assertRaises(bp.PackError):
            bp.build(self.tree, self.exes, "0.2.0-dev.32.14+meta", "0.2.0-dev.32.14")
        with self.assertRaises(bp.PackError):
            self.make(pack_id="../evil")
        with self.assertRaises(bp.PackError):
            bp.parse_exe("server:" + "z" * 64, self.tree)
        self.assertEqual(bp.parse_exe(CLI, self.tree), ("client", CLI), "the side comes from the record")

    def test_engine_profile_of_another_exe_is_left_out(self):
        p = Path(self.tree.root) / "sigdb" / "engine" / "server" / "2.json"
        p.write_text(json.dumps({"id": "x", "image": {"sha256": OTHER}}))
        lines = []
        _id, data, _e, m = self.make(log=lines.append)
        self.assertFalse(m["parts"]["engine"] and "sigdb/engine/server/2.json" in
                         zipfile.ZipFile(io.BytesIO(data)).namelist())
        self.assertTrue(any("another exe" in x for x in lines))


class OverlayTests(Fixture):
    def test_kinds(self):
        b, t = self.base.definitions("server"), self.tree.definitions("server")
        doc, summary = bp.make_overlay(b, t, "server")
        self.assertEqual(summary["symbols"], {"new": 1, "removed": 1, "strategies": 1})
        self.assertEqual(summary["constants"], {"changed": 1})
        self.assertEqual(summary["features"], {"qualification": 1})
        self.assertNotIn("core/Text", doc["symbols"], "a text-only edit is not shipped")
        self.assertEqual(doc["remove"], {"symbols": ["core/Gone"]})
        self.assertEqual(bp.overlay_changed_names(b, t), {"constants": ["core/limit"]})
        self.assertEqual(bp.overlay_problems(doc, "server"), [])

    def test_base_plus_overlay_is_the_tree_as_the_core_reads_it(self):
        for side in ("server", "client"):
            b, t = self.base.definitions(side), self.tree.definitions(side)
            doc, _ = bp.make_overlay(b, t, side)
            got = bp.apply_overlay(b, doc) if doc else b
            for section in ("symbols", "constants", "features"):
                self.assertEqual(sorted(got.get(section, {})), sorted(t.get(section, {})), f"{side} {section}: names")
                for name in t.get(section, {}):
                    self.assertEqual(bp.core_view(section, got[section][name]), bp.core_view(section, t[section][name]),
                                     f"{side} {section} {name}")

    def test_overlay_problems(self):
        self.assertTrue(bp.overlay_problems({"format": 1}, "server"))
        bad = {"format": 1, "overlay": 1, "side": "server", "symbols": {"x": {"find": [{"pattern": "GG"}]}},
               "features": {"f": {"symbols": "x"}}, "remove": {"symbols": "x"}}
        p = bp.overlay_problems(bad, "server")
        self.assertTrue(any("byte pattern" in x for x in p) and any("feature f" in x for x in p) and
                        any("remove" in x for x in p), p)
        self.assertTrue(bp.overlay_problems({"format": 1, "overlay": 1, "side": "client"}, "server"))


class RulesTests(Fixture):
    """pr-q6 and pr-b5's rules hold through a pack (work-2e, 12-03)."""

    def test_measured_values_of_the_packs_exe_are_kept(self):
        # the base measured core.measured on the pack's server exe; a tree that changes or drops that measurement makes
        # no pack (the core would refuse its overlay: a record could then qualify the feature without the measurement)
        base = copy.deepcopy(BASE_SERVER)
        base["features"]["core.measured"]["qualification"]["builds"].append(
            {"exe_sha256": SRV, "steam_build": 2, "constants": {"core/limit": 3}})
        root = Path(self.tmp.name)
        b = bp.Tree(write_tree(root / "b2", base, with_parts=False))
        for change in ("value", "drop", "remove"):
            t = copy.deepcopy(base)
            if change == "value":
                t["features"]["core.measured"]["qualification"]["builds"][-1]["constants"]["core/limit"] = 4
            elif change == "drop":
                t["features"]["core.measured"]["qualification"]["builds"].pop()
            else:
                del t["features"]["core.measured"]
            tree = bp.Tree(write_tree(root / f"t-{change}", t))
            with self.assertRaisesRegex(bp.PackError, "measured on exe"):
                bp.build(tree, [("server", SRV)], "0.2.0-dev.32.14", "0.2.0-dev.32.14", base=b,
                         created="2026-12-03T15:00:00Z", log=lambda *_: None)
        # another exe's measurement may change (the pack is not for it)
        t = copy.deepcopy(base)
        t["features"]["core.measured"]["qualification"]["builds"][0]["constants"] = {"core/limit": 9}
        tree = bp.Tree(write_tree(root / "t-other", t))
        bp.build(tree, [("server", SRV)], "0.2.0-dev.32.14", "0.2.0-dev.32.14", base=b, created="2026-12-03T15:00:00Z",
                 log=lambda *_: None)

    def test_overlay_lists_an_exe_twice(self):
        doc = {"format": 1, "overlay": 1, "side": "server", "features": {"f": {"symbols": [], "qualification": {
            "builds": [{"exe_sha256": SRV}, {"exe_sha256": SRV}]}}}}
        self.assertTrue(any("exe twice" in x for x in bp.overlay_problems(doc, "server")))
        doc["features"]["f"]["qualification"] = {"builds": []}
        self.assertTrue(any("measured builds" in x for x in bp.overlay_problems(doc, "server")))

    def test_a_key_given_twice_anywhere(self):
        _id, data, _e, _m = self.make()
        rel = f"sigdb/builds/server/{SRV}.json"
        for text in ('{"sha256": "%s", "side": "server", "record": 2, "verified": true, "qualified": '
                     '{"a.b": {"level": "lab"}, "a.b": {"level": "seen"}}}' % SRV,
                     '{"sha256": "%s", "side": "server", "record": 2, "verified": true, "qualified": {}, "qualified": {}}' % SRV):
            p = bp.validate(rezip(data, lambda f: f.update({rel: text.encode()})))
            self.assertTrue(any("given twice" in x for x in p), p)

    def test_regmap_record_provenance(self):
        _id, data, _e, _m = self.make()
        rel = f"regmap/server/{SRV}.json"
        for extra, needle in (({"markedLocally": True}, "markedLocally"), ({"provenBy": "oracle"}, "provenBy"),
                              ({"provenBy": None}, "provenBy")):
            doc = {"regmap": 1, "side": "server", "exeSha256": SRV, "verified": True, "provenBy": "lab", **extra}
            if doc["provenBy"] is None:
                del doc["provenBy"]
            p = bp.validate(rezip(data, lambda f: f.update({rel: json.dumps(doc).encode()})))
            self.assertTrue(any(needle in x for x in p), p)
        doc = {"regmap": 1, "side": "server", "exeSha256": SRV, "verified": True, "provenBy": "carry"}
        p = bp.validate(rezip(data, lambda f: f.update({rel: json.dumps(doc).encode()})))
        self.assertFalse([x for x in p if "provenBy" in x or "markedLocally" in x], p)


def rezip(data, edit):
    """The pack's files through `edit(files)`, zipped again (as a tamperer or a broken tool would)."""
    files = {i.filename: zipfile.ZipFile(io.BytesIO(data)).read(i) for i in zipfile.ZipFile(io.BytesIO(data)).infolist()}
    edit(files)
    return bp.zip_bytes(files)


class EngineTests(Fixture):
    """engine profiles: what kiln.engine and ShroudForge read is what a pack carries (pr-b4's catalog rules)"""
    REL = "sigdb/engine/server/2.json"

    def refile(self, data, doc):
        def edit(f):
            f[self.REL] = bp.canonical(doc)
            m = json.loads(f["kiln-pack.json"])
            for e in m["files"]:
                if e["path"] == self.REL:
                    e["sha256"], e["size"] = bp.sha256(f[self.REL]), len(f[self.REL])
            f["kiln-pack.json"] = bp.canonical(m)
        return rezip(data, edit)

    def test_identity_as_the_catalog_reads_it(self):
        _id, data, _e, _m = self.make()
        self.assertEqual(bp.validate(data), [])
        for change, needle in ((dict(id="beta_x"), "beta"), (dict(id=""), "id"), (dict(target="enshrouded.exe"), "target"),
                               (dict(image={"sha256": SRV, "size": 4096}), "timestamp"),
                               (dict(image={"sha256": SRV, "size": 1 << 32, "timestamp": 1}), "size")):
            doc = engine_profile("server", SRV, "x-2")
            doc.update(change)
            p = bp.validate(self.refile(data, doc))
            self.assertTrue(any(needle in x and self.REL in x for x in p), f"{change}: {p}")

    def test_one_profile_per_exe(self):
        _id, data, _e, _m = self.make()
        extra = "sigdb/engine/server/7.json"

        def add(f):
            f[extra] = f[self.REL]
            m = json.loads(f["kiln-pack.json"])
            m["files"].append({**next(e for e in m["files"] if e["path"] == self.REL), "path": extra})
            f["kiln-pack.json"] = bp.canonical(m)
        p = bp.validate(rezip(data, add))
        self.assertTrue(any("two engine profiles" in x for x in p), p)

    def test_a_profile_the_base_ships_already(self):
        e = Path(self.base.root) / "sigdb" / "engine" / "server"
        e.mkdir(parents=True)
        (e / "2.json").write_bytes((Path(self.tree.root) / self.REL).read_bytes())
        lines = []
        _id, data, _e, m = self.make(log=lines.append)
        self.assertNotIn(self.REL, zipfile.ZipFile(io.BytesIO(data)).namelist(), "the base has it byte for byte: left out")
        self.assertTrue(any("ships it already" in x for x in lines), lines)
        (e / "2.json").write_text(json.dumps(engine_profile("server", SRV, "older")))
        lines = []
        _id, data, _e, m = self.make(log=lines.append)
        self.assertIn(self.REL, zipfile.ZipFile(io.BytesIO(data)).namelist())
        self.assertTrue(any("kept aside" in x for x in lines), lines)


class ValidateTests(Fixture):
    def setUp(self):
        super().setUp()
        self.pack_id, self.data, self.entry, self.manifest = self.make()

    def assertProblem(self, data, needle, **kw):
        p = bp.validate(data, **kw)
        self.assertTrue(any(needle in x for x in p), f"no problem with {needle!r} in {p}")

    def test_changed_file(self):
        rel = f"sigdb/builds/server/{SRV}.json"

        def edit(f):
            rec = json.loads(f[rel])
            rec["holds"] = []
            f[rel] = json.dumps(rec).encode()
        self.assertProblem(rezip(self.data, edit), "sha256 or size is not the manifest's")

    def test_extra_and_missing_files(self):
        self.assertProblem(rezip(self.data, lambda f: f.update({f"sigdb/types/server/{OTHER}.json": b"{}"})),
                           "not in the manifest")
        self.assertProblem(rezip(self.data, lambda f: f.pop(f"regmap/client/{CLI}.json")), "not in the zip")

    def test_paths_and_executables(self):
        for name in ("../kiln/services/x.json", "kiln/services/kiln-x.dll", "sigdb/builds/server/x.json",
                     "sigdb/symbols/server.json"):
            buf = io.BytesIO()
            with zipfile.ZipFile(buf, "w") as z:
                z.writestr("kiln-pack.json", "{}")
                z.writestr(name, "{}")
            self.assertProblem(buf.getvalue(), "no path a pack may hold")
        rel = f"sigdb/types/server/{SRV}.json"

        def mz(f):
            f[rel] = b"MZ\x90\x00"
            m = json.loads(f["kiln-pack.json"])
            for e in m["files"]:
                if e["path"] == rel:
                    e["sha256"], e["size"] = bp.sha256(f[rel]), len(f[rel])
            f["kiln-pack.json"] = bp.canonical(m)
        self.assertProblem(rezip(self.data, mz), "not text")

    def test_record_of_another_exe(self):
        rel = f"sigdb/builds/client/{CLI}.json"

        def other(f):
            rec = json.loads(f[rel])
            rec["sha256"] = OTHER
            f[rel] = bp.canonical(rec)
            m = json.loads(f["kiln-pack.json"])
            for e in m["files"]:
                if e["path"] == rel:
                    e["sha256"], e["size"] = bp.sha256(f[rel]), len(f[rel])
            f["kiln-pack.json"] = bp.canonical(m)
        self.assertProblem(rezip(self.data, other), "not the exe")

    def test_entry_and_version(self):
        e = dict(self.entry, sha256="0" * 64)
        self.assertProblem(self.data, "sha256 or size is not the zip's", entry=e)
        e = dict(self.entry, manifest_sha256="0" * 64)
        self.assertProblem(self.data, "manifest_sha256", entry=e)
        e = dict(self.entry, builds=[{"side": "server", "sha256": SRV}])
        self.assertProblem(self.data, "builds are not the manifest's", entry=e)
        self.assertProblem(self.data, "outside the pack's range", kiln="0.2.0-dev.32.13")
        self.assertProblem(self.data, "outside the pack's range", kiln="0.2.0-dev.32.15")
        self.assertEqual(bp.validate(self.data, kiln="0.2.0-dev.32.14"), [])

    def test_semver_order(self):
        order = ["0.2.0-dev", "0.2.0-dev.9", "0.2.0-dev.32.13", "0.2.0-dev.32.14", "0.2.0-dev.33", "0.2.0", "0.2.1"]
        self.assertEqual(sorted(order, key=bp.semver_key), order)
        self.assertTrue(bp.in_range("0.2.0-dev.32.14", "0.2.0-dev.32.14", "0.2.0-dev.32.14"))
        self.assertFalse(bp.in_range("0.2.0-dev", "0.2.0-dev.32.14", "0.2.0-dev.33"))

    def test_cli_build_validate_and_index(self):
        out = Path(self.tmp.name) / "out"
        rc, text = quiet(bp.main, ["build", "--repo", str(self.tree.root), "--exe", f"server:{SRV}", "--exe", CLI,
                                   "--kiln-min", "0.2.0-dev.32.14", "--kiln-max", "0.2.0-dev.32.14",
                                   "--created", "2026-12-03T15:00:00Z", "--out", str(out)])
        self.assertEqual(rc, 0, text)
        pid = "0.2.0-dev.32.14_3-2_20261203T150000Z"
        zip_, entry = out / f"{pid}.zip", out / f"{pid}.entry.json"
        self.assertEqual(quiet(bp.main, ["validate", str(zip_), "--entry", str(entry)])[0], 0)
        index = out / "index.json"
        self.assertEqual(quiet(bp.main, ["index", "add", str(index), str(entry)])[0], 0)
        rc, text = quiet(bp.main, ["index", "add", str(index), str(entry)])
        self.assertEqual(rc, 2, "a pack id is never added twice")
        self.assertIn("never replaced", text)
        self.assertEqual(quiet(bp.main, ["index", "check", str(index), "--packs", str(out)])[0], 0)
        self.assertEqual(quiet(bp.main, ["validate", str(zip_), "--entry", str(index)])[0], 0)
        self.assertEqual(quiet(bp.main, ["index", "withdraw", str(index), pid, "--reason", " "])[0], 2)
        self.assertEqual(quiet(bp.main, ["index", "withdraw", str(index), pid, "--reason",
                                         "it holds a wrong record; Kiln 0.2.0-dev.32.15 has the right one"])[0], 0)
        doc = json.loads(index.read_text())
        self.assertTrue(doc["packs"][0]["withdrawn"])
        self.assertIn("32.15", doc["packs"][0]["reason"])
        zip_.unlink()
        self.assertEqual(quiet(bp.main, ["index", "check", str(index), "--packs", str(out)])[0], 0,
                         "a withdrawn pack's file may be gone")

    def test_index_problems(self):
        doc = {"format": 1, "updated": "2026-12-03T15:00:00Z", "packs": [self.entry, dict(self.entry)]}
        self.assertTrue(any("listed twice" in p for p in bp.index_problems(doc)))
        doc["packs"] = [dict(self.entry, withdrawn=True)]
        self.assertTrue(any("without a reason" in p for p in bp.index_problems(doc)))
        doc["packs"] = [dict(self.entry, file="../x.zip")]
        self.assertTrue(any("file is not <id>.zip" in p for p in bp.index_problems(doc)))
        doc["packs"] = [dict(self.entry, extra=1)]
        self.assertTrue(any("unknown key extra" in p for p in bp.index_problems(doc)))
        self.assertTrue(bp.index_problems({"format": 2, "packs": []}))


class RepositoryTests(unittest.TestCase):
    def test_pack_of_the_newest_builds(self):
        """The repository's newest record of each side packs and validates; the tree over itself has no overlay."""
        tree = bp.Tree(bp.REPO)
        exes = []
        for side in bp.SIDES:
            recs = [json.loads(p.read_text()) for p in (bp.REPO / "sigdb" / "builds" / side).glob("*.json")]
            newest = max(recs, key=lambda r: r.get("steam_build") or 0)
            exes.append((side, newest["sha256"]))
        _id, data, entry, m = bp.build(tree, exes, "0.2.0-dev.32.14", "0.2.0-dev.32.14", base=tree,
                                       created="2026-12-03T15:00:00Z", log=lambda *_: None)
        self.assertEqual(bp.validate(data, entry=entry), [])
        self.assertFalse(m["parts"]["overlay"])
        self.assertTrue(all(b["verified"] for b in m["builds"]))
        self.assertLess(len(data), 4 << 20)


if __name__ == "__main__":
    unittest.main()
