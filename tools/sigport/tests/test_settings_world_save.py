# SPDX-License-Identifier: MIT
"""Read-only exact-build checks for Settings.Save() on a client-hosted world (sigdb feature settings.world_save,
sigdb/symbols/client.d/settings.json, docs/re/world-settings.md); these tests never execute a game binary.

A hosted world's own settings are its save slot record in the game's save system (Save2): the 144-byte GameSettings at
+0xD8, its preset at +0xC0, a state byte at +0 that the game's store sets to 4 (the save system then writes the slot).
The game's store is WorldSettingsStore (the target of the difficulty menu's message 0x1D); the server world's instance
names its save system (+0x1C8) and its slot (+0x1754). Client only: the dedicated server keeps enshrouded_server.json.

While the world runs, its own saves (WorldSave, on the save thread: autosave, a player leaving, the shutdown save) write
the slot's info and settings from the save system's copy of the loaded world (+0xB7297 its slot, +0xB7358 its preset,
+0xB7370 its settings), which only the world's load fills; and leaving the world reads every slot back from disk. So
Save() writes that copy too (31.31 did not: netjunk's saved values were gone after the world closed), while the save
thread is not working on the world (+0xB7290, the flag the game's own save request checks).

    KILN_SETTINGS_CLIENT_EXE=<read-only copy of enshrouded.exe 26430625> \\
    KILN_SETTINGS_SERVER_EXE=<read-only copy of enshrouded_server.exe 26430253, optional> \\
        python3 -I -m unittest tools/sigport/tests/test_settings_world_save.py
"""
import hashlib
import json
import os
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from peimg import Image
from sides import compose, merged
from sigdb_check import Resolver, parse

ROOT = Path(__file__).resolve().parents[3]
ENV = "KILN_SETTINGS_CLIENT_EXE"
SERVER_ENV = "KILN_SETTINGS_SERVER_EXE"
SHA = "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77"  # client 26430625
SERVER_SHA = "f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2"  # server 26430253
FRAGMENT = ROOT / "sigdb/symbols/client.d/settings.json"
FEATURE = "settings.world_save"
# client 26430625 (docs/re/world-settings.md)
STORE = 0xE23AC0          # Save2: set the current world's GameSettings + preset, mark the slot record changed
RESOLVE = 0xE16520        # Save2: ResolveWorldSaveSlot(slot id) -> record
SLOT_ID_VALID = 0xEA52C0  # slot id: low byte > 0, storage < 2
CUSTOM_READER = 0xDE7750  # Save2: the current world's custom GameSettings (record + 0xD8)
WORLD_SAVE = 0xE1B550     # save thread: the loaded world's save (info from +0xB72B8, settings from +0xB7370 when Custom)
WORLD_LOAD = 0xDEAB20     # save thread: the world's load, the only filler of that copy
SAVE_REQUEST = 0xE24720   # the world save's request: refused while +0xB7290 is 1
EXPECTED = {
    "settings/instance.save2": 0x1C8,
    "settings/instance.slot": 0x1754,
    "settings/save2.world_slot": 0x1192BB,
    "settings/save2.world_slot_set": 0x1192BD,
    "settings/save2.slots": 0x990,
    "settings/save2.storage_stride": 0xE60,
    "settings/save2.slot_count": 10,
    "settings/save2.storage_count": 2,
    "settings/slot.stride": 0x170,
    "settings/slot.name": 0x58,
    "settings/slot.preset": 0xC0,
    "settings/slot.settings": 0xD8,
    "settings/slot.settings_size": 144,
    "settings/slot.dirty": 4,
    "settings/slot.loaded_min": 2,
    "settings/slot.loaded_max": 6,
    "settings/preset.custom": 4,
    "settings/save2.loaded_slot": 0xB7297,
    "settings/save2.loaded_preset": 0xB7358,
    "settings/save2.loaded_settings": 0xB7370,
    "settings/save2.world_job": 0xB7290,
}
PROBES = ("@settings/WorldSlotResolve.fields", "@settings/WorldSlotIdValid.fields", "@settings/WorldSettingsCustom.fields",
          "@settings/WorldSlotRename.fields", "@settings/InstanceInit.fields", "@settings/WorldSave.fields",
          "@settings/WorldSaveRequest.fields")


class WorldSaveDefinitions(unittest.TestCase):
    """What needs no exe: the fragment's shape and where it applies."""

    def test_the_fragment_extends_the_server_settings_on_the_client(self):
        doc = json.loads(FRAGMENT.read_text())
        self.assertEqual("client", doc["side"])
        self.assertEqual("server.d/settings.json", doc["extends"])
        composed = {name: d for name, d, _ in compose("client")}["settings.json"]
        for name in ("settings/SendServerInfo", "settings/TypeByHash", "settings/WorldSettingsStore"):
            self.assertIn(name, composed["symbols"])
        self.assertIn("settings.live", composed["features"])

    def test_the_feature_names_every_constant_of_the_world_record(self):
        doc = json.loads(FRAGMENT.read_text())
        feature = doc["features"][FEATURE]
        self.assertEqual(sorted(EXPECTED), sorted(feature["constants"]))
        self.assertEqual(sorted(EXPECTED), sorted(doc["constants"]))
        # the game's store is optional: without it kiln.settings writes the record's three fields itself
        self.assertNotIn("symbols", feature)
        self.assertEqual(144, doc["constants"]["settings/slot.settings_size"]["value"])

    def test_the_server_composition_has_no_world_save(self):
        doc = merged(ROOT / "sigdb/symbols/server.json")
        self.assertNotIn(FEATURE, doc.get("features", {}))
        self.assertNotIn("settings/WorldSettingsStore", doc.get("symbols", {}))
        self.assertIn("settings.live", doc.get("features", {}))



