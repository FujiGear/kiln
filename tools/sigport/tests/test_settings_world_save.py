# SPDX-License-Identifier: MIT
"""Read-only exact-build checks for Settings.Save() on a client-hosted world (sigdb feature settings.world_save,
sigdb/symbols/client.d/settings.json, docs/re/world-settings.md); these tests never execute a game binary.

A hosted world's own settings are its save slot record in the game's save system (Save2): the 144-byte GameSettings at
+0xD8, its preset at +0xC0, a state byte at +0 that the game's store sets to 4 (the save system then writes the slot).
The game's store is WorldSettingsStore (the target of the difficulty menu's message 0x1D); the server world's instance
names its save system (+0x1C8) and its slot (+0x1754). Client only: the dedicated server keeps enshrouded_server.json.

    KILN_SETTINGS_CLIENT_EXE=<read-only copy of enshrouded.exe 26430625> \\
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
SHA = "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77"  # client 26430625
FRAGMENT = ROOT / "sigdb/symbols/client.d/settings.json"
FEATURE = "settings.world_save"
# client 26430625 (docs/re/world-settings.md)
STORE = 0xE23AC0          # Save2: set the current world's GameSettings + preset, mark the slot record changed
RESOLVE = 0xE16520        # Save2: ResolveWorldSaveSlot(slot id) -> record
SLOT_ID_VALID = 0xEA52C0  # slot id: low byte > 0, storage < 2
CUSTOM_READER = 0xDE7750  # Save2: the current world's custom GameSettings (record + 0xD8)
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
}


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
        for name in ("@settings/WorldSlotResolve.fields", "@settings/WorldSlotIdValid.fields",
                     "@settings/WorldSettingsCustom.fields", "@settings/WorldSlotRename.fields",
                     "@settings/InstanceInit.fields"):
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


if __name__ == "__main__":
    unittest.main()
