# SPDX-License-Identifier: MIT
"""Static mod override generation with synthetic PE images."""
import json
import tempfile
import unittest
from pathlib import Path

from test_sigport import build_pe, caller, filler, target

import mod_port
from exeinfo import Exe, sha256
from peimg import Image
from sigdb_check import Resolver, parse


OWNER = "sample-mod"
MID = OWNER + "/Mid"
FIELD = OWNER + "/storage"
PROLOGUE = "48 89 5C 24 08 57 48 83 EC"
PATTERN = f"{PROLOGUE} 20 48 8D B9 {{{FIELD}:d32}} 8B 47 10"


class ModPort(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.d = Path(tmp.name)
        self.fragment = self.d / "submission.json"

    def write_fragment(self, symbols, path=None, **extra):
        path = path or self.fragment
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps({"format": 1, "side": "client", "symbols": symbols, **extra}))

    def exe(self, name, shard, frame, before=3, decoy=False):
        path = self.d / name
        funcs = [(filler(k), True) for k in range(1, before + 1)]
        if decoy:
            funcs.append((target(0x101000, 0x40, field_disp8=0x10), True))
        funcs.append((target(shard, frame, field_disp8=0x10), True))
        return path, build_pe(path, funcs)[-1]

    def port(self, old, new, out_name, *extra):
        out = self.d / out_name
        code = mod_port.main(["--side", "client", "--old", str(old), "--new", str(new),
                              "--out", str(out), "--cache", str(self.d / "cache"), "--quiet", *extra])
        output = out / "mods" / "client" / f"{sha256(new)}.json"
        return code, json.loads(output.read_text()), json.loads((out / "mod-port-report.json").read_text())

    def test_checkout_discovery_uses_the_mod_id(self):
        root = self.d / "mods" / "checkout-name"
        path = root / "sigdb" / "client.json"
        self.write_fragment({MID: {"find": [{"pattern": PATTERN, "offset": 10}]}}, path)
        (root / "Sample.csproj").write_text(f"<Project><PropertyGroup><KilnModId>{OWNER}</KilnModId>"
                                            "</PropertyGroup></Project>")
        self.write_fragment({}, root / "sigdb" / "server.json", side="server")
        self.write_fragment({MID: {"find": [{"pattern": PATTERN}]}}, root / "bin" / "Release" / "sigdb" / "client.json")
        fragments = mod_port.collect([self.d / "mods"], [], "client")
        self.assertEqual(list(fragments), [OWNER])
        self.assertEqual(fragments[OWNER][0], path)

    def test_changed_mid_hook_keeps_offset_and_operand_then_ports_from_previous_override(self):
        self.write_fragment({MID: {"find": [{"pattern": PATTERN, "offset": 10}]}},
                            constants={FIELD: {"min_votes": 1}})
        old, old_addr = self.exe("old.exe", 0xE15DC0, 0x20)
        new, new_addr = self.exe("new.exe", 0xE179C0, 0x30, before=4)
        future, future_addr = self.exe("future.exe", 0xE199C0, 0x50, before=5)
        input_args = ("--fragment", OWNER, str(self.fragment))

        rc, output, report = self.port(old, new, "first", *input_args)
        self.assertEqual(rc, 0, report)
        self.assertEqual((output["format"], output["side"], output["exe_sha256"]), (1, "client", sha256(new)))
        self.assertEqual(set(output["mods"]), {OWNER})
        strategy = output["mods"][OWNER][MID][0]
        self.assertNotEqual(strategy["pattern"], PATTERN)
        self.assertEqual(strategy["offset"], 10)
        evidence = report["mods"][OWNER]["symbols"][MID]
        self.assertEqual((evidence["old_rva"], evidence["shipped_new_rva"], evidence["new_rva"]),
                         (old_addr + 10, None, new_addr + 10))
        self.assertEqual(evidence["captures"][FIELD], 0xE179C0)
        resolved, values, _ = Resolver(Image(new), {"symbols": {MID: {"find": [strategy]}}}).run()
        self.assertEqual(resolved[MID]["rva"], new_addr + 10)
        self.assertEqual(values[FIELD]["value"], 0xE179C0)

        rc, _, report = self.port(new, future, "second", *input_args,
                                  "--previous-mods", str(self.d / "first" / "mods"))
        self.assertEqual(rc, 0, report)
        self.assertTrue(report["previous_overrides"].endswith(f"{sha256(new)}.json"))
        evidence = report["mods"][OWNER]["symbols"][MID]
        self.assertEqual((evidence["old_rva"], evidence["new_rva"], evidence["captures"][FIELD]),
                         (new_addr + 10, future_addr + 10, 0xE199C0))

    def test_core_scoped_strategy_becomes_globally_unique(self):
        core_name, name = "core/GetThing", OWNER + "/ReadField"
        core = self.d / "core" / "client.json"
        self.write_fragment({core_name: {"find": [{"pattern": PATTERN}]}}, core)
        field = OWNER + "/field"
        scoped = f"8B 47 {{{field}:d8}} 48 8B 5C 24 30"
        self.write_fragment({name: {"find": [{"pattern": scoped, "scope": {"symbol": core_name, "size": 32}}]}})
        old, _ = self.exe("old.exe", 0xE15DC0, 0x20, decoy=True)
        new, addr = self.exe("new.exe", 0xE179C0, 0x20, before=4, decoy=True)
        rc, output, report = self.port(old, new, "scoped", "--fragment", OWNER, str(self.fragment),
                                      "--core-defs", str(core))
        self.assertEqual(rc, 0, report)
        strategy = output["mods"][OWNER][name][0]
        self.assertNotIn("scope", strategy)
        self.assertNotEqual(strategy["pattern"], scoped)
        image = Image(new)
        self.assertEqual(len(list(parse(scoped)[0].finditer(image.text))), 2)
        resolved, values, _ = Resolver(image, {"symbols": {name: {"find": [strategy]}}}).run()
        self.assertEqual(resolved[name]["rva"], addr + 17)
        self.assertEqual(values[field]["value"], 0x10)

    def test_zero_offset_mid_site_rejects_a_changed_handler_register(self):
        self.write_fragment({MID: {"find": [{"pattern": "48 8D B9 {" + FIELD + ":d32} 8B 47 10", "offset": 0}]}})
        old, new = self.d / "old.exe", self.d / "new.exe"
        anchors = [(filler(k), True) for k in range(1, 4)]
        for path, rdi in ((old, True), (new, False)):
            body = target(0xE15DC0, 0x20, field_disp8=0x10, reg_rdi=rdi)
            build_pe(path, anchors + [(body, True), (caller(len(anchors)), True)])
        rc, override, report = self.port(old, new, "register", "--fragment", OWNER, str(self.fragment))
        self.assertEqual((rc, override["mods"]), (1, {}), report)
        notes = report["mods"][OWNER]["symbols"][MID]["strategies"][0]["notes"]
        self.assertIn("hook offset does not point to a corresponding instruction on both exes", notes)

    def test_maps_the_instruction_when_the_offset_lands_outside_an_exact_pattern(self):
        self.write_fragment({MID: {"find": [{"pattern": PROLOGUE + " 20", "offset": 10}]}})
        old, new = self.d / "old.exe", self.d / "new.exe"
        anchors = [(filler(k), True) for k in range(1, 4)]
        tail = [(filler(4), True), (caller(len(anchors)), True)]
        build_pe(old, anchors + [(target(0xE15DC0, 0x20, field_disp8=0x10), True)] + tail)
        moved = target(0xE179C0, 0x20, field_disp8=0x10)
        moved.insert(1, b"\x90")
        addr = build_pe(new, anchors + [(moved, True)] + tail)[len(anchors)]
        rc, output, report = self.port(old, new, "outside", "--fragment", OWNER, str(self.fragment))
        self.assertEqual(rc, 1, report)
        self.assertEqual(output["mods"], {})
        evidence = report["mods"][OWNER]["symbols"][MID]
        self.assertEqual((evidence["shipped_new_rva"], evidence["new_rva"]), (addr + 10, None))
        self.assertIn("shipped pattern would take precedence at a different address", evidence["error"], evidence)

    def test_rejects_candidates_with_disagreeing_read_back_operands(self):
        names = [OWNER + "/A", OWNER + "/B"]
        frames = [0x20, 0x40]
        self.write_fragment({name: {"find": [{"pattern": f"{PROLOGUE} {frame:02X} 48 8D B9 {{{FIELD}:d32}}"}]}
                             for name, frame in zip(names, frames)})
        old, new = self.d / "old.exe", self.d / "new.exe"
        anchors = [(filler(k), True) for k in range(1, 4)]
        for path, displacements in ((old, (0xE15DC0, 0xE15DC0)), (new, (0xE179C0, 0xE199C0))):
            build_pe(path, anchors + [(target(field, frame, field_disp8=0x10), True)
                                      for field, frame in zip(displacements, frames)])

        rc, output, report = self.port(old, new, "disagreement", "--fragment", OWNER, str(self.fragment))
        self.assertEqual((rc, output["mods"]), (1, {}))
        for name in names:
            self.assertIn("captures disagree", report["mods"][OWNER]["symbols"][name]["error"])

    def test_capture_only_symbol_ports_after_its_shipped_probe_breaks(self):
        callee = OWNER + "/Callee"
        self.write_fragment({"@" + OWNER + "/Calls": {"find": [
            {"pattern": "B8 2A 00 00 00 89 44 24 20 E8 {" + callee + ":rel32}"}]}})
        paths = [self.d / (name + ".exe") for name in ("old", "new", "future")]
        targets = []
        for i, path in enumerate(paths):
            anchors = [(filler(k), True) for k in range(1, 4 + i)]
            call = caller(len(anchors))
            if i:
                call[0] = call[0].replace(bytes.fromhex("B8 2A"), bytes.fromhex("B8 2B"))
            targets.append(build_pe(path, anchors + [(target(0xE00000 + i, 0x20, field_disp8=0x10), True),
                                                     (call, True)])[len(anchors)])
        for i in (0, 1):
            extra = ["--previous-mods", str(self.d / "round0" / "mods")] if i else []
            rc, overrides, report = self.port(paths[i], paths[i + 1], "round" + str(i),
                                               "--fragment", OWNER, str(self.fragment), *extra)
            self.assertEqual(rc, 0, report)
            self.assertEqual(report["total"], 1)
            self.assertEqual(set(overrides["mods"][OWNER]), {callee})
            evidence = report["mods"][OWNER]["symbols"][callee]
            self.assertEqual((evidence["old_rva"], evidence["new_rva"]), tuple(targets[i:i + 2]))
            self.assertIsNone(evidence["shipped_new_rva"])

    def test_previous_override_restores_shipped_scope_before_child(self):
        parent, child = OWNER + "/ZParent", OWNER + "/AChild"
        dead = "01 23 45 67 89 AB CD EF"
        self.write_fragment({parent: {"find": [{"pattern": dead, "scope": {"symbol": OWNER + "/Gone", "size": 8}}]},
                             child: {"find": [{"pattern": "8B 47 10", "scope": {"symbol": parent, "size": 32}}]}})
        old, addr = self.exe("old.exe", 0xE00000, 0x20)
        image = Exe(old, self.d / "cache", quiet=True)
        owner, doc = mod_port.read_fragment(self.fragment, "client", OWNER)
        working = mod_port.prepare(image, {}, owner, doc,
                                   {child: [{"pattern": PROLOGUE}], parent: [{"pattern": PROLOGUE}]})
        syms, _, _ = Resolver(image.image, working).run()
        self.assertEqual(working["symbols"][child], doc["symbols"][child])
        self.assertEqual(syms[child]["rva"], addr + 17)

    def test_stale_override_cannot_omit_an_operand_or_publish_an_undeclared_one(self):
        self.write_fragment({MID: {"find": [{"pattern": "01 23 45 67 {" + FIELD + ":d32}"}]}})
        old, _ = self.exe("old.exe", 0xE00000, 0x20)
        image = Exe(old, self.d / "cache", quiet=True)
        owner, doc = mod_port.read_fragment(self.fragment, "client", OWNER)
        for bad in (PROLOGUE, PATTERN.replace(FIELD, OWNER + "/other"), PATTERN.replace(":d32", ":s32")):
            with self.subTest(bad=bad):
                _, syms, _ = mod_port.apply_overrides(image, {}, owner, doc, {MID: [{"pattern": bad}]})
                self.assertFalse(syms[MID]["ok"])

    def test_valid_address_with_incompatible_descriptor_is_reported(self):
        self.write_fragment({MID: {"find": [{"pattern": PATTERN}], "sig": {"args": []}}})
        old, _ = self.exe("old.exe", 0xE15DC0, 0x20)
        new, _ = self.exe("new.exe", 0xE179C0, 0x20, before=4)
        rc, overrides, report = self.port(old, new, "abi", "--fragment", OWNER, str(self.fragment))
        self.assertEqual(rc, 0, report)
        self.assertIn(MID, overrides["mods"][OWNER])
        evidence = report["mods"][OWNER]
        self.assertEqual(evidence["descriptors"][MID]["verdict"], "mismatch")
        self.assertIn(MID, evidence["descriptor_review"][0])

    def test_commented_fragment_and_sdk_manifest_are_collected(self):
        root = self.d / "checkout"
        frag = root / "sigdb" / "client.json"
        self.write_fragment({MID: {"find": [{"pattern": PATTERN}]}}, frag)
        frag.write_text("// author note\n" + frag.read_text())
        (root / "kiln.mod.json").write_text('{"id":"sample-mod", /* URL https://example.test/ */ }')
        self.assertEqual(set(mod_port.collect([root], [], "client")), {OWNER})

    def test_rejects_malformed_author_patterns(self):
        self.write_fragment({MID: {"find": [{"pattern": "48 89 GG"}]}})
        with self.assertRaisesRegex(ValueError, "bad pattern token"):
            mod_port.collect([], [(OWNER, self.fragment)], "client")
