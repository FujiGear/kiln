#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""kiln.creatures' formula values (sigdb creatures.stats, since 0.2.0-dev.32.17) on explicit, read-only executable copies.

    python3 -I native/services/creatures/tests/creature_stats_sigdb_test.py --exe <enshrouded_server.exe> --exe <enshrouded.exe> ...

Each copy must be one of the pinned builds below (by its build record). Checked, with the side's whole composed sigdb:
both probes of creature-stats.json match once; both values resolve to the pinned addresses and to the build record, in
.rdata, and read as the game's numbers there (0.01 and 3, test-only historical values: the service reads them from the
image and never compiles them in); and a lost probe holds creatures.stats and nothing else (the S5 scope rule: every
other feature keeps its state). No executable is launched or modified.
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
from sides import merged  # noqa: E402
from sigdb_check import Resolver, parse  # noqa: E402

FEATURE = "creatures.stats"
GROWTH, POINTS = "creatures/HealthGrowthPerLevel", "creatures/AttributePointsPerLevel"
PROBES = {"@creatures/MaxHealth.growth": GROWTH, "@creatures/AttackDamage.points": POINTS}
# steam build: side, (growth probe, growth value, points probe, points value) RVAs
PINNED = {
    26430253: ("server", (0x93642F, 0xBDB710, 0x91E723, 0xBDC764)),
    27054986: ("server", (0x94772F, 0xBED708, 0x92FA03, 0xBEE760)),
    27094742: ("server", (0x947CBF, 0xBED708, 0x92FF93, 0xBEE760)),
    26430625: ("client", (0xE8F2EF, 0x13D111C, 0xE776F3, 0x13D107C)),
    27054636: ("client", (0xEAECCF, 0x140011C, 0xE970B3, 0x140007C)),
    27063612: ("client", (0xEAF7AF, 0x140111C, 0xE97B93, 0x140107C)),
    27093864: ("client", (0xEAFE3F, 0x140011C, 0xE98223, 0x140007C)),
}
# the numbers the game's code loads on every pinned build (historical parity only)
VALUES = {GROWTH: struct.unpack("<f", struct.pack("<f", 0.01))[0], POINTS: 3.0}
NEVER = "DE AD BE EF 11 22 33 44 55 66 77 88"


def side_of(path):
    return "server" if Path(path).name.lower() == "enshrouded_server.exe" else "client"


class CreatureStatsSigdbTest(unittest.TestCase):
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
            doc = merged(ROOT / "sigdb" / "symbols" / f"{side}.json")
            cls.builds.append((side, build, image, doc, record, Resolver(image, doc).run()))

    def test_definitions_scope(self):
        doc = merged(ROOT / "sigdb" / "symbols" / "server.json")
        self.assertEqual(sorted(doc["features"][FEATURE]["symbols"]), sorted([*PROBES, *PROBES.values()]))
        for name, feature in doc["features"].items():
            if name != FEATURE:
                self.assertFalse(set(feature.get("symbols", [])) & {*PROBES, *PROBES.values()}, f"{name} lists a creatures.stats input")

    def test_resolution(self):
        self.assertTrue(self.builds, "no executable given")
        for side, build, image, doc, record, (symbols, _, features) in self.builds:
            with self.subTest(side=side, build=build):
                self.assertIs(features.get(FEATURE), True, (build, {n: symbols.get(n) for n in [*PROBES, *PROBES.values()]}))
                growth_probe, growth, points_probe, points = PINNED[build][1]
                resolver = Resolver(image, doc)
                for probe, want in (("@creatures/MaxHealth.growth", growth_probe), ("@creatures/AttackDamage.points", points_probe)):
                    self.assertTrue(symbols[probe]["ok"], (build, probe, symbols[probe]))
                    (spec,) = doc["symbols"][probe]["find"]
                    hits = resolver.scan(parse(spec["pattern"])[0], resolver.text_lo, resolver.text_hi, limit=1000)
                    self.assertEqual(hits, [want], f"{build} {probe}: one match, at the pinned place")
                for name, want in ((GROWTH, growth), (POINTS, points)):
                    self.assertTrue(symbols[name]["ok"], (build, name, symbols[name]))
                    self.assertEqual(symbols[name]["rva"], want, f"{build} {name}")
                for name in (GROWTH, POINTS):
                    at = symbols[name]["rva"]
                    self.assertEqual(record["symbols"][name], hex(at), f"{build} {name}: record")
                    self.assertEqual(record["services"]["creature-stats"]["symbols"][name], "static")
                    section = next((n for n, (va, size) in image.sections.items() if va <= at < va + size), None)
                    self.assertEqual(section, ".rdata", f"{build} {name}: in {section}")
                    self.assertEqual(struct.unpack_from("<f", image.img, at)[0], VALUES[name], f"{build} {name}")
                self.assertIs(record["features"][FEATURE], True)
                print(f"RESOLVED {side} {build}: {FEATURE}", flush=True)

    def test_a_lost_probe_holds_only_creatures_stats(self):
        self.assertTrue(self.builds, "no executable given")
        for side, build, image, doc, _, (_, _, features) in self.builds:
            self.assertIs(features.get(FEATURE), True, build)
            for probe, value in PROBES.items():
                with self.subTest(build=build, probe=probe):
                    changed = copy.deepcopy(doc)
                    changed["symbols"][probe]["find"] = [{"pattern": NEVER}]
                    symbols, _, held = Resolver(image, changed).run()
                    self.assertFalse(symbols.get(value, {}).get("ok"), f"{build}: lost {probe} must leave {value} unresolved")
                    self.assertIs(bool(held.get(FEATURE)), False, f"{build}: lost {probe} must hold {FEATURE}")
                    moved = sorted(n for n in features if n != FEATURE and bool(held.get(n)) != bool(features[n]))
                    self.assertEqual(moved, [], f"{build}: lost {probe} changed other features")
            print(f"SCOPED {side} {build}: a lost probe holds {FEATURE} alone", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", action="append", required=True, help="an executable copy (repeat)")
    CreatureStatsSigdbTest.exes = parser.parse_args().exe
    unittest.main(argv=[sys.argv[0]], verbosity=2)
