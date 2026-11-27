#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Tests of tools/registrygen/views_check.py (dev.32 J1b): the maintainer's check of registry view names between two game builds'
catalogs (kiln.registry.view's views_json, which kiln.content writes once per build to its data folder) and of regmap/views.json.

    python3 -I tools/registrygen/tests/test_views_check.py
"""
import json
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
sys.path.insert(0, str(HERE.parent))

import views_check as vc  # noqa: E402


def cat(views, collisions=None):
    c = {"format": 1, "views": [{"name": n, "tier": "advanced", "type": h, "fields": 1} for n, h in views] +
         [{"name": "items", "tier": "stable", "registry": "items", "fields": 30}]}
    if collisions:
        c["collisions"] = collisions
    return c


EMPTY = {"views": 1, "types": {}, "fields": {}, "removed": {}, "values": {}, "ids": {"pinned": {}, "removed": {}}}


class ViewsCheck(unittest.TestCase):
    def test_the_same_names_on_both_builds_pass(self):
        r = vc.compare(cat([("quest", "00000003"), ("itemInfo", "00000001")]), cat([("itemInfo", "00000001"), ("quest", "00000003")]), EMPTY, {"items"})
        self.assertEqual(r.errors, [])
        self.assertEqual(r.warnings, [])

    def test_a_name_that_moved_to_another_kind_of_data_fails(self):
        r = vc.compare(cat([("quest", "00000003")]), cat([("quest", "00000004")]), EMPTY, {"items"})
        self.assertEqual(len(r.errors), 1)
        self.assertIn("quest", r.errors[0])
        self.assertIn("another kind of game data", r.errors[0])

    def test_a_pin_to_the_renamed_type_settles_a_move(self):
        table = dict(EMPTY, types={"quest": "keen::QuestDefinitionResource"})
        new = cat([("quest", "%08x" % vc.fnv1a32("keen::QuestDefinitionResource"))])
        old = cat([("quest", "00000003")])
        self.assertEqual(vc.compare(old, new, table, {"items"}).errors, [])

    def test_a_name_the_new_build_refuses_fails_until_the_table_pins_it(self):
        new = cat([("quest_00000003", "00000003"), ("quest_00000004", "00000004")],
                  [{"name": "quest", "views": ["quest_00000003", "quest_00000004"], "refused": "quest names more than one kind ..."}])
        r = vc.compare(cat([("quest", "00000003")]), new, EMPTY, {"items"})
        self.assertTrue(any("quest" in e and "regmap/views.json" in e for e in r.errors), r.errors)

    def test_a_registry_that_takes_an_advanced_views_name_fails(self):
        new = cat([("drops_00000002", "00000002")], [{"name": "drops", "holder": "registry", "views": ["drops_00000002"]}])
        r = vc.compare(cat([("drops", "00000002")]), new, EMPTY, {"items", "drops"})
        self.assertTrue(any("drops" in e and "registry" in e for e in r.errors), r.errors)

    def test_a_name_gone_with_its_type_is_a_warning(self):
        r = vc.compare(cat([("quest", "00000003"), ("old", "00000009")]), cat([("quest", "00000003")]), EMPTY, {"items"})
        self.assertEqual(r.errors, [])
        self.assertTrue(any("old" in w for w in r.warnings))

    def test_the_table_is_checked(self):
        bad = dict(EMPTY, types={"items": "keen::ItemInfo", "quest": "QuestResource"},
                   values={"quest": {"kind": {"Bad Name": "X", "ok": "Y", "two": "Y"}}})
        errs = vc.check_table(bad, {"items"})
        self.assertTrue(any("items" in e and "registry" in e for e in errs), errs)
        self.assertTrue(any("QuestResource" in e for e in errs), errs)
        self.assertTrue(any("Bad Name" in e for e in errs), errs)
        self.assertTrue(any("two Kiln names" in e for e in errs), errs)
        self.assertEqual(vc.check_table(EMPTY, {"items"}), [])

    def test_rows_kiln_content_ignores_or_refuses_fail(self):
        # review of J1b: a registry's values are its schema's (kiln.content never applies a values row to a stable view), and a
        # section or view that is not an object is refused by kiln.content (the whole table unused): the check says so, in its
        # own words, instead of passing or stopping with a traceback
        errs = vc.check_table(dict(EMPTY, values={"items": {"rarity": {"common": "Common"}}}), {"items"})
        self.assertTrue(any("values.items" in e and "registry" in e for e in errs), errs)
        for bad in ({"values": []}, {"values": {"quest": 1}}, {"fields": {"quest": "x"}}, {"types": []}):
            errs = vc.check_table(dict(EMPTY, **bad), {"items"})
            self.assertTrue(errs and all(e.startswith("regmap/views.json: ") for e in errs), (bad, errs))

    def test_the_committed_table_passes(self):
        table = json.loads((REPO / "regmap" / "views.json").read_text(encoding="utf-8"))
        registries = {p.stem for p in (REPO / "schema" / "registry").glob("*.json") if p.stem != "ids.lock"}
        self.assertEqual(vc.check_table(table, registries), [])

    def test_the_command_line(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            a, b = Path(d) / "a.json", Path(d) / "b.json"
            a.write_text(json.dumps(cat([("quest", "00000003")])))
            b.write_text(json.dumps(cat([("quest", "00000004")])))
            self.assertEqual(vc.main(["--root", str(REPO), "--old", str(a), "--new", str(a)]), 0)
            self.assertEqual(vc.main(["--root", str(REPO), "--old", str(a), "--new", str(b)]), 1)
            self.assertEqual(vc.main(["--root", str(REPO)]), 0)  # the table alone


if __name__ == "__main__":
    unittest.main()
