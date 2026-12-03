#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Qualify kiln.combat.damage's sigdb (combat.damage_calc) on explicit, read-only executable copies.

    python3 -I native/services/combat/tests/damage_sigdb_test.py --exe <enshrouded_server.exe> [--exe <exe> ...]

Each --exe must be one of the pinned builds below (servers 27094742, 27054986 and 26430253, clients 26430625, 27054636,
27063612 and 27093864). Checks the five sites and every frame constant on each, then that a changed register or a moved frame
slot turns only combat.damage_calc off (mutations of an in-memory image; nothing is launched or written).
Requires Capstone only through tools/sigport.
"""
import argparse
import copy
import hashlib
from pathlib import Path
import sys
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "tools" / "sigport"))

from defs import Tree  # noqa: E402
from peimg import Image  # noqa: E402
from sigdb_check import Resolver  # noqa: E402

FEATURE = "combat.damage_calc"
FILE = ROOT / "sigdb" / "symbols" / "server.d" / "combat-damage.json"
SITES = ("combat/ApplyDamage", "combat/DamageRaw", "combat/DamageHit", "combat/DamageTarget", "combat/DamageFinal",
         "combat/DamageSum", "combat/DamageStep", "combat/DamageQueued", "combat/DamageQueuedFallback")
# sha256 -> (label, rva of each name in SITES)
PINNED = {
    "d6037fd60049a7f4a596f8d5015441e27ffa8d607893ed57231d8cb1c08a3605":
        ("server 27054986", (0x17FF50, 0x1813EE, 0x1819A7, 0x181BAC, 0x181C38, 0x189F00, 0x1828F0, 0x1826D6, 0x182796)),
    # the server hotfix 27094742 keeps 27054986's applyDamage code at the same addresses
    "3eda8e4e573afc5cea38620d1cc00edfc9944ccab1dc2a9fe8360dfe7c3ed956":
        ("server 27094742", (0x17FF50, 0x1813EE, 0x1819A7, 0x181BAC, 0x181C38, 0x189F00, 0x1828F0, 0x1826D6, 0x182796)),
    "f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2":
        ("server 26430253", (0x17CF80, 0x17E3F4, 0x17E9AD, 0x17EBAC, 0x17EC38, 0x186ED0, 0x17F8F0, 0x17F6D6, 0x17F796)),
    "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77":
        ("client 26430625", (0x3DBDC0, 0x3DD234, 0x3DD7ED, 0x3DD9EC, 0x3DDA78, 0x3E5D10, 0x3DE730, 0x3DE516, 0x3DE5D6)),
    # the client builds 27054636 and 27063612 share their applyDamage code (and its addresses)
    "9dc2f50dbc4e1734e75bdfc1f76cba141e5013529fa2b6b3f1af04398470253c":
        ("client 27054636", (0x3E0CF0, 0x3E218E, 0x3E2747, 0x3E294C, 0x3E29D8, 0x3EACA0, 0x3E3690, 0x3E3476, 0x3E3536)),
    "20f1d447dffba3f027295ce8923296305b3ca7cd3db7e582c6030b958c306e9d":
        ("client 27063612", (0x3E0CF0, 0x3E218E, 0x3E2747, 0x3E294C, 0x3E29D8, 0x3EACA0, 0x3E3690, 0x3E3476, 0x3E3536)),
    # client hotfix 27093864: the same applyDamage code 0x130 further on
    "12360f808cd3116e4169269e7f8ffd012cdb37ed38956c8dbfebf3bc0bb4bc33":
        ("client 27093864", (0x3E0E20, 0x3E22BE, 0x3E2877, 0x3E2A7C, 0x3E2B08, 0x3EADD0, 0x3E37C0, 0x3E35A6, 0x3E3666)),
}
CONSTANTS = {"combat/dmg.player_limit": 1022, "combat/dmg.vec_a": 0xF0, "combat/dmg.vec_b": 0x90, "combat/dmg.raw": 0xA0, "combat/dmg.attack_mod": 0x38,
             "combat/dmg.attack_mod_off": 0xA4, "combat/dmg.healing": 0x728, "combat/dmg.crit": 0x41,
             "combat/dmg.immune": 0x48, "combat/dmg.ctx": 0x720, "combat/dmg.ctx_impact": 0x40,
             "combat/dmg.ctx_program": 0x54}


def changed(image, at, old, new):
    raw = bytearray(image.img)
    assert bytes(raw[at:at + len(old)]) == old, (hex(at), bytes(raw[at:at + len(old)]).hex(), old.hex())
    raw[at:at + len(new)] = new
    out = copy.copy(image)
    out.img = bytes(raw)
    return out


def cases(path, label, want):
    class DamageSigdbTest(unittest.TestCase):
        @classmethod
        def setUpClass(cls):
            cls.image = Image(path)
            tree = Tree(ROOT / "sigdb" / "symbols" / "server.json")
            cls.problems = tree.problems
            own = __import__("json").loads(FILE.read_text())
            # this file's definitions alone: mutations are judged on combat.damage_calc only
            cls.doc = {"symbols": own["symbols"], "constants": own["constants"], "features": own["features"]}
            cls.symbols, cls.constants, cls.features = Resolver(cls.image, cls.doc).run()

        def test_tree_loads(self):
            self.assertFalse(self.problems, self.problems)

        def test_sites(self):
            self.assertTrue(self.features.get(FEATURE), f"{label}: {FEATURE} off")
            for name, rva in zip(SITES, want):
                with self.subTest(symbol=name):
                    r = self.symbols.get(name, {})
                    self.assertTrue(r.get("ok"), f"{label} {name}: {r}")
                    self.assertEqual(r["rva"], rva, f"{label} {name}")

        def test_constants(self):
            for name, value in CONSTANTS.items():
                with self.subTest(constant=name):
                    r = self.constants.get(name, {})
                    self.assertTrue(r.get("ok"), f"{label} {name}: {r}")
                    self.assertEqual(r["value"], value, f"{label} {name}")

        def off_after(self, at, old, new):
            symbols, constants, features = Resolver(changed(self.image, at, old, new), self.doc).run()
            self.assertFalse(features.get(FEATURE), f"{label}: still on after {old.hex()} -> {new.hex()} at {at:#x}")
            return symbols

        def test_crit_factor_register_changed(self):
            # movaps xmm3, xmm13 (the crit factor into Step) -> xmm12: the hit site's pattern must refuse
            hit = want[2]
            at = self.image.img.find(bytes.fromhex("410f28dd"), hit, hit + 0x100)
            self.assertGreater(at, 0)
            symbols = self.off_after(at, bytes.fromhex("410f28dd"), bytes.fromhex("410f28dc"))
            self.assertFalse(symbols.get("combat/DamageHit", {}).get("ok"))

        def test_queue_patch_has_no_interior_branch_entry(self):
            # The hooks backend may need an absolute 14-byte jump when near allocation fails. A no-hit branch must
            # never land inside displaced instructions, even then.
            import capstone
            md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
            fn = want[0]
            insns = list(md.disasm(self.image.img[fn:fn + 0x3000], self.image.base + fn))
            for name in ("combat/DamageQueued", "combat/DamageQueuedFallback"):
                self.assertTrue(self.symbols.get(name, {}).get("ok"), name)
                at = self.symbols[name]["rva"]
                n = 0
                for ins in md.disasm(self.image.img[at:at + 32], self.image.base + at):
                    n += ins.size
                    if n >= 14: break
                for ins in insns:
                    if ins.mnemonic.startswith("j") and ins.op_str.startswith("0x"):
                        target = int(ins.op_str, 16) - self.image.base
                        self.assertFalse(at < target < at + n, f"{name}: branch to {target:#x} inside {at:#x}+{n}")

        def test_queue_register_changed(self):
            self.off_after(want[7], bytes.fromhex("4c8bc0"), bytes.fromhex("4c8bc1"))

        def test_scale_register_changed(self):
            # The parts view reads xmm14/15, so a reallocated scale must disable the feature too.
            for old, new in (("410f28de", "410f28dc"), ("410f28df", "410f28dc")):
                at = self.image.img.find(bytes.fromhex(old), want[1], want[2])
                self.assertGreater(at, 0)
                with self.subTest(scale=old):
                    self.off_after(at, bytes.fromhex(old), bytes.fromhex(new))

        def test_attacker_register_changed(self):
            # mov [rbp+rec+0x90], r12d (the record's rootSource) -> r13d: the attacker would not be r12d
            fn = want[0]
            at = self.image.img.find(bytes.fromhex("4489a5"), want[4], fn + 0x3000)
            self.assertGreater(at, 0)
            self.off_after(at, bytes.fromhex("4489a5"), bytes.fromhex("4489ad"))

        def test_category_register_changed(self):
            # movzx eax, sil (the category bits the modifiers test) -> dil
            at = self.image.img.find(bytes.fromhex("400fb6c6a808"), want[0], want[2])
            self.assertGreater(at, 0)
            self.off_after(at, bytes.fromhex("400fb6c6"), bytes.fromhex("400fb6c7"))

        def test_final_vector_moved(self):
            # lea rcx, [rbp-0x10] before the final sum -> [rbp-0x20]: the vectors would not agree (vec_a votes)
            final = want[4]
            at = final - 9
            symbols = self.off_after(at, bytes.fromhex("488d4df0"), bytes.fromhex("488d4de0"))
            self.assertIn(symbols.get("combat/DamageFinal", {}).get("ok"), (True, False, None))

    DamageSigdbTest.__name__ = DamageSigdbTest.__qualname__ = "DamageSigdb_" + label.replace(" ", "_")
    return DamageSigdbTest


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", action="append", default=[], type=Path, help="a pinned server or client exe (read only)")
    args, rest = ap.parse_known_args()
    if not args.exe:
        ap.error("give at least one --exe")
    suite = unittest.TestSuite()
    for path in args.exe:
        with path.open("rb") as stream:
            sha = hashlib.file_digest(stream, "sha256").hexdigest()
        if sha not in PINNED:
            ap.error(f"{path}: not a pinned build (sha256 {sha})")
        label, want = PINNED[sha]
        suite.addTests(unittest.defaultTestLoader.loadTestsFromTestCase(cases(path, label, want)))
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    sys.exit(0 if result.wasSuccessful() else 1)


if __name__ == "__main__":
    main()
