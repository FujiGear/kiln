# SPDX-License-Identifier: MIT
"""Read-only checks for the joined-client reads of lane ge-client-reads (the Greeneye gap table's rows 4, 6 and 21).
These tests never execute a game binary.

- The client's clock (row 4; kiln.time v4 client_get, ClientTime; docs/re/time.md "The client's clock"): the client world
  has a g38_daytime::Daytime that client_update_daytime writes every client step and the HUD's player_daytime_ui reads,
  and in every client exe that update is the server's update (same instructions, same calls).
- Gender and voice pack (row 6; docs/kiln/services/players.md "Gender and voice pack"): keen::ecs::CharacterSetup
  (gender @0 keen::Gender, voicePackId @4 keen::VoicePackId) is a component of every committed reflection dump, which
  Kiln.Game generates as Ecs.CharacterSetup, and the client world's local-player programs read it.
- Ready for gameplay (row 21; docs/re/player-state.md "Ready for gameplay and the client's area latch"):
  PlayerStateId.IsReadyForGameplay is BaseActor.currentState's bit IsReadyForGameplay, which actor_is_ready_for_gameplay
  sets from PlayerInput.fromClientIsReadyForGameplay (the client's latch as the server received it) and clears while a
  Teleport is pending; the client's latch is one byte of the game client, set in one place.

The catalog and dump checks need nothing. The exe checks run on the read-only copies named by KILN_CLIENT_READS_EXES
(paths separated by ':'; each is matched to its dump and catalog by SHA-256), and are skipped without it:

    KILN_CLIENT_READS_EXES=<client 26430625>:<client 27054636>:<client 27063612>:<client 27093864>:<server 26430253>:<server 27054986> \\
        python3 -I tools/sigport/tests/test_client_reads.py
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

ROOT = Path(__file__).resolve().parents[3]
ENV = "KILN_CLIENT_READS_EXES"
DAYTIME = "g38_daytime::Daytime"
# Greeneye's Hollow Halls (MIT, Copyright (c) 2026 Greeneye0) finds the client's "area loaded" latch with this pattern:
# a byte of the game client OR-ed with (area ready && ... ) and stored back. Here it only pins that the latch is one place.
LATCH = ("0F B6 8E ?? ?? ?? ?? 84 DB 74 12 45 84 F6 74 0D 45 84 FF 75 08 84 C0 75 04 B0 01 EB 02 32 C0 0A C1 88 86")


def catalogs(side):
    return {p.stem: json.loads(p.read_text()) for p in sorted((ROOT / "sigdb/programs" / side).glob("*.json"))}


def dumps():
    out = {}
    for side in ("server", "client"):
        for p in sorted((ROOT / "sigdb/types" / side).glob("*.json")):
            d = json.loads(p.read_text())
            if d.get("schema"):  # the reflection dumps (an old hand-made list of a few types has none)
                out[(side, p.stem)] = d
    return out


def program(catalog, name):
    found = [p for p in catalog["programs"] if p["name"] == name]
    return found[0] if len(found) == 1 else None


def types_of(dump):
    return {t["qualifiedName"]: t for t in dump["types"]}


def field(types, qn, name):
    t = types[qn]
    while True:
        for f in t["fields"]:
            if f["name"] == name:
                return f
        if "inner" not in t:
            raise KeyError(f"{qn}.{name}")
        t = types[t["inner"]]


def enum_value(types, qn, name):
    return next(v["value"] for v in types[qn]["values"] if v["name"] == name)


class Catalogs(unittest.TestCase):
    """What needs no exe: the program catalogs and the reflection dumps."""

    def test_client_clock_requires_a_leave_event_and_clears_a_missing_world(self):
        source = (ROOT / "native/services/time/time.cpp").read_text()
        startup = source.split('extern "C" KILN_EXPORT KilnResult KILN_CALL kiln_plugin_main', 1)[1]
        self.assertTrue('feat("world.lifecycle")' in startup,
                        "without world.lifecycle there is no STOPPING to invalidate the last clock in the menu")
        hook = source.split('void KILN_CALL on_client_post(', 1)[1].split('KilnResult KILN_CALL client_get', 1)[0]
        self.assertIn('if (!world) return g_client_clock.clear(', hook)
        self.assertIn('world(KILN_WORLD_CLIENT)', hook)
        self.assertNotIn('world(KILN_WORLD_SERVER)', hook)
        getter = source.split('KilnResult KILN_CALL client_get(', 1)[1].split('const KilnTimeApi kTable', 1)[0]
        self.assertIn('"world.lifecycle"', getter, "a destroy hook lost after publication must invalidate the clock too")
        caps = json.loads((ROOT / "sigdb/capabilities/time.json").read_text())["capabilities"]
        self.assertIn("world.lifecycle", caps["time.client"]["inputs"]["capabilities"])
        self.assertIn("client", caps["kiln.time"]["sides"], "the client clock's native service must declare its client side")

    def test_every_client_world_writes_its_daytime_each_step_and_its_hud_reads_it(self):
        cats = catalogs("client")
        self.assertGreaterEqual(len(cats), 3)
        for sha, cat in cats.items():
            with self.subTest(client=sha[:8]):
                upd = program(cat, "client_update_daytime")
                self.assertIsNotNone(upd)
                self.assertEqual((1, True), (upd["interval"], upd["update"]))
                self.assertEqual([DAYTIME], upd["lists"]["sys_write"])
                hud = program(cat, "player_daytime_ui")
                self.assertIsNotNone(hud)
                self.assertIn(DAYTIME, hud["lists"]["sys_read"])

    def test_every_client_build_resolves_the_daytime_offsets_client_get_reads(self):
        # kiln.time takes time.read's constants on a client too; a client build record without them would leave it off
        names = ["time/daytime." + n for n in ("tod", "day_start", "night_start", "day_length", "night_length", "scale",
                                               "is_day", "counter")]
        for sha in catalogs("client"):
            with self.subTest(client=sha[:8]):
                rec = json.loads((ROOT / "sigdb/builds/client" / f"{sha}.json").read_text())
                self.assertTrue(rec["features"]["time.read"])
                consts = rec.get("constants")
                if consts is not None:  # older records list features only
                    for n in names:
                        self.assertIn(n, consts)

    def test_character_setup_carries_gender_and_voice_pack_in_every_dump(self):
        ds = dumps()
        self.assertGreaterEqual(len(ds), 5)
        for (side, sha), d in ds.items():
            with self.subTest(side=side, exe=sha[:8]):
                types = types_of(d)
                self.assertIn("keen::ecs::CharacterSetup", d["components"])
                gender = field(types, "keen::ecs::CharacterSetup", "gender")
                voice = field(types, "keen::ecs::CharacterSetup", "voicePackId")
                self.assertEqual("keen::Gender", gender["type"])
                self.assertEqual("keen::VoicePackId", voice["type"])
                self.assertEqual({"Female": 0, "Male": 1}, {v["name"]: v["value"] for v in types["keen::Gender"]["values"]})
                self.assertEqual((4, "keen::HashKey32"), (types["keen::VoicePackId"]["size"], types["keen::VoicePackId"]["inner"]))

    def test_the_client_world_holds_the_local_player_s_character_setup(self):
        # local_player_ui_render_setup reads LocalPlayerData and the player's CharacterSetup: the client world has it
        for sha, cat in catalogs("client").items():
            with self.subTest(client=sha[:8]):
                p = program(cat, "local_player_ui_render_setup")
                self.assertIsNotNone(p)
                self.assertIn("CharacterSetup", p["lists"]["read"])
                self.assertIn("LocalPlayerData", p["lists"]["sys_read"])

    def test_ready_for_gameplay_reads_the_client_s_flag_and_the_teleport(self):
        for side in ("server", "client"):
            for sha, cat in catalogs(side).items():
                with self.subTest(side=side, exe=sha[:8]):
                    p = program(cat, "actor_is_ready_for_gameplay")
                    self.assertIsNotNone(p)
                    self.assertEqual(["Actor"], p["lists"]["write"])
                    self.assertEqual({"PlayerInput", "Teleport"}, set(p["lists"]["read_opt"]))
        for (side, sha), d in dumps().items():
            with self.subTest(dump=sha[:8]):
                types = types_of(d)
                self.assertEqual(50, enum_value(types, "keen::actor::StateFlag", "IsReadyForGameplay"))
                field(types, "keen::ecs::PlayerInput", "fromClientIsReadyForGameplay")
                field(types, "keen::ecs::Actor", "currentState")  # BaseActor's, what PlayerStates reads


def update_of(image, name):
    """The update functions of the ECS program `name`: its descriptor holds {name pointer, length, update}."""
    s = (name + "\0").encode()
    out = []
    at = image.img.find(s)
    while at != -1:
        va = struct.pack("<Q", image.base + at)
        d = image.img.find(va)
        while d != -1:
            n, fn = struct.unpack_from("<QQ", image.img, d + 8)
            if n == len(name) and image.base <= fn < image.base + len(image.img):
                out.append(fn - image.base)
            d = image.img.find(va, d + 1)
        at = image.img.find(s, at + 1)
    return out


def body(image, rva):
    import capstone
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    ins = []
    for i in md.disasm(image.img[rva:rva + 0x800], rva):
        ins.append(i)
        if i.mnemonic == "ret":
            break
    return ins


def shape(ins):
    """The instructions with branch targets and rip-relative operands left out (they differ by place)."""
    out = []
    for i in ins:
        if i.mnemonic == "call" or i.mnemonic.startswith("j"):
            out.append(i.mnemonic)
        elif "rip" in i.op_str:
            out.append(i.mnemonic + " rip")
        else:
            out.append(f"{i.mnemonic} {i.op_str}")
    return out


@unittest.skipUnless(os.environ.get(ENV), f"set {ENV} to the read-only exe copies")
class Executables(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.exes = []
        for path in os.environ[ENV].split(":"):
            raw = Path(path).read_bytes()
            sha = hashlib.sha256(raw).hexdigest()
            side = "client" if (ROOT / "sigdb/types/client" / f"{sha}.json").exists() else "server"
            cls.exes.append((side, sha, Image(path)))

    def test_the_client_world_s_daytime_update_is_the_server_s(self):
        n = 0
        for side, sha, im in self.exes:
            if side != "client":
                continue
            with self.subTest(client=sha[:8]):
                c, s = update_of(im, "client_update_daytime"), update_of(im, "server_update_daytime")
                self.assertEqual((1, 1), (len(c), len(s)))
                bc, bs = body(im, c[0]), body(im, s[0])
                self.assertEqual(shape(bs), shape(bc))
                calls = lambda b: [i.op_str for i in b if i.mnemonic == "call"]
                self.assertEqual(calls(bs), calls(bc))
                self.assertTrue(calls(bc))
                n += 1
        self.assertTrue(n, "no client exe given")

    def test_ready_for_gameplay_follows_the_client_s_flag_into_the_actor_state_bit(self):
        for side, sha, im in self.exes:
            with self.subTest(side=side, exe=sha[:8]):
                types = types_of(json.loads((ROOT / "sigdb/types" / side / f"{sha}.json").read_text()))
                ready = field(types, "keen::ecs::PlayerInput", "fromClientIsReadyForGameplay")["offset"]
                state = field(types, "keen::ecs::Actor", "currentState")["offset"]
                mask = 1 << enum_value(types, "keen::actor::StateFlag", "IsReadyForGameplay")
                ups = update_of(im, "actor_is_ready_for_gameplay")
                self.assertEqual(1, len(ups))
                text = [f"{i.mnemonic} {i.op_str}" for i in body(im, ups[0])]
                self.assertIn(f"movabs rbp, {mask:#x}", text)
                reads = [t for t in text if t.startswith("cmp byte ptr [") and t.endswith(f" + {ready:#x}], 0")]
                flips = [t for t in text if t.startswith("xor qword ptr [") and t.endswith(f" + {state:#x}], rbp")]
                self.assertEqual(2, len(reads), text)   # the two paths: a player whose terrain is in, and the other
                self.assertEqual(2, len(flips), text)   # each sets or clears the bit by flipping it when it differs

    def test_the_client_s_area_latch_is_one_byte_set_in_one_place(self):
        rx = Image.compile(LATCH)
        for side, sha, im in self.exes:
            with self.subTest(side=side, exe=sha[:8]):
                hits = [m.start() + im.text_va for m in rx.finditer(im.text)]
                if side == "server":
                    self.assertEqual([], hits)  # a dedicated server has no game client
                    continue
                self.assertEqual(1, len(hits))
                load = struct.unpack_from("<i", im.img, hits[0] + 3)[0]
                store = struct.unpack_from("<i", im.img, hits[0] + len(LATCH.split()))[0]
                self.assertEqual(load, store)  # latch |= ready: the same byte read and written


if __name__ == "__main__":
    unittest.main()
