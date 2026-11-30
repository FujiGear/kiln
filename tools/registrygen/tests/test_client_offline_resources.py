# SPDX-License-Identifier: MIT
"""client_offline_resources.py (client-only step 3): the copies the offline client proof writes, on a synthetic KFC4 game folder
(tools/kfc's own writer, no game files): only the client-local rows' resources, from the game's own archive (the `.bak` pair
a mod loader kept), with its identity and each copy's SHA-256; the game folder is only read.

    python3 -m unittest discover -s tools/registrygen/tests -p 'test_client_offline_resources.py'
"""
import hashlib
import json
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1] / "kfc" / "tests"))

import client_offline_resources as cbr  # noqa: E402
from test_kfc import build_kfc, zstd  # noqa: E402  (tools/kfc's synthetic KFC4 writer)
from test_regmap_check import SCHEMA, Tree  # noqa: E402

THING = 0x00C0FFEE
G1, G2 = "11111111-2222-4333-8444-555555555555", "66666666-7777-4888-8999-aaaaaaaaaaaa"
LOCAL = dict(SCHEMA, fields=dict(SCHEMA["fields"], three=dict(SCHEMA["fields"]["three"], side="client", joinedClient="localOnly")))
# client-only step 3 (F1): a client-local live row too (its resources are the same registry's; the harness decides what it proves)
LOCAL_LIVE = dict(LOCAL, fields=dict(LOCAL["fields"], on=dict(SCHEMA["fields"]["on"], side="client", joinedClient="localOnly")))


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


