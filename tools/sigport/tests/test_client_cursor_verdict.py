# SPDX-License-Identifier: MIT
"""Read-only exact-build checks for the cursor's verdict that kiln.client's building input clears (sigdb feature
client.cursor_verdict, sigdb/symbols/client.d/client-input.json, docs/re/client.md "The cursor's verdict"); these tests
never execute a game binary.

The game client sends, with its cursor's two transforms, its own cursor's verdict on them: two keen::ecs::CursorFlags
words (ClientPlayerInput +872 primary, +876 secondary). The server's cursor program (server_cursor_no_prediction: the
hosted world's inside the client exe, the dedicated server's in enshrouded_server.exe) judges the received transforms
itself (rules/CursorFlags: the actor state, an "area occupied" collider query, the rest of its checks), then ORs four bits
of the received verdict into ServerCursor's flags: InvalidCursorTransform 0, InvalidSurfaceNormal 10, DisableCursor 15,
AreaOccupied 8. A placement runs only when those flags are 0. So a mod's placement at P, sent as the player's input, was
refused whenever the player's own crosshair was invalid (on the sky). Kiln clears those four bits of both words while a
mod's placement input is active; of the four, only the surface normal is a check of the spot the server never makes.

    KILN_VERDICT_CLIENT_EXE=<read-only copy of enshrouded.exe 26430625> \\
    KILN_VERDICT_SERVER_EXE=<read-only copy of enshrouded_server.exe 26430253> \\
        python3 -I -m unittest tools/sigport/tests/test_client_cursor_verdict.py
"""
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
CLIENT_ENV = "KILN_VERDICT_CLIENT_EXE"
SERVER_ENV = "KILN_VERDICT_SERVER_EXE"
SHA = "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77"  # client 26430625
SERVER_SHA = "f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2"  # server 26430253
FRAGMENT = ROOT / "sigdb/symbols/client.d/client-input.json"
CORE = ROOT / "native/core/src/services/client_building_input.cpp"
CLIENT_CPP = ROOT / "native/core/src/services/client.cpp"
FEATURE = "client.cursor_verdict"
COPY = "@client/CursorVerdictCopy"
MERGE = "@client/HostedCursorMerge"
FLAGS = "client/cpi.cursor_flags"
# keen::ecs::CursorFlag: the four bits the server takes from the player's own cursor
VERDICT = {"InvalidCursorTransform": 0, "AreaOccupied": 8, "InvalidSurfaceNormal": 10, "DisableCursor": 15}
MERGE_ORDER = [0, 10, 15, 8]  # the order the server's merge tests them in (26430625)
MERGED = {"client/verdict.merge_normal": 10, "client/verdict.merge_disable": 15, "client/verdict.merge_occupied": 8}
NOT_THE_SERVERS = (1 << 10) | (1 << 15)  # the two of them the server's own checks never set

# client 26430625
C_COPY = 0x29608F             # client_cursor: the secondary transform's last qword (load, store), then the two verdict stores
C_COPY_PRIMARY = 0x29609D     # mov eax, [rsi + 0x80] (ClientCursor.primaryFlags); mov [r13 + 0x368], eax
C_COPY_SECONDARY = 0x2960AA   # mov eax, [rsi + 0x84] (secondaryFlags); mov [r13 + 0x36c], eax
C_TRANSFORMS = 0x296036       # client_cursor's first store into the record: movups [r13 + 0x2f8], cursorInput
C_PROGRAM = (0x297840, 0x299363)  # the hosted world's server_cursor_no_prediction
C_INPUT = 0x2979E7            # lea r15, [rax + 0x300]: PlayerInput.fromClient.cursorInput
C_ZERO = (0x29893B, 0x298982)  # ServerCursor.primaryFlags / secondaryFlags = 0
C_JUDGE = (0x2989F1, 0x298A63)  # rules/CursorFlags on the received primary / secondary transform
C_MERGE = (0x298A68, 0x298AE0, 0x298B58)  # the primary block, the secondary block, the end
C_FLAGS_FN = (0x29BFB0, 0x29C24C)  # rules/CursorFlags
C_MAIN_CHECKS = (0x29AD70, 0x29BFB0)  # its main checks (every chunk of 0x29ad70 lies inside)
C_ACTOR = 0x29C074            # or dword [rbx], 1: InvalidCursorTransform from the actor state
C_QUERY = 0x29C1F1            # the "area occupied" collider query
C_OCCUPIED = 0x29C1FC         # or dword [rbx], 0x100
C_CLIENT_VERDICT = 0x2994D0   # the client's own verdict on its ray (client_cursor only)
C_NORMAL = 0x299B57           # mov dl, 0xa; mov rcx, r12; call the bit setter: InvalidSurfaceNormal
C_BIT_SETTER = 0x29C250
# server 26430253
S_PROGRAM = (0x9CBD0, 0x9E6E3)
S_INPUT = 0x9CD77
S_ZERO = (0x9DCBB, 0x9DD02)
S_JUDGE = (0x9DD71, 0x9DDE3)
S_MERGE = (0x9DDE8, 0x9DE60, 0x9DED8)
S_FLAGS_FN = (0x9FB20, 0x9FDBC)
S_MAIN_CHECKS = (0x9E850, 0x9FB20)
S_ACTOR = 0x9FBE4
S_QUERY = 0x9FD61
S_OCCUPIED = 0x9FD6C

