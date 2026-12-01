# SPDX-License-Identifier: MIT
"""Client 27054636 (enshrouded.exe 9dc2f50d): the client features that resolved there on values nobody had checked on
that build (0.2.0-dev.32.5 shipped them on, out/game-update-27054636/gc-sigdb "CUT"). Each value a feature needs is
now either the build's own (a capture in a pattern of a symbol the feature needs, or the game's reflection by name in
the service), or held in the build's record with the reason players read; these tests never execute a game binary.

A fixed sigdb value is one number for every build: it stays only where a capture of the build checks it (the resolver
fails the constant when the capture differs) or where the code holds it with nothing to capture (an offset 0, a stride
that exists only as an addressing mode's scale) and a probe the feature needs pins that very code (PINNED).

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
)
# Fixed in parallel work on the same files, not by this test's change set: npcspeech.bubble / npcspeech.voice (their
# constants are npcspeech.json's, whose NpcBubble entry the 0.2.0-dev.32.6 hotfix re-ports), npcspeech.close (its talk
# close is also refused in code on an unmeasured build) and settings.world_save (settings.json's loaded-state range, the
# same hotfix). Their values were checked statically on 27054636 (out/game-update-27054636/gc-sweep FINDINGS D).
ELSEWHERE = {"npcspeech.bubble", "npcspeech.voice", "npcspeech.close", "settings.world_save"}
# constant -> the probe whose pattern holds the code that fixes it (no displacement or immediate to capture)
PINNED = {
    # 40: lea rax, [rdx + rdx*4]; lea r12, [rax*8], the only place the game's menu reader holds a subcategory's size
    "content/ui.menu_sub_stride": "@content/CraftMenu.layout",
    # 0xa0: the append's index*5 << 5 (lea rcx, [rax + rax*4]; shl rcx, 5)
    "markers/entry.size": "@markers/EntryStride",
    # 12: the channel whose mode byte the channel table sets at +0x19 (2 * 12 + 1); the mode itself is captured there
    "net/channel": "@net.channel_modes",
    # 15: r15 holds the GameServer across the SyncSockets call (mov r15, rcx before it)
    "net/after_sync.gs_register": "net/SyncReturn",
    # 32: the machine table index scaling (and r8d, 0x7f; shl r8, 5)
    "net/machine.stride": "@net.machine_lookup",
    # 0: mov ebx, [rsi], SayLine's read of the shown entry's line id
    "npcdialog/entry.line": "@npcdialog/SayLine.fields",
    # 0x28c: lea rdx, [rsi + 0x8c]; movzx edi, byte [rdx + 0x200], BuildTopics' copy of an option's voice-over count
    "npcdialog/entry.vo_n": "@npcdialog/BuildTopics.fields",
    # 0: mov r8, [rdi], the station HUD's read of G38UiPlayData's clock (the screen's: mov r8, [rsi])
    "stations/play.clock": "@stations/client.HudRemaining",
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
                    if "value" not in self.doc["constants"][c] or c in captured:
                        continue
                    if PINNED.get(c) in f.get("symbols", []):
                        continue
                    unchecked.append(c)
                self.assertEqual(unchecked, [], f"{feat}: fixed values no capture of the build checks")

    def test_elsewhere_names_are_listed_features(self):
        self.assertLessEqual(ELSEWHERE, set(FEATURES))

    def test_pinned_probes_exist(self):
        for c, probe in PINNED.items():
            with self.subTest(constant=c):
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
                    probe = PINNED.get(c)
                    self.assertTrue(probe and self.syms[probe]["ok"], f"{feat}: {c} = {r['source']}, nothing checks it here")


if __name__ == "__main__":
    unittest.main()
