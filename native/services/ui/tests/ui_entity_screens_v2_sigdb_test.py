#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Statically qualify what proves a chest, factory or Flame Altar screen opened (ui.entity_screens.chest, .factory,
.altar) on explicit read-only PE copies.

    python3 -I native/services/ui/tests/ui_entity_screens_v2_sigdb_test.py --client <client.exe> --server <server.exe>

Requires Capstone. No game code is run and no file is mutated. kiln.ui.entityscreens v2 opens these screens through
the v1 seam after the server's yes (ui.entity_check) and looks at what the game shows; these anchors are what it reads.
Checked here: every name resolves once at its measured address, inside its function; PlayStateUi draws 22 with
ChestWindow(0) and 28 with ChestWindow(2) (the jump table decoded); ChestWindow needs the target's and the player's
models (stride, count, ids) and closes itself without them, and in mode 2 also the factory row, without which it returns
leaving HUD 28 up; player_ui sets the row only with the player's base byte and after the v1 merge point; the altar UI
needs HUD 11..17, the level byte and the base byte, hydrated by player_ui after the merge point, and closes itself
without them; the client's own view of the press rules (ui.entity_screens.view, review-es2): PlayerPermissions, the
function player_ui calls for its local player, and the layouts and hashes of what the adapter reads (reflection and
program catalogs); each feature is independent (a changed, missing or ambiguous anchor turns off only its own feature); the
adapter's names and values agree.
"""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import re
import struct
import sys
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "tools" / "sigport"))

from capstone import CS_ARCH_X86, CS_MODE_64, Cs  # noqa: E402
from capstone.x86 import X86_OP_IMM  # noqa: E402
from defs import Tree  # noqa: E402
from peimg import Image  # noqa: E402
from sigdb_check import Resolver, parse  # noqa: E402

SHA = "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77"
SERVER_SHA = "f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2"
CHEST_WINDOW, ALTAR_UI, PLAYER_UI, MERGE = 0xB9D0F0, 0xBC3F70, 0x2B8430, 0x2B8A22
FEATURES = {
    "ui.entity_screens.chest": (
        {"ui/EntityChestWindow": CHEST_WINDOW, "ui/EntityChestModels": 0xB9D13E, "ui/EntityChestRefusal": 0xB9EEBF,
         "ui/EntityChestCases": 0xC61163},
        {"ui/EntityChestToggle": 0xD74850, "ui/EntityChestCasesCallee": CHEST_WINDOW, "ui/EntityChestModelsExit": 0xB9EEBF},
        {"ui/entity_chest.target": 0x2C50, "ui/entity_chest.models": 0x3060, "ui/entity_chest.count": 0x3068,
         "ui/entity_chest.stride": 0x8F70, "ui/entity_chest.entity": 0x18}),
    "ui.entity_screens.factory": (
        {"ui/EntityFactoryRow": 0xB9D1FB, "ui/EntityFactorySilent": 0xB9EEAD, "ui/EntityFactoryBase": 0x2BD402},
        {"ui/EntityFactoryFind": 0x3BF700, "ui/EntityFactoryRowExit": 0xB9EEAD},
        {"ui/entity_factory.row": 0x2CC0, "ui/entity_factory.base_valid": 0x83C}),
    "ui.entity_screens.altar": (
        {"ui/EntityAltarUi": ALTAR_UI, "ui/EntityAltarGate": 0xBC3FA6, "ui/EntityAltarRefusal": 0xBC6E33},
        {"ui/EntityAltarToggle": 0xD74850, "ui/EntityAltarGateExit": 0xBC6E33},
        {"ui/entity_altar.hud": 0x1CD8, "ui/entity_altar.level": 0x2CAC, "ui/entity_altar.base": 0x2C68}),
    "ui.entity_screens.view": (
        {"ui/EntityViewPermissions": 0x3B8410, "ui/EntityViewCall": 0x2BAA56},
        {"ui/EntityViewPermissionsCall": 0x3B8410},
        {}),
}
# Each captured twin (<Name>Callee, <Name>Exit) must equal its body-pinned name: the adapter refuses otherwise.
UNSCOPED = {"ui/EntityChestWindow", "ui/EntityChestCases", "ui/EntityFactoryBase", "ui/EntityAltarUi",
            "ui/EntityViewPermissions", "ui/EntityViewCall"}
# the client view's reads (ui_native_entity_screens.cpp): component -> (hash, {field: offset}) from the reflection catalog
VIEW = {"ClientInteractionOffer": (0x8598AD86, {"isOffered": 0x8}), "ClientInteractionLock": (0xF4158D17, {"itemUsed": 0}),
        "InteractionLock": (0xFBA1F222, {"requiredItem": 0x10, "requiredPermission": 0x14})}
HUD_CHEST, HUD_FACTORY, HUD_ALTAR, HUD_INGAME = 22, 28, 12, 1


def fnv(text):
    h = 0x811C9DC5
    for b in text.encode():
        h = ((h ^ b) * 0x1000193) & 0xFFFFFFFF
    return h


def changed(image, edits):
    raw = bytearray(image.img)
    for at, data in edits:
        raw[at:at + len(data)] = data
    out = copy.copy(image)
    out.img = bytes(raw)
    return out


def cases(client, server):
    class EntityScreensV2SigdbTest(unittest.TestCase):
        @classmethod
        def setUpClass(cls):
            cls.image = Image(client)
            cls.tree = Tree(ROOT / "sigdb" / "symbols" / "client.json")
            names = {n for f in FEATURES.values() for n in f[0]}
            consts = {c for f in FEATURES.values() for c in f[2]}
            cls.doc = {"symbols": {n: d for n, d in cls.tree.doc["symbols"].items() if n in names},
                       "constants": {n: d for n, d in cls.tree.doc["constants"].items() if n in consts},
                       "features": {n: d for n, d in cls.tree.doc["features"].items() if n in FEATURES}}
            cls.doc["constants"]["fixture/unrelated"] = {"value": 1}
            cls.doc["features"]["fixture.unrelated"] = {"constants": ["fixture/unrelated"]}
            cls.symbols, cls.constants, cls.features = Resolver(cls.image, cls.doc).run()
            cls.md = Cs(CS_ARCH_X86, CS_MODE_64)
            cls.md.detail = True

        def code(self, lo, size):
            return {i.address: i for i in self.md.disasm(self.image.img[lo:lo + size], lo)}

        def at(self, code, address, mnemonic, operands):
            self.assertIn(address, code, f"{address:#x} is not an instruction boundary")
            self.assertEqual((code[address].mnemonic, code[address].op_str), (mnemonic, operands), f"{address:#x}")

        def require(self, feature):
            if not self.features.get(feature):
                self.skipTest("signature resolution is checked separately")

        def feature_of(self, symbol):
            return next(f for f, v in FEATURES.items() if symbol in v[0])

        # ---- resolution ----

        def test_pinned_image(self):
            with client.open("rb") as stream:
                self.assertEqual(hashlib.file_digest(stream, "sha256").hexdigest(), SHA)
            self.assertFalse(self.tree.problems, self.tree.problems)

        def test_resolution_is_unique_and_function_scoped(self):
            for feature, (names, captured, consts) in FEATURES.items():
                definition = self.doc["features"][feature]
                self.assertEqual(set(definition["symbols"]), set(names) | set(captured))
                self.assertEqual(set(definition["constants"]), set(consts))
                for name, want in {**names, **captured}.items():
                    with self.subTest(symbol=name):
                        self.assertTrue(self.symbols.get(name, {}).get("ok"), self.symbols.get(name))
                        self.assertEqual(self.symbols[name]["rva"], want)
                for name, want in names.items():
                    spec = self.doc["symbols"][name]["find"][0]
                    lo, hi = self.image.text_va, self.image.text_va + len(self.image.text)
                    if "scope" in spec:
                        lo = self.symbols[spec["scope"]["symbol"]]["rva"]
                        hi = min(hi, lo + spec["scope"]["size"])
                    else:
                        self.assertIn(name, UNSCOPED)
                    with self.subTest(pattern=name):
                        self.assertEqual(Resolver(self.image, {}).scan(parse(spec["pattern"])[0], lo, hi),
                                         [want - spec.get("offset", 0)])
                text = json.dumps(self.doc["symbols"])
                for name, want in consts.items():
                    with self.subTest(constant=name):
                        self.assertTrue(self.constants[name].get("ok"), self.constants[name])
                        self.assertEqual(self.constants[name]["value"], want)
                        self.assertEqual(len(re.findall(re.escape("{" + name + ":"), text)),
                                         self.doc["constants"][name]["min_votes"])
                self.assertTrue(self.features[feature], feature)
                gate = definition["qualification"]
                self.assertEqual((gate["side"], gate["exe_sha256"], gate["level"]), ("client", SHA, "static"))

        def test_features_are_independent(self):
            mine = {f: set(v[0]) | set(v[1]) | set(v[2]) for f, v in FEATURES.items()}
            for name, definition in self.tree.doc["features"].items():
                used = set(definition.get("symbols", [])) | set(definition.get("constants", []))
                for feature, names in mine.items():
                    if name != feature:
                        with self.subTest(feature=name, of=feature):
                            self.assertFalse(used & names)
            server = Tree(ROOT / "sigdb" / "symbols" / "server.json")
            for feature in FEATURES:
                self.assertNotIn(feature, server.doc["features"])

        # ---- the chest and the factory ----

        def test_play_state_ui_draws_22_and_28_with_chest_window(self):
            self.require("ui.entity_screens.chest")
            img = self.image.img
            psu = self.code(0xC61135, 0x80)
            self.at(psu, 0xC61135, "movzx", "edx, byte ptr [rdi + 0x1cd8]")
            self.at(psu, 0xC6113C, "lea", "eax, [rdx - 0x16]")
            self.at(psu, 0xC6113F, "cmp", "eax, 0x17")
            self.at(psu, 0xC61161, "jmp", "rcx")

            def case(screen):
                return struct.unpack_from("<I", img, 0xC6129C + 4 * img[0xC612B4 + screen - 0x16])[0]
            self.assertEqual(case(HUD_CHEST), 0xC61163)
            self.at(psu, 0xC61163, "xor", "ecx, ecx")
            self.at(psu, 0xC61165, "call", hex(CHEST_WINDOW))
            # 28 lands on the dl compares: 0x2a is another screen, 0x1c (28) is ChestWindow(2)
            self.assertEqual(case(HUD_FACTORY), 0xC61175)
            self.at(psu, 0xC61181, "cmp", "dl, 0x1c")
            self.at(psu, 0xC61186, "mov", "cl, 2")
            self.at(psu, 0xC61188, "call", hex(CHEST_WINDOW))

        def test_chest_window_needs_both_models_and_the_factory_row(self):
            self.require("ui.entity_screens.chest")
            code = self.code(CHEST_WINDOW, 0x140)
            self.at(code, 0xB9D145, "mov", "ebx, dword ptr [r15 + 0x2c50]")
            self.at(code, 0xB9D167, "cmp", "dword ptr [r13], ebx")  # the target's model: first u32 == target
            self.at(code, 0xB9D199, "mov", "eax, dword ptr [r12 + 0x18]")
            self.at(code, 0xB9D1B6, "cmp", "dword ptr [r12], eax")  # the player's model
            self.at(code, 0xB9D1D5, "cmp", "sil, 1")  # mode 1 (commerce) tests something else
            self.at(code, 0xB9D1EC, "je", hex(0xB9EEBF))
            self.at(code, 0xB9D1F5, "je", hex(0xB9EEBF))
            refusal = self.code(0xB9EEAD, 0x20)
            self.at(refusal, 0xB9EEBF, "mov", "dl, 1")
            self.at(refusal, 0xB9EEC1, "mov", "rcx, r10")  # UiApp (loaded at +0x23)
            self.at(refusal, 0xB9EEC4, "call", hex(0xD74850))
            self.at(code, 0xB9D113, "mov", "r10, qword ptr [rip + 0x1ca238e]")
            if self.features.get("ui.entity_screens.factory"):
                self.at(code, 0xB9D207, "mov", "rax, qword ptr [rax + 0x2cc0]")
                self.at(code, 0xB9D212, "cmp", "sil, 2")
                self.at(code, 0xB9D21B, "je", hex(0xB9EEAD))
                self.at(refusal, 0xB9EEAD, "add", "rsp, 0x6950")
                self.at(refusal, 0xB9EEBE, "ret", "")  # no toggleHudScreen on the missing-row path

        def test_factory_row_needs_the_players_base_after_the_merge(self):
            self.require("ui.entity_screens.factory")
            code = self.code(0x2BD2FB, 0x1B0)
            self.at(code, 0x2BD2FB, "cmp", "byte ptr [rsi + 0x83c], 0")
            self.at(code, 0x2BD304, "mov", "byte ptr [rsi + 0x83c], 0")  # cleared every update
            self.at(code, 0x2BD415, "mov", "byte ptr [rsi + 0x83c], 1")  # set with the base record of the position
            self.at(code, 0x2BD46A, "mov", "qword ptr [rsi + 0x2cc0], rbx")  # row = 0
            self.at(code, 0x2BD478, "cmp", "byte ptr [rsi + 0x83c], bl")
            self.at(code, 0x2BD47E, "je", hex(0x2BD4A9))
            self.at(code, 0x2BD480, "mov", "r8d, dword ptr [rsi + 0x2c50]")  # FactoryInfoFind(info, &guid, target)
            self.at(code, 0x2BD498, "call", hex(0x3BF700))
            self.at(code, 0x2BD4A2, "mov", "qword ptr [rsi + 0x2cc0], rax")
            self.assertTrue(MERGE < 0x2BD2FB < 0x2BD4A2 < PLAYER_UI + 0x6A1C)

        # ---- the altar ----

        def test_altar_ui_needs_hud_level_and_base(self):
            self.require("ui.entity_screens.altar")
            code = self.code(ALTAR_UI, 0x80)
            self.at(code, 0xBC3FA6, "movzx", "ecx, byte ptr [r14 + 0x1cd8]")
            self.at(code, 0xBC3FAE, "cmp", "cl, 0xc")
            self.at(code, 0xBC3FC3, "cmp", "byte ptr [r14 + 0x2cac], sil")
            self.at(code, 0xBC3FCA, "je", hex(0xBC6E33))
            self.at(code, 0xBC3FD0, "cmp", "byte ptr [r14 + 0x2c68], sil")
            self.at(code, 0xBC3FD7, "je", hex(0xBC6E33))
            self.at(code, 0xBC3F8C, "xor", "esi, esi")
            ref = self.code(0xBC6E33, 0x10)
            self.at(ref, 0xBC6E33, "mov", "dl, 1")
            self.at(ref, 0xBC6E38, "call", hex(0xD74850))
            # called every UI frame from PlayStateUi; its data hydrated by player_ui after the merge point
            self.at(self.code(0xC60EF7, 5), 0xC60EF7, "call", hex(ALTAR_UI))
            pui = self.code(0x2B9690, 0x600)
            self.assertIn("byte ptr [rsi + 0x2c68]", pui[0x2B969C].op_str)
            self.assertIn("byte ptr [rsi + 0x2c68]", pui[0x2B97F9].op_str)
            self.assertIn("[rsi + 0x2cac]", pui[0x2B9BD4].op_str)
            self.assertIn("[rsi + 0x2cac]", pui[0x2B9C6E].op_str)
            self.assertTrue(MERGE < 0x2B969C < 0x2B9C6E)

        # ---- the client's own view of the press rules (review-es2) ----

        def test_client_view(self):
            self.require("ui.entity_screens.view")
            # PlayerPermissions: out = infos[(id-1)*0xa0 + 0x9d] for id 1..1023 whose record starts with id, else 0
            code = self.code(0x3B8410, 0x2E)
            self.at(code, 0x3B8413, "cmp", "eax, 0x3fe")
            self.at(code, 0x3B841A, "lea", "r9, [rax + rax*4]")
            self.at(code, 0x3B841E, "shl", "r9, 5")
            self.at(code, 0x3B8422, "cmp", "dword ptr [r9 + r8], edx")
            self.at(code, 0x3B8428, "movzx", "eax, byte ptr [r9 + r8 + 0x9d]")
            self.at(code, 0x3B8431, "mov", "byte ptr [rcx], al")
            self.at(code, 0x3B8437, "mov", "byte ptr [rcx], 0")
            # player_ui calls it for its iterated (local) player with its BasicPlayerInfos slot, into the byte it hands to
            # its inventory model builds, before its target maintenance
            pui = self.code(0x2BAA56, 0x40)
            self.at(pui, 0x2BAA64, "mov", "rbx, qword ptr [rbp + 0x158]")
            self.at(pui, 0x2BAA6B, "call", hex(0x9BF9E0))
            self.at(pui, 0x2BAA70, "mov", "r8, rbx")
            self.at(pui, 0x2BAA73, "lea", "rcx, [rbp + 0x2d5f0]")
            self.at(pui, 0x2BAA7A, "mov", "edx, dword ptr [rax]")
            self.at(pui, 0x2BAA7C, "call", hex(0x3B8410))
            self.at(pui, 0x2BAA81, "movzx", "ecx, byte ptr [rsi + 0x1cd8]")
            build = self.code(0x2BABB4, 0x10)
            self.at(build, 0x2BABB4, "movzx", "ecx, byte ptr [rbp + 0x2d5f0]")
            self.assertTrue(MERGE < 0x2BAA56 < PLAYER_UI + 0x6A1C)
            # the program catalog: player_ui (a client program) reads what the adapter reads, in the update it opens from
            catalog = json.loads((ROOT / "sigdb/programs/client" / f"{SHA}.json").read_text())
            pui_lists = next(p for p in catalog["programs"] if p["name"] == "player_ui")["lists"]
            self.assertIn("ClientInteractionOffer", pui_lists["other_read"])
            self.assertIn("ClientInteractionLock", pui_lists["other_read"])
            self.assertIn("InteractionLock", pui_lists["other_tpl"])
            self.assertIn("BasicPlayerInfos", pui_lists["sys_read"])
            # the reflection catalog: layouts and hashes; the names are the exe's own
            types = json.loads((ROOT / "sigdb/types/client" / f"{SHA}.json").read_text())
            by = {t["qualifiedName"]: t for t in types["types"] if isinstance(t, dict) and "qualifiedName" in t}
            for name, (h, fields) in VIEW.items():
                with self.subTest(component=name):
                    t = by["keen::ecs::" + name]
                    self.assertEqual(int(t["hash"], 16), h)
                    self.assertEqual(fnv("keen::ecs::" + name), h)
                    offsets = {f["name"]: f["offset"] for f in t["fields"]}
                    for field, at in fields.items():
                        self.assertEqual(offsets[field], at, field)
                    self.assertIn(b"keen::ecs::" + name.encode() + b"\x00", self.image.img)
            self.assertEqual(by["keen::ecs::ClientInteractionOffer"]["size"], 12)
            self.assertEqual(by["keen::ecs::ClientInteractionLock"]["size"], 1)
            # the adapter reads exactly these
            source = (ROOT / "native/core/src/services/ui_native_entity_screens.cpp").read_text(encoding="utf-8")
            got = dict(re.findall(r"constexpr uint32_t (kView[A-Za-z]+) = (0x[0-9a-f]+)u;", source))
            self.assertEqual({k: int(v, 16) for k, v in got.items()},
                             {"kViewOffer": VIEW["ClientInteractionOffer"][0],
                              "kViewLockState": VIEW["ClientInteractionLock"][0],
                              "kViewLock": VIEW["InteractionLock"][0]})
            line = "kViewOffered" + source.split("constexpr int64_t kViewOffered")[1].split(";")[0]
            offs = {k: int(v, 16) for k, v in re.findall(r"(kView[A-Za-z]+) = (0x[0-9a-f]+)", line)}
            self.assertEqual(offs, {"kViewOffered": 0x8, "kViewItemUsed": 0, "kViewLockItem": 0x10,
                                    "kViewLockPermission": 0x14})
            self.assertIn('"BasicPlayerInfos"', source)
            self.assertIn('"ui/EntityViewPermissions", "ui/EntityViewPermissionsCall"', source)

        # ---- the setter's back ----

        def test_setter_one_is_the_games_back(self):
            # screen < 2 restores the return screen (+0x1cd9) or InGame: what Kiln calls for a factory without a row
            code = self.code(0x1221D00, 0xA5)
            self.at(code, 0x1221D18, "cmp", "r9b, 2")
            self.at(code, 0x1221D1C, "jb", hex(0x1221D7F))
            self.at(code, 0x1221D7F, "movzx", "eax, byte ptr [rcx + 0x1cd9]")
            self.at(code, 0x1221D97, "mov", "byte ptr [rcx + 0x1cd8], al")

        # ---- refusals ----

        def test_missing_or_mutated_anchor_refuses_only_its_feature(self):
            for name, definition in self.doc["symbols"].items():
                feature = self.feature_of(name)
                self.require(feature)
                spec = definition["find"][0]
                at = self.symbols[name]["rva"] - spec.get("offset", 0)
                with self.subTest(symbol=name):
                    symbols, _, features = Resolver(changed(self.image, [(at, bytes([self.image.img[at] ^ 1]))]),
                                                    self.doc).run()
                    self.assertFalse(features[feature], features)
                    self.assertTrue(features["fixture.unrelated"])
                    for other in FEATURES:
                        if other != feature and not (feature == "ui.entity_screens.chest" and
                                                     other == "ui.entity_screens.factory"):
                            self.assertEqual(features[other], self.features[other], (name, other))

        def test_ambiguous_anchors(self):
            for name, definition in self.doc["symbols"].items():
                spec = definition["find"][0]
                if "scope" in spec:
                    continue
                size = parse(spec["pattern"])[2]
                at = self.symbols[name]["rva"] - spec.get("offset", 0)
                outside = self.image.text_va + len(self.image.text) - size
                with self.subTest(symbol=name):
                    symbols, _, features = Resolver(changed(self.image, [(outside, self.image.img[at:at + size])]),
                                                    self.doc).run()
                    self.assertFalse(features[self.feature_of(name)])
                    self.assertIn("2+ matches", symbols[name].get("error", ""))

        # ---- the adapter ----

        def test_adapter_names_and_values(self):
            source = (ROOT / "native/core/src/services/ui_native_entity_screens.cpp").read_text(encoding="utf-8")
            if "ui/entity_chest" not in source:
                self.skipTest("kiln.ui.entityscreens v2 is not in this tree yet (step 1: anchors only)")
            consts = {c: v for f in FEATURES.values() for c, v in f[2].items()}
            for name, value in re.findall(r'\{"(ui/entity_(?:chest|factory|altar)\.[a-z_]+)", (0x[0-9a-f]+)\}', source):
                with self.subTest(constant=name):
                    self.assertEqual(int(value, 16), consts[name])
            self.assertEqual(set(re.findall(r'"(ui\.entity_screens\.[a-z]+)"', source)), set(FEATURES))
            screens = dict(re.findall(r"(kHud[A-Za-z]+) = (\d+)", source))
            for k, v in (("kHudStorageChest", HUD_CHEST), ("kHudFactory", HUD_FACTORY), ("kHudFlameAltar", HUD_ALTAR),
                         ("kHudInGame", HUD_INGAME)):
                self.assertEqual(int(screens[k]), v, k)

    return EntityScreensV2SigdbTest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--client", type=Path, required=True)
    parser.add_argument("--server", type=Path, required=True)
    args = parser.parse_args()
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(cases(args.client, args.server))
    return 0 if unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
