# SPDX-License-Identifier: MIT
"""Read-only exact-build checks for Kiln's hold on channel 12 in the game's machine loops (sigdb features net.client_take,
net.host_take and net.transport_take; symbols net/ClientMachineRead and net/ServerMachineRead in
sigdb/symbols/{client,server}.d/net.json; docs/re/network.md "The game's loops read channel 12 too"). These tests never
execute a game binary.

The game's machine loops read every channel of a machine until it is empty and free what they have no handler for, Kiln's
channel 12 (the game's Debug channel) included. Kiln drains channel 12 before the loop, but the session's receive thread
queues while the loop runs, so a frame that came after the drain went into the game's free. Kiln's mid hook on the loop's
SessionRead call reads channel 12 there itself and hands the game no socket.

    KILN_NET_CLIENT_EXE=<read-only copy of enshrouded.exe 26430625> \\
    KILN_NET_SERVER_EXE=<read-only copy of enshrouded_server.exe 26430253> \\
        python3 -I -m unittest tools/sigport/tests/test_net_machine_read.py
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
from sides import merged
from sigdb_check import Resolver, parse

ROOT = Path(__file__).resolve().parents[3]
FRAGMENT = {side: ROOT / f"sigdb/symbols/{side}.d/net.json" for side in ("server", "client")}
SHA = {"client": "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77",   # client 26430625
       "server": "f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2"}   # server 26430253
ENV = {"client": "KILN_NET_CLIENT_EXE", "server": "KILN_NET_SERVER_EXE"}

# The reviewed places: the hooked SessionRead call, per side (the client exe has a host's ServerReceive too).
CLIENT_READ = 0x874F64          # ClientReceive 0x874ED0: the first read of a channel of the server machine
CLIENT_FREE_PATH = 0x875641     # the jump table's target for channels 8-13: SessionFree, then the next read
CLIENT_JUMP_TABLE = 0x876328    # ClientReceive's switch over the channel (u32 rvas, channels 0..22)
HOST_READ = 0xE61715            # the client exe's ServerReceive 0xE61620
SERVER_READ = 0x7BDC15          # ServerReceive 0x7BDB20
SESSION_READ = {"client": 0xA6F380, "server": 0xA03220}


class Definitions(unittest.TestCase):
    """What needs no exe: the definitions' shape."""

    def test_each_side_declares_the_reads_and_a_feature_of_their_own(self):
        client = json.loads(FRAGMENT["client"].read_text())
        server = json.loads(FRAGMENT["server"].read_text())
        self.assertEqual(["net/ClientMachineRead"], client["features"]["net.client_take"]["symbols"])
        self.assertEqual(["net/ServerMachineRead"], client["features"]["net.host_take"]["symbols"])
        self.assertEqual(["net/ServerMachineRead"], server["features"]["net.transport_take"]["symbols"])
        # the features the roles already need do not name the new symbols: without them a role still comes up
        for feature in ("net.client", "net.host"):
            self.assertNotIn("net/ClientMachineRead", client["features"][feature]["symbols"])
            self.assertNotIn("net/ServerMachineRead", client["features"][feature]["symbols"])
        self.assertNotIn("net/ServerMachineRead", server["features"]["net.transport"]["symbols"])

    def test_the_reads_are_the_reviewed_patterns_anchored_on_their_call(self):
        client = json.loads(FRAGMENT["client"].read_text())["symbols"]
        server = json.loads(FRAGMENT["server"].read_text())["symbols"]
        for read, probe, symbols in (("net/ClientMachineRead", "@net.client_read", client),
                                     ("net/ServerMachineRead", "@net.machine_lookup", client),
                                     ("net/ServerMachineRead", "@net.machine_lookup", server)):
            strategy = symbols[read]["find"][0]
            self.assertEqual(symbols[probe]["find"][0]["pattern"], strategy["pattern"], read)
            _, holes, length = parse(strategy["pattern"])
            # the offset is the E8 of the call, the last 5 bytes of the pattern
            self.assertEqual(length - 5, strategy["offset"], read)
            self.assertEqual(("net/SessionRead", "rel32", length - 4), holes[-1], read)


