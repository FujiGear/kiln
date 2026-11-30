# SPDX-License-Identifier: MIT
"""Read-only exact-build checks for kiln.combat.shelter's buffs (sigdb feature combat.shelter.buffs;
sigdb/symbols/server.d/combat-shelter.json; docs/re/abilities.md section 12). These tests never execute a game binary.

What they pin, on client 26430625 and server 26430253:
- applyBuff (0x91f30b26, argc 5) as the server world's setup registers it, at the reviewed address, with the body the
  attachment relies on: the target is args[1], a variable at the instance's data (NativeCtx+0x10) plus its ImpactVariable
  offset (+0x0e); the source applyBuffCore gets is IterSelf (the core's own world/CurrentEntityId) of NativeCtx+0x30; the
  value is 1 only when applyBuffCore applied.
- No hook: the fragment has no hook descriptor, and nothing in it is a detour site (kiln.abilities' native_attach swaps
  the native registry's function pointer for its thunk; the game's code is not patched, so no 14-byte jump, no
  register or flag to preserve).
- applyBuffCore's direct callers are seven functions: applyBuff (the impact programs' path, the one the shelter answers)
  and six the game runs on its own: actor_apply_buff (an actor's sequence ApplyBuffEvent on itself: food, potions),
  thirst_and_hunger, update_buffcontainer (a buff's follow-up when it times out, through one helper), movement_collider
  (ground-material buffs), actor_wet_soaked_apply and daytime_temp. So every buff an enemy's attack gives goes through
  applyBuff.

    KILN_SHELTER_CLIENT_EXE=<read-only copy of enshrouded.exe 26430625> \\
    KILN_SHELTER_SERVER_EXE=<read-only copy of enshrouded_server.exe 26430253> \\
        python3 -I -m unittest tools/sigport/tests/test_combat_shelter.py
"""
import bisect
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from peimg import Image
from sides import merged
from sigdb_check import Resolver, parse

ROOT = Path(__file__).resolve().parents[3]
FRAGMENT = ROOT / "sigdb/symbols/server.d/combat-shelter.json"
SHA = {"client": "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77",   # client 26430625
       "server": "f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2"}   # server 26430253
ENV = {"client": "KILN_SHELTER_CLIENT_EXE", "server": "KILN_SHELTER_SERVER_EXE"}
FEATURE = "combat.shelter.buffs"
# (client rva, server rva), from the static reading in docs/re/abilities.md section 12
SITES = {
    "combat/shelter.ApplyBuff": (0x3DB990, 0x17CB50),
    "combat/shelter.IterSelf": (0x9BF9E0, 0x65B870),
    "combat/shelter.ApplyBuffCore": (0x3B3540, 0x15E130),
}
REGISTER = (0x49F104, 0x2371D4)  # the RegisterNative call's pattern start in the server world's setup
CONSTANTS = {"combat/shelter.target_arg": 4, "combat/shelter.var_offset": 0x0E, "combat/shelter.ctx_data": 0x10,
             "combat/shelter.ctx_iter": 0x30, "combat/shelter.applied": 1}
PROBES = ["@combat/shelter.ApplyBuff.args", "@combat/shelter.ApplyBuff.core"]
APPLY_BUFF = 0x91F30B26
# applyBuffCore's callers: the program whose update each one is, or (helper, program) for a helper only it calls
CORE_CALLERS = {
    "client": {0x3DB990: None, 0x262A80: "actor_apply_buff", 0x240F00: "thirst_and_hunger",
               0x240870: ("helper", "update_buffcontainer"), 0x33EC90: "movement_collider",
               0x481C60: "actor_wet_soaked_apply", 0x482FD0: "daytime_temp"},
    "server": {0x17CB50: None, 0x75BC0: "actor_apply_buff", 0x5DDD0: "thirst_and_hunger",
               0x5D740: ("helper", "update_buffcontainer"), 0xFE790: "movement_collider",
               0x219B90: "actor_wet_soaked_apply", 0x21ACA0: "daytime_temp"},
}


def fnv(s):
    h = 0x811C9DC5
    for b in s.encode():
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


