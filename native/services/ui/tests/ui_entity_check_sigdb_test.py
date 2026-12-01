#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Statically qualify the server's check before a client opens a chest, factory or Flame Altar screen (ui.entity_check)
on explicit read-only PE copies of both game executables.

    python3 -I native/services/ui/tests/ui_entity_check_sigdb_test.py --client <client.exe> --server <server.exe>

Requires Capstone. No game code is run and no file is mutated. kiln.ui.entitycheck (ui_entity_check.cpp and its service)
calls the game's own target-selection test from a mid hook in the game's query update and stops it before its geometry
with a second mid hook; it copies the press's lock rules, calling the press's helpers; it decodes the press's sequence
for the screen it opens. Checked here, on the server exe and the client exe (which hosts worlds with the same code):
every name resolves once at its measured address; the client fragment only extends the server's; the candidate test,
the lock check and every helper are the same code on both; both hook sites are whole position-independent instructions
no branch lands in; the update's block, player id and permission byte are what the game passes to the candidate test;
every rule of the candidate test comes before the geometry site and refuses through the refusal exit, which returns
through the function's own epilogue; the arguments Kiln does not supply are read only by the geometry; each lock helper
answers "unlocked" when its enable flag is 0 and is a leaf (the daytime one calls leaves only); GuidToSeq is FNV-1a over
the 16 bytes; the sequence lookup is a leaf; the press's argument slots are BuffContainer, BasicPlayerInfos and Daytime;
the sequence's track and event layout and the OpenHudScreen event (client); the adapter's SHAs, names and values agree;
a changed, missing or ambiguous anchor turns off ui.entity_check only.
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
sys.path.insert(0, str(ROOT / "tools" / "typegen"))

from capstone import CS_ARCH_X86, CS_MODE_64, Cs  # noqa: E402
from capstone.x86 import X86_OP_IMM, X86_OP_MEM, X86_REG_RIP  # noqa: E402
from peimg import Image  # noqa: E402
from sides import merged  # noqa: E402
from sigdb_check import Resolver, parse  # noqa: E402

FEATURE = "ui.entity_check"
CSHA = "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77"
SSHA = "f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2"
QUERY_SIZE, CAND_SIZE, LOCK_SIZE = 0xB4B, 0x9A3, 0x4CF
# name -> (client rva, server rva)
NAMES = {
    "ui/EntityCheckQuery": (0x2AA360, 0xA77D0), "ui/EntityCheckQueryHook": (0x2AA5C2, 0xA7A32),
    "ui/EntityCheckCandidateCall": (0x2AAA27, 0xA7E97), "ui/EntityCheckCandidate": (0x2A5550, 0xA2D90),
    "ui/EntityCheckGeometry": (0x2A59FC, 0xA323C), "ui/EntityCheckRefusal": (0x2A5E9A, 0xA36DA),
    "ui/EntityCheckTracks": (0x2A5843, 0xA3083), "ui/EntityCheckLock": (0x2C5350, 0xB08A0),
    "ui/EntityCheckLockOffer": (0x2C54AD, 0xB09FD), "ui/EntityCheckLockRules": (0x2C559C, 0xB0AEC),
    "ui/EntityCheckLockWater": (0x2C567B, 0xB0BCB), "ui/EntityCheckLockSuccess": (0x2C56E3, 0xB0C33),
    "ui/EntityCheckBuffLock": (0x2A6430, 0xA3C70), "ui/EntityCheckToggleLock": (0x2A64D0, 0xA3D10),
    "ui/EntityCheckDaytimeLock": (0x2A6500, 0xA3D40), "ui/EntityCheckPermissions": (0x3B8410, 0x163040),
    "ui/EntityCheckGuidToSeq": (0x223400, 0x40720),
}
CAPTURED = {"ui/EntityCheckIterEntity": (0x9BF9E0, 0x65B870), "ui/EntityCheckDaytimeRange": (0xEA2C60, 0x949EB0),
            "ui/EntityCheckDaytimeDay": (0xEA2CA0, 0x949EF0), "ui/EntityCheckDaytimeNight": (0xEA4C90, 0x94BEE0),
            # captured from ui/EntityCheckTracks: its body is not unique (an identical lookup of another registry type)
            "ui/EntityCheckSequence": (0xE8B680, 0x9327C0),
            # the game's calls of what Kiln calls or resumes at: each must equal its body-pinned twin
            "ui/EntityCheckBuffLockCall": (0x2A6430, 0xA3C70), "ui/EntityCheckPermissionsCall": (0x3B8410, 0x163040),
            "ui/EntityCheckDaytimeLockCall": (0x2A6500, 0xA3D40), "ui/EntityCheckToggleLockCall": (0x2A64D0, 0xA3D10),
            "ui/EntityCheckGuidToSeqCall": (0x223400, 0x40720), "ui/EntityCheckCandidateCallee": (0x2A5550, 0xA2D90),
            "ui/EntityCheckGeometryExit": (0x2A5E9A, 0xA36DA)}