_TYPES = {}


def reflected(side, qualified):
    if side not in _TYPES:
        sha = SHA if side == "client" else SERVER_SHA
        doc = json.loads((ROOT / f"sigdb/types/{side}/{sha}.json").read_text())
        _TYPES[side] = {t.get("qualifiedName"): t for t in doc["types"]}
    return _TYPES[side][qualified]


def fields(side, qualified):
    return {f["name"]: f["offset"] for f in reflected(side, qualified)["fields"]}


def disasm(image, lo, hi):
    import capstone
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    return list(md.disasm(bytes(image.img[lo:hi]), lo))


def merge_block(image, lo, hi):
    """One merge block: the received word it reads ([r15 + disp]) and what it ORs into ServerCursor, [(bit, disp, imm)],
    each OR skipped by a conditional jump on its bit."""
    ins = disasm(image, lo, hi)
    reads = [int(m[1], 16) for i in ins if i.mnemonic == "mov"
             for m in [re.fullmatch(r"ebx, dword ptr \[r15 \+ (0x[0-9a-f]+)\]", i.op_str)] if m]
    merges = []
    for k, i in enumerate(ins):
        if i.mnemonic == "test" and i.op_str == "bl, 1":
            bit = 0
        elif i.mnemonic == "bt" and i.op_str.startswith("ebx, "):
            bit = int(i.op_str.split(", ")[1], 0)
        else:
            continue
        jcc, orr = ins[k + 1], ins[k + 2]
        assert jcc.mnemonic in ("je", "jae") and int(jcc.op_str, 16) == orr.address + orr.size, (hex(jcc.address), jcc.op_str)
        m = re.fullmatch(r"dword ptr \[rax \+ (0x[0-9a-f]+)\], (0x[0-9a-f]+|\d+)", orr.op_str)
        assert orr.mnemonic == "or" and m, (hex(orr.address), orr.mnemonic, orr.op_str)
        merges.append((bit, int(m[1], 16), int(m[2], 0)))
    return reads, merges


def flag_writes(image, lo, hi, reg):
    """Every instruction of [lo, hi) that writes through `reg` (the flags pointer) as (mnemonic, op_str)."""
    return [(i.mnemonic, i.op_str) for i in disasm(image, lo, hi)
            if i.op_str.startswith(f"dword ptr [{reg}]") and i.mnemonic not in ("cmp", "test")]


def fragment():
    return json.loads(FRAGMENT.read_text())


class Mutated:
    """A copy of an image with bytes changed (Resolver reads img, text_va and text)."""

    def __init__(self, image, patches):
        img = bytearray(image.img)
        for at, data in patches:
            img[at:at + len(data)] = data
        self.img = bytes(img)
        self.text_va = image.text_va
        self.text = self.img[image.text_va:image.text_va + len(image.text)]