class ShelterDefinitions(unittest.TestCase):
    """What needs no exe: the fragment's shape."""

    def test_the_feature_names_the_native_its_body_and_the_layout(self):
        doc = json.loads(FRAGMENT.read_text())
        f = doc["features"][FEATURE]
        self.assertEqual(sorted(list(SITES) + PROBES), sorted(f["symbols"]))
        self.assertEqual(sorted(CONSTANTS), sorted(f["constants"]))
        for name in PROBES:
            self.assertIn(name, doc["symbols"])
        for name in CONSTANTS:  # captured, never fixed: a fixed value with no capture would pass unseen
            self.assertNotIn("value", doc["constants"][name], name)

    def test_no_hook_of_its_own(self):
        doc = json.loads(FRAGMENT.read_text())
        self.assertNotIn("sigs", doc)
        self.assertNotIn("structs", doc)
        for name, d in doc["symbols"].items():
            self.assertNotIn("sig", d, name)
            for f in d["find"]:
                self.assertNotIn("offset", f, name)  # every name is a function start or a probe, no mid-function site

    def test_the_register_pattern_names_applybuff_and_its_argc(self):
        doc = json.loads(FRAGMENT.read_text())
        pat = doc["symbols"]["@combat/shelter.ApplyBuff.register"]["find"][0]["pattern"]
        self.assertEqual(APPLY_BUFF, fnv("ApplyBuff"))  # the hash of the node's name (its display name is applyBuff)
        self.assertIn("BA " + " ".join(f"{b:02X}" for b in struct.pack("<I", APPLY_BUFF)) + " C6 44 24 20 05", pat)
        hdr = (ROOT / "native/core/abi/services/kiln_abilities.h").read_text()
        self.assertRegex(hdr, r"#define KILN_NATIVE_APPLY_BUFF 0x91f30b26u\s+/\* argc 5 \*/")

    def test_both_compositions_carry_it(self):
        self.assertIn(FEATURE, merged(ROOT / "sigdb/symbols/client.json")["features"])
        self.assertIn(FEATURE, merged(ROOT / "sigdb/symbols/server.json")["features"])