@unittest.skipIf(zstd is None, "no zstd in this Python")
class Copies(unittest.TestCase):
    def setUp(self):
        self.work = Path(tempfile.mkdtemp(prefix="client-offline-resources-"))
        self.addCleanup(shutil.rmtree, self.work, True)
        self.game = self.work / "game"
        self.game.mkdir()
        # the game's own archive, then a mod loader's patch of it that kept the originals as the .bak pair
        build_kfc(self.game, [(G1, THING, 0, b"the game's first thing"), (G2, THING, 0, b"the game's second thing")], [b"content"])
        (self.game / "test.kfc").rename(self.game / "test.kfc.bak")
        (self.game / "test.kfc_resources").rename(self.game / "test.kfc_resources.bak")
        build_kfc(self.game, [(G1, THING, 0, b"a mod's thing")], [b"content"])
        self.refl = self.work / "refl.json"
        self.refl.write_text(json.dumps({"exe_sha256": "cc" * 32, "types": [{"name": "keen::Thing", "hash": THING, "kind": 18, "size": 64}]}))

    def run_on(self, schema, out=None):
        t = Tree(schema=schema)
        self.addCleanup(t.close)
        out = out or self.work / "out"
        before = {p.name: p.read_bytes() for p in self.game.iterdir()}
        rc = cbr.main(["--root", str(t.root), "--archive", str(self.game), "--refl", str(self.refl), "--out", str(out)])
        self.assertEqual({p.name: p.read_bytes() for p in self.game.iterdir()}, before, "the game folder is only read")
        return rc, (json.loads((out / "resources.json").read_text()) if (out / "resources.json").is_file() else None)

    def test_the_client_local_boot_rows_resources_come_from_the_games_own_archive(self):
        rc, m = self.run_on(LOCAL)
        self.assertEqual(rc, 0, m)
        self.assertEqual(m["kind"], "registry-client-offline-resources")
        self.assertEqual(m["rows"], ["things.three"])
        self.assertEqual(m["archive"], {"indexSha256": sha(self.game / "test.kfc.bak"), "resourcesSha256": sha(self.game / "test.kfc_resources.bak"),
                                        "backup": True})
        self.assertEqual([Path(r["file"]).read_bytes() for r in m["resources"]], [b"the game's first thing", b"the game's second thing"],
                         "the game's own bytes, never the patched archive's")
        for r in m["resources"]:
            self.assertEqual(r["sha256"], sha(r["file"]))
            self.assertEqual((r["type"], r["part"], r["registry"]), ("keen::Thing", 0, "things"))
            self.assertEqual(Path(r["file"]).parent, (self.work / "out").resolve())
        self.assertEqual({r["guid"] for r in m["resources"]}, {G1, G2})

    def test_client_local_live_rows_are_listed_with_the_boot_rows(self):
        rc, m = self.run_on(LOCAL_LIVE)
        self.assertEqual(rc, 0, m)
        self.assertEqual(m["rows"], ["things.on", "things.three"])
        self.assertEqual(len(m["resources"]), 2, "one copy per resource, whichever rows need it")

    def test_shared_rows_copy_nothing(self):
        rc, m = self.run_on(SCHEMA)
        self.assertEqual(rc, 0)
        self.assertEqual((m["rows"], m["resources"]), ([], []))

    def test_existing_output_links_cannot_write_into_the_game_folder(self):
        for name in (f"{G1}.{THING:08x}.0.bin", "resources.json"):
            with self.subTest(name=name):
                out = self.work / name.replace(".", "-")
                out.mkdir()
                target = self.game / "sentinel.txt"
                target.write_text("unchanged")
                (out / name).symlink_to(target)
                t = Tree(schema=LOCAL)
                self.addCleanup(t.close)
                rc = cbr.main(["--root", str(t.root), "--archive", str(self.game), "--refl", str(self.refl), "--out", str(out)])
                self.assertEqual(target.read_bytes(), b"unchanged", "output links must not escape the copies folder")
                self.assertNotEqual(rc, 0)

    def test_copies_never_go_into_the_game_folder(self):
        rc, m = self.run_on(LOCAL, out=self.game / "copies")
        self.assertEqual(rc, 2)
        self.assertIsNone(m)

    # 0.2.0-dev.32.2 (client-looks): registries of one resource each that share it (the UI bundle: difficultyUi, mapZoom, intro) get
    # one copy of it, never one per registry (the harness would read the same resource twice and name its entry twice)
    def test_registries_that_share_a_resource_get_one_copy_of_it(self):
        t = Tree(schema=dict(LOCAL, fields={"three": LOCAL["fields"]["three"]}), entries={"kind": "single", "resourceType": "keen::Thing", "resourceGuid": G1})
        self.addCleanup(t.close)
        other = dict(LOCAL, registry="others", fields={"three": LOCAL["fields"]["three"]})
        (t.root / "schema" / "registry" / "others.json").write_text(json.dumps(other))
        import registrygen
        registrygen.update_lock(t.root)
        (t.root / "regmap" / "common" / "others.json").write_text(json.dumps({"regmap": 1, "registry": "others", "entries": {
            "kind": "single", "resourceType": "keen::Thing", "resourceGuid": G1}, "rows": {"three": {"paths": ["three"], "conv": "list",
                                                                                                    "read": "restart", "backend": "boot"}}}))
        out = self.work / "shared"
        rc = cbr.main(["--root", str(t.root), "--archive", str(self.game), "--refl", str(self.refl), "--out", str(out)])
        m = json.loads((out / "resources.json").read_text())
        self.assertEqual(rc, 0, m)
        self.assertEqual(m["rows"], ["others.three", "things.three"])
        self.assertEqual([(r["guid"], r["type"]) for r in m["resources"]], [(G1, "keen::Thing")])


class Tree_(unittest.TestCase):
    """The shipped tree: the client-looks registries' client-local rows are the offline proof's (their resources copied from the
    client's archive), every mapped row of the five."""

    def test_the_client_looks_rows_are_the_offline_proofs(self):
        rows = cbr.client_offline_rows(HERE.parents[2])
        for name, kind in (("difficultyUi", "single"), ("fog", "single"), ("mapZoom", "single"), ("intro", "single"), ("mapMarkerLooks", "array")):
            if name not in json.loads((HERE.parents[2] / "schema" / "registry" / "ids.lock.json").read_text())["registries"]:
                continue
            m = json.loads((HERE.parents[2] / "regmap" / "common" / f"{name}.json").read_text())
            self.assertEqual((rows[name][0]["kind"], rows[name][0]["side"]), (kind, "client"), name)
            self.assertEqual(sorted(rows[name][1]), sorted(m["rows"]), name)


if __name__ == "__main__":
    unittest.main()
