#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""nexus_stats.py without Nexus: the Kiln mod rules, the summaries, the badge files and the README blocks.
    python3 -I -m unittest discover -s tools/readme -p 'test_*.py'"""
import json
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import nexus_stats as ns  # noqa: E402

CFG = {"game": {"domain": "enshrouded", "id": 5811}, "kiln": 301, "own": [355], "names": {"355": "Auto Loot"},
       "blurbs": {"355": "Loot comes to you."}, "summaries": {"30": "Faster stations."}, "libraries": [377],
       "include": {"20": "ships a Kiln edition"}, "exclude": {"21": "the kiln is a station"}, "featured": 2}


def mod(mid, name, summary="", description="", downloads=0, status="published"):
    return {"modId": mid, "name": name, "author": "a", "summary": summary, "description": description,
            "downloads": downloads, "endorsements": 0, "status": status, "version": "1", "uploader": {"name": "a"}}


ANSWER = {"asked": "2026-12-03T22:00:00+00:00", "total": 12, "requiring": [11], "mods": [
    mod(301, "Kiln", "The framework", downloads=4577),
    mod(355, "Kiln Auto Loot", "Walk and the loot comes to you", downloads=1500),
    mod(10, "Vein Mining(Kiln)", "按住连锁挖矿，支持专用服务器/Hold to vein-mine,Dedicated server support.", downloads=900),
    mod(11, "Listed", "Needs nothing it says", downloads=800),
    mod(12, "Planter", "Plant a grid. Requires Kiln.", downloads=700),
    mod(13, "Leveler", "Loot follows you", "REQUIREMENTS - Kiln 0.2.0-dev.30.4 or newer", downloads=600),
    mod(20, "Endless", "Chests", "Use the Kiln steps if you launch through Kiln", downloads=500),
    mod(21, "Stations", "Production stations like the kiln work like chests", downloads=400),
    mod(22, "Other", "Unrelated", "Works next to loaders such as Kiln", downloads=300),
    mod(30, "Faster Stations", "Faster Stations", "REQUIREMENTS - Kiln 0.2.0-dev.27 or newer", downloads=200),
    mod(31, "Hidden (Kiln)", "x", downloads=100, status="hidden"),
    mod(377, "XHL-Kiln-Core", "a library for Kiln", downloads=50)]}


class Rules(unittest.TestCase):
    def test_which_mods_count(self):
        stats, review = ns.build(CFG, ANSWER)
        rules = {m["id"]: m["rule"] for m in stats["mods"]}
        self.assertEqual(rules, {355: "own", 10: "title or summary", 11: "requirement", 12: "title or summary",
                                 13: "page says it needs Kiln", 20: "reviewed", 30: "page says it needs Kiln",
                                 377: "title or summary"})
        self.assertEqual(stats["kilnMods"], 8)
        self.assertEqual([m["modId"] for m in review], [22])
        self.assertEqual(stats["kiln"]["downloads"], 4577)

    def test_summaries(self):
        stats, _ = ns.build(CFG, ANSWER)
        by = {m["id"]: m for m in stats["mods"]}
        self.assertEqual(by[10]["summary"], "Hold to vein-mine. Dedicated server support.")
        self.assertEqual(by[30]["summary"], "Faster stations.")
        self.assertEqual(by[355]["name"], "Auto Loot")
        self.assertTrue(ns.short("word " * 40).endswith("…"))
        self.assertLessEqual(len(ns.short("word " * 40)), 111)


class Outputs(unittest.TestCase):
    def test_badges(self):
        stats, _ = ns.build(CFG, ANSWER)
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(ns.endpoints(stats, d), ["kiln-mods.json", "nexus-downloads.json"])
            with open(os.path.join(d, "kiln-mods.json")) as f:
                self.assertEqual(json.load(f)["message"], "8")
            with open(os.path.join(d, "nexus-downloads.json")) as f:
                self.assertEqual(json.load(f)["message"], "4.6k")

    def test_readme_blocks(self):
        stats, _ = ns.build(CFG, ANSWER)
        text = "a\n<!-- nexus:community:begin -->\nSTALE-ROW\n<!-- nexus:community:end -->\nb"
        out = ns.splice(text, "community", ns.community_block(CFG, stats))
        self.assertNotIn("STALE-ROW", out)
        self.assertIn("| 1 | [Vein Mining(Kiln)](https://www.nexusmods.com/enshrouded/mods/10) |", out)
        self.assertIn("<summary><b>4 more Kiln mods</b>", out)
        self.assertNotIn("XHL-Kiln-Core", out)
        self.assertNotIn("Auto Loot", out)
        self.assertEqual(ns.count_block(stats), "**8 Kiln mods** on Nexus Mods as of 3 December 2026, out of 12 Enshrouded mods.")
        with self.assertRaises(ns.Fail):
            ns.splice("no markers", "own", "x")

    def test_cells_are_escaped(self):
        self.assertEqual(ns.cell("a|b <c> *d*"), "a\\|b &lt;c&gt; \\*d\\*")


if __name__ == "__main__":
    unittest.main()