class _Side(unittest.TestCase):
    side = None

    @classmethod
    def setUpClass(cls):
        if cls.side is None:
            raise unittest.SkipTest("base class")
        exe = os.environ.get(ENV[cls.side])
        if not exe:
            raise unittest.SkipTest(f"set {ENV[cls.side]} to a read-only copy of the {cls.side} exe")
        cls.exe = Path(exe)
        cls.image = Image(cls.exe)
        cls.doc = merged(ROOT / f"sigdb/symbols/{cls.side}.json")
        cls.syms, cls.consts, cls.features = Resolver(cls.image, cls.doc).run()
        img = cls.image.img
        raw = cls.exe.read_bytes()
        pe = struct.unpack_from("<I", raw, 0x3C)[0]
        va, size = struct.unpack_from("<II", raw, pe + 24 + 112 + 3 * 8)  # PE32+ data directory 3: exceptions
        cls.rows = sorted(struct.unpack_from("<III", img, va + i) for i in range(0, size - 11, 12))
        cls.starts = [r[0] for r in cls.rows]
        cls.text_lo, cls.text = cls.image.text_va, cls.image.text

    @classmethod
    def at(cls, name):
        return SITES[name][0 if cls.side == "client" else 1]

    @classmethod
    def row_at(cls, rva):
        i = bisect.bisect_right(cls.starts, rva) - 1
        return cls.rows[i] if i >= 0 and cls.rows[i][0] <= rva < cls.rows[i][1] else None

    @classmethod
    def function_of(cls, rva):
        img = cls.image.img
        chunk = cls.row_at(rva)
        if chunk is None:
            return None
        for _ in range(8):  # UNW_FLAG_CHAININFO: the parent RUNTIME_FUNCTION follows the unwind codes
            info = chunk[2]
            if not (img[info] >> 3) & 4:
                return chunk[0]
            n = img[info + 2]
            parent = struct.unpack_from("<I", img, info + 4 + ((n + 1) & ~1) * 2)[0]
            chunk = cls.row_at(parent)
        return None

    def calls_to(self, target):
        out = []
        t = self.text
        for m in re.finditer(rb"\xe8", t):
            s = m.start()
            if s + 5 <= len(t) and self.text_lo + s + 5 + struct.unpack_from("<i", t, s + 1)[0] == target:
                out.append(self.text_lo + s)
        return out

    def program_update(self, name):
        """The update function of the game's program descriptor {name, length, update} called `name` (each place the
        name's bytes appear is tried: names are packed without a NUL in front of every one)."""
        img = bytes(self.image.img)
        found = []
        for m in re.finditer(re.escape(name.encode()) + b"\0", img):
            ref = img.find(struct.pack("<QQ", self.image.base + m.start(), len(name)))
            if ref > 0:
                found.append(struct.unpack_from("<Q", img, ref + 16)[0])
        self.assertEqual(1, len(found), name)
        return found[0] - self.image.base if found[0] else None

    def test_exact_build(self):
        self.assertEqual(SHA[self.side], hashlib.sha256(self.exe.read_bytes()).hexdigest())

    def test_the_feature_resolves_at_the_reviewed_places(self):
        self.assertTrue(self.features.get(FEATURE))
        for name in SITES:
            self.assertTrue(self.syms[name]["ok"], name)
            self.assertEqual(self.at(name), self.syms[name]["rva"], name)
        for name in PROBES + ["@combat/shelter.ApplyBuff.register"]:
            self.assertTrue(self.syms[name]["ok"], name)
        for name, value in CONSTANTS.items():
            self.assertTrue(self.consts[name]["ok"], name)
            self.assertEqual(value, self.consts[name]["value"], name)
        # IterSelf is the core's own symbol: the iterator's current entity
        self.assertEqual(self.syms["world/CurrentEntityId"]["rva"], self.syms["combat/shelter.IterSelf"]["rva"])

    def test_each_pattern_matches_once(self):
        doc = json.loads(FRAGMENT.read_text())
        reg = doc["symbols"]["@combat/shelter.ApplyBuff.register"]["find"][0]["pattern"]
        rx = parse(reg)[0]
        hits = [m.start() for m in rx.finditer(self.image.img, self.text_lo, self.text_lo + len(self.text))]
        self.assertEqual([REGISTER[0 if self.side == "client" else 1]], hits)
        fn = self.at("combat/shelter.ApplyBuff")
        for name in PROBES:
            for f in doc["symbols"][name]["find"]:
                rx = parse(f["pattern"])[0]
                lo, hi = fn, fn + f["scope"]["size"]
                self.assertEqual(1, len([m for m in rx.finditer(self.image.img, lo, hi)]), (name, f["pattern"][:40]))

    def test_applybuff_is_a_whole_function_and_holds_the_core_call(self):
        fn = self.at("combat/shelter.ApplyBuff")
        row = self.row_at(fn)
        self.assertIsNotNone(row)
        self.assertEqual(fn, row[0])
        self.assertEqual(fn, self.function_of(fn))
        calls = [c for c in self.calls_to(self.at("combat/shelter.ApplyBuffCore")) if self.function_of(c) == fn]
        self.assertEqual(1, len(calls), calls)
        self.assertLess(calls[0], row[1])
        # the call reads the source from IterSelf's answer just before it (mov r8d, [rax]) and the target from ebx
        window = bytes(self.image.img[calls[0] - 0x20:calls[0]])
        self.assertIn(b"\x8b\xd3", window)        # mov edx, ebx (the target)
        self.assertIn(b"\x44\x8b\x00", window)    # mov r8d, [rax] (IterSelf's entity: the source)
        it = [c for c in self.calls_to(self.at("combat/shelter.IterSelf")) if calls[0] - 0x20 <= c < calls[0]]
        self.assertEqual(1, len(it), it)

    def test_applybuffcore_has_seven_callers_and_applybuff_is_the_programs_one(self):
        core = self.at("combat/shelter.ApplyBuffCore")
        funcs = {self.function_of(c) for c in self.calls_to(core)}
        want = CORE_CALLERS[self.side]
        self.assertEqual(sorted(want), sorted(funcs))
        for fn, prog in want.items():
            if prog is None:
                self.assertEqual(self.at("combat/shelter.ApplyBuff"), fn)
            elif isinstance(prog, tuple):  # a helper whose every caller is in that program's update
                upd = self.program_update(prog[1])
                callers = {self.function_of(c) for c in self.calls_to(fn)}
                self.assertEqual({upd}, callers, prog)
            else:
                self.assertEqual(self.program_update(prog), fn, prog)


class ClientShelter(_Side):
    side = "client"


class ServerShelter(_Side):
    side = "server"


if __name__ == "__main__":
    unittest.main()