# The slot-loaded predicate (WorldSettingsCustom's first call): movzx eax, byte [rcx]; cmp eax, <max>; ja <assert>; then a
# jump table whose entries for states loaded_min..max return true. Game update 27054636 added the loaded state 7
# (cmp eax, 6 -> 7), so settings/slot.loaded_max is captured per build, never fixed. sha -> (predicate, max).
LOADED_BUILDS = {
    SHA: (0xDEA1B0, 6),
    "9dc2f50dbc4e1734e75bdfc1f76cba141e5013529fa2b6b3f1af04398470253c": (0xE066B0, 7),  # client 27054636
}


class SlotLoadedRange(unittest.TestCase):
    def test_the_upper_bound_is_captured(self):
        doc = json.loads(FRAGMENT.read_text())
        self.assertNotIn("value", doc["constants"]["settings/slot.loaded_max"])
        self.assertEqual(2, doc["constants"]["settings/slot.loaded_min"]["value"])
        self.assertIn("@settings/WorldSlotLoaded.fields", doc["symbols"])

    def test_the_range_is_the_predicates_on_each_build(self):
        exes = [p for p in os.environ.get("KILN_SETTINGS_CLIENT_EXES", "").split(os.pathsep) if p]
        if not exes:
            self.skipTest("set KILN_SETTINGS_CLIENT_EXES to client 26430625 / 27054636 copies")
        for exe in exes:
            sha = hashlib.sha256(Path(exe).read_bytes()).hexdigest()
            fn, top = LOADED_BUILDS[sha]
            with self.subTest(build=sha[:8]):
                image = Image(exe)
                syms, consts, features = Resolver(image, merged(ROOT / "sigdb/symbols/client.json")).run()
                self.assertTrue(features.get(FEATURE))
                self.assertEqual(fn, syms["settings/WorldSlotLoaded"]["rva"])
                self.assertEqual(top, consts["settings/slot.loaded_max"]["value"])
                low = consts["settings/slot.loaded_min"]["value"]
                raw = image.img
                self.assertEqual(bytes.fromhex("48 83 EC 28 0F B6 01 83 F8") + bytes([top]) + b"\x77", raw[fn:fn + 11])
                self.assertEqual(bytes.fromhex("48 8D 15"), raw[fn + 0xC:fn + 0xF])
                self.assertEqual(bytes.fromhex("8B 8C 82"), raw[fn + 0x13:fn + 0x16])
                table = fn + 0x13 + struct.unpack_from("<i", raw, fn + 0xF)[0]  # lea rdx, [rip + x]: the image base
                disp = struct.unpack_from("<i", raw, fn + 0x16)[0]               # mov ecx, [rdx + rax*4 + disp]
                for state in range(top + 1):
                    target = table + struct.unpack_from("<i", raw, table + disp + 4 * state)[0]
                    returns = raw[target:target + 2]
                    self.assertEqual(b"\xb0\x01" if low <= state <= top else b"\x32\xc0", returns, f"state {state}")

