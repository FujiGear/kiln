# SPDX-License-Identifier: MIT
"""Read-only checks that the client symbols Kiln detours at their entry resolve to a real function start (the begin of a
primary .pdata row) on every client build given; never executes a game binary.

A RawHook / raw_detour replaces the first instructions of a function and hands its trampoline the original prologue.
Resolved a few bytes in, the detour skips part of the prologue for the trampoline path: on client 27054636 NpcBubble
starts with a new `mov [rsp+0x18], rbx` (0xcdfbb0) and a pattern that matched the second instruction (0xcdfbb5) left
the epilogue's `mov rbx, [rsp+0x1b0]` restoring stale stack data into a callee-saved register.

    KILN_DETOUR_CLIENT_EXES=<old enshrouded.exe copy>:<new enshrouded.exe copy> \\
        python3 -I tools/sigport/tests/test_detour_entries.py

With two or more exes (oldest first), every client symbol that is a function start on the first one must be a function
start on each later one too (entry drift): a pattern that keeps matching after a prologue changed is the failure this
catches, for any detour target.
"""
import bisect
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
from sigdb_check import Resolver

ROOT = Path(__file__).resolve().parents[3]
ENV = "KILN_DETOUR_CLIENT_EXES"
FRAGMENT = ROOT / "sigdb/symbols/client.d/npcspeech.json"

# Function-entry detours whose target must resolve on every client given: kiln.npcspeech's (install()).
ENTRY_DETOURS = ("npcspeech/NpcBubble", "npcspeech/BubbleDraw")
# Every client symbol Kiln's native code detours at its entry (RawHook::install, kiln.hooks raw_detour / detour2, safetyhook
# create_inline on a sigdb address; the 0.2.0-dev.32.6 sweep of all 115 install sites in native/, client 27054636). A
# build where one does not resolve keeps that feature off; one that resolves must be a function start: the begin of a
# primary .pdata row, or a leaf function (no .pdata) that direct calls reach, 16-aligned after int3 / ret padding.
ALL_ENTRY_DETOURS = (
    "RegisterSingleton", "SimStep", "abilities/CreateInstance", "abilities/RegisterNative", "abilities/RunImpact",
    "assets/ResourceInit", "audio/SoundScenesInit", "audio/SoundStart", "audio/VoiceoverUpdate", "build/SaveRegions",
    "characters/Capture", "characters/JoinApply", "characters/Read", "chat/ChatLogAdd", "chatui/TextInputProcess",
    "combat/ApplyHit", "combat/HitConclusion", "content/CraftMenuCategories", "content/DefaultInventoryAcquire",
    "content/ItemRegistryFind", "content/ItemRegistryUpdate", "content/LocaLookup", "content/LocaRecord",
    "content/LootItems", "content/RecipeAll", "content/UiTextureGet", "dyes/TintAction", "dyes/client.PaletteGrid",
    "emf/ChatClientSend", "emf/ClientOutboxFlush", "gameplay/DeliverEvents", "gameplay/TerraformImpact",
    "gems/GemAction", "gems/PayMaterial", "items/InventoryPageFetch", "items/InventoryRemoveItems",
    "items/ItemPower", "items/RecipeApply", "items/RegisterAllPrograms", "net/ClientReceive", "net/MachineLogin",
    "net/ReplicationEnqueue", "net/ServerReceive", "net/SessionAlloc", "net/SessionCommit", "npcdialog/BuildTopics",
    "npcdialog/DialogUpdate", "npcdialog/DialogWindow", "npcdialog/SayLine", "npcspeech/BubbleDraw",
    "npcspeech/NpcBubble", "players/RegisterSingleton", "quests/KnowledgeApplyQueue", "repl/ClientStore",
    "repl/Decode", "repl/DeltaWriter", "repl/EntityWriter", "repl/SendStep", "repl/Snapshot",
    "routines/BaseAdoption", "routines/DecideTask", "routines/FinishState", "routines/ProcessCommands",
    "routines/SetDecision", "routines/SetState", "routines/SleepCheck", "routines/VillagerWorker",
    "rules/ApplyMaterials", "rules/FlightMover", "rules/RecipePayAlt", "rules/ResolveActorCollider",
    "saves/CapturesDone", "settings/SendServerInfo", "skills/LoginCheck", "skills/TreeLoad", "spawn/CreateEntity",
    "spawn/DestroyEntity", "stations/RebuildBaseStock", "stations/client.UiActionStatus",
    "stations/client.UiAvailableCount", "steamguard/ReportAchievements", "tools/HistoryBegin",
    "tools/RemoveBuildingVoxels", "tools/TerrainCarveDispatch", "tools/TerrainCarveKernel", "tools/TerrainCostBuild",
    "tools/TerrainCostScale", "types/ProgramRunner", "ui/CraftingMenu", "ui/GameUiFrame", "ui/MainMenuEntry",
    "ui/MainMenuFooter", "ui/PopupWindowBegin", "ui/PreGameCredits", "ui/SystemMenuEntry", "vfx/CreateInstance",
    "vfx/FxStart", "vfx/FxUpdate", "world/RegisterAllPrograms",
)


class Entries:
    """Primary function starts from .pdata (rows whose unwind info chains to a parent are fragments, not entries)."""

    def __init__(self, img):
        va, size = img.sections[".pdata"]
        starts, rows = set(), []
        for off in range(va, va + size, 12):
            b, e, u = struct.unpack_from("<III", img.img, off)
            if b == 0:
                break
            rows.append((b, e))
            if not (img.img[u] >> 3) & 4:  # UNW_FLAG_CHAININFO
                starts.add(b)
        rows.sort()
        self.starts, self.rows, self.begins = starts, rows, [r[0] for r in rows]

    def is_entry(self, rva):
        return rva in self.starts

    def is_leaf_start(self, img, rva, call_targets):
        return self.containing(rva) is None and rva % 16 == 0 and img.img[rva - 1] in (0xCC, 0xC3) and rva in call_targets

    def containing(self, rva):
        i = bisect.bisect_right(self.begins, rva) - 1
        return self.rows[i][0] if i >= 0 and self.rows[i][0] <= rva < self.rows[i][1] else None


