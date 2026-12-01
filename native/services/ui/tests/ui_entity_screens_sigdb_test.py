#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Statically qualify the game's screens about an entity (ui.entity_screens) on explicit read-only PE copies.

    python3 -I native/services/ui/tests/ui_entity_screens_sigdb_test.py --client <client.exe> --server <server.exe>

Requires Capstone. No game code is run and no file is mutated. kiln.ui.entityscreens (ui_native_entity_screens.cpp) puts
one mid hook at the player-UI update's merge point, calls the HUD screen setter and reads/writes four fields of the play
data; every other name is a guard of what the game does around them. Checked here: every name resolves once at its
measured address, inside its function; the hook site (whole position-independent instructions under a 5- or 14-byte
jump, no branch into them, rsi the play data there); the order inside the update (merge, entity store, the target's
workshop read, the target maintenance) and that Kiln's two writes are the game's own accepted-interaction writes; the
setter is a leaf writing only the screen bytes; the workshop is ClientCraftingInteraction.workshopId (reflection
catalog); the target is kept on 25 and 27 and dropped only when the entity is gone (no distance); the HUD dispatcher
needs exactly target and workshop for both crafting screens and draws both with the same builder (why
STATION_CRAFTING is in v1); the adapter's measured SHA, names and values agree with the definitions; a changed,
missing, ambiguous or disagreeing anchor turns off ui.entity_screens only.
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
from capstone.x86 import X86_OP_IMM, X86_OP_MEM, X86_REG_RIP, X86_REG_RSI, X86_REG_ESI, X86_REG_SI, X86_REG_SIL  # noqa: E402
from defs import Tree  # noqa: E402
from peimg import Image  # noqa: E402
from sigdb_check import Resolver, parse  # noqa: E402

FEATURE = "ui.entity_screens"
SHA = "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77"
SERVER_SHA = "f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2"
UPDATE, UPDATE_SIZE = 0x2B8430, 0x6A1C
DISPATCH, DISPATCH_SIZE = 0xBE87D0, 0x18E4
SETTER, SETTER_SIZE = 0x1221D00, 0xA5
MERGE = UPDATE + 0x5F2
NAMES = {
    "ui/EntityScreenUpdate": UPDATE, "ui/EntityScreenAccepted": UPDATE + 0x4B2, "ui/EntityScreenEvent": UPDATE + 0x5BF,
    "ui/EntityScreenMerge": MERGE, "ui/EntityScreenEntity": UPDATE + 0x75A, "ui/EntityScreenHydrate": UPDATE + 0x14D7,
    "ui/EntityScreenKeep": UPDATE + 0x2651, "ui/EntityScreenSetter": SETTER, "ui/EntityScreenDispatch": DISPATCH,
    "ui/EntityScreenSwitch": DISPATCH + 0xCAB, "ui/EntityScreenNpcCase": DISPATCH + 0xCD4,
    "ui/EntityScreenNpcCraft": DISPATCH + 0xD61, "ui/EntityScreenClose": DISPATCH + 0xD86,
    "ui/EntityScreenStationCase": DISPATCH + 0xD9F, "ui/EntityScreenStationCraft": DISPATCH + 0xE12,
}
CAPTURED = {
    "ui/EntityScreenIterEntity": 0x9BF9E0, "ui/EntityScreenComponent": 0x9BF540,
    "ui/EntityScreenClosesTarget": 0x1221C10, "ui/EntityScreenExists": 0x9A9360, "ui/EntityScreenUiApp": 0x283F4A8,
    "ui/EntityScreenCraftingMenu": 0xB80130, "ui/EntityScreenToggle": 0xD74850,
}
CONSTANTS = {"ui/entity_screens.target": 0x2C50, "ui/entity_screens.workshop": 0x2E48, "ui/entity_screens.hud": 0x1CD8,
             "ui/entity_screens.entity": 0x18, "ui/entity_screens.workshop_id": 0xC}
UNSCOPED = {"ui/EntityScreenUpdate", "ui/EntityScreenSetter", "ui/EntityScreenDispatch"}
HUD_STATION, HUD_NPC, HUD_FACTORY, HUD_NO_UI = 25, 27, 28, 51
PLAY_STATE_UI = 0xC603D0  # kiln.ui's ui/PlayStateUi (the build record), for NoUi's value


