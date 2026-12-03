# SPDX-License-Identifier: MIT
"""Mid-link site contracts (since 0.2.0-dev.32.14; docs/kiln/sigport.md "Site contracts of mid links"): the pins rule of
sigdb_check.py on synthetic code, and the shape of every site block in the repo's definitions. Never reads a game exe.

    python3 -I -m unittest tools/sigport/tests/test_site_contracts.py

The rule: inside a strategy's match, an instruction that uses an operand the site block names must not have "??" over
that operand's encoding (a register in the prefix/REX/opcode/ModRM/SIB bytes, a [register+offset] slot's
displacement). A typed hole is a capture, not a wildcard; a multi-byte nop's operands are padding. A block's
"wildcards" ({"<operand>": "<why>"}) accepts the findings for an operand.
"""
import contextlib
import io
from pathlib import Path
import re
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import sigdb_check  # noqa: E402
from sides import merged  # noqa: E402

ROOT = Path(__file__).resolve().parents[3]
REGS = set(sigdb_check.GPRS) | {f"xmm{i}" for i in range(16)} | {"flags"}
KEYS = {"reads", "writes", "pins", "wildcards", "comment"}


class Img:
    """A code buffer at rva 0 shaped like peimg.Image for the resolver."""

    def __init__(self, code):
        self.img = bytes(code) + b"\xcc" * 32
        self.text_va = 0
        self.text = self.img
        self.sections = {}  # no exception table: the pass starts at the match


class NoPdata:
    def begin(self, rva):
        return None


def run_rule(code_hex, pattern, block, consts=None, offset=0):
    img = Img(bytes.fromhex(code_hex))
    doc = {"symbols": {"t/Site": {"find": [{"pattern": pattern, "offset": offset}]}}, "sites": {"t/Site": block}}
    res = sigdb_check.Resolver(img, doc)
    consts = {k: {"ok": True, "value": v} for k, v in (consts or {}).items()}
    found = sigdb_check.pin_violations(img, NoPdata(), res, "t/Site", block, consts, with_operand=True)
    with contextlib.redirect_stdout(io.StringIO()) as out:
        res.symbols = {"t/Site": {"ok": True, "rva": offset}}
        _results, bad = sigdb_check.check_sites(doc, res, res.symbols, consts, "synthetic", None)
    return found, bad, out.getvalue()


