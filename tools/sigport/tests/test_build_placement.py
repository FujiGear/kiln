# SPDX-License-Identifier: MIT
"""Read-only exact-build checks for kiln.build's placement-zone query (sigdb feature build.placement, 0.2.0-dev.32.17;
sigdb/symbols/server.d/build.json; docs/re/build.md section 7, "Placement checks"). These tests never execute a game
binary.

What they pin, on all seven builds (clients 26430625, 27054636, 27063612, 27093864; servers 26430253, 27054986,
27094742):
- build/NoBuildZoneQuery and build/PlayableAreaContains resolve to the reviewed addresses, each pattern matches once in
  the whole image, and both are the functions the build cursor's placement checks (rules/AltarCursorMain) call: the
  no-build query only from there (twice), the playable-area test twice from there.
- The no-build query walks the BuildZoneSystem's dynamic list (build/bzs.dynamic) and its no-build list
  (build/bzs.nobuild) and ORs build/nobuild.strict for the first, build/nobuild.lenient for the second into its answer.
- build/CursorZoneConfig is the server cursor program's settings store whose third byte is build/cursor.no_build_kinds,
  inside the program rules/ZoneFlag is in.

    KILN_PLACEMENT_BINARIES=<directory with <side>-<steam build>/<exe> read-only copies> \\
        python3 -I -m unittest tools/sigport/tests/test_build_placement.py
"""
import hashlib
import json
import os
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from peimg import Image
from sides import merged
from sigdb_check import Resolver, parse

ROOT = Path(__file__).resolve().parents[3]
FRAGMENT = ROOT / "sigdb/symbols/server.d/build.json"
FEATURE = "build.placement"
SYMBOLS = ["build/NoBuildZoneQuery", "@build/NoBuildZoneQuery.result", "build/CursorZoneConfig",
           "build/PlayableAreaContains"]
CONSTANTS = ["build/nobuild.strict", "build/nobuild.lenient", "build/cursor.no_build_kinds"]
# directory -> (sha256, NoBuildZoneQuery, CursorZoneConfig, PlayableAreaContains), from the static reading
BUILDS = {
    "client-26430625": ("5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77", 0xEA3F30, 0x2985C1, 0xEA3A50),
    "client-27054636": ("9dc2f50dbc4e1734e75bdfc1f76cba141e5013529fa2b6b3f1af04398470253c", 0xEC3A40, 0x29AE11, 0xEC3560),
    "client-27063612": ("20f1d447dffba3f027295ce8923296305b3ca7cd3db7e582c6030b958c306e9d", 0xEC4520, 0x29AE11, 0xEC4040),
    "client-27093864": ("12360f808cd3116e4169269e7f8ffd012cdb37ed38956c8dbfebf3bc0bb4bc33", 0xEC4BB0, 0x29AF41, 0xEC46D0),
    "server-26430253": ("f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2", 0x94B180, 0x9D942, 0x94ACA0),
    "server-27054986": ("d6037fd60049a7f4a596f8d5015441e27ffa8d607893ed57231d8cb1c08a3605", 0x95C5B0, 0x9ED91, 0x95C0D0),
    "server-27094742": ("3eda8e4e573afc5cea38620d1cc00edfc9944ccab1dc2a9fe8360dfe7c3ed956", 0x95CB40, 0x9ED91, 0x95C660),
}
# the values every build answers today (the service reads them from sigdb; these only pin the reading)
VALUES = {"build/nobuild.strict": 2, "build/nobuild.lenient": 1, "build/cursor.no_build_kinds": 0xFF}
CURSOR_SPAN = 0x1400  # rules/AltarCursorMain's calls of both functions lie within this many bytes of its entry


class PlacementDefinitions(unittest.TestCase):
    """What needs no exe: the fragment's shape."""

    def test_the_feature_names_its_functions_probe_and_captures(self):
        doc = json.loads(FRAGMENT.read_text())
        f = doc["features"][FEATURE]
        self.assertEqual(SYMBOLS, f["symbols"])
        self.assertEqual(CONSTANTS, f["constants"])
        for name in CONSTANTS:
            self.assertEqual({"min_votes": 1}, doc["constants"][name], name)  # captured per build, never a fixed value

    def test_the_cursor_settings_strategies_point_at_the_same_instruction(self):
        doc = json.loads(FRAGMENT.read_text())
        finds = doc["symbols"]["build/CursorZoneConfig"]["find"]
        self.assertEqual(2, len(finds))
        for f in finds:
            self.assertEqual({"symbol": "rules/ZoneFlag", "size": 4096}, f["scope"])
            self.assertEqual(4, f["offset"])
            self.assertTrue(f["pattern"].split()[4:7] == ["48", "C7", "45"], f["pattern"])