class VerdictDefinitions(unittest.TestCase):
    """What needs no exe: the fragment, the game's reflection and the core's mask agree."""

    def test_the_feature_names_the_two_probes_and_the_constants(self):
        doc = fragment()
        self.assertEqual("client", doc["side"])
        self.assertEqual({"symbols": [COPY, MERGE], "constants": [FLAGS, *MERGED]}, doc["features"][FEATURE])
        for name in MERGED:
            self.assertNotIn("value", doc["constants"][name], name)  # captured per build, never fixed
        self.assertEqual(872, doc["constants"][FLAGS]["value"])
        # an unresolved verdict never turns building input off: the observation's feature does not need it
        observation = doc["features"]["client.input_observation"]
        self.assertFalse({COPY, MERGE} & set(observation["symbols"]))
        self.assertNotIn(FLAGS, observation["constants"])
        self.assertFalse(set(MERGED) & set(observation["constants"]))
        self.assertIn(FEATURE, merged(ROOT / "sigdb/symbols/client.json")["features"])

    def test_the_server_composition_has_no_verdict(self):
        doc = merged(ROOT / "sigdb/symbols/server.json")
        self.assertNotIn(FEATURE, doc.get("features", {}))
        self.assertNotIn(FLAGS, doc.get("constants", {}))

    def test_the_words_are_the_reflected_cursor_input_flags(self):
        for side in ("client", "server"):
            data = fields(side, "keen::ecs::ClientPlayerInputData")
            cursor = fields(side, "keen::ecs::ClientCursorInput")
            self.assertEqual(0, fields(side, "keen::ecs::ClientPlayerInput")["data"], side)
            self.assertEqual(872, data["cursorInput"] + cursor["primaryFlags"], side)
            self.assertEqual(cursor["primaryFlags"] + 4, cursor["secondaryFlags"], side)
            self.assertEqual(112, cursor["primaryFlags"], side)  # right after the two 56-byte transforms
            flag = reflected(side, "keen::ecs::CursorFlags")
            self.assertEqual((4, "keen::Bitmask32<keen::ecs::CursorFlag>"), (flag["size"], flag["inner"]), side)

    def test_the_four_bits_are_the_reflected_cursor_flags(self):
        for side in ("client", "server"):
            enum = {v["name"]: v["value"] for v in reflected(side, "keen::ecs::CursorFlag")["values"]}
            for name, bit in VERDICT.items():
                self.assertEqual(bit, enum[name], f"{side} {name}")

    def test_the_servers_side_is_the_reflected_player_input_and_server_cursor(self):
        # the server reads the client's verdict from PlayerInput.fromClient.cursorInput (r15 = PlayerInput + 0x300) and
        # ORs it into ServerCursor.primaryFlags (+0xC) / secondaryFlags (+0x10)
        for side in ("client", "server"):
            player_input = fields(side, "keen::ecs::PlayerInput")
            data = fields(side, "keen::ecs::ClientPlayerInputData")
            cursor = fields(side, "keen::ecs::ClientCursorInput")
            server_cursor = fields(side, "keen::ecs::ServerCursor")
            self.assertEqual(0x300, player_input["fromClient"] + data["cursorInput"], side)
            self.assertEqual((0x70, 0x74), (cursor["primaryFlags"], cursor["secondaryFlags"]), side)
            self.assertEqual((0xC, 0x10), (server_cursor["primaryFlags"], server_cursor["secondaryFlags"]), side)

    def test_the_merge_pattern_takes_four_bits_from_both_words_and_captures_three(self):
        # bit 0 is tested literally (test bl, 1); the other three are captured from both words (0.2.0-dev.32.5: 27054636
        # merges DisableCursor 16, not 15), in the order the server tests them
        pattern = fragment()["symbols"][MERGE]["find"][0]["pattern"].upper()
        self.assertEqual(["70", "74"], re.findall(r"41 8B 5F (7[0-9A-F])", pattern))
        for target in ("0C", "10"):
            self.assertEqual(1, len(re.findall(rf"F6 C3 01 74 04 83 48 {target} 01", pattern)), target)
            self.assertEqual(3, len(re.findall(rf"73 07 81 48 {target} \?\? \?\? \?\? \?\?", pattern)), target)
        tested = re.findall(r"F6 C3 01|0F BA E3 \{(CLIENT/VERDICT\.MERGE_[A-Z]+):D8\}", pattern)
        self.assertEqual(["", "CLIENT/VERDICT.MERGE_NORMAL", "CLIENT/VERDICT.MERGE_DISABLE", "CLIENT/VERDICT.MERGE_OCCUPIED"] * 2,
                         tested)
        feature = fragment()["features"][FEATURE]["constants"]
        for name in MERGED:
            self.assertIn(name, feature)

    def test_the_core_clears_the_merged_bits_when_they_are_the_builds_four_names(self):
        # no CursorFlag number compiled in (kVerdictBits was 0, 8, 10, 15): the merged bits from sigdb, checked against
        # the build's own names (kiln.types) at the first request
        source = CORE.read_text()
        self.assertNotIn("kVerdictBits", source)
        body = source[source.index("const char* resolve_names("):]
        body = body[:body.index("\n}\n")]
        self.assertIn('"keen::ecs::CursorFlag"', body)
        for name in VERDICT:
            self.assertIn(f'"{name}"', body, name)
        client = CLIENT_CPP.read_text()
        self.assertIn(f'"{FEATURE}"', client)
        self.assertIn(f'"{FLAGS}"', client)
        for name in MERGED:
            self.assertIn(f'"{name}"', client, name)