class WorldSaveSignatures(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        exe = os.environ.get(ENV)
        if not exe:
            raise unittest.SkipTest(f"set {ENV} to a read-only copy of enshrouded.exe 26430625")
        cls.exe = Path(exe)
        cls.image = Image(cls.exe)
        doc = merged(ROOT / "sigdb/symbols/client.json")
        for name in [n for n, d in doc.get("symbols", {}).items() if isinstance(d, dict) and "sig" in d and "find" not in d]:
            doc.setdefault("sigs", {})[name] = doc["symbols"].pop(name)["sig"]
        cls.resolver = Resolver(cls.image, doc)
        cls.syms, cls.consts, cls.features = cls.resolver.run()

    def test_exact_build(self):
        self.assertEqual(SHA, hashlib.sha256(self.exe.read_bytes()).hexdigest())

    def test_the_feature_resolves_at_the_reviewed_places(self):
        self.assertTrue(self.features.get(FEATURE))
        self.assertEqual(STORE, self.syms["settings/WorldSettingsStore"]["rva"])
        self.assertEqual(RESOLVE, self.syms["settings/WorldSlotResolve"]["rva"])
        self.assertEqual(SLOT_ID_VALID, self.syms["settings/WorldSlotIdValid"]["rva"])
        self.assertEqual(CUSTOM_READER, self.syms["settings/WorldSettingsCustom"]["rva"])
        for name, value in EXPECTED.items():
            self.assertTrue(self.consts[name]["ok"], name)
            self.assertEqual(value, self.consts[name]["value"], name)
        for name in PROBES:
            self.assertTrue(self.syms[name]["ok"], name)
        # the instance's slot field sits right before the settings block pointer (one copy from the start parameters)
        self.assertEqual(0x1758, self.consts["settings/instance.settings"]["value"])

    def test_every_pattern_matches_once_in_its_scope(self):
        doc = json.loads(FRAGMENT.read_text())
        for name, defn in doc["symbols"].items():
            for i, f in enumerate(defn["find"]):
                lo, hi = self.image.text_va, self.image.text_va + len(self.image.text)
                if "scope" in f:
                    lo = self.syms[f["scope"]["symbol"]]["rva"]
                    hi = lo + f["scope"]["size"]
                hits = self.resolver.scan(parse(f["pattern"])[0], lo, hi, limit=3)
                self.assertEqual(1, len(hits), f"{name}.find[{i}]")

    def test_the_store_copies_the_whole_block_then_sets_preset_and_state(self):
        # nine 16-byte moves from the argument (0x00..0x80) into record + 0xD8.., the preset byte, the state byte 4
        code = self.image.img[STORE:STORE + 0xD2]
        for k in range(9):
            dst = struct.pack("<I", 0xD8 + 16 * k)
            self.assertIn(dst, code, f"movups into record + {0xD8 + 16 * k:#x}")
        self.assertIn(bytes.fromhex("40 88 B3") + struct.pack("<I", 0xC0), code)
        self.assertIn(bytes.fromhex("C6 03 04"), code)

    def test_the_worlds_own_save_writes_the_copy_its_load_filled(self):
        # WorldSave: `cmp byte [rsi+0xB7358], 4` (the settings entry only with Custom), `lea r8, [rsi+0xB7370]`, then the
        # settings entry's writer; the info entry from `lea r8, [rsi+0xB72B8]` (the copy's +0xA0 is that preset)
        code = self.image.img[WORLD_SAVE:WORLD_SAVE + 0x5C0]
        self.assertIn(bytes.fromhex("80 BE") + struct.pack("<I", 0xB7358) + b"\x04", code)
        self.assertIn(bytes.fromhex("4C 8D 86") + struct.pack("<I", 0xB7370), code)
        self.assertIn(bytes.fromhex("4C 8D 86") + struct.pack("<I", 0xB72B8), code)
        self.assertEqual(0xB72B8 + 0xA0, 0xB7358)  # the copy's preset sits where the record's does (+0xC0 - 0x20)
        # WorldLoad reads the slot's file into the same two places (`lea rdi, [rbx+0xB72B8]`, `lea rax, [rbx+0xB7370]`)
        load = self.image.img[WORLD_LOAD:WORLD_LOAD + 0xA0]
        self.assertIn(bytes.fromhex("48 8D BB") + struct.pack("<I", 0xB72B8), load)
        self.assertIn(bytes.fromhex("48 8D 83") + struct.pack("<I", 0xB7370), load)
        # the save request refuses while the save thread works on the world (+0xB7290 == 1), then sets the command 2
        req = self.image.img[SAVE_REQUEST:SAVE_REQUEST + 0x70]
        self.assertIn(bytes.fromhex("8B 82") + struct.pack("<I", 0xB7290), req)
        self.assertIn(bytes.fromhex("C6 85") + struct.pack("<I", 0xB7294) + b"\x02", req)


class WorldSaveOnTheServer(unittest.TestCase):
    """The fragment is client-only (the server's composition never reads it); recorded: what its new sites do there."""

    @classmethod
    def setUpClass(cls):
        exe = os.environ.get(SERVER_ENV)
        if not exe:
            raise unittest.SkipTest(f"set {SERVER_ENV} to a read-only copy of enshrouded_server.exe 26430253")
        cls.exe = Path(exe)
        cls.image = Image(cls.exe)
        cls.resolver = Resolver(cls.image, {"symbols": {}, "constants": {}, "features": {}})

    def test_exact_build(self):
        self.assertEqual(SERVER_SHA, hashlib.sha256(self.exe.read_bytes()).hexdigest())

    def test_the_world_save_sites_are_client_code(self):
        doc = json.loads(FRAGMENT.read_text())
        lo, hi = self.image.text_va, self.image.text_va + len(self.image.text)
        for f in doc["symbols"]["@settings/WorldSave.fields"]["find"]:
            self.assertEqual([], self.resolver.scan(parse(f["pattern"])[0], lo, hi, limit=3), f["pattern"])
        # the save request has the same code on the server, over the server's own (smaller) save system: its flag is
        # at +0xD8 there, which is one more reason the client's constants must never apply to the server
        (f,) = doc["symbols"]["@settings/WorldSaveRequest.fields"]["find"]
        rx, holes, _ = parse(f["pattern"])
        hits = self.resolver.scan(rx, lo, hi, limit=3)
        self.assertEqual(1, len(hits))
        (name, kind, off), = holes
        self.assertEqual(("settings/save2.world_job", "d32"), (name, kind))
        self.assertEqual(0xD8, struct.unpack_from("<I", self.image.img, hits[0] + off)[0])


if __name__ == "__main__":
    unittest.main()
