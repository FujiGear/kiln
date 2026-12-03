# SPDX-License-Identifier: MIT
"""Read-only exact-build checks for a topic that closes the talk (sigdb feature npcspeech.close,
sigdb/symbols/client.d/npcdialog.json, docs/re/npc-speech.md section 7, Living Legends #49); never executes a game binary.

Kiln writes "close" as the line's end action PlayOutro (keen::DialogAction 1). The game reads the shown line's end action
only when the player dismisses the speech box, and then only requests a UI state (the one the Ancient Capital Holy
Flame's greeting requests through DialogUpdate); whether the window stays open is the topics' call. So "close" closed
nothing. Since 0.2.0-dev.32.3 kiln.npcspeech ends the talk at the pick: the window's draw (DialogWindow) runs a topic's
click (SayLine) inside it, and a 0 from the draw the HUD's NPC layer calls runs the game's own leave.

    KILN_NPCDIALOG_CLIENT_EXE=<read-only copy of enshrouded.exe 26430625> \\
        python3 -I tools/sigport/tests/test_npcdialog_close.py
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
CLIENT_ENV = "KILN_NPCDIALOG_CLIENT_EXE"
SHA = "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77"  # client 26430625
FRAGMENT = ROOT / "sigdb/symbols/client.d/npcdialog.json"
SERVICE = ROOT / "native/services/npcspeech/npcspeech.cpp"
FEATURE = "npcspeech.close"
WINDOW, LAYER, SAY, UPDATE = "npcdialog/DialogWindow", "npcdialog/NpcLayerWindowCall", "npcdialog/SayLine", "npcdialog/DialogUpdate"

# client 26430625
DIALOG_WINDOW = 0xB8F690
LAYER_CALL = 0xC49A4E          # doNpcUIWindow (0xc48d70): call DialogWindow
LAYER_RET = 0xC49A53
FLAME_CALLS = (0xBC40B3, 0xC6A018)  # the pre-altar Flame speech window's two calls
TOPIC_MENU = 0xB8FFC0          # doVerticalTopicListDialogMenu, called by DialogWindow
TOPIC_MENU_CALL = 0xB8FD1B
TOPIC_CLICK = 0xD91D10         # a topic's click: kind 0 -> SayLine(W, entry copy)
TOPIC_CLICK_CALLS = (0xB9096D, 0xB90DA0)
SAY_LINE = 0xD80AB0
SAY_CALLS = {0xB90D1D: TOPIC_MENU, 0xD91D7E: TOPIC_CLICK, 0xD95E78: 0xD95CA0}  # the last: DialogUpdate's Flame greeting
EVENT_ALLOC = 0xB0F2C0         # appends the line's voice event to the local UI queue; not a server-close barrier
HUD_REQUEST = 0xD74850         # (app, HudScreenType): queues a HUD screen change
LAYER_ESI_ZERO = 0xC49452      # xor esi, esi: the farewell's line id 0 at the leave
OUTRO_READS = (0xB3994E, 0xB8FE85)  # the only reads of the shown line's end action (W+0x2ae)
OUTRO_FROM = {0xB3994E: 0xB39920, 0xB8FE85: 0xB8FE53}  # an instruction boundary before each: the box-dismissal block


def fragment():
    return json.loads(FRAGMENT.read_text())


def disasm(image, lo, hi):
    import capstone
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    return list(md.disasm(bytes(image.img[lo:hi]), lo))


class CloseDefinitions(unittest.TestCase):
    """What needs no exe: the fragment and kiln.npcspeech agree."""

    def test_the_feature_names_the_window_its_layer_call_and_the_captures(self):
        doc = fragment()
        f = doc["features"][FEATURE]
        for name in (WINDOW, "@npcdialog/DialogWindow.fields", LAYER, SAY, "@npcdialog/SayLine.fields", "ui/UiApp",
                     "npcspeech/NpcBubble", "npcspeech/BubbleDraw"):
            self.assertIn(name, f["symbols"])
        for name in ("npcdialog/win.entry", "npcdialog/win.say_end", "npcdialog/win.line", "npcdialog/entry.end_action",
                     "ui/play.target"):
            self.assertIn(name, f["constants"])
        (layer,) = doc["symbols"][LAYER]["find"]
        self.assertEqual(8, layer["offset"])  # the call's return address: 3 bytes of mov rcx, r13 + 5 of the call
        self.assertTrue(layer["pattern"].startswith("49 8B CD E8 ?? ?? ?? ?? 84 C0 75"))
        self.assertIn(FEATURE, merged(ROOT / "sigdb/symbols/client.json")["features"])
        self.assertNotIn(FEATURE, merged(ROOT / "sigdb/symbols/server.json").get("features", {}))

    def test_quest_close_descriptions_do_not_promise_a_server_effect_barrier(self):
        # Quest do is driven by the game's ServerSelectDialogOptionEvent, not the deferred Kiln talk-page pick.
        for schema, definition in (("kiln-quests", "option"), ("kiln-blocks", "dialogueOption")):
            with self.subTest(schema=schema):
                doc = json.loads((ROOT / f"schema/{schema}.schema.json").read_text())
                text = doc["$defs"][definition]["properties"]["close"]["description"]
                self.assertIn("not delayed until the close or farewell", text)
                self.assertIn("must not rely on the talk screen being open or closed", text)

    def test_the_service_gates_on_the_measured_build_and_the_ui_tick(self):
        source = SERVICE.read_text()
        # the measured builds are build record data (since 0.2.0-dev.32.15): no exe hash in the service
        self.assertIn(f'kCloseQualified = "qualified/{FEATURE}"', source)
        self.assertNotRegex(source, r'"[0-9a-f]{64}"')
        self.assertIn(f'kCloseRow = "{FEATURE}"', source)
        self.assertIn("subscribe_ui_tick", source)
        # the hooks go in from the UI tick only
        install = re.search(r"void install_close\(\)", source)
        self.assertIsNotNone(install)
        callers = [m.start() for m in re.finditer(r"\binstall_close\(\);", source)]
        tick = source.index("void KILN_CALL on_ui_tick(")
        self.assertEqual(1, len(callers))
        self.assertTrue(tick < callers[0] < source.index("}", tick + 60) + 200)


    def test_the_measured_build_s_record_qualifies_the_close(self):
        # client 26430625's record qualifies npcspeech.close; every record that does says on what (level, evidence)
        qualified = {}
        for f in sorted((ROOT / "sigdb/builds/client").glob("*.json")):
            entry = (json.loads(f.read_text()).get("qualified") or {}).get(FEATURE)
            if entry is not None:
                qualified[f.stem] = entry
        self.assertIn(SHA, qualified)
        for sha, entry in qualified.items():
            self.assertIn(entry.get("level"), ("static", "lab", "seen"), sha)
            self.assertTrue(entry.get("evidence"), sha)
        for f in (ROOT / "sigdb/builds/server").glob("*.json"):
            self.assertNotIn(FEATURE, json.loads(f.read_text()).get("qualified") or {}, f.name)


class CloseOnTheClient(unittest.TestCase):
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
        self.assertIn(img[at], (0xE8, 0xE9), hex(at))
        return at + 5 + struct.unpack_from("<i", img, at + 1)[0]

    def calls_to(self, target):
        text, va = self.image.text, self.image.text_va
        return sorted(m.start() + va for m in re.finditer(rb"\xe8", text)
                      if m.start() + 5 <= len(text) and m.start() + va + 5 + struct.unpack_from("<i", text, m.start() + 1)[0] == target)

    def test_exact_build(self):
        self.assertEqual(SHA, hashlib.sha256(self.exe.read_bytes()).hexdigest())

    def test_the_feature_resolves_at_the_reviewed_places(self):
        self.assertTrue(self.features.get(FEATURE))
        self.assertEqual(DIALOG_WINDOW, self.syms[WINDOW]["rva"])
        self.assertEqual(LAYER_RET, self.syms[LAYER]["rva"])
        self.assertEqual(SAY_LINE, self.syms[SAY]["rva"])
        entry, say_end = self.consts["npcdialog/win.entry"]["value"], self.consts["npcdialog/win.say_end"]["value"]
        self.assertEqual((0x1C, 0x2AE), (entry, say_end))
        self.assertEqual(say_end, entry + self.consts["npcdialog/entry.end_action"]["value"])
        lo, hi = self.resolver.text_lo, self.resolver.text_hi
        for name in (WINDOW, LAYER):
            (strategy,) = fragment()["symbols"][name]["find"]
            self.assertEqual(1, len(self.resolver.scan(parse(strategy["pattern"])[0], lo, hi, limit=3)), name)

    def test_the_window_has_the_npc_layer_and_the_two_flame_calls(self):
        self.assertEqual(sorted((LAYER_CALL,) + FLAME_CALLS), self.calls_to(DIALOG_WINDOW))
        self.assertEqual(LAYER_RET, LAYER_CALL + 5)
        # only the NPC layer's call is the one kiln.npcspeech acts for: the Flame calls return elsewhere
        self.assertNotIn(LAYER_RET, [c + 5 for c in FLAME_CALLS])

    def test_a_zero_from_the_npc_layers_call_runs_the_games_leave(self):
        ins = disasm(self.image, LAYER_RET, LAYER_RET + 0x52)
        ops = [f"{i.mnemonic} {i.op_str}" for i in ins]
        self.assertEqual("test al, al", ops[0])
        self.assertTrue(ops[1].startswith("jne "))
        after = int(ins[1].op_str, 16)
        leave = [i for i in ins if i.address < after]
        calls = [int(i.op_str, 16) for i in leave if i.mnemonic == "call"]
        self.assertEqual(EVENT_ALLOC, calls[0])  # the voice event {play.target, line}: the farewell the server hears
        self.assertIn("mov dword ptr [rax + 4], ebx", ops)
        self.assertIn("mov dword ptr [rax + 8], esi", ops)
        self.assertIn("mov ebx, dword ptr [r15 + 0x2c50]", ops)  # play.target
        self.assertEqual([EVENT_ALLOC, HUD_REQUEST, 0xA4F310], calls)  # farewell, normal screen, close sound
        hud = [i for i in leave if i.mnemonic == "mov" and i.op_str == "dl, 1"]
        self.assertEqual(1, len(hud))  # HudScreenType 1, InGame: the normal screen
        # esi is 0 there: cleared at 0xc49452 and not written again on the way to the call (rsi is callee-saved)
        self.assertEqual("xor esi, esi", " ".join(f"{i.mnemonic} {i.op_str}" for i in disasm(self.image, LAYER_ESI_ZERO, LAYER_ESI_ZERO + 2)))
        path = disasm(self.image, LAYER_ESI_ZERO + 2, LAYER_CALL)
        self.assertEqual(LAYER_CALL, path[-1].address + path[-1].size)
        self.assertFalse([i for i in path if re.match(r"(e?si|rsi|sil)(,|$)", i.op_str) and i.mnemonic not in ("cmp", "test", "push")])

    def test_a_topics_click_runs_inside_the_windows_draw(self):
        self.assertEqual(TOPIC_MENU, self.rel32(TOPIC_MENU_CALL))
        self.assertEqual([TOPIC_MENU_CALL], self.calls_to(TOPIC_MENU))
        self.assertTrue(DIALOG_WINDOW < TOPIC_MENU_CALL < LAYER_CALL)
        self.assertEqual(list(TOPIC_CLICK_CALLS), self.calls_to(TOPIC_CLICK))
        self.assertTrue(all(TOPIC_MENU < c < TOPIC_MENU + 0x1000 for c in TOPIC_CLICK_CALLS))
        self.assertEqual(sorted(SAY_CALLS), self.calls_to(SAY_LINE))
        # SayLine copies the entry into W + win.entry and queues the line's voice event (the pick), never sends it
        say = disasm(self.image, SAY_LINE, SAY_LINE + 0x12A)
        ops = [f"{i.mnemonic} {i.op_str}" for i in say]
        self.assertIn("add rcx, 0x1c", ops)
        self.assertIn(EVENT_ALLOC, [int(i.op_str, 16) for i in say if i.mnemonic == "call"])

    def test_the_game_queues_pick_then_farewell_then_screen_request_not_a_server_barrier(self):
        # SayLine's event append occurs inside the draw; only after the draw returns does the NPC layer append the
        # farewell and request the normal screen. Neither game's event is Kiln's deferred talk-page PickedMsg.
        self.assertEqual(EVENT_ALLOC, self.rel32(0xD80B8A))
        self.assertEqual(EVENT_ALLOC, self.rel32(0xC49A65))
        self.assertEqual(HUD_REQUEST, self.rel32(0xC49A7E))
        alloc = [f"{i.mnemonic} {i.op_str}" for i in disasm(self.image, EVENT_ALLOC, 0xB0F36C)]
        self.assertIn("mov rbx, qword ptr [rax + 0x33ce0]", alloc)
        self.assertIn("mov byte ptr [rdi], 0x55", alloc)
        self.assertIn("inc qword ptr [rbx + 0x10]", alloc)
        request = [f"{i.mnemonic} {i.op_str}" for i in disasm(self.image, HUD_REQUEST, 0xD7499A)]
        self.assertIn("mov rbx, qword ptr [rax + 0x33ce0]", request)
        self.assertIn("mov word ptr [rdi], 1", request)
        self.assertIn("inc qword ptr [rbx + 0x10]", request)

    def test_a_picks_new_box_cannot_read_playoutro_in_the_same_draw(self):
        # The menu is drawn only when the box was hidden at entry; that saved flag also skips the dismissal block
        # after the click returns. Clearing PlayOutro on leaving the draw therefore precedes either game's read.
        saved = disasm(self.image, 0xB8F75C, 0xB8F764)
        self.assertEqual(["movzx r12d, byte ptr [rsi + 0x3ce0]"], [f"{i.mnemonic} {i.op_str}" for i in saved])
        menu = disasm(self.image, 0xB8F7EF, 0xB8F7F8)
        self.assertEqual(["test r12b, r12b", "jne 0xb8fcb9"], [f"{i.mnemonic} {i.op_str}" for i in menu])
        after = disasm(self.image, 0xB8FE2B, 0xB8FE3C)
        self.assertEqual("test r12b, r12b", f"{after[0].mnemonic} {after[0].op_str}")
        self.assertEqual("jne 0xb8feea", f"{after[-1].mnemonic} {after[-1].op_str}")
        self.assertGreater(int(after[-1].op_str, 16), OUTRO_READS[1])

    def test_the_end_action_is_read_only_when_the_box_is_dismissed(self):
        text, va = self.image.text, self.image.text_va
        reads = set()
        for m in re.finditer(re.escape(struct.pack("<I", 0x2AE)), text):
            at = m.start() + va
            for back in (4, 3, 2):  # the earliest decode that ends at the displacement (+ an imm8) wins
                ins = disasm(self.image, at - back, at + 5)
                if ins and ins[0].address + ins[0].size in (at + 4, at + 5) and ins[0].mnemonic == "cmp" and \
                        ins[0].op_str.startswith("byte ptr [") and "+ 0x2ae]" in ins[0].op_str:
                    reads.add(ins[0].address)
                    break
        self.assertEqual(list(OUTRO_READS), sorted(reads))
        for at in OUTRO_READS:
            (cmp,) = disasm(self.image, at, at + 8)[:1]
            m = re.fullmatch(r"byte ptr \[(r[cs][xi]) \+ 0x2ae\], (1|r14b)", cmp.op_str)
            self.assertIsNotNone(m, cmp.op_str)
            before = [f"{i.mnemonic} {i.op_str}" for i in disasm(self.image, OUTRO_FROM[at], at)]
            # the box is hidden right before (W+0x3ce0 = the compared value, 1): the player dismissed the reply
            self.assertIn(f"mov byte ptr [{m[1]} + 0x3ce0], {m[2]}", before, hex(at))
            after = [f"{i.mnemonic} {i.op_str}" for i in disasm(self.image, at, at + 0x20)]
            self.assertIn("mov byte ptr [rcx + 0xc], 5", after)  # the UI state request, nothing that closes
        self.assertTrue(DIALOG_WINDOW < OUTRO_READS[1] < LAYER_CALL)

if __name__ == "__main__":
    unittest.main()
