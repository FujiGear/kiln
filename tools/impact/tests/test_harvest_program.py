# SPDX-License-Identifier: MIT
"""Kiln's harvesting program (managed/services/Kiln.Abilities/Harvest/programs, Harvesting.Hit, since 0.2.0-dev.32.17):
the .kimp assembles to the committed .bin that Kiln.Abilities embeds, passes the linter kiln.abilities' verifier
follows, has the GUID and the variables Harvest sets through RunProgram's configs (a 4-byte target and a 16-byte weapon
category with no default: Kiln finds the game's Skill category at run time, nothing compiled in), and calls the game's
applyDamage from the root (the player) at the target, with no hit reaction and no push-back. No game files.

    python3 -m unittest discover -s tools/impact/tests -p 'test_harvest_program.py' -v
"""
import re
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
sys.path.insert(0, str(HERE.parent.parent / "kfc"))

from impact import asm, catalog, disasm, lint, program as P, values  # noqa: E402

PROGRAMS = HERE.parents[2] / "managed" / "services" / "Kiln.Abilities" / "Harvest" / "programs"
HARVEST_CS = PROGRAMS.parent / "Harvesting.cs"
CAT = catalog.Catalog.default()
GUID = "6b696c6e-6861-7276-8000-000000000001"  # Harvesting.Program


def build():
    src = (PROGRAMS / "harvest_hit.kimp").read_text()
    return asm.assemble(src, CAT, src="harvest_hit.kimp")


class HarvestProgram(unittest.TestCase):
    def test_only_the_harvest_program_is_there(self):
        self.assertEqual(["harvest_hit"], sorted(p.stem for p in PROGRAMS.glob("*.kimp")))
        self.assertEqual(["harvest_hit"], sorted(p.stem for p in PROGRAMS.glob("*.bin")))

    def test_the_committed_blob_is_the_assembled_source(self):
        self.assertEqual(P.encode(build()), (PROGRAMS / "harvest_hit.bin").read_bytes(),
                         "harvest_hit.bin is stale: python3 tools/impact/impact.py asm harvest_hit.kimp -o harvest_hit.bin")

    def test_lint_passes_with_the_guid_and_id_kiln_expects(self):
        p = build()
        self.assertEqual(GUID, str(p.guid).lower())
        self.assertEqual(P.program_id(p.guid), p.id)
        rep = lint.lint(p, CAT)
        self.assertTrue(rep.ok, [f"{f.code} {f.msg}" for f in rep.errors])
        self.assertLessEqual(max(rep.max_depth.values()), 31)

    def test_the_guid_and_the_variables_are_the_ones_Harvest_names(self):
        cs = HARVEST_CS.read_text()
        self.assertIn(f'Program = new("{GUID}")', cs)
        m = re.search(r'TargetVariable = "([^"]+)", CategoryVariable = "([^"]+)"', cs)
        self.assertIsNotNone(m, "Harvesting.cs names its two config variables")
        p = build()
        target, category = (p.variables[p.var_index(name)] for name in m.groups())
        self.assertEqual(4, target.size)      # an EntityId
        self.assertEqual(16, category.size)   # a WeaponCategoryReference: the category's GUID
        # no default category: an unset one would be a category Kiln did not choose, and Kiln never compiles one in
        self.assertEqual(bytes(16), p.data[category.offset:category.offset + 16])

    def test_the_hit_is_the_games_applyDamage_from_the_root_at_the_target(self):
        text = disasm.disassemble(build(), CAT)
        calls = [line.strip() for line in text.splitlines() if "applyDamage(" in line]
        self.assertEqual(1, len(calls), text)
        args = [a.strip() for a in calls[0].split("applyDamage(", 1)[1].rsplit(")", 1)[0].split(",")]
        self.assertEqual(25, len(args))
        self.assertEqual(["$Root::entityId", "$Target::value", "$Target::position"], args[1:4])
        self.assertEqual(["$Pushback::value", "$HitReaction::value", "$Harvest::damageSetup"], args[12:15])
        self.assertEqual("$WeaponCategory::value", args[16])
        # In particular: no attack/stamina/noise modifiers, alternate target, material, block/crit overrides, or
        # collision/area query. Explosion is a damage channel here, not an explosion-spawning native.
        self.assertEqual(["_"] * 6, args[6:12])
        self.assertEqual("_", args[15])
        self.assertEqual(["_"] * 8, args[17:25])
        self.assertEqual(["getRoot", "getTransform", "applyDamage"], re.findall(r"ecall\s+(\w+)\(", text))
        self.assertIn("getRoot($Root::entityId)", text)
        self.assertIn("dself", text)

    def test_damage_bytes_have_the_same_large_single_target_channels_as_smash(self):
        p = build()
        v = p.variables[p.var_index("Harvest::damageSetup")]
        t = CAT.type_by_name["impact.DamageSetup"]["qualified"]
        text = values.format_value(CAT.records, t, p.data, v.offset)
        fields = {"physicalBluntDamage", "woodDamage", "stoneDamage", "metalDamage", "explosionDamage"}
        for field in fields:
            self.assertRegex(text, rf"\b{field}: 100000(?:\.0)?\b")
        # The codec lists nonzero struct fields only: every other damage channel must be zero.
        self.assertEqual(fields, set(re.findall(r"(\w+):", text)))

    def test_no_hit_reaction_and_no_push_back(self):
        src = (PROGRAMS / "harvest_hit.kimp").read_text()
        self.assertRegex(src, r"\$HitReaction::value\s+impact\.HitReactionType = None")
        self.assertRegex(src, r"\$Pushback::value\s+impact\.PushBackForce = None")


if __name__ == "__main__":
    unittest.main()