class Signatures(unittest.TestCase):
    side = None

    @classmethod
    def setUpClass(cls):
        if cls.side is None:
            raise unittest.SkipTest("base class")
        exe = os.environ.get(ENV[cls.side])
        if not exe:
            raise unittest.SkipTest(f"set {ENV[cls.side]} to a read-only copy of the {cls.side} exe")
        cls.exe = Path(exe)
        cls.image = Image(cls.exe)
        cls.resolver = Resolver(cls.image, merged(ROOT / f"sigdb/symbols/{cls.side}.json"))
        cls.syms, cls.consts, cls.features = cls.resolver.run()

    def call_target(self, at):
        img = self.image.img
        self.assertEqual(0xE8, img[at])
        return at + 5 + struct.unpack_from("<i", img, at + 1)[0]

    def test_exact_build(self):
        self.assertEqual(SHA[self.side], hashlib.sha256(self.exe.read_bytes()).hexdigest())

    def test_every_new_pattern_matches_once_in_its_scope(self):
        doc = json.loads(FRAGMENT[self.side].read_text())
        for name in ("net/ClientMachineRead", "net/ServerMachineRead"):
            if name not in doc["symbols"]:
                continue
            for strategy in doc["symbols"][name]["find"]:
                lo = self.syms[strategy["scope"]["symbol"]]["rva"]
                hi = min(self.resolver.text_hi, lo + strategy["scope"]["size"])
                self.assertEqual(1, len(self.resolver.scan(parse(strategy["pattern"])[0], lo, hi)), name)

    def server_read_site(self, at):
        img = self.image.img
        self.assertEqual(SESSION_READ[self.side], self.call_target(at))
        # its arguments: rcx the result, rdx the session (mov rdx, [rdx]), r8 = [r8 + r14] (r14 = the channel * 8)
        self.assertEqual(bytes.fromhex("48 8b 12 4f 8b 04 30"), bytes(img[at - 7:at]))
        # r9d = the machine: mov r9d, eax right after the handle is read from the machine list (mov eax, [rdi])
        self.assertEqual(bytes.fromhex("8b 07 44 8b c8"), bytes(img[at - 0x35:at - 0x30]))


class ClientSignatures(Signatures):
    side = "client"

    def test_the_features_resolve_at_the_reviewed_places(self):
        self.assertTrue(self.features.get("net.client_take"))
        self.assertTrue(self.features.get("net.host_take"))
        self.assertEqual(CLIENT_READ, self.syms["net/ClientMachineRead"]["rva"])
        self.assertEqual(HOST_READ, self.syms["net/ServerMachineRead"]["rva"])
        self.assertEqual(12, self.consts["net/channel"]["value"])

    def test_client_receive_reads_channel_rsi_and_frees_channel_12_unread(self):
        img = self.image.img
        self.assertEqual(SESSION_READ["client"], self.call_target(CLIENT_READ))
        # rdx = the session, r8 = sockets[rsi]: mov rdx, [rdx]; mov r8, [r8 + rsi*8]
        self.assertEqual(bytes.fromhex("48 8b 12 4d 8b 04 f0"), bytes(img[CLIENT_READ - 7:CLIENT_READ]))
        # the loop over the channels skips 14 and 17 only, up to 25 (cmp edi, 0xe / 0x11; cmp edi, 0x19)
        self.assertEqual(bytes.fromhex("83 ff 0e"), bytes(img[CLIENT_READ - 0x2E:CLIENT_READ - 0x2B]))
        self.assertEqual(bytes.fromhex("83 ff 11"), bytes(img[CLIENT_READ - 0x25:CLIENT_READ - 0x22]))
        # channel 12's case is the shared path of the channels without a handler: SessionFree, then the next read
        self.assertEqual(CLIENT_FREE_PATH, struct.unpack_from("<I", img, CLIENT_JUMP_TABLE + 4 * 12)[0])
        for unhandled in (8, 9, 10, 11, 13):
            self.assertEqual(CLIENT_FREE_PATH, struct.unpack_from("<I", img, CLIENT_JUMP_TABLE + 4 * unhandled)[0])
        self.assertEqual(self.syms["net/SessionFree"]["rva"], self.call_target(CLIENT_FREE_PATH + 0xE))
        self.assertEqual(SESSION_READ["client"], self.call_target(CLIENT_FREE_PATH + 0x29))

    def test_the_hosts_server_receive_reads_channel_r14(self):
        self.server_read_site(HOST_READ)


class ServerSignatures(Signatures):
    side = "server"

    def test_the_feature_resolves_at_the_reviewed_place(self):
        self.assertTrue(self.features.get("net.transport_take"))
        self.assertEqual(SERVER_READ, self.syms["net/ServerMachineRead"]["rva"])
        self.assertEqual(12, self.consts["net/channel"]["value"])

    def test_server_receive_reads_channel_r14(self):
        self.server_read_site(SERVER_READ)
        img = self.image.img
        # one read site for the first and every later read of a channel: after the free the loop jumps back above it
        # (jmp 0x7bdbe0), and the next channel is inc esi; add r14, 8
        self.assertEqual(bytes.fromhex("ff c6 49 83 c6 08 83 fe 19"), bytes(img[0x7BE107:0x7BE110]))


del Signatures

if __name__ == "__main__":
    unittest.main()