CLIENT_ONLY = {"ui/EntityCheckOpenHud": 0x2657E0}
CONSTANTS = {"ui/entity_check.player": 0xF90, "ui/entity_check.perm": 0xF88, "ui/entity_check.offer_offered": 0x2D,
             "ui/entity_check.offer_override": 0xC, "ui/entity_check.offer_default": 0x8,
             "ui/entity_check.lock_item": 0x10, "ui/entity_check.dyn_used": 0x1,
             "ui/entity_check.lock_permission": 0x14, "ui/entity_check.toggle_extinguished": 0x10,
             "ui/entity_check.lock_water": 0x19, "ui/entity_check.lock_success": 0xE0,
             "ui/entity_check.seq_tracks": 0x10, "ui/entity_check.seq_count": 0x14}
CLIENT_CONSTANTS = {"ui/entity_check.open_hud": 0x30F29E01, "ui/entity_check.open_hud_screen": 0x60}
UNSCOPED = {"ui/EntityCheckQuery", "ui/EntityCheckCandidate", "ui/EntityCheckLock", "ui/EntityCheckBuffLock",
            "ui/EntityCheckToggleLock", "ui/EntityCheckDaytimeLock", "ui/EntityCheckPermissions",
            "ui/EntityCheckGuidToSeq", "ui/EntityCheckOpenHud"}
HOOK_OFF, GEOMETRY_OFF, JOIN_OFF, REFUSAL_OFF = 0x262, 0x4AC, 0x4A4, 0x94A
BLOCK = -0x60  # the update's iterator block, rbp-relative (lea rdx,[rbp-0x60] in the patterns)
COMPONENTS = ("InteractionOfferRuntime", "InteractionLock", "DynamicInteractionLock", "BuffContainer",
              "ServerToggleState", "DynamicIsInWaterCheck")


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


def fragment(doc, names, constants):
    return {"symbols": {n: d for n, d in doc["symbols"].items() if n in names},
            "constants": {n: d for n, d in doc["constants"].items() if n in constants},
            "features": {n: d for n, d in doc["features"].items() if n == FEATURE}}


