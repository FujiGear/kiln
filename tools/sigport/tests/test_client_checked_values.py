# SPDX-License-Identifier: MIT
"""Client 27054636 (enshrouded.exe 9dc2f50d): the client features that resolved there on values nobody had checked on
that build (0.2.0-dev.32.5 shipped them on, out/game-update-27054636/gc-sigdb "CUT"). Each value a feature needs is
now either the build's own (a capture in a pattern of a symbol the feature needs, or the game's reflection by name in
the service), or held in the build's record with the reason players read; these tests never execute a game binary.

A fixed sigdb value is one number for every build: it stays only where a capture of the build checks it (the resolver
fails the constant when the capture differs) or where the code holds it with nothing to capture (an offset 0, a stride
that exists only as an addressing mode's scale) and a probe the feature needs pins that very code (PINNED: any one of
the listed probes, each holding that code in its pattern on every build it matches).

    python3 -I -m unittest tools/sigport/tests/test_client_checked_values.py
    KILN_CHECKED_CLIENT_EXE=<read-only copy of enshrouded.exe 27054636> python3 -I -m unittest ...   (also resolves it)
"""
import hashlib
import json
import os
from pathlib import Path
import re
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from peimg import Image
from sides import merged
from sigdb_check import HOLE, Resolver

ROOT = Path(__file__).resolve().parents[3]
ENV = "KILN_CHECKED_CLIENT_EXE"
SHA = "9dc2f50dbc4e1734e75bdfc1f76cba141e5013529fa2b6b3f1af04398470253c"  # client 27054636
RECORD = ROOT / "sigdb/builds/client" / f"{SHA}.json"
DEFINITIONS = ROOT / "sigdb/symbols/client.json"
FEATURES = (
    "ui.tooltip.lines", "ui.tooltip.values", "ui.slots.click", "ui.slots.inspect", "ui.slots.tint", "ui.item_detail",
    "ui.inventory.panels", "ui.gemforge.inspect", "ui.values.slot", "ui.values.tooltip_lines", "npcspeech.bubble",
    "npcspeech.close", "npcspeech.topics", "npcspeech.voice", "audio.narration", "content.recipe_menu",
    "markers.client_map", "models.chain2.readers", "models.cloth.readers", "net.host", "settings.world_save",
    "stations.client_view",
    # 0.2.0-dev.32.7 (gc6-uivalues): the rest of the kiln.ui.values family, whose code gate (ui_values_service.cpp
    # layout_supported) qualified client 26430625 alone until then
    "ui.values.hud", "ui.chest.buttons", "ui.hud.lines", "ui.hud.banner", "map.view", "map.view.clip",
    "ui.values.detail", "ui.values.held",
    # 0.2.0-dev.32.14 (gcx-gemforge): the chest gems in the GEMS grid, on clients 27054636, 27063612 and 27093864 since
    # then (their price tests follow a UiAvailableCount call; the selected view's frame slot is captured)
    "ui.gemforge.sources",
)
# Fixed in parallel work on the same files, not by this test's change set: npcspeech.bubble / npcspeech.voice (their
# constants are npcspeech.json's, whose NpcBubble entry the 0.2.0-dev.32.6 hotfix re-ports), npcspeech.close (its talk
# close is also refused in code on an unmeasured build) and settings.world_save (settings.json's loaded-state range, the
# same hotfix). Their values were checked statically on 27054636 (out/game-update-27054636/gc-sweep FINDINGS D).
ELSEWHERE = {"npcspeech.bubble", "npcspeech.voice", "npcspeech.close", "settings.world_save"}
# constant -> the probes whose patterns hold the code that fixes it (the feature must need one of them)
PINNED = {
    # 40: lea rax, [rdx + rdx*4]; lea r12, [rax*8], the only place the game's menu reader holds a subcategory's size
    "content/ui.menu_sub_stride": ("@content/CraftMenu.layout",),
    # 0xa0: the append's index*5 << 5 (lea rcx, [rax + rax*4]; shl rcx, 5)
    "markers/entry.size": ("@markers/EntryStride",),
    # 12: the channel whose mode byte the channel table sets at +0x19 (2 * 12 + 1); the mode itself is captured there
    "net/channel": ("@net.channel_modes",),
    # 15: r15 holds the GameServer across the SyncSockets call (mov r15, rcx before it)
    "net/after_sync.gs_register": ("net/SyncReturn",),
    # 32: the machine table index scaling (and r8d, 0x7f; shl r8, 5)
    "net/machine.stride": ("@net.machine_lookup",),
    # 0: mov ebx, [rsi], SayLine's read of the shown entry's line id
    "npcdialog/entry.line": ("@npcdialog/SayLine.fields",),
    # 0x28c: lea rdx, [rsi + 0x8c]; movzx edi, byte [rdx + 0x200], BuildTopics' copy of an option's voice-over count
    "npcdialog/entry.vo_n": ("@npcdialog/BuildTopics.fields",),
    # 0: mov r8, [rdi], the station HUD's read of G38UiPlayData's clock (the screen's: mov r8, [rsi])
    "stations/play.clock": ("@stations/client.HudRemaining",),
    # 0: the InventorySlotId stored as one qword (page in its low dword) and compared as such (cmp eax, [rdx])
    "ui/view.inventoryPage": ("@ui/ViewFill.fields",),
    # 4: the slot byte of that qword (shr rcx, 0x20; cmp cl, [rdx + 4])
    "ui/view.slotIndex": ("@ui/ViewFill.fields",),
    # 0x48: the appended view's address, index*9 scaled by 8 (lea rcx, [rax + rax*8]; lea r, [rax + rcx*8])
    "ui/view.stride": ("@ui/ViewFill.fields",),
    # the slot bar: lea rcx, [rbp + 0x20] (the Bar), movss [rbp + 0x20] (+0 fraction), the fuel pair widened to
    # [rbp + 0x24] (+4 current) and [rbp + 0x28] (+8 max), the label block at [rbp + 0x58] (+0x38); the detail bar:
    # the Bar at rbp + 0x50 (ui/DetailBarDraw: lea rcx, [rbp + 0x50]; its label block at [rbp + 0x88]), the
    # durability branch's movss [rbp + 0x50] and pair at [rbp + 0x54] / [rbp + 0x58] (@ui/DetailBar.fields)
    "ui/bar.fraction": ("ui/SlotBarDraw", "@ui/DetailBar.fields"),
    "ui/bar.current": ("ui/SlotBarDraw", "@ui/DetailBar.fields"),
    "ui/bar.max": ("ui/SlotBarDraw", "@ui/DetailBar.fields"),
    "ui/bar.label": ("ui/SlotBarDraw", "ui/DetailBarDraw"),
    # 0x20: two 16-byte stores into the hidden result, the second at +ui/slot.hoverCandidate
    "ui/slot.resultBytes": ("ui/ItemSlotResult",),
    # 0: cmp [rbx], eax, the candidates' test of a model's owner against the play data's entity
    "ui/model.owner": ("@ui/gemforge.modelFields",),
    # 0: movzx eax, byte [rdi], the GEMS grid's read of its selection state's mode
    "ui/gemforge.mode": ("@ui/GemForgeGrid.state",),
    # 0 / 0x10: the GEMS list header built as data, count, capacity (mov [rbp+0x4eb0], rax; mov [rbp+0x4eb8], r14;
    # mov qword [rbp+0x4ec0], 0x100); the grid reads data at +0 (mov rax, [r12])
    "ui/gemforge.arrayData": ("@ui/GemForgeGrid.state", "ui/GemForgeSourceRet"),
    "ui/gemforge.arrayCapacity": ("ui/GemForgeSourceRet",),
}