def changed(image, edits):
    raw = bytearray(image.img)
    for at, data in edits:
        raw[at:at + len(data)] = data
    out = copy.copy(image)
    out.img = bytes(raw)
    return out


def qualified(image, doc, sha):
    gate = doc.get("features", {}).get(FEATURE, {}).get("qualification", {})
    return gate.get("side") == "client" and gate.get("exe_sha256") == sha and bool(
        Resolver(image, doc).run()[2].get(FEATURE))


def cases(client, server):
    class EntityScreensSigdbTest(unittest.TestCase):
        @classmethod
        def setUpClass(cls):
            cls.image, cls.server = Image(client), Image(server)
            cls.tree = Tree(ROOT / "sigdb" / "symbols" / "client.json")
            cls.server_tree = Tree(ROOT / "sigdb" / "symbols" / "server.json")
            cls.doc = {
                "symbols": {n: d for n, d in cls.tree.doc["symbols"].items() if n in NAMES},
                "constants": {n: d for n, d in cls.tree.doc["constants"].items() if n in CONSTANTS},
                "features": {n: d for n, d in cls.tree.doc["features"].items() if n == FEATURE},
            }
            # An unrelated capability must survive every refusal fixture.
            cls.doc["constants"]["fixture/unrelated"] = {"value": 1}
            cls.doc["features"]["fixture.unrelated"] = {"constants": ["fixture/unrelated"]}
            cls.symbols, cls.constants, cls.features = Resolver(cls.image, cls.doc).run()
            cls.decoder = Cs(CS_ARCH_X86, CS_MODE_64)
            cls.decoder.detail = True
            cls.update = cls.decode_function(UPDATE)
            cls.dispatch = cls.decode_function(DISPATCH)

        @classmethod
        def decode_function(cls, entry):
            """{address: instruction} of a function and its chained unwind chunks (.pdata), decoded per chunk."""
            va, size = cls.image.sections[".pdata"]
            entries = [struct.unpack_from("<III", cls.image.img, va + 12 * k) for k in range(size // 12)]
            begin = next(e for e in entries if e[0] == entry)
            chunks, at = [begin], entries.index(begin) + 1
            while at < len(entries) and entries[at][0] == chunks[-1][1]:  # contiguous chained chunks
                chunks.append(entries[at])
                at += 1
            out = {}
            for lo, hi, _ in chunks:
                for i in cls.decoder.disasm(cls.image.img[lo:hi], lo):
                    out[i.address] = i
            return out

        def at(self, code, address, mnemonic, operands):
            self.assertIn(address, code, f"{address:#x} is not an instruction boundary")
            i = code[address]
            self.assertEqual((i.mnemonic, i.op_str), (mnemonic, operands), f"{address:#x}")

        def require_resolution(self):
            if not self.features.get(FEATURE):
                self.skipTest("signature resolution is checked separately")

        def assert_refused(self, edits, symbol=None, reason=None):
            image = changed(self.image, edits)
            symbols, _, features = Resolver(image, self.doc).run()
            self.assertFalse(features.get(FEATURE), features)
            self.assertTrue(features["fixture.unrelated"])
            self.assertFalse(qualified(image, self.doc, SHA))
            if symbol:
                self.assertFalse(symbols.get(symbol, {}).get("ok"), symbols.get(symbol))
                if reason:
                    self.assertIn(reason, symbols[symbol].get("error", ""))

        def branch_targets(self, code):
            return {i.operands[0].imm for i in code.values() if (i.mnemonic.startswith("j") or i.mnemonic == "call")
                    and i.operands and i.operands[0].type == X86_OP_IMM}

        # ---- resolution ----

        def test_pinned_images(self):
            for path, sha in ((client, SHA), (server, SERVER_SHA)):
                with path.open("rb") as stream:
                    self.assertEqual(hashlib.file_digest(stream, "sha256").hexdigest(), sha)
            self.assertFalse(self.tree.problems, self.tree.problems)
            self.assertFalse(self.server_tree.problems, self.server_tree.problems)

        def test_client_resolution_is_unique_and_function_scoped(self):
            self.assertEqual(set(self.doc["symbols"]), set(NAMES))
            self.assertEqual(set(self.doc["features"][FEATURE]["symbols"]), set(NAMES) | set(CAPTURED))
            self.assertEqual(set(self.doc["features"][FEATURE]["constants"]), set(CONSTANTS))
            for name, want in {**NAMES, **CAPTURED}.items():
                with self.subTest(symbol=name):
                    result = self.symbols.get(name, {})
                    self.assertTrue(result.get("ok"), f"{name}: {result or 'definition missing'}")
                    self.assertEqual(result["rva"], want)
            for name, want in NAMES.items():
                for spec in self.doc["symbols"][name]["find"]:
                    with self.subTest(pattern=name):
                        lo, hi = self.image.text_va, self.image.text_va + len(self.image.text)
                        if "scope" in spec:
                            lo = self.symbols[spec["scope"]["symbol"]]["rva"]
                            hi = min(hi, lo + spec["scope"]["size"])
                        else:
                            self.assertIn(name, UNSCOPED)
                        self.assertEqual(Resolver(self.image, {}).scan(parse(spec["pattern"])[0], lo, hi),
                                         [want - spec.get("offset", 0)])
            for name, want in CONSTANTS.items():
                with self.subTest(constant=name):
                    self.assertTrue(self.constants[name].get("ok"), self.constants[name])
                    self.assertEqual(self.constants[name]["value"], want)
                    self.assertEqual(len(re.findall(re.escape("{" + name + ":"), json.dumps(self.doc["symbols"]))),
                                     self.doc["constants"][name]["min_votes"], "min_votes is every capture")
            self.assertTrue(self.features.get(FEATURE), "ui.entity_screens is missing or unavailable")
            # The captured callees are the names kiln.ui and its siblings already measured on this build.
            record = json.loads((ROOT / "sigdb/builds/client" / f"{SHA}.json").read_text())["symbols"]
            self.assertEqual(int(record["ui/CraftingMenu"], 16), CAPTURED["ui/EntityScreenCraftingMenu"])
            self.assertEqual(int(record["ui/UiApp"], 16), CAPTURED["ui/EntityScreenUiApp"])
            self.assertEqual(int(record["ui/PlayerUiUpdate"], 16), UPDATE)
            print("RESOLVED client: " + ", ".join(f"{n}={a:#x}" for n, a in {**NAMES, **CAPTURED}.items()), flush=True)

        def test_measured_build_qualification(self):
            gate = self.doc["features"][FEATURE]["qualification"]
            self.assertEqual((gate.get("side"), gate.get("exe_sha256"), gate.get("level")), ("client", SHA, "static"))
            self.assertTrue(qualified(self.image, self.doc, SHA))
            self.assertFalse(qualified(self.image, self.doc, "0" * 64))
            self.assertFalse(qualified(self.image, self.doc, SERVER_SHA))
            overlay_sha = hashlib.sha256(client.read_bytes() + b"\x00").hexdigest()
            self.assertFalse(qualified(self.image, self.doc, overlay_sha), "identical code in another PE does not qualify")

        def test_no_other_capability_depends_on_these_anchors(self):
            mine = set(NAMES) | set(CAPTURED) | set(CONSTANTS)
            for name, definition in self.tree.doc["features"].items():
                if name != FEATURE:
                    with self.subTest(feature=name):
                        self.assertFalse((set(definition.get("symbols", [])) | set(definition.get("constants", []))) & mine)

        def test_zero_server_resolution(self):
            self.assertNotIn(FEATURE, self.server_tree.doc["features"])
            self.assertFalse((set(NAMES) | set(CAPTURED)) & set(self.server_tree.doc["symbols"]))
            symbols, _, features = Resolver(self.server, self.doc).run()
            self.assertFalse([n for n, r in symbols.items() if r.get("ok")], symbols)
            self.assertFalse(features.get(FEATURE))
            self.assertTrue(features["fixture.unrelated"])

        # ---- the player-UI update ----

        def test_merge_hook_site(self):
            self.require_resolution()
            # A 5-byte jump covers the first 7-byte instruction, a 14-byte jump exactly the two; neither rip-relative.
            first, second = self.update[MERGE], self.update[MERGE + 7]
            self.assertEqual((first.mnemonic, first.op_str), ("mov", "rdx, qword ptr [rbp + 0x1a0]"))
            self.assertEqual((second.mnemonic, second.op_str), ("lea", "rcx, [rsi + 0x1e60]"))
            self.assertEqual((first.size, second.size), (7, 7))
            for i in (first, second):
                self.assertFalse(any(op.type == X86_OP_MEM and op.mem.base == X86_REG_RIP for op in i.operands))
            self.at(self.update, MERGE + 14, "call", "0x1222f90")
            # No direct branch and no jump-table target of the update lands inside the 14 bytes; the merge itself is the
            # loop exit's fall-through and the empty stream's je.
            targets = self.branch_targets(self.update)
            table = struct.unpack_from("<6I", self.image.img, 0x2BEE34)  # the update's one jump table (+0x567d: jmp rcx)
            self.at(self.update, 0x2BDAB0, "jmp", "rcx")
            self.assertFalse({t for t in targets | set(table) if MERGE < t < MERGE + 14})
            jumps_to_merge = [a for a, i in self.update.items() if i.mnemonic.startswith("j") and i.operands and
                              i.operands[0].type == X86_OP_IMM and i.operands[0].imm == MERGE]
            self.assertEqual(jumps_to_merge, [UPDATE + 0x512])
            self.at(self.update, MERGE - 8, "movzx", "r14d, byte ptr [rbp + 0x2d5e8]")
            # rsi is the play data from its load (+0x158, [rbp + 0x220]) through the merge: no write to it between.
            self.at(self.update, UPDATE + 0x158, "mov", "rsi, qword ptr [rbp + 0x220]")
            rsi = (X86_REG_RSI, X86_REG_ESI, X86_REG_SI, X86_REG_SIL)
            writes = [hex(a) for a, i in self.update.items() if UPDATE + 0x158 < a < MERGE and
                      any(r in i.regs_access()[1] for r in rsi)]
            self.assertEqual(writes, [])
            # play.target and the screen are the same play data the event path uses at this point (rsi).
            self.at(self.update, UPDATE + 0x5B6, "mov", "rcx, rsi")

        def test_kilns_writes_are_the_games_own(self):
            self.require_resolution()
            # The accepted interaction: target = its host, then workshop = r9d, zero since +0x49e.
            self.at(self.update, UPDATE + 0x49E, "xor", "r9d, r9d")
            self.at(self.update, UPDATE + 0x4B2, "mov", "dword ptr [rsi + 0x2c50], eax")
            self.at(self.update, UPDATE + 0x4B8, "mov", "dword ptr [rsi + 0x2e48], r9d")
            # The screen event: target = its host, then setter(play, screen byte): no workshop clear on this path.
            self.at(self.update, UPDATE + 0x5BF, "mov", "dword ptr [rsi + 0x2c50], eax")
            self.at(self.update, UPDATE + 0x5C5, "movzx", "edx, byte ptr [rdx]")
            self.at(self.update, UPDATE + 0x5C8, "call", hex(SETTER))
            # Every write of play.target / play.workshop / play.hud in the update, in order: the two above, the
            # workshop read from the target, the maintenance's clears; none between the merge and the workshop read.
            fields = ("0x2c50]", "0x2e48]", "0x1cd8]")
            stores = [a for a, i in sorted(self.update.items()) if i.mnemonic == "mov" and
                      i.op_str.startswith("dword ptr [rsi + ") and i.op_str.split(",")[0].endswith(fields)]
            self.assertEqual([hex(a - UPDATE) for a in stores],
                             ["0x4b2", "0x4b8", "0x5bf", "0x14da", "0x269d", "0x28a7"])
            self.assertFalse([a for a in stores if MERGE <= a < UPDATE + 0x14DA])
            hud_writes = [a for a, i in self.update.items() if i.op_str.startswith("byte ptr [rsi + 0x1cd8]") and
                          i.mnemonic == "mov"]
            self.assertEqual(hud_writes, [], "the update itself never writes the screen byte")

        def test_order_inside_the_update(self):
            self.require_resolution()
            entity, gate, hydrate, keep = UPDATE + 0x75A, UPDATE + 0x1339, UPDATE + 0x14DA, UPDATE + 0x2651
            self.assertTrue(MERGE < entity < gate < hydrate < keep)
            self.at(self.update, entity, "mov", "dword ptr [rsi + 0x18], ecx")
            self.at(self.update, entity - 0x10, "call", "0x9bf9e0")
            self.at(self.update, UPDATE + 0x6F8, "mov", "rdi, qword ptr [rbp + 0x2d5e0]")  # the iterator
            # play.entity is the iterated entity: the same accessor the event paths compare the event's player with.
            self.at(self.update, UPDATE + 0x499, "call", "0x9bf9e0")
            self.at(self.update, UPDATE + 0x5A2, "call", "0x9bf9e0")
            # From the merge to the workshop read nothing leaves: no jump out of [merge, gate), and the gate skips the
            # read only when play.target is 0.
            out = [hex(a) for a, i in self.update.items() if MERGE <= a < gate and
                   (i.mnemonic.startswith("j") and i.operands and i.operands[0].type == X86_OP_IMM and
                    not MERGE <= i.operands[0].imm < gate or i.mnemonic in ("ret", "int3"))]
            self.assertEqual(out, [])
            self.at(self.update, gate, "cmp", "dword ptr [rsi + 0x2c50], ebx")
            self.at(self.update, gate + 6, "je", hex(UPDATE + 0x18DB))
            self.at(self.update, hydrate - 0x22, "mov", "r8, qword ptr [rbp + 0x2a0]")
            self.at(self.update, hydrate - 0x1B, "call", "0x9bf540")
            self.at(self.update, hydrate - 3, "mov", "eax, dword ptr [rcx + 0xc]")
            self.at(self.update, hydrate, "mov", "dword ptr [rsi + 0x2e48], eax")
            # The component lookup answers null for a null entity (an id the client does not have).
            lookup = {i.address: i for i in self.decoder.disasm(self.image.img[0x9BF540:0x9BF5B0], 0x9BF540)}
            self.at(lookup, 0x9BF546, "test", "r8, r8")
            self.at(lookup, 0x9BF54B, "test", "rdx, rdx")
            self.at(lookup, 0x9BF54E, "je", "0x9bf5a8")

        def test_workshop_is_client_crafting_interaction(self):
            catalog = json.loads((ROOT / "sigdb/types/client" / f"{SHA}.json").read_text())
            types = {t["qualifiedName"]: t for section in ("components", "events", "types")
                     for t in catalog.get(section, []) if isinstance(t, dict) and "qualifiedName" in t}
            cci = types["keen::ecs::ClientCraftingInteraction"]
            self.assertEqual(cci["size"], 16)
            self.assertEqual({f["name"]: f["offset"] for f in cci["fields"]},
                             {"craftingPropsInRange": 0, "nextRecipeComfortRequirement": 8, "workshopId": 12})
            self.assertEqual(CONSTANTS["ui/entity_screens.workshop_id"], 12)
            event = types["keen::ecs::OpenHudScreenEvent"]
            self.assertEqual({f["name"]: f["offset"] for f in event["fields"]},
                             {"playerEntityId": 8, "interactionHostId": 12, "screen": 16})
            # The update's event loop reads them at +0x10/+0x14/+0x18 of its stream slot (an 8-byte slot header).
            self.at(self.update, UPDATE + 0x576, "lea", "rcx, [rbx + 0x14]")
            self.at(self.update, UPDATE + 0x582, "lea", "rcx, [rbx + 0x18]")
            self.at(self.update, UPDATE + 0x589, "add", "rax, 0x10")

        def test_target_kept_on_crafting_screens_dropped_only_when_gone(self):
            self.require_resolution()
            keep = UPDATE + 0x2651
            self.at(self.update, keep, "movzx", "ecx, byte ptr [rsi + 0x1cd8]")
            self.at(self.update, keep + 7, "cmp", "cl, 1")
            self.at(self.update, keep + 0x10, "cmp", "cl, 0x30")
            self.at(self.update, keep + 0x19, "call", "0x1221c10")
            self.at(self.update, keep + 0x43, "call", "0x9a9360")
            self.at(self.update, keep + 0x4C, "mov", "dword ptr [rsi + 0x2c50], edi")
            for zero in (UPDATE + 0x25F1, UPDATE + 0x2610, UPDATE + 0x261E):
                self.at(self.update, zero, "xor", "edi, edi")
            # ClosesTarget(screen): a byte map over 0..0x35, 1 = drop the target.
            closes = {i for i in range(0x36) if self.image.img[0x1221C44 + i] == 1}
            self.assertEqual(closes, {29, 31, 32, 33, 36, 37})
            self.assertNotIn(HUD_NPC, closes)
            self.assertNotIn(HUD_STATION, closes)
            # Exists(iterator, id): a storage-map lookup by id (0 -> false); no floating point: no position, no distance.
            exists = list(self.decoder.disasm(self.image.img[0x9A9360:0x9A93CE], 0x9A9360))
            self.assertEqual([i.mnemonic for i in exists][-1], "ret")
            self.assertIn(("call", "0x9b4dc0"), [(i.mnemonic, i.op_str) for i in exists])
            self.assertFalse([i for i in exists if "xmm" in i.op_str or i.mnemonic.endswith(("ss", "sd", "ps"))])

        # ---- the setter ----

        def test_setter_is_a_leaf_writing_only_the_screen_bytes(self):
            self.require_resolution()
            code = list(self.decoder.disasm(self.image.img[SETTER:SETTER + SETTER_SIZE], SETTER))
            self.assertEqual(sum(i.size for i in code), SETTER_SIZE)
            self.assertFalse([i for i in code if i.mnemonic in ("call", "push", "pop") or "rsp" in i.op_str])
            self.assertEqual([i.address for i in code if i.mnemonic == "ret"], [SETTER + 0x7E, SETTER + 0xA4])
            stores = sorted({i.op_str.split(",")[0] for i in code if i.mnemonic == "mov" and i.op_str.startswith("byte ptr")})
            self.assertEqual(stores, ["byte ptr [r8 + 0x1cd8]", "byte ptr [r8 + 0x1cd9]", "byte ptr [rcx + 0x1cd8]",
                                      "byte ptr [rcx + 0x1cd9]"])
            ins = {i.address: i for i in code}
            self.at(ins, SETTER, "movzx", "r10d, byte ptr [rcx + 0x1cd8]")
            self.at(ins, SETTER + 0xB, "movzx", "r9d, dl")
            self.at(ins, SETTER + 0xF, "cmp", "r9b, r10b")
            self.at(ins, SETTER + 0x18, "cmp", "r9b, 2")
            self.at(ins, SETTER + 0x77, "mov", "byte ptr [r8 + 0x1cd8], r9b")  # every screen >= 2 ends here: current

        # ---- the HUD dispatcher ----

        def test_dispatcher_crafting_cases_need_target_and_workshop(self):
            self.require_resolution()
            switch = DISPATCH + 0xCAB
            self.at(self.dispatch, switch, "lea", "eax, [rbx - 2]")
            self.at(self.dispatch, switch + 3, "cmp", "eax, 0x2c")
            img = self.image.img

            def case(screen):
                return struct.unpack_from("<I", img, 0xBEA0B4 + 4 * img[0xBEA0D8 + screen - 2])[0]
            default = case(HUD_FACTORY)
            self.assertEqual((case(HUD_NPC), case(HUD_STATION)), (NAMES["ui/EntityScreenNpcCase"],
                                                                   NAMES["ui/EntityScreenStationCase"]))
            self.assertEqual(default, DISPATCH + 0xEEB, "FactoryCrafting has no crafting case")
            close, uiapp = NAMES["ui/EntityScreenClose"], CAPTURED["ui/EntityScreenUiApp"]
            for entry, target_je, workshop_load, workshop_je, craft in (
                (NAMES["ui/EntityScreenNpcCase"], 0x23, ("r9d", 0x29), 0x33, NAMES["ui/EntityScreenNpcCraft"]),
                (NAMES["ui/EntityScreenStationCase"], 0x23, ("edx", 0x25), 0x2D, NAMES["ui/EntityScreenStationCraft"]),
            ):
                with self.subTest(case=hex(entry)):
                    first = self.dispatch[entry]
                    self.assertEqual(first.address + first.size + first.operands[1].mem.disp, uiapp)
                    self.at(self.dispatch, entry + 0x19, "mov", "rax, qword ptr [rcx + 0x38]")  # the GameUi state's play
                    self.at(self.dispatch, entry + 0x1D, "cmp", "dword ptr [rax + 0x2c50], edi")
                    self.assertEqual(self.dispatch[entry + target_je].operands[0].imm, close)
                    reg, at = workshop_load
                    self.at(self.dispatch, entry + at, "mov", f"{reg}, dword ptr [rax + 0x2e48]")
                    self.assertEqual(self.dispatch[entry + workshop_je].mnemonic, "je")
                    self.assertEqual(self.dispatch[entry + workshop_je].operands[0].imm, close)
                    calls = [i for a, i in self.dispatch.items() if craft <= a < craft + 0x24 and i.mnemonic == "call"]
                    self.assertEqual([c.op_str for c in calls], [hex(CAPTURED["ui/EntityScreenCraftingMenu"])])
                    self.assertIn(("mov", "byte ptr [rbp + 0x1168], 1"),
                                  [(i.mnemonic, i.op_str) for a, i in self.dispatch.items() if craft <= a < craft + 0x24])
            # edi is zero in the dispatcher's body (the tests compare with it)
            self.at(self.dispatch, DISPATCH + 0xA4, "xor", "edi, edi")
            self.at(self.dispatch, close, "mov", "dl, 1")
            self.at(self.dispatch, close + 5, "call", hex(CAPTURED["ui/EntityScreenToggle"]))
            # PlayStateUi sends 25 and 27 the same way (one default case) before the dispatcher; NoUi is 0x33 there.
            psu = {i.address: i for i in self.decoder.disasm(img[0xC61135:0xC61163], 0xC61135)}
            self.at(psu, 0xC61135, "movzx", "edx, byte ptr [rdi + 0x1cd8]")
            self.at(psu, 0xC6113C, "lea", "eax, [rdx - 0x16]")
            m = lambda screen: img[0xC612B4 + screen - 0x16]  # noqa: E731
            self.assertEqual(m(HUD_STATION), m(HUD_NPC))
            self.assertIn(bytes([0x3C, HUD_NO_UI, 0x0F, 0x84]), img[PLAY_STATE_UI:PLAY_STATE_UI + 0x80])
            record = json.loads((ROOT / "sigdb/builds/client" / f"{SHA}.json").read_text())["constants"]
            self.assertEqual(int(record["ui/hud.no_ui"], 16), HUD_NO_UI)
            self.assertEqual(int(record["ui/play.target"], 16), CONSTANTS["ui/entity_screens.target"])
            self.assertEqual(int(record["ui/play.interaction"], 16), CONSTANTS["ui/entity_screens.workshop"])
            self.assertEqual(int(record["ui/play.hud_screen"], 16), CONSTANTS["ui/entity_screens.hud"])

        # ---- refusals ----

        def test_missing_or_mutated_anchor_refuses_only_entity_screens(self):
            self.require_resolution()
            for name, definition in self.doc["symbols"].items():
                spec = definition["find"][0]
                at = self.symbols[name]["rva"] - spec.get("offset", 0)
                with self.subTest(symbol=name):
                    self.assert_refused([(at, bytes([self.image.img[at] ^ 1]))], name, "0 matches")
            # The setter call target in the event site, the merge's own bytes, a crafting case's tests.
            for at in (UPDATE + 0x5C9, MERGE + 3, MERGE + 10, NAMES["ui/EntityScreenNpcCase"] + 0x19,
                       NAMES["ui/EntityScreenStationCase"] + 0x27):
                with self.subTest(byte=hex(at)):
                    self.assert_refused([(at, bytes([self.image.img[at] ^ 1]))])

        def test_capture_disagreement_refuses(self):
            self.require_resolution()
            # One of the maintenance's target captures names another field: the votes disagree.
            at = UPDATE + 0x2651 + 0x26 + 2
            self.assertEqual(self.image.img[at:at + 4], struct.pack("<I", 0x2C50))
            image = changed(self.image, [(at, struct.pack("<I", 0x2C54))])
            _, constants, features = Resolver(image, self.doc).run()
            self.assertIn("captures disagree", constants["ui/entity_screens.target"].get("error", ""))
            self.assertFalse(features[FEATURE])
            self.assertTrue(features["fixture.unrelated"])
            # The event site's call names the setter Kiln calls (pinned): another callee refuses.
            call = UPDATE + 0x5C8
            self.assertEqual(call + 5 + struct.unpack_from("<i", self.image.img, call + 1)[0], SETTER)
            self.assert_refused([(call + 1, struct.pack("<i", 0x1221E10 - (call + 5)))], "ui/EntityScreenEvent", "0 matches")

        def test_ambiguous_anchors_and_out_of_function_decoys(self):
            self.require_resolution()
            for name, definition in self.doc["symbols"].items():
                spec = definition["find"][0]
                size = parse(spec["pattern"])[2]
                at = self.symbols[name]["rva"] - spec.get("offset", 0)
                raw = self.image.img[at:at + size]
                outside = self.image.text_va + len(self.image.text) - size
                with self.subTest(symbol=name):
                    if "scope" not in spec:
                        self.assert_refused([(outside, raw)], name, "2+ matches")
                        continue
                    symbols, _, features = Resolver(changed(self.image, [(outside, raw)]), self.doc).run()
                    self.assertTrue(features[FEATURE], "an out-of-function decoy must not compete")
                    self.assertEqual(symbols[name]["rva"], self.symbols[name]["rva"])
                    scope = self.symbols[spec["scope"]["symbol"]]["rva"]
                    inside = scope + 0x80
                    self.assertTrue(inside + size <= at or at + size <= inside)
                    self.assert_refused([(inside, raw)], name, "2+ matches")

        # ---- the adapter ----

        def test_adapter_gate_names_and_values(self):
            source = (ROOT / "native/core/src/services/ui_native_entity_screens.cpp").read_text(encoding="utf-8")
            gate = self.doc["features"][FEATURE]["qualification"]["exe_sha256"]
            self.assertEqual(re.findall(r'kMeasuredClient = "([0-9a-f]{64})"', source), [gate])
            # v1's names (v2's chest, factory, altar and client view names are ui_entity_screens_v2_sigdb_test.py's)
            named = {n for n in re.findall(r'"(ui/[A-Za-z0-9_.]+)"', source)
                     if not n.startswith(("ui/entity_chest.", "ui/entity_factory.", "ui/entity_altar.", "ui/EntityChest",
                                          "ui/EntityFactory", "ui/EntityAltar", "ui/EntityView"))}
            self.assertEqual(named, {"ui/EntityScreenMerge", "ui/EntityScreenSetter", "ui/entity_screens.target",
                                     "ui/entity_screens.workshop", "ui/entity_screens.hud", "ui/entity_screens.entity"})
            self.assertTrue(named <= set(self.doc["features"][FEATURE]["symbols"]) | set(CONSTANTS))
            self.assertIn('"ui.entity_screens/PlayerUiMerge"', source)
            self.assertIn('"ui.entity_screens"', source)
            for name, value in re.findall(r'\{"(ui/entity_screens\.[a-z_]+)", (0x[0-9a-f]+)\}', source):
                with self.subTest(constant=name):
                    self.assertEqual(int(value, 16), CONSTANTS[name])
            screens = dict(re.findall(r"(kHud[A-Za-z]+) = (\d+)", source))
            v1 = {"kHudNone": "0", "kHudNoUi": str(HUD_NO_UI), "kHudStationCrafting": str(HUD_STATION),
                  "kHudNpcCrafting": str(HUD_NPC)}
            self.assertEqual({k: v for k, v in screens.items() if k in v1}, v1)
            self.assertEqual(set(screens) - set(v1), {"kHudStorageChest", "kHudFactory", "kHudFlameAltar", "kHudInGame"})
            header = (ROOT / "native/core/abi/services/kiln_ui_entity_screens.h").read_text(encoding="utf-8")
            self.assertFalse(re.findall(r"0x[0-9a-fA-F]{4,}", header), "the public header carries no game address")

    return EntityScreensSigdbTest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--client", type=Path, required=True)
    parser.add_argument("--server", type=Path, required=True)
    args = parser.parse_args()
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(cases(args.client, args.server))
    return 0 if unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
