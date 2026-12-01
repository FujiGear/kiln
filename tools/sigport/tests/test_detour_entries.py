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

# Function-entry detours (RawHook::install on the resolved address): native/services/npcspeech/npcspeech.cpp install().
ENTRY_DETOURS = ("npcspeech/NpcBubble", "npcspeech/BubbleDraw")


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

    def containing(self, rva):
        i = bisect.bisect_right(self.begins, rva) - 1
        return self.rows[i][0] if i >= 0 and self.rows[i][0] <= rva < self.rows[i][1] else None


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
        cls.builds = []
        for exe in exes:
            img, syms, feats = resolve(exe)
            cls.builds.append((Path(exe).name, Entries(img), syms, feats))

    def test_every_entry_detour_resolves_to_a_function_start(self):
        for exe, entries, syms, _ in self.builds:
            for name in ENTRY_DETOURS:
                with self.subTest(exe=exe, symbol=name):
                    r = syms.get(name, {})
                    self.assertTrue(r.get("ok"), r)
                    fn = entries.containing(r["rva"])
                    self.assertTrue(entries.is_entry(r["rva"]),
                                    f"{name} at {r['rva']:#x} is not a function start (function {fn and hex(fn)})")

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