class PinsRule(unittest.TestCase):
    def test_slot_displacement_wildcard_fails(self):
        # mov rax, [rbp+0x5c8]: the camera's slot (rules/client.CameraInput before 0.2.0-dev.32.14)
        found, bad, out = run_rule("48 8B 85 C8 05 00 00 C3", "48 8B 85 ?? ?? ?? ?? C3",
                                   {"reads": ["[rbp+{cam.obj}]"]}, {"cam.obj": 0x5C8})
        self.assertEqual([op for _v, op in found], ["[rbp+{cam.obj}]"])
        self.assertIn("pattern bytes 3, 4, 5, 6", found[0][0])
        self.assertEqual(bad, 1)
        self.assertIn("FAIL  pin t/Site.find[0] has a wildcard over [rbp+{cam.obj}]", out)

    def test_typed_hole_is_a_capture(self):
        found, bad, _out = run_rule("48 8B 85 C8 05 00 00 C3", "48 8B 85 {cam.obj:d32} C3",
                                    {"reads": ["[rbp+{cam.obj}]"]}, {"cam.obj": 0x5C8})
        self.assertEqual(found, [])
        self.assertEqual(bad, 0)

    def test_register_in_modrm_fails_and_wildcards_accept_it(self):
        # movzx ecx, word [r14+0xdc]: ModRM open, so the base could be any of r8..r15
        block = {"reads": ["r14"]}
        found, bad, _out = run_rule("41 0F B7 8E DC 00 00 00", "41 0F B7 ?? DC 00 00 00", block)
        self.assertEqual([op for _v, op in found], ["r14"])
        self.assertEqual(bad, 1)
        block["wildcards"] = {"r14": "pinned by an earlier literal instruction"}
        found, bad, out = run_rule("41 0F B7 8E DC 00 00 00", "41 0F B7 ?? DC 00 00 00", block)
        self.assertEqual(len(found), 1)  # still found ...
        self.assertEqual(bad, 0)         # ... and accepted with its reason
        self.assertIn("ok  pin t/Site.find[0] has a wildcard over r14", out)
        self.assertIn("(accepted: pinned by an earlier literal instruction)", out)

    def test_open_displacement_does_not_unpin_the_register(self):
        found, _bad, _out = run_rule("41 0F B7 8E DC 00 00 00", "41 0F B7 8E ?? ?? ?? ??", {"reads": ["r14"]})
        self.assertEqual(found, [])
        found, _bad, _out = run_rule("41 0F B7 8E DC 00 00 00", "41 0F B7 8E ?? ?? ?? ??", {"reads": ["[r14+0xdc]"]})
        self.assertEqual([op for _v, op in found], ["[r14+0xdc]"])

    def test_signed_slot(self):
        # movaps [rbp-0x20], xmm0; the slot named literally and through a signed byte constant
        for op, consts in (("[rbp-0x20]", {}), ("[rbp+{row:s8}]", {"row": 0xE0})):
            found, _bad, _out = run_rule("0F 29 45 E0 C3", "0F 29 45 ?? C3", {"writes": [op]}, consts)
            self.assertEqual([o for _v, o in found], [op], op)
        found, _bad, _out = run_rule("0F 29 45 E0 C3", "0F 29 45 ?? C3", {"writes": ["[rbp-0x18]"]})
        self.assertEqual(found, [], "another slot of the same base is not this operand")

    def test_other_operands_and_nops_are_free(self):
        found, _bad, _out = run_rule("48 8B 05 10 00 00 00 C3", "48 8B 05 ?? ?? ?? ?? C3", {"reads": ["r14"]})
        self.assertEqual(found, [])
        found, _bad, _out = run_rule("0F 1F 44 00 00 C3", "0F 1F 44 ?? 00 C3", {"reads": ["rax"]})
        self.assertEqual(found, [], "a multi-byte nop's operands are padding")

    def test_unresolved_constant_names_nothing(self):
        found, _bad, _out = run_rule("48 8B 85 C8 05 00 00 C3", "48 8B 85 ?? ?? ?? ?? C3", {"reads": ["[rbp+{gone}]"]})
        self.assertEqual(found, [])


class RepoSiteBlocks(unittest.TestCase):
    """Every site block in sigdb/symbols is well formed for its side (the core refuses a malformed one: Bad holds)."""

    def test_blocks(self):
        for side in ("server", "client"):
            with contextlib.redirect_stdout(io.StringIO()) as dup:
                doc = merged(ROOT / f"sigdb/symbols/{side}.json")
            self.assertNotIn("site", dup.getvalue(), dup.getvalue())
            blocks, twice = sigdb_check.site_blocks(doc)
            # a constant is declared, or captured by a hole of some pattern
            known = set(doc.get("constants", {})) | {
                h.group(1) for d in doc["symbols"].values() if isinstance(d, dict) for f in d.get("find", [])
                for h in sigdb_check.HOLE.finditer(f.get("pattern", ""))}
            self.assertEqual(twice, [], f"{side}: a symbol with two site blocks")
            for name, block in blocks.items():
                where = f"{side}: {name}"
                self.assertIn(name, doc["symbols"], f"{where}: a contract for a symbol the side does not define")
                self.assertTrue(set(block) <= KEYS, f"{where}: keys {sorted(set(block) - KEYS)}")
                named = sigdb_check.site_operands(block)
                self.assertTrue(named, f"{where}: names no operand")
                for op in named:
                    m = sigdb_check.SITE_OPERAND.fullmatch(op)
                    self.assertTrue(op in REGS or (m and m.group(1) in sigdb_check.GPRS), f"{where}: {op!r}")
                    if m and m.group(4):
                        self.assertIn(m.group(4), known, f"{where}: {op}: no such constant")
                for sec in ("reads", "writes"):
                    for op, texts in block.get(sec, {}).items():
                        self.assertTrue(isinstance(texts, list) and texts and all(isinstance(t, str) and t for t in texts),
                                        f"{where}: {sec}.{op} needs accepted texts")
                for op, why in block.get("wildcards", {}).items():
                    self.assertIn(op, named, f"{where}: wildcards.{op} is no operand of the block")
                    self.assertTrue(isinstance(why, str) and len(why) > 20, f"{where}: wildcards.{op} needs its proof")


if __name__ == "__main__":
    unittest.main()
