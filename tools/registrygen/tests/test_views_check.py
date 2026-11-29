#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Tests of tools/registrygen/views_check.py (dev.32 J1b): the maintainer's check of registry view names between two game builds'
catalogs (kiln.registry.view's views_json, which kiln.content writes per build to its data folder) and of regmap/views.json.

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


    # dev.32 J1d: the kinds of a variant field (a template's components) keep their names across builds
    @staticmethod
    def kinds_cat(kinds, refused=None):
        c = cat([("template", "39768775")])
        c["views"][0]["kinds"] = {"components": kinds}
        if refused:
            c["views"][0]["kindsRefused"] = {"components": refused}
        return c

    def test_kind_names_on_both_builds_pass(self):
        k = ViewsCheck.kinds_cat
        r = vc.compare(k({"lifeTime": "00000101", "level": "00000102"}), k({"level": "00000102", "lifeTime": "00000101", "health": "00000104"}), EMPTY, {"items"})
        self.assertEqual((r.errors, r.warnings), ([], []))

    def test_a_kind_name_that_moved_to_another_type_fails_until_pinned(self):
        k = ViewsCheck.kinds_cat
        r = vc.compare(k({"lifeTime": "00000101"}), k({"lifeTime": "00000999"}), EMPTY, {"items"})
        self.assertEqual(len(r.errors), 1)
        self.assertIn("template.components[lifeTime]", r.errors[0])
        self.assertIn('"kinds"', r.errors[0])
        pinned = dict(EMPTY, kinds={"template": {"components": {"lifeTime": "keen::ecs::LifeTimeV2"}}})
        h = "%08x" % vc.fnv1a32("keen::ecs::LifeTimeV2")
        self.assertEqual(vc.compare(k({"lifeTime": "00000101"}), k({"lifeTime": h}), pinned, {"items"}).errors, [])

    def test_a_kind_name_the_new_build_refuses_fails_and_a_gone_kind_warns(self):
        k = ViewsCheck.kinds_cat
        r = vc.compare(k({"health": "00000104", "old": "00000105"}), k({"ecsHealth": "00000104", "otherHealth": "00000106"},
                       {"health": "template.components[health] names more than one kind of value on this game build (ecsHealth, otherHealth)"}),
                       EMPTY, {"items"})
        self.assertEqual(len(r.errors), 1)
        self.assertIn("template.components[health]", r.errors[0])
        self.assertTrue(any("components[old]" in w for w in r.warnings), r.warnings)

    def test_kinds_rows_of_the_table_are_checked(self):
        self.assertEqual(vc.check_table(dict(EMPTY, kinds={"template": {"components": {"lifeTime": "keen::ecs::LifeTime"}}},
                                             fields={"template": {"components[lifeTime].life": "components[keen::ecs::LifeTime].lifeTime"}}), {"items"}), [])
        errs = vc.check_table(dict(EMPTY, kinds={"items": {"x": {}}, "template": {"components": {"Bad": "keen::X", "a": "keen::Y", "b": "keen::Y", "c": "Y"}}}),
                              {"items"})
        self.assertTrue(any("kinds.items" in e for e in errs), errs)
        self.assertTrue(any("kinds.template.components.Bad" in e for e in errs), errs)
        self.assertTrue(any("two Kiln names" in e for e in errs), errs)
        self.assertTrue(any("kinds.template.components.c" in e for e in errs), errs)

    # review of J1d (G3b): a view whose resources come in several parts (the world scene's chunks) has an entry per part,
    # "<id>.p<k>": the catalog file says how many parts, and a change of that between builds moves what those ids name
    @staticmethod
    def parts_cat(parts):
        c = cat([("sceneEntityChunk", "00004444"), ("quest", "00000003")])
        if parts:
            c["views"][0]["parts"] = parts
        return c

    def test_the_same_parts_on_both_builds_pass(self):
        p = ViewsCheck.parts_cat
        self.assertEqual(vc.compare(p(1601), p(1601), EMPTY, {"items"}).warnings, [])
        self.assertEqual(vc.compare(p(None), p(None), EMPTY, {"items"}).warnings, [])

    def test_a_change_of_parts_warns(self):
        p = ViewsCheck.parts_cat
        for old, new in ((1601, 1700), (1601, None), (None, 4)):
            r = vc.compare(p(old), p(new), EMPTY, {"items"})
            self.assertEqual(r.errors, [])
            self.assertEqual(len(r.warnings), 1, (old, new, r.warnings))
            self.assertIn("sceneEntityChunk", r.warnings[0])
            self.assertIn(".p<", r.warnings[0])

    def test_a_pin_of_a_parts_id_fails(self):
        g = "00000000-0000-0000-0000-0000000000a1"
        ok = dict(EMPTY, ids={"pinned": {f"sceneEntityChunk|{g}": "game:scene_world"}, "removed": {}})
        self.assertEqual(vc.check_table(ok, {"items"}), [])
        for bad in ({"pinned": {f"sceneEntityChunk|{g}": "game:scene_world.p3"}, "removed": {}},
                    {"pinned": {f"sceneEntityChunk|{g}.p3": "game:scene_world"}, "removed": {}},
                    {"pinned": {}, "removed": {"sceneEntityChunk|game:scene_world.p3~00000000": "1287369"}}):
            errs = vc.check_table(dict(EMPTY, ids=bad), {"items"})
            self.assertEqual(len(errs), 1, (bad, errs))
            self.assertIn("part", errs[0])


if __name__ == "__main__":
    unittest.main()