def load_doc():
    doc = merged(DEFINITIONS)
    for name in [n for n, d in doc.get("symbols", {}).items() if isinstance(d, dict) and "sig" in d and "find" not in d]:
        doc.setdefault("sigs", {})[name] = doc["symbols"].pop(name)["sig"]
    return doc


def holes_of(doc, symbol):
    out = set()
    for f in doc["symbols"].get(symbol, {}).get("find", []):
        out.update(m.group(1) for m in HOLE.finditer(f["pattern"]))
    return out


def held():
    rec = json.loads(RECORD.read_text())
    return {h["feature"]: h["reason"] for h in rec.get("holds", []) if "feature" in h}


class Definitions(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.doc = load_doc()
        cls.held = held()

    def test_every_value_is_the_builds_own_or_held(self):
        for feat in FEATURES:
            with self.subTest(feature=feat):
                if feat in ELSEWHERE:
                    continue
                if feat in self.held:
                    self.assertTrue(self.held[feat].strip(), f"{feat}: held without a reason")
                    continue
                f = self.doc["features"][feat]
                captured = set()
                for s in f.get("symbols", []):
                    captured |= holes_of(self.doc, s)
                unchecked = []
                for c in f.get("constants", []):
                    if "value" not in self.doc["constants"].get(c, {}) or c in captured:  # declared or capture-only
                        continue
                    if set(PINNED.get(c, ())) & set(f.get("symbols", [])):
                        continue
                    unchecked.append(c)
                self.assertEqual(unchecked, [], f"{feat}: fixed values no capture of the build checks")

    def test_native_text_buffers_require_constructor_extents(self):
        for feature in ("ui.tooltip.lines", "ui.hud.lines"):
            with self.subTest(feature=feature):
                f = self.doc["features"][feature]
                self.assertLessEqual({"ui/text.lastDword", "ui/frame.lastByte"}, set(f["constants"]))
                self.assertLessEqual({"@ui/NativeTextLine.extent", "@ui/NativeTextSetup.extent",
                                      "@ui/UiChildFrame.extent"}, set(f["symbols"]))

    def test_elsewhere_names_are_listed_features(self):
        self.assertLessEqual(ELSEWHERE, set(FEATURES))

    def test_pinned_probes_exist(self):
        for c, probes in PINNED.items():
            with self.subTest(constant=c):
                self.assertIsInstance(probes, tuple)
                for probe in probes:
                    self.assertIn(probe, self.doc["symbols"])
                self.assertIn("value", self.doc["constants"][c])


@unittest.skipUnless(os.environ.get(ENV), f"set {ENV} to a read-only copy of enshrouded.exe 27054636")
class Build27054636(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        exe = Path(os.environ[ENV])
        if hashlib.sha256(exe.read_bytes()).hexdigest() != SHA:
            raise unittest.SkipTest(f"{exe} is not client 27054636")
        cls.doc = load_doc()
        cls.syms, cls.consts, cls.feats = Resolver(Image(str(exe)), cls.doc).run()
        cls.held = held()

    def test_features_resolve_on_the_builds_own_values(self):
        for feat in FEATURES:
            with self.subTest(feature=feat):
                if feat in self.held or feat in ELSEWHERE:
                    continue
                self.assertTrue(self.feats[feat], f"{feat} is off on 27054636")
                f = self.doc["features"][feat]
                for c in f.get("constants", []):
                    r = self.consts[c]
                    self.assertTrue(r["ok"], f"{feat}: {c}")
                    if "captures" in r["source"]:
                        continue
                    probes = set(PINNED.get(c, ())) & set(f.get("symbols", []))
                    self.assertTrue(any(self.syms[p]["ok"] for p in probes),
                                    f"{feat}: {c} = {r['source']}, nothing checks it here")


if __name__ == "__main__":
    unittest.main()
