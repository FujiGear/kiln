#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Qualify personal-pin sites on explicit, read-only executable copies.

    python3 -I native/services/markers/tests/pins_sigdb_test.py --client <client.exe> --server <server.exe>

Requires Capstone. Never launches or modifies either image. Mutations are in memory only.
The server contains shared engine copies: only client UI call sites may qualify these functions.
--client is either measured client: 26430625 (5d9ef2f1) or 27054636 (9dc2f50d, 0.2.0-dev.32.6: the same functions, the
client state's registry at +0x3ed0 and its publication at G38UiPlayData+0x469e00, both captured per build).
"""
import argparse
import copy
import hashlib
from pathlib import Path
import struct
import sys
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "tools" / "sigport"))

from capstone import CS_ARCH_X86, CS_MODE_64, Cs  # noqa: E402
from defs import Tree  # noqa: E402
from peimg import Image  # noqa: E402
from sigdb_check import Resolver, WIDTH, parse  # noqa: E402

PART = "client.d/personal-map-pins.json"
FEATURE = "markers.personal_pins"
CSHA = "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77"   # client 26430625
C2SHA = "9dc2f50dbc4e1734e75bdfc1f76cba141e5013529fa2b6b3f1af04398470253c"  # client 27054636
# Per measured client: each site's function (start, size), the probes' match, the publication's registry load (the
# symbol's address) and the strategy its code matches, and the two layout values captured per build.
BUILDS = {
    CSHA: {"sites": {"pins/Create": (0xE6E540, 0x184), "pins/Remove": (0xEB0370, 0x135),
                     "pins/ListHeader": (0xE8ECB0, 8), "pins/Generation": (0xE8ECC0, 4), "pins/Registry": (0x3AAB20, 8)},
           "anchors": {"@pins/ClientMutations": 0x85D177, "@pins/ClientList": 0x3087F0, "@pins/PublishedReader": 0xD6389D},
           "publication": (0x3AF173, 0),
           "layout": {"pins/client_state.registry": 0x3E80, "pins/ui.registry": 0x4667F0}},
    C2SHA: {"sites": {"pins/Create": (0xE8DF00, 0x184), "pins/Remove": (0xED01C0, 0x135),
                      "pins/ListHeader": (0xEAE690, 8), "pins/Generation": (0xEAE6A0, 4), "pins/Registry": (0x3AF3C0, 8)},
            "anchors": {"@pins/ClientMutations": 0x8635C7, "@pins/ClientList": 0x30BB60, "@pins/PublishedReader": 0xD7C88D},
            "publication": (0x3B3A7E, 1),
            "layout": {"pins/client_state.registry": 0x3ED0, "pins/ui.registry": 0x469E00}},
}
PUBLICATION = "pins/Publication"
CAPTURED_PER_BUILD = {"pins/client_state.registry", "pins/ui.registry"}  # no fixed value: each build's own capture
LAYOUT = {
    "pins/client_state.registry": None,
    "pins/ui.registry": None,
    "pins/node.size": 0xC0,
    "pins/node.x": 0, "pins/node.y": 8, "pins/node.z": 0x10,
    "pins/node.colour": 0x18, "pins/node.type": 0x1C,
    "pins/node.name": 0x20, "pins/node.name_capacity": 128,
    "pins/node.name_len": 0xA0, "pins/node.slot": 0xA8,
    "pins/node.prev": 0xB0, "pins/node.next": 0xB8,
    "pins/registry.generation": 0x38, "pins/registry.pool": 0x40,
    "pins/registry.slot_count": 0x68, "pins/registry.slot_stride": 0x6C,
    "pins/registry.head": 0x80, "pins/registry.tail": 0x88,
    "pins/registry.count": 0x90, "pins/registry.bitmap": 0x98,
}
SERVERS = {"f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2",   # 26430253
           "d6037fd60049a7f4a596f8d5015441e27ffa8d607893ed57231d8cb1c08a3605",   # 27054986
           "3eda8e4e573afc5cea38620d1cc00edfc9944ccab1dc2a9fe8360dfe7c3ed956"}   # 27094742


def changed(image, edits):
    raw = bytearray(image.img)
    for at, data in edits:
        raw[at:at + len(data)] = data
    out = copy.copy(image)
    out.img = bytes(raw)
    return out


def fragment(tree):
    return {
        "symbols": {n: d for n, d in tree.doc["symbols"].items() if tree.origin.get(n) == PART},
        "constants": {n: d for n, d in tree.doc["constants"].items() if tree.cdest.get(n) == PART},
        "features": {n: d for n, d in tree.doc["features"].items() if n == FEATURE},
    }


def cases(client, server):
    class PinsSigdbTest(unittest.TestCase):
        @classmethod
        def setUpClass(cls):
            cls.tree = Tree(ROOT / "sigdb" / "symbols" / "client.json")
            cls.doc = fragment(cls.tree)
            cls.client, cls.server = Image(client), Image(server)
            with client.open("rb") as stream:
                cls.sha = hashlib.file_digest(stream, "sha256").hexdigest()
            build = BUILDS.get(cls.sha, BUILDS[CSHA])
            cls.sites, cls.anchors, cls.publication = build["sites"], build["anchors"], build["publication"]
            cls.layout = {**LAYOUT, **build["layout"]}
            cls.symbols, cls.constants, cls.features = Resolver(cls.client, cls.doc).run()
            decoder = Cs(CS_ARCH_X86, CS_MODE_64)
            decoder.detail = True
            cls.code = {}
            for name, (start, size) in cls.sites.items():
                ins = list(decoder.disasm(cls.client.img[start:start + size], start))
                cls.code[name] = {i.address - start: i for i in ins}

        def require_resolution(self):
            if not self.features.get(FEATURE):
                self.skipTest("client signature resolution is a prerequisite (checked separately)")

        def assert_off(self, edits):
            symbols, constants, features = Resolver(changed(self.client, edits), self.doc).run()
            self.assertFalse(features.get(FEATURE), (symbols, constants, features))

        def instruction(self, name, offset, mnemonic, operands):
            i = self.code[name][offset]
            self.assertEqual((i.mnemonic, i.op_str), (mnemonic, operands))

        def at(self, name):
            """Where `name`'s own strategy matches on this client (its pattern's first byte)."""
            if name == PUBLICATION:
                rva, k = self.publication
                return rva - self.doc["symbols"][name]["find"][k].get("offset", 0)
            return self.sites[name][0] if name in self.sites else self.anchors[name]

        def own(self, name):
            """This client's strategy of `name` (the publication has one per code shape)."""
            return self.doc["symbols"][name]["find"][self.publication[1] if name == PUBLICATION else 0]

        def test_pinned_images_and_tree(self):
            self.assertIn(self.sha, BUILDS, "the client exe is client 26430625 or 27054636")
            with server.open("rb") as stream:
                self.assertIn(hashlib.file_digest(stream, "sha256").hexdigest(), SERVERS)
            self.assertFalse(self.tree.problems, self.tree.problems)

        def test_client_resolves_once_at_each_function(self):
            self.assertEqual(set(self.doc["symbols"]), set(self.sites) | set(self.anchors) | {PUBLICATION})
            resolver = Resolver(self.client, self.doc)
            for name, definition in self.doc["symbols"].items():
                for k, spec in enumerate(definition["find"]):
                    lo, hi = self.client.text_va, self.client.text_va + len(self.client.text)
                    if "scope" in spec:
                        scope = self.symbols.get(spec["scope"]["symbol"], {})
                        self.assertTrue(scope.get("ok"), scope)
                        lo, hi = scope["rva"], scope["rva"] + spec["scope"]["size"]
                    hits = resolver.scan(parse(spec["pattern"])[0], lo, hi)
                    mine = spec is self.own(name)
                    # one strategy per code shape: another build's publication pattern matches nothing here
                    self.assertEqual(hits, [self.at(name)] if mine else [], (name, k))
            result = self.symbols.get(PUBLICATION, {})
            self.assertTrue(result.get("ok"), result)
            self.assertEqual((result["rva"], result["source"]), (self.publication[0], f"{PUBLICATION}.find[{self.publication[1]}]"))
            for name, (want, _) in self.sites.items():
                result = self.symbols.get(name, {})
                self.assertTrue(result.get("ok"), f"{name}: {result or 'definition missing'}")
                self.assertEqual(result["rva"], want)
                print(f"RESOLVED client: {name} RVA {want:#x}, VA {self.client.base + want:#x}", flush=True)
            self.assertTrue(self.features.get(FEATURE))
            self.assertEqual(set(self.doc["features"][FEATURE]["symbols"]),
                             set(self.sites) | set(self.anchors) | {PUBLICATION})
            self.assertEqual(set(self.doc["features"][FEATURE]["constants"]), set(LAYOUT))

        def test_layout_captures(self):
            self.assertEqual(set(self.doc["constants"]), set(LAYOUT))
            captured = set()
            for definition in self.doc["symbols"].values():
                for spec in definition["find"]:
                    captured.update(n for n, kind, _ in parse(spec["pattern"])[1] if kind != "rel32")
            # x/y are the implicit +0/+8 lanes of a 16-byte movups, not encoded displacements.
            self.assertEqual(captured, set(LAYOUT) - {"pins/node.x", "pins/node.y"})
            for name, want in self.layout.items():
                result = self.constants.get(name, {})
                self.assertTrue(result.get("ok"), (name, result))
                self.assertEqual(result["value"], want, name)
                if name in CAPTURED_PER_BUILD:  # each build's own capture, never a fixed value
                    self.assertNotIn("value", self.doc["constants"][name], name)
                    self.assertEqual(int(result["source"].split()[0]), self.doc["constants"][name]["min_votes"], name)
                else:
                    self.assertEqual(self.doc["constants"][name]["value"], want, name)
            # the publication's registry is the one the client state's getter returns, and the slot it is published at
            # is the one the game's UI reads (two captures each, which must agree)
            self.assertEqual(self.constants["pins/client_state.registry"]["source"], "2 captures agree")
            self.assertEqual(self.constants["pins/ui.registry"]["source"], "2 captures agree")

        def test_server_zero_matches_and_no_deployment(self):
            self.assertTrue(self.doc["symbols"], "client fragment missing")
            symbols, constants, features = Resolver(self.server, self.doc).run()
            for name in self.sites:
                self.assertFalse(symbols.get(name, {}).get("ok"), (name, symbols.get(name)))
            for name in set(self.anchors) | {PUBLICATION}:
                self.assertIn(name, self.doc["symbols"])
                for spec in self.doc["symbols"][name]["find"]:
                    self.assertNotIn("scope", spec)
                    self.assertEqual(Resolver(self.server, {}).scan(parse(spec["pattern"])[0],
                                     self.server.text_va, self.server.text_va + len(self.server.text)), [], name)
            self.assertFalse(features.get(FEATURE))
            server_tree = Tree(ROOT / "sigdb" / "symbols" / "server.json")
            self.assertFalse(server_tree.problems, server_tree.problems)
            self.assertNotIn(FEATURE, server_tree.doc["features"])
            self.assertFalse(set(self.sites) & set(server_tree.doc["symbols"]))
            print("RESOLVED server: zero client anchors / zero qualified personal-pin symbols; feature off", flush=True)

        def test_getter_bodies(self):
            self.instruction("pins/Registry", 0, "mov",
                             f"rax, qword ptr [rcx + {self.layout['pins/client_state.registry']:#x}]")
            self.instruction("pins/ListHeader", 0, "lea", "rax, [rcx + 0x80]")
            self.instruction("pins/Generation", 0, "mov", "eax, dword ptr [rcx + 0x38]")
            for name in ("pins/Registry", "pins/ListHeader", "pins/Generation"):
                self.assertEqual(list(self.code[name].values())[-1].mnemonic, "ret")

        def test_create_arguments_payload_and_name_bound(self):
            for name, (start, size) in self.sites.items():
                self.assertEqual(sum(i.size for i in self.code[name].values()), size, name)
            create = self.sites["pins/Create"][0]
            for offset, mnemonic, operands in (
                (0x18, "mov", "r14, rcx"), (0x1B, "mov", "ebx, r9d"),
                (0x1E, "lea", "rcx, [rdx + 0x40]"), (0x22, "mov", "r15, r8"),
                (0x25, "mov", "rsi, rdx"), (0x3B, "mov", "r8d, 0xc0"),
                (0x49, "movups", "xmm0, xmmword ptr [r15]"),
                (0x4D, "movzx", "eax, byte ptr [rsp + 0x60]"),
                (0x52, "lea", "rcx, [rdi + 0x20]"), (0x56, "movups", "xmmword ptr [rdi], xmm0"),
                (0x59, "movsd", "xmm1, qword ptr [r15 + 0x10]"),
                (0x5F, "mov", "byte ptr [rdi + 0x18], al"),
                (0x62, "mov", "rax, qword ptr [rsp + 0x68]"),
                (0x67, "mov", "dword ptr [rdi + 0x1c], ebx"),
                (0x6A, "movsd", "qword ptr [rdi + 0x10], xmm1"),
                (0x7B, "cmp", "rbx, 0x80"), (0x82, "ja", hex(create + 0xCF)),
                (0xC9, "add", "byte ptr [rdi + 0xa0], bl"),
                (0xE1, "mov", "dword ptr [rdi + 0xa8], r8d"),
                (0x12D, "mov", "byte ptr [r14], 0"), (0x15C, "mov", "byte ptr [r14], 0x27"),
                (0x165, "mov", "rax, r14"), (0x172, "mov", "dword ptr [r14 + 4], 0"),
            ):
                self.instruction("pins/Create", offset, mnemonic, operands)

        def test_remover_reads_bitmap_before_bounds_check(self):
            # The game dereferences a slot-derived bitmap address first. Public ids must NEVER be native slots.
            remove = self.sites["pins/Remove"][0]
            for offset, mnemonic, operands in (
                (0xF, "mov", "edi, edx"), (0x11, "mov", "rbx, rcx"),
                (0x28, "mov", "rax, qword ptr [rcx + 0x98]"),
                (0x31, "mov", "rdx, qword ptr [rsi + rax]"),
                (0x3B, "jne", hex(remove + 0x7D)), (0x7D, "mov", "eax, dword ptr [rbx + 0x68]"),
                (0x80, "cmp", "r9, rax"), (0x83, "jae", hex(remove + 0x125)),
            ):
                self.instruction("pins/Remove", offset, mnemonic, operands)
            self.assertLess(self.code["pins/Remove"][0x31].address, self.code["pins/Remove"][0x80].address)

        def test_function_guard_mutations_refuse(self):
            self.require_resolution()
            for name, (start, _) in self.sites.items():
                with self.subTest(symbol=name):
                    self.assert_off([(start, b"\x90")])
            for name, offset in (("pins/Create", 0x1D), ("pins/Create", 0x83),
                                 ("pins/Create", 0x15F), ("pins/Remove", 0x31), ("pins/Remove", 0x83)):
                at = self.sites[name][0] + offset
                with self.subTest(symbol=name, offset=hex(offset)):
                    self.assert_off([(at, bytes([self.client.img[at] ^ 1]))])

        def test_capture_mutations_refuse(self):
            self.require_resolution()
            for name in self.doc["symbols"]:
                at, spec = self.at(name), self.own(name)
                if True:
                    for field, kind, offset in parse(spec["pattern"])[1]:
                        where = at + offset
                        with self.subTest(symbol=name, capture=field, offset=hex(offset)):
                            self.assert_off([(where, bytes([self.client.img[where] ^ 1]))])

        def test_client_anchor_mutations_and_ambiguity_refuse(self):
            self.require_resolution()
            for name in set(self.anchors) | {PUBLICATION}:
                at, spec = self.at(name), self.own(name)
                size = parse(spec["pattern"])[2]
                duplicate = self.client.text_va + len(self.client.text) - size
                raw = self.client.img[at:at + size]
                with self.subTest(anchor=name, fixture="damaged entry"):
                    self.assert_off([(at, b"\x90")])
                with self.subTest(anchor=name, fixture="ambiguous client call site"):
                    self.assert_off([(duplicate, raw)])

        def test_unscoped_body_cannot_be_a_fallback(self):
            self.require_resolution()
            for name, (at, size) in self.sites.items():
                duplicate = self.client.text_va + len(self.client.text) - size
                raw = self.client.img[at:at + size]
                with self.subTest(symbol=name):
                    _, _, features = Resolver(changed(self.client, [(duplicate, raw)]), self.doc).run()
                    self.assertTrue(features[FEATURE], "a copy outside the called function is not ambiguous")
                    self.assert_off([(duplicate, raw), (at, b"\x90")])

        def test_client_calls_retargeted_to_unqualified_code_refuse(self):
            self.require_resolution()
            for name in self.anchors:
                at, spec = self.at(name), self.own(name)
                for target, kind, offset in parse(spec["pattern"])[1]:
                    if kind != "rel32":
                        continue
                    where = at + offset
                    # A syntactically valid direct call is not enough: its callee must match its complete guard.
                    data = struct.pack("<i", self.client.text_va - (where + WIDTH[kind]))
                    with self.subTest(target=target):
                        self.assert_off([(where, data)])

    return PinsSigdbTest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--client", type=Path, required=True)
    parser.add_argument("--server", type=Path, required=True)
    args = parser.parse_args()
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(cases(args.client, args.server))
    return 0 if unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