class VerdictOnTheClient(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        exe = os.environ.get(CLIENT_ENV)
        if not exe:
            raise unittest.SkipTest(f"set {CLIENT_ENV} to a read-only copy of enshrouded.exe 26430625")
        cls.exe = Path(exe)
        cls.image = Image(cls.exe)
        cls.resolver = Resolver(cls.image, merged(ROOT / "sigdb/symbols/client.json"))
        cls.syms, cls.consts, cls.features = cls.resolver.run()

    def rel32(self, at):
        img = self.image.img
        self.assertIn(img[at], (0xE8, 0xE9))
        return at + 5 + struct.unpack_from("<i", img, at + 1)[0]

    def test_exact_build(self):
        self.assertEqual(SHA, hashlib.sha256(self.exe.read_bytes()).hexdigest())

    def test_the_feature_resolves_with_the_constant_captured(self):
        self.assertTrue(self.features.get(FEATURE))
        self.assertTrue(self.features.get("client.input_observation"))
        self.assertTrue(self.syms[COPY]["ok"] and self.syms[MERGE]["ok"])
        self.assertTrue(self.consts[FLAGS]["ok"])
        self.assertEqual(872, self.consts[FLAGS]["value"])
        self.assertEqual("fixed, 1 captures", self.consts[FLAGS]["source"])  # the game's own store agrees
        for name, bit in MERGED.items():  # the server's merge, both words agreeing
            self.assertEqual((bit, "2 captures agree"), (self.consts[name]["value"], self.consts[name]["source"]), name)

    def test_every_pattern_matches_once_at_the_reviewed_place(self):
        doc = fragment()
        lo, hi = self.resolver.text_lo, self.resolver.text_hi
        for name, at in ((COPY, C_COPY), (MERGE, C_MERGE[0])):
            (strategy,) = doc["symbols"][name]["find"]
            self.assertNotIn("scope", strategy)
            self.assertEqual([at], self.resolver.scan(parse(strategy["pattern"])[0], lo, hi, limit=3), name)

    def test_client_cursor_copies_its_verdict_after_its_transforms(self):
        img = self.image.img
        # the record is r13: client_cursor's first store into it is cursorInput (+0x2f8 = 760)
        self.assertEqual(bytes.fromhex("41 0f 11 85 f8 02 00 00"), bytes(img[C_TRANSFORMS:C_TRANSFORMS + 8]))
        # ClientCursor.primaryFlags (+0x80) to +0x368 (872), secondaryFlags (+0x84) to +0x36c (876)
        self.assertEqual(bytes.fromhex("8b 86 80 00 00 00 41 89 85") + struct.pack("<I", 872),
                         bytes(img[C_COPY_PRIMARY:C_COPY_PRIMARY + 13]))
        self.assertEqual(bytes.fromhex("8b 86 84 00 00 00 41 89 85") + struct.pack("<I", 876),
                         bytes(img[C_COPY_SECONDARY:C_COPY_SECONDARY + 13]))
        client_cursor = fields("client", "keen::ecs::ClientCursor")
        self.assertEqual((0x80, 0x84), (client_cursor["primaryFlags"], client_cursor["secondaryFlags"]))

    def test_the_hosted_server_merges_exactly_the_four_bits_of_each_word(self):
        self.assertEqual(([0x70], [(b, 0xC, 1 << b) for b in MERGE_ORDER]),
                         merge_block(self.image, C_MERGE[0], C_MERGE[1]))
        self.assertEqual(([0x74], [(b, 0x10, 1 << b) for b in MERGE_ORDER]),
                         merge_block(self.image, C_MERGE[1], C_MERGE[2]))

    def test_the_hosted_server_reads_the_received_cursor_input(self):
        ins = {i.address: i for i in disasm(self.image, *C_PROGRAM)}
        lea = ins[C_INPUT]
        self.assertEqual(("lea", "r15, [rax + 0x300]"), (lea.mnemonic, lea.op_str))
        # r15 is written there and restored in the epilogue only; the received verdict is read only by the merge
        writes = [a for a, i in ins.items() if re.match(r"r15(,|$)", i.op_str) and i.mnemonic not in ("cmp", "test", "push")]
        self.assertEqual(2, len(writes))
        self.assertEqual("mov", ins[max(writes)].mnemonic)
        self.assertTrue(ins[max(writes)].op_str.startswith("r15, qword ptr [rsp + "))
        reads = [a for a, i in ins.items() if re.search(r"\[r15 \+ 0x7[0-7]\]", i.op_str) and "dword" in i.op_str]
        self.assertEqual([C_MERGE[0] + 7, C_MERGE[1] + 7], reads)

    def test_the_hosted_server_judges_the_received_transforms_itself_first(self):
        img, ins = self.image.img, {i.address: i for i in disasm(self.image, *C_PROGRAM)}
        for at, disp in zip(C_ZERO, (0xC, 0x10)):
            self.assertEqual(("mov", f"dword ptr [rax + {disp:#x}], ebx"), (ins[at].mnemonic, ins[at].op_str))
        self.assertEqual(("xor", "ebx, ebx"), (ins[C_ZERO[0] - 2].mnemonic, ins[C_ZERO[0] - 2].op_str))
        for at, disp, transform in zip(C_JUDGE, (0xC, 0x10), ("mov r9, r15", "lea r9, [r15 + 0x38]")):
            self.assertEqual(C_FLAGS_FN[0], self.rel32(at))
            window = [f"{i.mnemonic} {i.op_str}" for a, i in ins.items() if at - 0x30 <= a < at]
            self.assertIn(f"add rcx, {disp:#x}", window)
            self.assertIn(transform, window)
        self.assertEqual(C_FLAGS_FN[0], self.syms["rules/CursorFlags"]["rva"])
        self.assertTrue(C_ZERO[1] < C_JUDGE[0] < C_JUDGE[1] < C_MERGE[0])

    def test_the_server_checks_occupancy_and_the_actor_itself_never_the_normal(self):
        img = self.image.img
        self.assertEqual(bytes.fromhex("83 0b 01"), bytes(img[C_ACTOR:C_ACTOR + 3]))
        self.assertEqual(0x9A5510, self.rel32(C_QUERY))
        self.assertEqual(bytes.fromhex("4c 39 7d a8 74 06 81 0b 00 01 00 00"), bytes(img[C_QUERY + 5:C_OCCUPIED + 6]))
        self.assertEqual(C_MAIN_CHECKS[0], self.rel32(C_FLAGS_FN[0] + 0x48))
        main = flag_writes(self.image, *C_MAIN_CHECKS, "r15")
        own = flag_writes(self.image, *C_FLAGS_FN, "rbx")
        self.assertEqual([("and", "dword ptr [rcx], 0xfffc9581")],
                         [(i.mnemonic, i.op_str) for i in disasm(self.image, C_MAIN_CHECKS[0] + 0x20, C_MAIN_CHECKS[0] + 0x26)])
        set_bits = 0
        for mnemonic, op in main + own:
            m = re.fullmatch(r"dword ptr \[(?:r15|rbx)\], (0x[0-9a-f]+|\d+)", op)
            if mnemonic == "or" and m:
                set_bits |= int(m[1], 0)
            else:
                self.assertEqual(("mov", "dword ptr [rbx], edx"), (mnemonic, op))  # bit 12 (bts/btr edx, 0xc) only
        self.assertEqual(1 | 0x100, set_bits & (1 | 0x100))
        self.assertEqual(0, set_bits & NOT_THE_SERVERS)

    def test_the_surface_normal_is_the_clients_check(self):
        # only the client's verdict on its own ray sets InvalidSurfaceNormal: the bit setter, called once in the exe
        img = self.image.img
        self.assertEqual(bytes.fromhex("b2 0a 49 8b cc"), bytes(img[C_NORMAL:C_NORMAL + 5]))
        self.assertEqual(C_BIT_SETTER, self.rel32(C_NORMAL + 5))
        calls = [m.start() + self.image.text_va for m in re.finditer(rb"\xe8", self.image.text)
                 if m.start() + 5 <= len(self.image.text) and
                 m.start() + self.image.text_va + 5 + struct.unpack_from("<i", self.image.text, m.start() + 1)[0] == C_BIT_SETTER]
        self.assertEqual([C_NORMAL + 5], calls)
        self.assertTrue(C_CLIENT_VERDICT < C_NORMAL < C_BIT_SETTER)

    def resolve_fragment(self, patches):
        doc = fragment()
        _syms, consts, feats = Resolver(Mutated(self.image, patches), doc).run()
        return consts, feats

    def test_the_fragment_alone_resolves_on_this_build(self):
        consts, feats = self.resolve_fragment([])
        self.assertTrue(feats[FEATURE] and feats["client.input_observation"])
        self.assertEqual(872, consts[FLAGS]["value"])

    def test_a_moved_secondary_verdict_disables_only_this_feature(self):
        # apply() clears the word immediately after primaryFlags. The copy probe must verify that the game's
        # secondaryFlags still live there, not accept a build that moved only that store elsewhere.
        consts, feats = self.resolve_fragment([(C_COPY_SECONDARY + 9, struct.pack("<I", 880))])
        self.assertTrue(consts[FLAGS]["ok"])  # the primary word itself did not move
        self.assertTrue(feats["client.input_observation"])
        self.assertFalse(feats[FEATURE], "secondaryFlags moved from +876 to +880 but the verdict feature stayed on")

    def test_mutated_builds_are_refused(self):
        img = self.image.img
        primary, secondary = C_MERGE[0], C_MERGE[1]
        far = 0x1000 + 0x40000  # unrelated code: a second merge there makes the pattern ambiguous

        def at(lo, hi, needle):
            i = bytes(img[lo:hi]).index(bytes.fromhex(needle))
            return lo + i

        cases = {
            "the merge takes bit 11 for the surface normal": [(at(primary, secondary, "0f ba e3 0a") + 3, b"\x0b")],
            "the merge takes bit 9 for area occupied (secondary)": [(at(secondary, C_MERGE[2], "0f ba e3 08") + 3, b"\x09")],
            "the merge reads another word": [(at(primary, secondary, "41 8b 5f 70") + 3, b"\x78")],
            "the merge ORs into another field": [(at(secondary, C_MERGE[2], "81 48 10 00 80") + 2, b"\x14")],
            "the merge drops the cursor-off bit": [(at(primary, secondary, "0f ba e3 0f"), bytes.fromhex("90" * 13))],
            "client_cursor stores its verdict elsewhere": [(C_COPY_PRIMARY + 9, struct.pack("<I", 880))],
            "two merges": [(far, bytes(img[primary:C_MERGE[2]]))],
        }
        for name, patches in cases.items():
            with self.subTest(name):
                consts, feats = self.resolve_fragment(patches)
                self.assertFalse(feats[FEATURE], name)
                self.assertTrue(feats["client.input_observation"], name)  # building input itself stays
        consts, _ = self.resolve_fragment(cases["client_cursor stores its verdict elsewhere"])
        self.assertFalse(consts[FLAGS]["ok"])


class VerdictOnTheDedicatedServer(unittest.TestCase):
    """The fragment is client-only (the dedicated server has no local input); recorded: the dedicated server's own merge
    of a joined client's verdict is the same code, byte for byte in the pattern."""

    @classmethod
    def setUpClass(cls):
        exe = os.environ.get(SERVER_ENV)
        if not exe:
            raise unittest.SkipTest(f"set {SERVER_ENV} to a read-only copy of enshrouded_server.exe 26430253")
        cls.exe = Path(exe)
        cls.image = Image(cls.exe)
        cls.resolver = Resolver(cls.image, merged(ROOT / "sigdb/symbols/server.json"))
        cls.syms, _consts, _features = cls.resolver.run()

    def rel32(self, at):
        img = self.image.img
        self.assertIn(img[at], (0xE8, 0xE9))
        return at + 5 + struct.unpack_from("<i", img, at + 1)[0]

    def test_exact_build(self):
        self.assertEqual(SERVER_SHA, hashlib.sha256(self.exe.read_bytes()).hexdigest())

    def test_the_merge_pattern_matches_once_there_and_the_copy_not_at_all(self):
        doc = fragment()
        lo, hi = self.resolver.text_lo, self.resolver.text_hi
        (merge,) = doc["symbols"][MERGE]["find"]
        (copy,) = doc["symbols"][COPY]["find"]
        self.assertEqual([S_MERGE[0]], self.resolver.scan(parse(merge["pattern"])[0], lo, hi, limit=3))
        self.assertEqual([], self.resolver.scan(parse(copy["pattern"])[0], lo, hi, limit=3))  # client code only

    def test_the_dedicated_server_merges_exactly_the_four_bits_of_each_word(self):
        self.assertEqual(([0x70], [(b, 0xC, 1 << b) for b in MERGE_ORDER]),
                         merge_block(self.image, S_MERGE[0], S_MERGE[1]))
        self.assertEqual(([0x74], [(b, 0x10, 1 << b) for b in MERGE_ORDER]),
                         merge_block(self.image, S_MERGE[1], S_MERGE[2]))

    def test_the_dedicated_server_reads_the_received_cursor_input(self):
        ins = {i.address: i for i in disasm(self.image, *S_PROGRAM)}
        self.assertEqual(("lea", "r15, [rax + 0x300]"), (ins[S_INPUT].mnemonic, ins[S_INPUT].op_str))
        writes = [a for a, i in ins.items() if re.match(r"r15(,|$)", i.op_str) and i.mnemonic not in ("cmp", "test", "push")]
        self.assertEqual(2, len(writes))
        reads = [a for a, i in ins.items() if re.search(r"\[r15 \+ 0x7[0-7]\]", i.op_str) and "dword" in i.op_str]
        self.assertEqual([S_MERGE[0] + 7, S_MERGE[1] + 7], reads)

    def test_the_dedicated_server_judges_the_received_transforms_itself_first(self):
        ins = {i.address: i for i in disasm(self.image, *S_PROGRAM)}
        for at, disp in zip(S_ZERO, (0xC, 0x10)):
            self.assertEqual(("mov", f"dword ptr [rax + {disp:#x}], ebx"), (ins[at].mnemonic, ins[at].op_str))
        self.assertEqual(("xor", "ebx, ebx"), (ins[S_ZERO[0] - 2].mnemonic, ins[S_ZERO[0] - 2].op_str))
        for at, disp, transform in zip(S_JUDGE, (0xC, 0x10), ("mov r9, r15", "lea r9, [r15 + 0x38]")):
            self.assertEqual(S_FLAGS_FN[0], self.rel32(at))
            window = [f"{i.mnemonic} {i.op_str}" for a, i in ins.items() if at - 0x30 <= a < at]
            self.assertIn(f"add rcx, {disp:#x}", window)
            self.assertIn(transform, window)
        self.assertEqual(S_FLAGS_FN[0], self.syms["rules/CursorFlags"]["rva"])
        self.assertTrue(S_ZERO[1] < S_JUDGE[0] < S_JUDGE[1] < S_MERGE[0])

    def test_the_dedicated_server_checks_occupancy_and_the_actor_itself_never_the_normal(self):
        img = self.image.img
        self.assertEqual(bytes.fromhex("83 0b 01"), bytes(img[S_ACTOR:S_ACTOR + 3]))
        self.assertEqual(bytes.fromhex("4c 39 7d a8 74 06 81 0b 00 01 00 00"), bytes(img[S_QUERY + 5:S_OCCUPIED + 6]))
        self.assertEqual(S_MAIN_CHECKS[0], self.rel32(S_FLAGS_FN[0] + 0x48))
        set_bits = 0
        for mnemonic, op in flag_writes(self.image, *S_MAIN_CHECKS, "r15") + flag_writes(self.image, *S_FLAGS_FN, "rbx"):
            m = re.fullmatch(r"dword ptr \[(?:r15|rbx)\], (0x[0-9a-f]+|\d+)", op)
            if mnemonic == "or" and m:
                set_bits |= int(m[1], 0)
            else:
                self.assertEqual(("mov", "dword ptr [rbx], edx"), (mnemonic, op))
        self.assertEqual(1 | 0x100, set_bits & (1 | 0x100))
        self.assertEqual(0, set_bits & NOT_THE_SERVERS)


if __name__ == "__main__":
    unittest.main()