def cases(client, server):
    class EntityCheckSigdbTest(unittest.TestCase):
        @classmethod
        def setUpClass(cls):
            cls.images = {"c": Image(client), "s": Image(server)}
            cls.paths = {"c": client, "s": server}
            cls.docs = {"c": merged(ROOT / "sigdb" / "symbols" / "client.json"),
                        "s": merged(ROOT / "sigdb" / "symbols" / "server.json")}
            cls.frag = {}
            cls.res = {}
            for side in "cs":
                names = set(NAMES) | (set(CLIENT_ONLY) if side == "c" else set())
                consts = set(CONSTANTS) | (set(CLIENT_CONSTANTS) if side == "c" else set())
                f = fragment(cls.docs[side], names, consts)
                f["constants"]["fixture/unrelated"] = {"value": 1}
                f["features"]["fixture.unrelated"] = {"constants": ["fixture/unrelated"]}
                cls.frag[side] = f
                cls.res[side] = Resolver(cls.images[side], f).run()
            cls.md = Cs(CS_ARCH_X86, CS_MODE_64)
            cls.md.detail = True

        def rva(self, side, name):
            k = 0 if side == "c" else 1
            return {**NAMES, **CAPTURED}[name][k] if name in NAMES or name in CAPTURED else CLIENT_ONLY[name]

        def code(self, side, lo, size):
            img = self.images[side].img
            return {i.address: i for i in self.md.disasm(img[lo:lo + size], lo)}

        def at(self, code, address, mnemonic, operands):
            self.assertIn(address, code, f"{address:#x} is not an instruction boundary")
            self.assertEqual((code[address].mnemonic, code[address].op_str), (mnemonic, operands), f"{address:#x}")

        def norm(self, side, lo, size):
            out = []
            for i in self.code(side, lo, size).values():
                s = f"{i.mnemonic} {i.op_str}"
                s = re.sub(r"rip [+-] 0x[0-9a-f]+", "rip+X", s)
                s = re.sub(r"0x[0-9a-f]{5,}", "ADDR", s)
                out.append(s)
            return out

        def targets(self, code):
            return {i.operands[0].imm for i in code.values() if (i.mnemonic.startswith("j") or i.mnemonic == "call")
                    and i.operands and i.operands[0].type == X86_OP_IMM}

        def require(self, side):
            if not self.res[side][2].get(FEATURE):
                self.skipTest("signature resolution is checked separately")

        def refused(self, side, edits, symbol=None, reason=None):
            image = changed(self.images[side], edits)
            symbols, _, features = Resolver(image, self.frag[side]).run()
            self.assertFalse(features.get(FEATURE), features)
            self.assertTrue(features["fixture.unrelated"])
            if symbol:
                self.assertFalse(symbols.get(symbol, {}).get("ok"), symbols.get(symbol))
                if reason:
                    self.assertIn(reason, symbols[symbol].get("error", ""))

        # ---- resolution ----

        def test_pinned_images(self):
            for side, sha in (("c", CSHA), ("s", SSHA)):
                with self.paths[side].open("rb") as stream:
                    self.assertEqual(hashlib.file_digest(stream, "sha256").hexdigest(), sha)

        def test_resolution_is_unique_and_function_scoped(self):
            for side in "cs":
                symbols, constants, features = self.res[side]
                names = {**NAMES, **CAPTURED, **({n: (v, v) for n, v in CLIENT_ONLY.items()} if side == "c" else {})}
                feature = self.frag[side]["features"][FEATURE]
                self.assertEqual(set(feature["symbols"]), set(names))
                for name in names:
                    with self.subTest(side=side, symbol=name):
                        self.assertTrue(symbols.get(name, {}).get("ok"), symbols.get(name))
                        self.assertEqual(symbols[name]["rva"], self.rva(side, name))
                img = self.images[side]
                for name, definition in self.frag[side]["symbols"].items():
                    spec = definition["find"][0]
                    lo, hi = img.text_va, img.text_va + len(img.text)
                    if "scope" in spec:
                        lo = symbols[spec["scope"]["symbol"]]["rva"]
                        hi = min(hi, lo + spec["scope"]["size"])
                    else:
                        self.assertIn(name, UNSCOPED)
                    with self.subTest(side=side, pattern=name):
                        self.assertEqual(Resolver(img, {}).scan(parse(spec["pattern"])[0], lo, hi),
                                         [self.rva(side, name) - spec.get("offset", 0)])
                consts = {**CONSTANTS, **(CLIENT_CONSTANTS if side == "c" else {})}
                self.assertEqual(set(feature["constants"]), set(consts))
                text = json.dumps(self.frag[side]["symbols"])
                for name, want in consts.items():
                    with self.subTest(side=side, constant=name):
                        self.assertTrue(constants[name].get("ok"), constants[name])
                        self.assertEqual(constants[name]["value"], want)
                        self.assertEqual(len(re.findall(re.escape("{" + name + ":"), text)),
                                         self.frag[side]["constants"][name]["min_votes"], "min_votes is every capture")
                self.assertTrue(features[FEATURE])
            print("RESOLVED server: " + ", ".join(f"{n}={v[1]:#x}" for n, v in {**NAMES, **CAPTURED}.items()), flush=True)

        def test_client_fragment_only_extends_the_server_one(self):
            over = json.loads((ROOT / "sigdb/symbols/client.d/ui-entity-check.json").read_text())
            base = json.loads((ROOT / "sigdb/symbols/server.d/ui-entity-check.json").read_text())
            self.assertEqual(over["extends"], "server.d/ui-entity-check.json")
            self.assertEqual(set(over["symbols"]), set(CLIENT_ONLY))
            self.assertEqual(set(over["constants"]), set(CLIENT_CONSTANTS))
            self.assertFalse(set(over["symbols"]) & set(base["symbols"]))
            self.assertEqual(set(over["features"][FEATURE]["symbols"]) - set(CLIENT_ONLY),
                             set(base["features"][FEATURE]["symbols"]))

        def test_measured_build_qualification(self):
            for side, sha, other in (("c", CSHA, SSHA), ("s", SSHA, CSHA)):
                gate = self.frag[side]["features"][FEATURE]["qualification"]
                self.assertEqual((gate["side"], gate["exe_sha256"], gate["level"]),
                                 ("client" if side == "c" else "server", sha, "static"))
                self.assertNotEqual(gate["exe_sha256"], other)

        def test_no_other_capability_depends_on_these_anchors(self):
            mine = set(NAMES) | set(CAPTURED) | set(CLIENT_ONLY) | set(CONSTANTS) | set(CLIENT_CONSTANTS)
            for side in "cs":
                for name, definition in self.docs[side]["features"].items():
                    if name != FEATURE:
                        with self.subTest(side=side, feature=name):
                            used = set(definition.get("symbols", [])) | set(definition.get("constants", []))
                            self.assertFalse(used & mine)

        # ---- the same code on both exes ----

        def test_client_and_server_code_are_the_same(self):
            for name, size in (("ui/EntityCheckCandidate", CAND_SIZE), ("ui/EntityCheckLock", LOCK_SIZE),
                               ("ui/EntityCheckQuery", QUERY_SIZE), ("ui/EntityCheckBuffLock", 0x91),
                               ("ui/EntityCheckToggleLock", 0x22), ("ui/EntityCheckDaytimeLock", 0x92),
                               ("ui/EntityCheckPermissions", 0x2E), ("ui/EntityCheckGuidToSeq", 0x130),
                               ("ui/EntityCheckSequence", 0xAC)):
                with self.subTest(name=name):
                    both = {**NAMES, **CAPTURED}[name]
                    c, s = self.norm("c", both[0], size), self.norm("s", both[1], size)
                    self.assertEqual(c, s)

        # ---- the query update and the hook in it ----

        def test_query_hook_site(self):
            for side in "cs":
                self.require(side)
                upd = self.rva(side, "ui/EntityCheckQuery")
                code = self.code(side, upd, QUERY_SIZE)
                hook = upd + HOOK_OFF
                self.assertEqual(self.rva(side, "ui/EntityCheckQueryHook"), hook)
                ins = [code[hook], code[hook + 4], code[hook + 9]]
                self.assertEqual([(i.mnemonic, i.op_str) for i in ins],
                                 [("movups", "xmm13, xmmword ptr [rax]"), ("movups", "xmm12, xmmword ptr [rax + 0x10]"),
                                  ("movups", "xmm14, xmmword ptr [rax + 0x20]")])
                self.assertEqual(sum(i.size for i in ins), 14)
                for i in ins:
                    self.assertFalse(any(op.type == X86_OP_MEM and op.mem.base == X86_REG_RIP for op in i.operands))
                self.assertFalse({t for t in self.targets(code) if hook < t < hook + 14})
                self.assertFalse([i for i in code.values() if i.mnemonic == "jmp" and i.operands[0].type != X86_OP_IMM],
                                 "the update has no jump table that could land in the hook")
                # right before: IterEntity(iterator, &[rbp+player]) and PlayerPermissions(&[rbp+perm], id, infos)
                self.at(code, upd + 0x231, "lea", "rdx, [rbp + 0xf90]")
                self.at(code, upd + 0x238, "mov", "rcx, r14")
                self.at(code, upd + 0x23B, "call", hex(self.rva(side, "ui/EntityCheckIterEntity")))
                self.at(code, upd + 0x243, "lea", "rcx, [rbp + 0xf88]")
                self.at(code, upd + 0x24C, "call", hex(self.rva(side, "ui/EntityCheckPermissions")))
                # rbp is the update's frame pointer from its prologue on: never written again before the hook
                self.at(code, upd + 4, "lea", "rbp, [rsp - 0xf68]")
                writes = [hex(a) for a, i in code.items() if upd + 8 < a < hook and "rbp" in i.op_str.split(",")[0]
                          and i.op_str.split(",")[0].strip() in ("rbp", "ebp")]
                self.assertEqual(writes, [])
                # the block the iterator fills is the one the game hands the candidate test
                self.at(code, upd + 0x2F, "lea", "rdx, [rbp - 0x60]")
                call = self.rva(side, "ui/EntityCheckCandidateCall")
                self.at(code, call - 0x2A, "lea", "rdx, [rbp - 0x60]")
                self.at(code, call - 0x3F, "movzx", "eax, byte ptr [rbp + 0xf88]")
                self.at(code, call - 0x26, "mov", "byte ptr [rsp + 0x30], al")
                self.at(code, call, "call", hex(self.rva(side, "ui/EntityCheckCandidate")))
            # IterEntity writes the id through its second argument
            for side in "cs":
                it = self.code(side, self.rva(side, "ui/EntityCheckIterEntity"), 0x30)
                stores = [i.op_str for i in it.values() if i.mnemonic == "mov" and i.op_str.startswith("dword ptr [")]
                self.assertTrue(all(s.startswith(("dword ptr [rdx]", "dword ptr [r8]")) for s in stores), stores)

        # ---- the candidate test ----

        def test_candidate_rules_end_at_the_geometry_site(self):
            for side in "cs":
                self.require(side)
                lo = self.rva(side, "ui/EntityCheckCandidate")
                code = self.code(side, lo, CAND_SIZE)
                geo, refusal, join = lo + GEOMETRY_OFF, lo + REFUSAL_OFF, lo + JOIN_OFF
                self.assertEqual((self.rva(side, "ui/EntityCheckGeometry"), self.rva(side, "ui/EntityCheckRefusal")),
                                 (geo, refusal))
                first = [code[geo], code[geo + 5], code[geo + 12]]
                self.assertEqual([(i.mnemonic, i.op_str) for i in first],
                                 [("lea", "rcx, [rsp + 0x50]"), ("mov", "rax, qword ptr [rbp + 0x170]"),
                                  ("mov", "r9d, esi")])
                self.assertEqual(sum(i.size for i in first), 15)
                for i in first:
                    self.assertFalse(any(op.type == X86_OP_MEM and op.mem.base == X86_REG_RIP for op in i.operands))
                self.assertFalse({t for t in self.targets(code) if geo < t < geo + 15})
                self.assertIn(join, self.targets(code))
                self.at(code, join, "movss", code[join].op_str)
                self.assertEqual(join + code[join].size, geo)
                # the refusal exit: out = {6,0,0,0}, then the epilogue every refusal takes
                self.at(code, refusal + 0xE, "mov", "byte ptr [r15], 6")
                epi = code[refusal + 0x12].operands[0].imm
                self.at(code, epi, "mov", "rbx, qword ptr [rsp + 0x250]")
                self.at(code, epi + 0x8, "mov", "rax, r15")
                rets = [a for a, i in code.items() if epi <= a < epi + 0x30 and i.mnemonic == "ret"]
                self.assertEqual(len(rets), 1)
                # every jump out of the rule section goes to the refusal exit, the spark exit or stays inside
                spark = lo + 0xCE
                self.at(code, lo + 0xCA, "mov", "byte ptr [r15], 0x1e")
                self.assertEqual(code[spark].operands[0].imm, epi)
                outs = {i.operands[0].imm for a, i in code.items() if lo <= a < join and i.mnemonic.startswith("j")
                        and i.operands and i.operands[0].type == X86_OP_IMM and not lo <= i.operands[0].imm <= join}
                self.assertEqual(outs, {refusal, epi})
                self.assertFalse([i for a, i in code.items() if lo <= a < geo and i.mnemonic in ("ret", "int3")])
                # r15 is out from +0x2a on and nothing in the rules writes it; the only non-stack stores are into out
                self.at(code, lo + 0x2A, "mov", "r15, rcx")
                for a, i in code.items():
                    if lo + 0x2D < a < geo:
                        dst = i.op_str.split(",")[0]
                        if i.mnemonic.startswith("mov") and "ptr [" in dst:
                            self.assertTrue(any(r in dst for r in ("rsp", "rbp", "r15")), f"{a:#x} {i.op_str}")
                        self.assertFalse(i.mnemonic in ("mov", "lea") and dst.strip() == "r15", f"{a:#x}")
                # the arguments Kiln does not supply (r8 home, a5, a6, the float) are read only from the geometry on;
                # the permission byte (a7) is read by the rules
                for a, i in code.items():
                    for slot in ("[rbp + 0x160]", "[rbp + 0x170]", "[rbp + 0x178]", "[rbp + 0x188]"):
                        if slot in i.op_str:
                            self.assertGreaterEqual(a, geo, f"{a:#x} reads {slot} before the geometry")
                self.at(code, lo + 0x2F3, "movzx", "r13d, byte ptr [rbp + 0x180]")
                self.at(code, lo + 0x7, "mov", "qword ptr [rax + 0x18], r8")

        # ---- the press's lock helpers ----

        def test_lock_helpers(self):
            for side in "cs":
                self.require(side)
                checks = (("ui/EntityCheckBuffLock", 0x91, "byte ptr [rcx + 0x64]"),
                          ("ui/EntityCheckToggleLock", 0x22, "byte ptr [rcx + 0x3c]"),
                          ("ui/EntityCheckDaytimeLock", 0x92, "byte ptr [rcx + 0xa0]"))
                for name, size, flag in checks:
                    lo = self.rva(side, name)
                    code = self.code(side, lo, size)
                    with self.subTest(side=side, helper=name):
                        cmp = [i for i in code.values() if i.mnemonic == "cmp" and i.op_str == flag + ", 0"]
                        self.assertEqual(len(cmp), 1)
                        je = next(i for i in code.values() if i.address > cmp[0].address and i.mnemonic == "je")
                        tgt = code[je.operands[0].imm]
                        path = [i for a, i in sorted(code.items()) if a >= tgt.address][:6]
                        self.assertTrue(any((i.mnemonic, i.op_str) in (("xor", "al, al"),) for i in path),
                                        f"{name}: the disabled path answers 0")
                        stores = [i for i in code.values() if i.mnemonic.startswith("mov") and
                                  i.op_str.split(",")[0].startswith(("byte ptr", "dword ptr", "qword ptr")) and
                                  "rsp" not in i.op_str.split(",")[0]]
                        self.assertEqual(stores, [], f"{name} stores into memory")
                        calls = [i.operands[0].imm for i in code.values() if i.mnemonic in ("call", "jmp") and
                                 i.operands and i.operands[0].type == X86_OP_IMM and not lo <= i.operands[0].imm < lo + size]
                        if name != "ui/EntityCheckDaytimeLock":
                            self.assertEqual(calls, [])
                        else:
                            leaves = {self.rva(side, n) for n in ("ui/EntityCheckDaytimeRange", "ui/EntityCheckDaytimeDay",
                                                                  "ui/EntityCheckDaytimeNight")}
                            self.assertEqual(set(calls), leaves)
                            for leaf in leaves:
                                lc = list(self.md.disasm(self.images[side].img[leaf:leaf + 0x40], leaf))
                                end = next(k for k, i in enumerate(lc) if i.mnemonic == "ret")
                                body = lc[:end + 1]
                                if any(i.mnemonic == "ret" for i in lc[end + 1:end + 8]):
                                    body = lc[:next(k for k, i in enumerate(lc) if k > end and i.mnemonic == "ret") + 1]
                                self.assertFalse([i for i in body if i.mnemonic in ("call", "jmp") or
                                                  (i.mnemonic.startswith("mov") and "ptr [" in i.op_str.split(",")[0])])
                # PlayerPermissions: a leaf storing only through its out argument
                lo = self.rva(side, "ui/EntityCheckPermissions")
                code = self.code(side, lo, 0x2E)
                self.at(code, lo, "lea", "eax, [rdx - 1]")
                self.at(code, lo + 3, "cmp", "eax, 0x3fe")
                self.assertEqual({i.op_str.split(",")[0] for i in code.values() if i.mnemonic == "mov" and "ptr" in
                                  i.op_str.split(",")[0]}, {"byte ptr [rcx]"})
                self.assertFalse([i for i in code.values() if i.mnemonic == "call"])
                # GuidToSeq: zero GUID -> 0, else FNV-1a 32 over the 16 bytes in memory order
                lo = self.rva(side, "ui/EntityCheckGuidToSeq")
                code = list(self.code(side, lo, 0x130).values())
                self.assertEqual(sum(1 for i in code if i.mnemonic == "imul" and i.op_str.endswith("0x1000193")), 16)
                self.assertTrue(any(i.mnemonic == "xor" and i.op_str.endswith("0x811c9dc5") for i in code))
                self.assertFalse([i for i in code if i.mnemonic == "call" or
                                  (i.mnemonic.startswith("mov") and "ptr [" in i.op_str.split(",")[0] and
                                   "rsp" not in i.op_str.split(",")[0])])
                # the sequence lookup: a leaf
                lo = self.rva(side, "ui/EntityCheckSequence")
                code = list(self.code(side, lo, 0xAC).values())
                self.assertFalse([i for i in code if i.mnemonic == "call" or
                                  (i.mnemonic.startswith("mov") and "ptr [" in i.op_str.split(",")[0] and
                                   "rsp" not in i.op_str.split(",")[0])])
            # FNV-1a over 16 bytes as the adapter recomputes it (a check of the oracle the host tests use)
            self.assertEqual(fnv("keen::ecs::InteractionLock"), 0xFBA1F222)

        def test_press_slots_and_components(self):
            # The lock check's helper arguments: [rsi+0x18] the presser's BuffContainer (its three lists of 12-byte
            # entries at +0, +0x30, +0xf0, 4/16/16 long: foodBuffs, genericBuffs, genericDebuffs), [rsi+0x3c8]
            # BasicPlayerInfos, [rsi+0x408] the Daytime singleton (the program catalog's lists of the press).
            catalog = json.loads((ROOT / "sigdb/programs/server" / f"{SSHA}.json").read_text())
            press = next(p for p in catalog["programs"] if p["name"] == "player_control_action_sequence")
            self.assertEqual(press["lists"]["read"][0], "BuffContainer")
            self.assertEqual(press["lists"]["sys_read"].index("BasicPlayerInfos"), 2)
            self.assertEqual(press["lists"]["sys_read"].index("g38_daytime::Daytime"), 10)
            for name in ("DynamicInteractionLock", "InteractionOfferRuntime", "DynamicIsInWaterCheck", "ServerToggleState"):
                self.assertIn(name, press["lists"]["other_read"])
            self.assertIn("InteractionLock", press["lists"]["other_tpl"])
            # sys_read slots are 8 bytes from 0x3b8 (BasicPlayerInfos third, Daytime eleventh), as the code reads them
            self.assertEqual(0x3B8 + 8 * 2, 0x3C8)
            self.assertEqual(0x3B8 + 8 * 10, 0x408)
            types = json.loads((ROOT / "sigdb/types/server" / f"{SSHA}.json").read_text())
            by = {t["qualifiedName"]: t for t in types["types"] if isinstance(t, dict) and "qualifiedName" in t}
            buff = {f["name"]: f["offset"] for f in by["keen::ecs::BuffContainer"]["fields"]}
            self.assertEqual((buff["foodBuffs"], buff["genericBuffs"], buff["genericDebuffs"]), (0, 0x30, 0xF0))
            offer = {f["name"]: f["offset"] for f in by["keen::ecs::InteractionOfferRuntime"]["fields"]}
            self.assertEqual((offer["isOffered"], offer["overrideSequence"], offer["defaultSequence"]), (0x2D, 0xC, 8))
            lock = {f["name"]: f["offset"] for f in by["keen::ecs::InteractionLock"]["fields"]}
            self.assertEqual((lock["requiredItem"], lock["requiredPermission"], lock["enableWaterLock"],
                              lock["successfulAttempt"], lock["enableToggleLock"], lock["enableBuffLock"],
                              lock["enableDaytimeLock"]), (0x10, 0x14, 0x19, 0xE0, 0x3C, 0x64, 0xA0))
            toggle = {f["name"]: f["offset"] for f in by["keen::ecs::ServerToggleState"]["fields"]}
            self.assertEqual(toggle["isExtinguished"], 0x10)
            self.assertEqual(by["keen::ecs::InteractionLock"]["hash"], "0xFBA1F222")
            for side in "cs":
                img = self.images[side].img
                for name in COMPONENTS:
                    with self.subTest(side=side, component=name):
                        self.assertIn(b"keen::ecs::" + name.encode() + b"\x00", img)
            for name, h in (("InteractionOfferRuntime", 0x78EE0F23), ("BuffContainer", 0x39B3D879),
                            ("ServerToggleState", 0xE996DA6D), ("DynamicInteractionLock", 0x7CD057A3),
                            ("DynamicIsInWaterCheck", 0x3AC9045A)):
                self.assertEqual(fnv("keen::ecs::" + name), h)

        # ---- the screen a sequence opens ----

        def test_sequence_layout_and_open_hud_event(self):
            # client: actor_client_play's OpenHudScreen case: event type, payload = event+4 + rel, screen at +0x60,
            # into OpenHudScreenEvent (hash 0xfe6077fc, 24 bytes) +0x10 = screen (reflection)
            self.require("c")
            img = self.images["c"].img
            case = CLIENT_ONLY["ui/EntityCheckOpenHud"]
            code = self.code("c", case, 0xE8)
            self.at(code, case, "cmp", "ecx, 0x30f29e01")
            self.at(code, case + 0xC, "movsxd", "rcx, dword ptr [rax + 4]")
            self.at(code, case + 0x1B, "lea", "rsi, [rcx + 0x64]")
            self.at(code, case + 0x1F, "add", "rsi, rax")
            self.at(code, case + 0x3D, "mov", "edx, 0xfe6077fc")
            self.at(code, case + 0x42, "mov", "r8d, 0x18")
            self.at(code, case + 0xDC, "movzx", "eax, byte ptr [rsi]")
            self.at(code, case + 0xDF, "mov", "byte ptr [rbx + 0x10], al")
            types = json.loads((ROOT / "sigdb/types/client" / f"{CSHA}.json").read_text())
            by = {t["qualifiedName"]: t for t in types["types"] if isinstance(t, dict) and "qualifiedName" in t}
            ev = by["keen::ecs::OpenHudScreenEvent"]
            self.assertEqual((ev["hash"], ev["size"]), ("0xFE6077FC", 24))
            self.assertEqual({f["name"]: f["offset"] for f in ev["fields"]}["screen"], 0x10)
            screens = {v["name"]: v["value"] for v in by["keen::HudScreenType"]["values"]}
            self.assertEqual((screens["StorageChest"], screens["FactoryCrafting"], screens["FlameAltar"]), (22, 28, 12))
            # the track the actor plays (C 0xe8b790): sequence +0x10 self-relative tracks, +0x14 count, stride 0x48
            tr = self.code("c", 0xE8B790, 0x5F)
            self.at(tr, 0xE8B7B9, "mov", "eax, dword ptr [rax + 0x14]")
            self.at(tr, 0xE8B7C1, "movsxd", "rax, dword ptr [r8 + 0x10]")
            self.at(tr, 0xE8B7DD, "lea", "rcx, [r8 + rax]")
            self.at(tr, 0xE8B7E1, "lea", "rax, [rdx + rdx*8]")
            self.at(tr, 0xE8B7E5, "lea", "rax, [rcx + rax*8]")
            # the event walk (C 0x217680, S 0x34620, the same code): track +0 self-relative events, +4 count, stride 12,
            # event +0 type, +4 self-relative payload
            for side, walk in (("c", 0x217680), ("s", 0x34620)):
                wc = self.code(side, walk, 0x1F8)
                self.at(wc, walk + 0x2E, "mov", "eax, dword ptr [rdx + 4]")
                self.at(wc, walk + 0x70, "movsxd", "r9, dword ptr [r15]")
                self.at(wc, walk + 0x81, "movsxd", "r8, dword ptr [rdx + rbp + 4]")
                self.at(wc, walk + 0x1D4, "add", "rbp, 0xc")
                self.at(wc, walk + 0x1CD, "mov", "eax, dword ptr [r15 + 4]")
            self.assertEqual(self.norm("c", 0x217680, 0x1F8), self.norm("s", 0x34620, 0x1F8))

        # ---- refusals ----

        def test_missing_or_mutated_anchor_refuses_only_entity_check(self):
            for side in "cs":
                self.require(side)
                for name, definition in self.frag[side]["symbols"].items():
                    spec = definition["find"][0]
                    at = self.res[side][0][name]["rva"] - spec.get("offset", 0)
                    with self.subTest(side=side, symbol=name):
                        self.refused(side, [(at, bytes([self.images[side].img[at] ^ 1]))], name, "0 matches")
                # a hook site's own bytes
                for name, k in (("ui/EntityCheckQueryHook", 5), ("ui/EntityCheckGeometry", 3)):
                    at = self.rva(side, name) + k
                    with self.subTest(side=side, byte=hex(at)):
                        self.refused(side, [(at, bytes([self.images[side].img[at] ^ 1]))])

        def test_capture_disagreement_refuses(self):
            for side in "cs":
                self.require(side)
                call = self.rva(side, "ui/EntityCheckCandidateCall")
                perm = call - 0x3F + 3
                self.assertEqual(self.images[side].img[perm:perm + 4], struct.pack("<I", 0xF88))
                image = changed(self.images[side], [(perm, struct.pack("<I", 0xF8C))])
                _, constants, features = Resolver(image, self.frag[side]).run()
                self.assertIn("captures disagree", constants["ui/entity_check.perm"].get("error", ""))
                self.assertFalse(features[FEATURE])
                self.assertTrue(features["fixture.unrelated"])

        def test_ambiguous_anchors_and_out_of_function_decoys(self):
            # Every pattern's bytes, to place a decoy where it overwrites none of them.
            def spans(side):
                out = []
                for n, d in self.frag[side]["symbols"].items():
                    sp = d["find"][0]
                    at = self.res[side][0][n]["rva"] - sp.get("offset", 0)
                    out.append((at, at + parse(sp["pattern"])[2]))
                return out

            text = json.dumps
            for side in "cs":
                self.require(side)
                img = self.images[side]
                taken = spans(side)
                captured = set(re.findall(r"\{(ui/[A-Za-z]+):rel32\}", text(self.frag[side]["symbols"])))
                for name, definition in self.frag[side]["symbols"].items():
                    spec = definition["find"][0]
                    size = parse(spec["pattern"])[2]
                    at = self.res[side][0][name]["rva"] - spec.get("offset", 0)
                    raw = img.img[at:at + size]
                    outside = img.text_va + len(img.text) - size
                    with self.subTest(side=side, symbol=name):
                        if "scope" not in spec:
                            if name in captured:
                                # Another anchor's call names it: its own pattern failing (2+ matches) leaves the
                                # captured address, which is the one the game calls.
                                symbols, _, features = Resolver(changed(img, [(outside, raw)]), self.frag[side]).run()
                                self.assertTrue(features[FEATURE])
                                self.assertEqual(symbols[name]["rva"], self.res[side][0][name]["rva"])
                                self.assertIn("captured by", symbols[name]["source"])
                            else:
                                self.refused(side, [(outside, raw)], name, "2+ matches")
                            continue
                        symbols, _, features = Resolver(changed(img, [(outside, raw)]), self.frag[side]).run()
                        self.assertTrue(features[FEATURE], "an out-of-function decoy must not compete")
                        scope = self.res[side][0][spec["scope"]["symbol"]]["rva"]
                        inside = next(p for p in range(scope + 0x10, scope + spec["scope"]["size"] - size, 0x10)
                                      if all(p + size <= lo or hi <= p for lo, hi in taken))
                        image = changed(img, [(inside, raw)])
                        symbols, _, features = Resolver(image, self.frag[side]).run()
                        self.assertFalse(features.get(FEATURE))
                        self.assertTrue(features["fixture.unrelated"])
                        self.assertIn("2+ matches", symbols[name].get("error", ""))

        # ---- the adapter ----

        def test_adapter_gate_names_and_values(self):
            src = ROOT / "native/core/src/services/ui_entity_check_service.cpp"
            logic = ROOT / "native/core/src/services/ui_entity_check.cpp"
            if not src.is_file():
                self.skipTest("kiln.ui.entitycheck is not in this tree yet (step 1: anchors only)")
            text = logic.read_text(encoding="utf-8")
            source = src.read_text(encoding="utf-8") + text
            self.assertEqual(sorted(set(re.findall(r'"([0-9a-f]{64})"', source))), sorted({CSHA, SSHA}))
            named = set(re.findall(r'"(ui/[A-Za-z0-9_.]+)"', source))
            calls = {"ui/EntityCheckBuffLockCall", "ui/EntityCheckToggleLockCall", "ui/EntityCheckDaytimeLockCall",
                     "ui/EntityCheckPermissionsCall", "ui/EntityCheckGuidToSeqCall", "ui/EntityCheckCandidateCallee",
                     "ui/EntityCheckGeometryExit"}
            self.assertEqual(named, {"ui/EntityCheckQueryHook", "ui/EntityCheckCandidate", "ui/EntityCheckGeometry",
                                     "ui/EntityCheckRefusal", "ui/EntityCheckBuffLock", "ui/EntityCheckToggleLock",
                                     "ui/EntityCheckDaytimeLock", "ui/EntityCheckPermissions", "ui/EntityCheckGuidToSeq",
                                     "ui/EntityCheckSequence"} | calls | set(CONSTANTS) | set(CLIENT_CONSTANTS))
            self.assertTrue(calls <= set(CAPTURED))
            for name, value in re.findall(r'\{"(ui/entity_check\.[a-z_]+)", (0x[0-9a-f]+)\}', source):
                with self.subTest(constant=name):
                    self.assertEqual(int(value, 16), {**CONSTANTS, **CLIENT_CONSTANTS}[name])
            self.assertEqual(len(re.findall(r'\{"(ui/entity_check\.[a-z_]+)", (0x[0-9a-f]+)\}', source)),
                             len(CONSTANTS) + len(CLIENT_CONSTANTS))
            for k, v in (("kBlock", BLOCK), ("kTrackStride", 0x48), ("kEventStride", 12), ("kOpenHudType", 0x30F29E01),
                         ("kOpenHudScreen", 0x60), ("kSparkOut", 0x1E), ("kRefusedOut", 6), ("kBuffEnable", 0x64),
                         ("kDaytimeEnable", 0xA0)):
                m = re.search(rf"\b{k} = (-?0x[0-9a-fA-F]+|-?\d+)", text)
                self.assertTrue(m, k)
                self.assertEqual(int(m.group(1), 0), v, k)
            for name in COMPONENTS:
                self.assertIn(f'"keen::ecs::{name}"', text)
            for label in ("ui.entity_check/QueryHook", "ui.entity_check/Geometry"):
                self.assertIn(f'"{label}"', text)
            header = (ROOT / "native/core/abi/services/kiln_ui_entity_check.h").read_text(encoding="utf-8")
            self.assertFalse(re.findall(r"0x[0-9a-fA-F]{4,}", header), "the public header carries no game address")

    return EntityCheckSigdbTest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--client", type=Path, required=True)
    parser.add_argument("--server", type=Path, required=True)
    args = parser.parse_args()
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(cases(args.client, args.server))
    return 0 if unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
