#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Statically qualify kiln.ui.screenrows' screens (sigdb features ui.screen_rows.*) on read-only PE copies.

    python3 -I native/services/ui/tests/ui_screen_rows_sigdb_test.py [--client <client.exe>]...

Without --client only the definitions are checked (the naming contract kiln-core reads). With a client exe (a copy:
never the owner's game folder) every screen feature must resolve, and every site must be a safe mid-hook site: the
instructions under a 5-byte jump are whole and position independent and no direct branch of the screen's function
lands inside them. The value recipe must be the game's frame functions (ValueFrame = ui/UiChildFrame, ValueEnd =
ui/UiFrameEnd), the block's node must sit inside a frame Kiln can hold, and the block width must be a sane float.
Requires Capstone. No game code is run and no file is mutated.
"""
import argparse
from pathlib import Path
import struct
import sys
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "tools" / "sigport"))

from capstone import CS_ARCH_X86, CS_MODE_64, CS_GRP_CALL, CS_GRP_JUMP, Cs  # noqa: E402
from capstone.x86 import X86_OP_IMM, X86_OP_MEM, X86_REG_RIP  # noqa: E402
from defs import Tree  # noqa: E402
from peimg import Image  # noqa: E402
from sigdb_check import Resolver  # noqa: E402

PREFIX_FEATURE = "ui.screen_rows."
PREFIX_SYMBOL = "ui/screen_rows."
SITES = ("values.before", "values.after", "actions.before", "actions.after")
VALUE_RECIPE = ("ValueFrame", "ValueWidth", "value_width", "ValueRow", "ValueEnd")
VALUE_CONSTANTS = ("value_list", "value_frame", "value_node")
CURRENT_SCREEN = ({"ui/UiApp"}, {"ui/ui.data", "ui/state.play", "ui/state.ui_state", "ui/play.hud_screen"})
FRAME_CAPACITY = 0x80  # kFrameCopyBytes (ui_values_internal.h): Kiln's own frame buffer, not a game value

CLIENTS = []


def tree():
    return Tree(ROOT / "sigdb" / "symbols" / "client.json")


def screens(doc):
    return sorted(f[len(PREFIX_FEATURE):] for f in doc["features"] if f.startswith(PREFIX_FEATURE))


class Definitions(unittest.TestCase):
    """The naming contract (no exe): a screen is a feature plus names under its own prefix."""

    @classmethod
    def setUpClass(cls):
        cls.doc = tree().doc

    def test_altar_pages_are_defined(self):
        self.assertEqual({"FlameAltar", "AltarUpgrade"} - set(screens(self.doc)), set())

    def test_each_feature_lists_its_sites_recipe_and_current_screen_reads(self):
        for s in screens(self.doc):
            f = self.doc["features"][PREFIX_FEATURE + s]
            syms, consts = set(f.get("symbols", [])), set(f.get("constants", []))
            sites = {x for x in SITES if PREFIX_SYMBOL + s + "." + x in syms}
            self.assertTrue(sites, s)
            for x in sites:
                self.assertIn(PREFIX_SYMBOL + s + "." + x, self.doc["symbols"], s)
            if any(x.startswith("values.") for x in sites):
                for r in VALUE_RECIPE:
                    self.assertIn(PREFIX_SYMBOL + s + "." + r, syms, s)
                for c in VALUE_CONSTANTS:
                    self.assertIn(PREFIX_SYMBOL + s + "." + c, consts, s)
                    self.assertIn(PREFIX_SYMBOL + s + "." + c, self.doc["constants"], s)
            if any(x.startswith("actions.") for x in sites):
                self.assertIn("ui/SystemMenuEntry", syms, s)
            self.assertLessEqual(CURRENT_SCREEN[0], syms, s)
            self.assertLessEqual(CURRENT_SCREEN[1], consts, s)

    def test_altar_upgrade_takes_action_rows_after_its_button_only(self):
        # Owner's decision (0.2.0-dev.32.15): the game knows a menu entry by its place, so in the frame a Before row goes
        # the Upgrade button moves into its place and a press there spends the player's materials. No Before site.
        p = PREFIX_SYMBOL + "AltarUpgrade."
        f = self.doc["features"][PREFIX_FEATURE + "AltarUpgrade"]
        self.assertNotIn(p + "actions.before", self.doc["symbols"])
        self.assertNotIn(p + "actions.before", f["symbols"])
        self.assertIn(p + "actions.after", f["symbols"])
        for x in ("values.before", "values.after"):
            self.assertIn(p + x, f["symbols"])

    def test_no_fallback_addresses(self):
        for name, d in self.doc["symbols"].items():
            if name.startswith(PREFIX_SYMBOL):
                for spec in d["find"]:
                    self.assertIn("pattern", spec)
                    self.assertNotIn("rva", spec)


def client_case(path):
    class ClientScreens(unittest.TestCase):
        @classmethod
        def setUpClass(cls):
            cls.image = Image(path)
            cls.doc = tree().doc
            cls.symbols, cls.constants, cls.features = Resolver(cls.image, cls.doc).run()
            cls.cs = Cs(CS_ARCH_X86, CS_MODE_64)
            cls.cs.detail = True

        def rva(self, name):
            r = self.symbols.get(name, {})
            self.assertTrue(r.get("ok"), f"{name}: {r.get('error')}")
            return r["rva"]

        def const(self, name):
            r = self.constants.get(name, {})
            self.assertTrue(r.get("ok"), f"{name}: {r}")
            return r["value"]

        def function(self, name):
            scope = next(s["scope"] for s in self.doc["symbols"][name]["find"] if "scope" in s)
            lo = self.rva(scope["symbol"])
            return lo, lo + scope["size"]

        def branch_targets(self, lo, hi):
            out = set()
            for i in self.cs.disasm(bytes(self.image.img[lo:hi]), lo):
                if (i.group(CS_GRP_JUMP) or i.group(CS_GRP_CALL)) and i.operands and i.operands[0].type == X86_OP_IMM:
                    out.add(i.operands[0].imm)
            return out

        def test_every_screen_resolves(self):
            for s in screens(self.doc):
                self.assertTrue(self.features.get(PREFIX_FEATURE + s), s)

        def test_sites_are_safe_mid_hook_sites(self):
            for s in screens(self.doc):
                for x in SITES:
                    name = PREFIX_SYMBOL + s + "." + x
                    if name not in self.doc["symbols"]:
                        continue
                    at = self.rva(name)
                    lo, hi = self.function(name)
                    self.assertTrue(lo <= at < hi, name)
                    covered, end = [], at
                    for i in self.cs.disasm(bytes(self.image.img[at:at + 32]), at):
                        if end - at >= 5:
                            break
                        covered.append(i)
                        end = i.address + i.size
                    self.assertGreaterEqual(end - at, 5, name)
                    for i in covered:
                        self.assertFalse(i.group(CS_GRP_JUMP) or i.group(CS_GRP_CALL), f"{name}: {i.mnemonic}")
                        for op in i.operands:
                            self.assertFalse(op.type == X86_OP_MEM and op.mem.base == X86_REG_RIP,
                                             f"{name}: rip-relative {i.mnemonic} {i.op_str}")
                    inside = {t for t in self.branch_targets(lo, hi) if at < t < end}
                    self.assertEqual(inside, set(), f"{name}: a branch lands inside the hooked bytes")

        def test_value_recipe_is_the_games_frame_code(self):
            for s in screens(self.doc):
                p = PREFIX_SYMBOL + s + "."
                if p + "values.before" not in self.doc["symbols"] and p + "values.after" not in self.doc["symbols"]:
                    continue
                self.assertEqual(self.rva(p + "ValueFrame"), self.rva("ui/UiChildFrame"), s)
                self.assertEqual(self.rva(p + "ValueEnd"), self.rva("ui/UiFrameEnd"), s)
                node = self.const(p + "value_node") - self.const(p + "value_frame")
                self.assertTrue(0 <= node <= FRAME_CAPACITY - 8, f"{s}: node at frame + {node}")
                width = struct.unpack("<f", bytes(self.image.img[self.rva(p + "value_width"):][:4]))[0]
                self.assertTrue(16.0 <= width <= 1920.0, f"{s}: block width {width}")

        def test_shared_sites_are_one_list(self):
            # FlameAltar's and AltarUpgrade's stat list is one piece of the game's code: kiln-core hooks it once and
            # draws the rows of the screen the game shows.
            a, b = PREFIX_SYMBOL + "FlameAltar.", PREFIX_SYMBOL + "AltarUpgrade."
            for x in ("values.before", "values.after", "ValueRow"):
                self.assertEqual(self.rva(a + x), self.rva(b + x), x)
            self.assertNotEqual(self.rva(a + "actions.after"), self.rva(b + "actions.after"))

    ClientScreens.__name__ = f"ClientScreens_{Path(path).parent.name}"
    return ClientScreens


def load_tests(loader, standard, pattern):
    suite = unittest.TestSuite([loader.loadTestsFromTestCase(Definitions)])
    for c in CLIENTS:
        suite.addTests(loader.loadTestsFromTestCase(client_case(c)))
    return suite


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--client", action="append", default=[], help="a client enshrouded.exe copy (repeatable)")
    args, rest = ap.parse_known_args()
    CLIENTS.extend(args.client)
    unittest.main(argv=[sys.argv[0]] + rest, verbosity=1)