def call_targets(img):
    """Every target of an E8 rel32 in .text (a superset: any E8 byte counts)."""
    t, base, out = img.text, img.text_va, set()
    i = t.find(b"\xe8")
    while i != -1:
        if i + 5 <= len(t):
            out.add(base + i + 5 + struct.unpack_from("<i", t, i + 1)[0])
        i = t.find(b"\xe8", i + 1)
    return out


def resolve(exe):
    img = Image(exe)
    doc = merged(ROOT / "sigdb/symbols/client.json")
    for name in [n for n, d in doc.get("symbols", {}).items() if isinstance(d, dict) and "sig" in d and "find" not in d]:
        doc.setdefault("sigs", {})[name] = doc["symbols"].pop(name)["sig"]
    syms, _, feats = Resolver(img, doc).run()
    return img, syms, feats


class EntryDefinitions(unittest.TestCase):
    """What needs no exe."""

    def test_the_entry_detours_are_client_symbols_without_an_offset(self):
        doc = json.loads(FRAGMENT.read_text())
        for name in ENTRY_DETOURS:
            for strategy in doc["symbols"][name]["find"]:
                self.assertNotIn("offset", strategy, name)  # an entry detour names the match's first byte
                self.assertNotIn("scope", strategy, name)

    def test_every_listed_detour_target_is_a_client_symbol(self):
        doc = merged(ROOT / "sigdb/symbols/client.json")
        captured = set(re.findall(r"\{([^}:]+):rel32\}", json.dumps(doc["symbols"])))  # symbols named by captures only
        names = set(doc["symbols"]) | set(doc.get("sigs", {})) | captured
        self.assertEqual([], [n for n in ALL_ENTRY_DETOURS if n not in names])
        self.assertTrue(set(ENTRY_DETOURS) <= set(ALL_ENTRY_DETOURS))

    def test_the_bubble_keeps_one_strategy_per_prologue(self):
        # 26430625: push rbp; push rbx ... (rbx saved by push); 27054636: mov [rsp+0x18], rbx first, no push rbx.
        pats = [s["pattern"] for s in json.loads(FRAGMENT.read_text())["symbols"]["npcspeech/NpcBubble"]["find"]]
        self.assertTrue(any(p.startswith("4C 89 4C 24 20 48 89 54 24 10 55 53 56 57") for p in pats), pats)
        self.assertTrue(any(p.startswith("48 89 5C 24 18 4C 89 4C 24 20 48 89 54 24 10 55 56 57") for p in pats), pats)


class EntryDetoursOnClients(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        exes = [p for p in os.environ.get(ENV, "").split(os.pathsep) if p]
        if not exes:
            raise unittest.SkipTest(f"set {ENV} to read-only copies of enshrouded.exe (oldest first, '{os.pathsep}'-separated)")
        cls.builds, cls.images = [], {}
        for exe in exes:
            img, syms, feats = resolve(exe)
            cls.builds.append((Path(exe).name, Entries(img), syms, feats))
            cls.images[Path(exe).name] = img

    def test_every_entry_detour_resolves_to_a_function_start(self):
        for exe, entries, syms, _ in self.builds:
            for name in ENTRY_DETOURS:
                with self.subTest(exe=exe, symbol=name):
                    r = syms.get(name, {})
                    self.assertTrue(r.get("ok"), r)
                    fn = entries.containing(r["rva"])
                    self.assertTrue(entries.is_entry(r["rva"]),
                                    f"{name} at {r['rva']:#x} is not a function start (function {fn and hex(fn)})")

    def test_every_entry_detour_target_is_a_function_start(self):
        bad = []
        for exe, entries, syms, _ in self.builds:
            img = self.images[exe]
            targets = call_targets(img)
            for name in ALL_ENTRY_DETOURS:
                r = syms.get(name, {})
                if not r.get("ok"):
                    continue  # unresolved: that feature is off on this build
                if not (entries.is_entry(r["rva"]) or entries.is_leaf_start(img, r["rva"], targets)):
                    fn = entries.containing(r["rva"])
                    bad.append(f"{exe}: {name} {r['rva']:#x} (function {fn and hex(fn)})")
        self.assertEqual([], bad)

    def test_the_bubble_feature_resolves_on_every_client(self):
        for exe, _, _, feats in self.builds:
            with self.subTest(exe=exe):
                self.assertTrue(feats.get("npcspeech.bubble"))

    def test_no_function_start_drifts_into_its_function(self):
        if len(self.builds) < 2:
            self.skipTest("entry drift needs two client builds")
        _, old_entries, old_syms, _ = self.builds[0]
        drift = []
        for exe, entries, syms, _ in self.builds[1:]:
            for name, r in old_syms.items():
                if name.startswith("@") or not r.get("ok") or not old_entries.is_entry(r["rva"]):
                    continue
                new = syms.get(name, {})
                if new.get("ok") and not entries.is_entry(new["rva"]):
                    fn = entries.containing(new["rva"])
                    drift.append(f"{exe}: {name} {r['rva']:#x} -> {new['rva']:#x} (function {fn and hex(fn)})")
        self.assertEqual([], drift)


if __name__ == "__main__":
    unittest.main()