@unittest.skipUnless(os.environ.get("KILN_PLACEMENT_BINARIES"), "set KILN_PLACEMENT_BINARIES to the read-only exe copies")
class PlacementOnEveryBuild(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        base = Path(os.environ["KILN_PLACEMENT_BINARIES"])
        cls.runs = {}
        for d, (sha, *_rest) in BUILDS.items():
            side = d.split("-")[0]
            exe = base / d / ("enshrouded_server.exe" if side == "server" else "enshrouded.exe")
            data = exe.read_bytes()
            if hashlib.sha256(data).hexdigest() != sha:
                raise AssertionError(f"{d}: executable identity mismatch")
            img = Image(str(exe))
            doc = merged(ROOT / f"sigdb/symbols/{side}.json")
            symbols, constants, features = Resolver(img, doc).run()
            cls.runs[d] = (img, doc, symbols, constants, features)

    def callers(self, img, target):
        text, base, out = img.text, img.text_va, []
        i = text.find(b"\xe8")
        while i != -1:
            if i + 5 <= len(text) and base + i + 5 + struct.unpack_from("<i", text, i + 1)[0] == target:
                out.append(base + i)
            i = text.find(b"\xe8", i + 1)
        return out

    def test_the_feature_resolves_at_the_reviewed_addresses(self):
        for d, (_sha, nbq, czc, pac) in BUILDS.items():
            img, doc, symbols, constants, features = self.runs[d]
            with self.subTest(build=d):
                self.assertTrue(features[FEATURE])
                self.assertEqual(nbq, symbols["build/NoBuildZoneQuery"]["rva"])
                self.assertEqual(czc, symbols["build/CursorZoneConfig"]["rva"])
                self.assertEqual(pac, symbols["build/PlayableAreaContains"]["rva"])
                self.assertTrue(symbols["@build/NoBuildZoneQuery.result"]["ok"])
                for name, value in VALUES.items():
                    self.assertEqual(value, constants[name]["value"], name)

    def test_each_function_pattern_is_unique_in_the_whole_image(self):
        for d in BUILDS:
            img, doc, *_ = self.runs[d]
            r = Resolver(img, doc)
            for name in ("build/NoBuildZoneQuery", "build/PlayableAreaContains"):
                for f in doc["symbols"][name]["find"]:
                    with self.subTest(build=d, symbol=name):
                        self.assertEqual(1, len(r.scan(parse(f["pattern"])[0], r.text_lo, r.text_hi, limit=100)))

    def test_the_cursor_placement_checks_call_both_functions(self):
        for d, (_sha, nbq, _czc, pac) in BUILDS.items():
            img, _doc, symbols, *_ = self.runs[d]
            main = symbols["rules/AltarCursorMain"]["rva"]
            with self.subTest(build=d):
                nb_callers = self.callers(img, nbq)
                self.assertEqual(2, len(nb_callers), [hex(c) for c in nb_callers])
                self.assertTrue(all(main < c < main + CURSOR_SPAN for c in nb_callers))
                in_main = [c for c in self.callers(img, pac) if main < c < main + CURSOR_SPAN]
                self.assertEqual(2, len(in_main))

    def test_the_answer_bits_belong_to_the_lists_the_query_walks(self):
        for d, (_sha, nbq, *_r) in BUILDS.items():
            img, _doc, _symbols, constants, _f = self.runs[d]
            body = img.img[nbq:nbq + 0x400]
            strict, lenient = constants["build/nobuild.strict"]["value"], constants["build/nobuild.lenient"]["value"]
            dynamic, nobuild = constants["build/bzs.dynamic"]["value"], constants["build/bzs.nobuild"]["value"]
            with self.subTest(build=d):
                # mov rsi, [rbp + list]; ...; or byte [r12], bit -- the dynamic list first, then the no-build list
                at_dynamic = body.find(bytes([0x48, 0x8B, 0x75, dynamic]))
                at_nobuild = body.find(bytes([0x48, 0x8B, 0x75, nobuild]))
                or_strict = body.find(bytes([0x41, 0x80, 0x0C, 0x24, strict]))
                or_lenient = body.find(bytes([0x41, 0x80, 0x0C, 0x24, lenient]))
                self.assertTrue(0 <= at_dynamic < or_strict < at_nobuild < or_lenient,
                                (at_dynamic, or_strict, at_nobuild, or_lenient))

    def test_the_kinds_store_is_in_the_server_cursor_program(self):
        for d, (_sha, _nbq, czc, _pac) in BUILDS.items():
            img, _doc, symbols, constants, _f = self.runs[d]
            zone_flag = symbols["rules/ZoneFlag"]["rva"]
            with self.subTest(build=d):
                self.assertTrue(zone_flag < czc < zone_flag + 4096)
                # mov qword [rbp+disp8], imm32: 01 02 <kinds> 00
                self.assertEqual(b"\x48\xc7\x45", img.img[czc:czc + 3])
                self.assertEqual(bytes([1, 2, constants["build/cursor.no_build_kinds"]["value"], 0]), img.img[czc + 4:czc + 8])


if __name__ == "__main__":
    unittest.main()
