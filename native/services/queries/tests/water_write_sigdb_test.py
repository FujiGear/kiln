#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""kiln.queries water writes (sigdb queries.water_write, since 0.2.0-dev.32.17) on explicit, read-only executable copies.

    python3 -I native/services/queries/tests/water_write_sigdb_test.py --exe <enshrouded_server.exe> --exe <enshrouded.exe> ...

Each copy must be one of the pinned builds below (by its build record). Checked: every pattern of water-write.json
matches once; the symbols and constants resolve to the pinned values and to the build record; the cell's size reads
0.5 m; and breaking one pattern turns off only the feature(s) that need it: any of water-write.json's patterns turns off
queries.water_write alone, the shared update site (queries/WaterServerUpdate) turns off both water features, and the
reader's in-water test (queries/WaterInside) turns off queries.water alone. No executable is launched or modified; the
mutations change an in-memory image only.
"""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import struct
import sys
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "tools" / "sigport"))

from peimg import Image  # noqa: E402
from sides import compose  # noqa: E402
from sigdb_check import Resolver, parse  # noqa: E402

FILES = ("queries-water.json", "water-write.json")
READ, WRITE = "queries.water", "queries.water_write"
UPDATE, INSIDE = "queries/WaterServerUpdate", "queries/WaterInside"
SYMBOLS = ("WaterAdd", "WaterRemove", "WaterClearBox", "WaterInArea", "WaterAreaTest", "WaterCellSize")
# steam build: side, then the RVAs in SYMBOLS' order
PINNED = {
    26430253: ("server", (0x8f7b50, 0x8dfb40, 0x8e1fb0, 0x8ba2b0, 0x8b9f50, 0xbd6b94)),
    27054986: ("server", (0x907f30, 0x8ef440, 0x8f1a20, 0x8c8760, 0x8c8400, 0xbe8b94)),
    27094742: ("server", (0x9084c0, 0x8ef9d0, 0x8f1fb0, 0x8c8cf0, 0x8c8990, 0xbe8b94)),
    26430625: ("client", (0x11711e0, 0x1159e30, 0x115c2a0, 0x1134640, 0x11342e0, 0x13d0c94)),
    27054636: ("client", (0x119f010, 0x1187180, 0x1189760, 0x1160540, 0x11601e0, 0x13ffc94)),
    27063612: ("client", (0x119faf0, 0x1187c60, 0x118a240, 0x1161020, 0x1160cc0, 0x1400c94)),
    27093864: ("client", (0x119f070, 0x11871e0, 0x11897c0, 0x11605a0, 0x1160240, 0x13ffc94)),
}
# the same on every pinned build
CONSTANTS = {"queries/water.origin": 0x84, "queries/water.origin_z": 0x8C, "queries/water.size": 0x60,
             "queries/water.size_z": 0x68, "queries/water.add_added": 8}


def side_of(path):
    return "server" if Path(path).name.lower() == "enshrouded_server.exe" else "client"


def doc_for(side):
    """queries-water.json and water-write.json as this side composes them (the client shares the server's files)."""
    doc = {"symbols": {}, "constants": {}, "features": {}}
    found = set()
    for name, d, _ in compose(side):
        if name in FILES:
            found.add(name)
            for key in doc:
                doc[key].update(d.get(key, {}))
    assert found == set(FILES), f"{side}: {sorted(set(FILES) - found)} not composed"
    return doc


def changed(image, at):
    raw = bytearray(image.img)
    raw[at] ^= 0xFF
    out = copy.copy(image)
    out.img = bytes(raw)
    return out


class WaterWriteSigdbTest(unittest.TestCase):
    exes = []

    @classmethod
    def setUpClass(cls):
        cls.builds = []
        for path in cls.exes:
            side = side_of(path)
            sha = hashlib.sha256(Path(path).read_bytes()).hexdigest()
            record_path = ROOT / "sigdb" / "builds" / side / f"{sha}.json"
            if not record_path.exists():
                raise AssertionError(f"{path}: no {side} build record for {sha}")
            record = json.loads(record_path.read_text())
            build = record["steam_build"]
            if PINNED.get(build, (None,))[0] != side:
                raise AssertionError(f"{path}: steam build {build} ({side}) is not pinned here")
            image = Image(path)
            doc = doc_for(side)
            cls.builds.append((side, build, image, doc, record, Resolver(image, doc).run()))

    def hits(self, image, doc, symbols, spec):
        resolver = Resolver(image, doc)
        lo, hi = resolver.text_lo, resolver.text_hi
        if "scope" in spec:
            lo = symbols[spec["scope"]["symbol"]]["rva"]
            hi = min(hi, lo + spec["scope"]["size"])
        return resolver.scan(parse(spec["pattern"])[0], lo, hi, limit=1000)

    def test_resolution(self):
        self.assertTrue(self.builds, "no executable given")
        for side, build, image, doc, record, (symbols, constants, features) in self.builds:
            with self.subTest(side=side, build=build):
                self.assertTrue(features.get(WRITE), (build, {n: r for n, r in symbols.items() if not r.get("ok")}))
                self.assertTrue(features.get(READ), build)
                for name, definition in doc["symbols"].items():
                    for spec in definition.get("find", []):
                        self.assertEqual(len(self.hits(image, doc, symbols, spec)), 1, f"{build} {name}: not unique")
                for name, want in zip(SYMBOLS, PINNED[build][1]):
                    full = "queries/" + name
                    self.assertTrue(symbols[full]["ok"], (build, full, symbols[full]))
                    self.assertEqual(symbols[full]["rva"], want, f"{build} {full}")
                    self.assertEqual(record["symbols"][full], hex(want), f"{build} {full}: record")
                    self.assertEqual(record["services"]["water-write"]["symbols"][full], "static")
                for name, want in CONSTANTS.items():
                    self.assertTrue(constants[name]["ok"], (build, name, constants[name]))
                    self.assertEqual(constants[name]["value"], want, f"{build} {name}")
                    self.assertEqual(record["constants"][name], hex(want), f"{build} {name}: record")
                self.assertIs(record["features"][WRITE], True)
                self.assertIs(record["features"][READ], True)
                cell = symbols["queries/WaterCellSize"]["rva"]
                self.assertEqual(struct.unpack_from("<f", image.img, cell)[0], 0.5, f"{build}: the cell's size")
                print(f"RESOLVED {side} {build}: {WRITE}", flush=True)

    def test_each_pattern_turns_off_only_its_features(self):
        self.assertTrue(self.builds, "no executable given")
        for side, build, image, doc, _, (symbols, _, features) in self.builds:
            if not (features.get(READ) and features.get(WRITE)):
                self.fail(f"{build}: both water features must resolve first")
            cases = []
            for name, definition in doc["symbols"].items():
                for i, spec in enumerate(definition.get("find", [])):
                    want = {UPDATE: (False, False), INSIDE: (False, True)}.get(name, (True, False))
                    cases.append((f"{name}[{i}]", spec, want))
            self.assertEqual(len(cases), 11)  # water-write.json's 9 patterns, the reader's 2
            for label, spec, (read_on, write_on) in cases:
                with self.subTest(build=build, pattern=label):
                    self.assertNotEqual(spec["pattern"].split()[0], "??", label)
                    (at,) = self.hits(image, doc, symbols, spec)
                    _, _, after = Resolver(changed(image, at), doc).run()
                    self.assertEqual((bool(after.get(READ)), bool(after.get(WRITE))), (read_on, write_on), label)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", action="append", required=True, help="an executable copy (repeat)")
    WaterWriteSigdbTest.exes = parser.parse_args().exe
    unittest.main(argv=[sys.argv[0]], verbosity=2)
