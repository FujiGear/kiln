#!/usr/bin/env python3
"""Tests of tools/capdeps/capdeps.py: python3 -I -m unittest discover -s tools/capdeps -p 'test_*.py'"""
import contextlib
import io
import json
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import capdeps  # noqa: E402

REPO = os.path.dirname(os.path.dirname(HERE))


def write(root, rel, text):
    p = os.path.join(root, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "w", encoding="utf-8") as fh:
        fh.write(text if isinstance(text, str) else json.dumps(text, indent=2))


def entry(**kw):
    e = {"kind": "sigdb-feature", "sides": ["server"], "producer": "kiln.items", "class": 1, "confidence": "checked",
         "evidence": ["native/services/items/items.cpp:2"]}
    e.update(kw)
    return e


class Fixture(unittest.TestCase):
    """A tiny Kiln tree: two server features (items.read requires items.base), one client feature, a service, a core
    row, a row a service reports, a regmap registry, an engine profile and a type dump."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        write(self.root, "sigdb/symbols/server.json", {"format": 1, "symbols": {"Base": {}}, "constants": {"base.off": {}},
                                                        "features": {"items.base": {"symbols": ["Base"]}}})
        write(self.root, "sigdb/symbols/server.d/items.json", {
            "format": 1, "symbols": {"items/Read": {}, "items/Write": {}}, "constants": {"items/item.flags": {}},
            "features": {"items.read": {"symbols": ["items/Read"], "requires": ["items.base"]},
                         "items.write": {"symbols": ["items/Write"], "constants": ["items/item.flags"]}}})
        write(self.root, "sigdb/symbols/client.json", {"format": 1, "symbols": {"ui/Frame": {}},
                                                        "features": {"ui.frame": {"symbols": ["ui/Frame"]}}})
        # a standalone client twin replaces server.d/items.json on the client: the items features are the server's only
        write(self.root, "sigdb/symbols/client.d/items.json", {"format": 1, "side": "client"})
        write(self.root, "regmap/common/items.json", {"regmap": 1, "registry": "items", "rows": {"maxStack": {}}})
        write(self.root, "sigdb/engine/server/1.json", {"ecsWriteLayout": {}, "id": "x"})
        write(self.root, "sigdb/types/server/a.json", {"types": [
            {"qualifiedName": "keen::ItemInfo", "fields": [{"name": "maxStackSize"}]},
            {"qualifiedName": "keen::ecs::PlayerInputType", "values": [{"name": "Sprint", "value": 53}]}]})
        write(self.root, "native/core/abi/services/kiln_items.h", '#define KILN_ITEMS_SERVICE "kiln.items"\n')
        write(self.root, "native/core/src/services/caps.cpp",
              'void f() {\n    set_core_locked("tasks.pool", kService);\n}\n')
        write(self.root, "native/services/items/items.cpp",
              '// items\nvoid g() { caps->report(owner, ks("items.equip_sets"), 1, 0, ks("")); }\n'
              'const char* k = "items.not_a_row";\n')
        self.manifest = {
            "items.base": entry(), "items.read": entry(),
            "items.write": entry(**{"class": 4, "writes": [{"what": "flags", "via": ["items/Write"],
                                                              "constants": ["items/item.flags"]}]}),
            "ui.frame": entry(sides=["client"], producer="kiln.ui", **{"class": 2},
                              hooks=[{"symbol": "ui/Frame", "mode": "observe"}]),
            "kiln.items": entry(kind="service", **{"class": 4}, confidence="guess", note="the table's highest class",
                                inputs={"capabilities": ["items.write"]}),
            "tasks.pool": entry(kind="core", producer="core", game=False),
            "items.equip_sets": entry(kind="service-row", inputs={"capabilities": ["kiln.items"]}),
        }
        self.not_rows = {"items.not_a_row": "a log key"}

    def tearDown(self):
        self.tmp.cleanup()

    def run_check(self, caps_json=()):
        write(self.root, "sigdb/capabilities/items.json", {"format": 1, "area": "items", "capabilities": self.manifest})
        write(self.root, "sigdb/capabilities/not-rows.json", {"format": 1, "notRows": self.not_rows})
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = capdeps.run(self.root, caps_json)
        self.out = buf.getvalue()
        return rc

    def errors(self):
        return [ln for ln in self.out.splitlines() if " ERROR " in ln]

    def warns(self):
        return [ln for ln in self.out.splitlines() if " WARN " in ln]

    def assertError(self, needle):
        self.assertEqual(self.run_check(), 1, self.out)
        self.assertTrue(any(needle in ln for ln in self.errors()), self.out)


class Clean(Fixture):
    def test_clean_manifest_passes_without_warnings(self):
        self.assertEqual(self.run_check(), 0, self.out)
        self.assertEqual(self.warns(), [])
        self.assertIn("capdeps: OK: 7 entries (class 1: 4, 2: 1, 3: 0, 4: 2), 0 errors, 0 warnings", self.out)


class Coverage(Fixture):
    def test_feature_without_entry_warns(self):
        del self.manifest["items.read"]
        self.assertEqual(self.run_check(), 0, self.out)
        self.assertTrue(any("WARN items.read: capability row with no manifest entry (sigdb feature)" in w
                            for w in self.warns()), self.out)

    def test_service_core_and_reported_rows_without_entry_warn(self):
        for n in ("kiln.items", "tasks.pool", "items.equip_sets"):
            self.manifest.pop(n)
        self.manifest["items.base"]["inputs"] = {}
        self.run_check()
        warned = " ".join(self.warns())
        self.assertIn("kiln.items: capability row with no manifest entry (native/core/abi/services/kiln_items.h:1)", warned)
        self.assertIn("tasks.pool: capability row with no manifest entry (native/core/src/services/caps.cpp:2)", warned)
        self.assertIn("items.equip_sets: capability row with no manifest entry (native/services/items/items.cpp:2)", warned)

    def test_not_rows_silences_a_literal_and_unlisted_literal_warns(self):
        self.assertEqual(self.run_check(), 0)
        self.assertFalse(any("items.not_a_row" in w for w in self.warns()))
        self.not_rows = {}
        self.run_check()
        self.assertTrue(any("items.not_a_row" in w for w in self.warns()), self.out)

    def test_not_rows_and_entry_together_is_an_error(self):
        self.not_rows["items.read"] = "wrong"
        self.assertError("items.read: has a manifest entry too")

    def test_entry_for_no_row_is_an_error(self):
        self.manifest["items.ghost"] = entry(kind="service-row")
        self.assertError("items.ghost: no such capability row")

    def test_family_covers_rows_and_caps_json_rows_without_entry_warn(self):
        self.manifest["registry.items.*"] = entry(kind="family", pattern="registry.items*", inputs={"regmap": ["items"]})
        snap = os.path.join(self.root, "lab/state/capabilities.json")
        write(self.root, "lab/state/capabilities.json", {"capabilities": [
            {"name": "registry.items.maxStack", "source": "service:kiln-content.dll"},
            {"name": "sig/m/Thing", "source": "sigdb"},
            {"name": "pets.follow", "source": "capabilities"}]})
        self.assertEqual(self.run_check([snap]), 0, self.out)
        warned = " ".join(self.warns())
        self.assertIn("pets.follow: row of lab (source capabilities) has no manifest entry", warned)
        self.assertNotIn("registry.items.maxStack", warned)
        self.assertNotIn("sig/m/Thing", warned)

    def test_family_needs_a_pattern_and_a_star(self):
        self.manifest["registry.items.*"] = entry(kind="family", inputs={"regmap": ["items"]})
        self.assertError("a family needs a pattern")
        self.manifest["registry.items.*"]["pattern"] = "registry.items*"
        self.manifest["items.read"]["kind"] = "family"
        self.manifest["items.read"]["pattern"] = "x"
        self.assertError("only a family's name has a '*'")


class Names(Fixture):
    def test_unknown_sigdb_names_are_errors(self):
        self.manifest["items.read"]["inputs"] = {"symbols": ["items/Nope"]}
        self.assertError("sigdb symbol items/Nope: not declared on server")
        self.manifest["items.read"]["inputs"] = {"constants": ["items/nope"]}
        self.assertError("sigdb constant items/nope: not declared on server")
        self.manifest["items.read"]["inputs"] = {"features": ["ui.frame"]}
        self.assertError("sigdb feature ui.frame: not declared on server")

    def test_pattern_captures_declare_names(self):
        write(self.root, "sigdb/symbols/server.d/caps.json", {
            "format": 1, "comment": "{items/in_comment:d32} is no declaration",
            "symbols": {"items/Scan": {"find": [{"pattern": "48 8B 81 {items/scan.off:d32} E8 {items/Callee:rel32}"},
                                                {"scope": "items/Read", "pattern": "41 8B 4A {items/scan.small:d8}"}]}}})
        self.manifest["items.read"]["inputs"] = {"symbols": ["items/Callee"],
                                                 "constants": ["items/scan.off", "items/scan.small"]}
        self.assertEqual(self.run_check(), 0, self.out)
        self.manifest["items.read"]["inputs"] = {"constants": ["items/Callee"]}
        self.assertError("sigdb constant items/Callee: not declared")  # a rel32 hole names a symbol, not a constant
        self.manifest["items.read"]["inputs"] = {"constants": ["items/in_comment"]}
        self.assertError("sigdb constant items/in_comment: not declared")  # only "pattern" strings count
        self.manifest["items.read"]["inputs"] = {"symbols": ["items/scan.off"]}
        self.assertError("sigdb symbol items/scan.off: not declared")

    def test_a_features_own_lists_declare_names(self):
        write(self.root, "sigdb/symbols/server.d/listed.json", {
            "format": 1, "features": {"items.listed": {"symbols": ["items/OnlyListed"],
                                                       "constants": ["items/only.listed"]}}})
        write(self.root, "sigdb/symbols/client.d/listed.json", {"format": 1, "side": "client"})  # server only
        self.manifest["items.listed"] = entry()
        self.manifest["items.read"]["inputs"] = {"symbols": ["items/OnlyListed"], "constants": ["items/only.listed"]}
        self.assertEqual(self.run_check(), 0, self.out)
        self.manifest["items.read"]["sides"] = ["server", "client"]
        self.manifest["items.read"]["kind"] = "service-row"
        self.manifest["items.read"]["inputs"] = {"symbols": ["items/OnlyListed"]}
        self.assertEqual(self.run_check(), 0, self.out)  # declared on one of the entry's sides is enough

    def test_a_feature_entry_must_exist_on_each_of_its_sides(self):
        self.manifest["items.read"]["sides"] = ["server", "client"]
        self.assertError("no sigdb feature of this name on the client side")

    def test_the_client_composes_server_d_as_the_core_loads_it(self):
        # shared: a server.d file without a client.d twin is the client's too, so its feature is a row on both sides
        write(self.root, "sigdb/symbols/server.d/shared.json", {
            "format": 1, "symbols": {"shared/S": {}}, "features": {"shared.f": {"symbols": ["shared/S"]}}})
        self.manifest["shared.f"] = entry()
        self.assertError("sigdb declares this feature on the client side too: sides must name it")
        self.manifest["shared.f"]["sides"] = ["server", "client"]
        self.manifest["ui.frame"]["inputs"] = {"symbols": ["shared/S"]}  # a client-only entry sees the shared name
        self.assertEqual(self.run_check(), 0, self.out)
        # an overlay: its entries replace the base's, its "remove" lists drop base entries on the client
        write(self.root, "sigdb/symbols/server.d/over.json", {
            "format": 1, "symbols": {"over/Gone": {}, "over/Kept": {}},
            "features": {"over.gone": {"symbols": ["over/Gone"]}}})
        write(self.root, "sigdb/symbols/client.d/over.json", {
            "format": 1, "side": "client", "extends": "server.d/over.json", "symbols": {"over/ClientOnly": {}},
            "remove": {"symbols": ["over/Gone"], "features": ["over.gone"]}})
        self.manifest["over.gone"] = entry()  # server only: the client's overlay removed it
        self.manifest["ui.frame"]["inputs"] = {"symbols": ["over/Kept", "over/ClientOnly"]}
        self.assertEqual(self.run_check(), 0, self.out)
        self.manifest["ui.frame"]["inputs"] = {"symbols": ["over/Gone"]}
        self.assertError("sigdb symbol over/Gone: not declared on client")

    def test_write_and_hook_names_are_checked(self):
        self.manifest["items.write"]["writes"][0]["via"] = ["items/Gone"]
        self.assertError("sigdb symbol items/Gone")
        self.manifest["items.write"]["writes"][0]["via"] = ["items/Write"]
        self.manifest["ui.frame"]["hooks"] = [{"symbol": "ui/Gone", "mode": "observe"}]
        self.assertError("sigdb symbol ui/Gone: not declared on client")

    def test_hook_site_outside_sigdb_is_allowed_but_not_both(self):
        self.manifest["ui.frame"]["hooks"] = [{"site": "vkQueuePresentKHR", "mode": "observe"}]
        self.assertEqual(self.run_check(), 0, self.out)
        self.manifest["ui.frame"]["hooks"] = [{"site": "x", "symbol": "ui/Frame", "mode": "observe"}]
        self.assertError("hooks: a list of")

    def test_regmap_engine_and_types(self):
        self.manifest["items.read"]["inputs"] = {"regmap": ["items.maxStack", "items"]}
        self.assertEqual(self.run_check(), 0, self.out)
        self.manifest["items.read"]["inputs"] = {"regmap": ["items.nope"]}
        self.assertError("regmap row items.nope")
        self.manifest["items.read"]["inputs"] = {"engineProfile": ["ecsReadLayout"]}
        self.assertError("engine profile section ecsReadLayout")
        self.manifest["items.read"]["inputs"] = {"layouts": ["maxStackSize"]}
        self.assertError('kiln.types layout "maxStackSize"')

    def test_type_member_missing_from_a_dump_warns_and_unknown_type_passes(self):
        self.manifest["items.read"]["inputs"] = {"layouts": ["keen::ItemInfo.maxStackSize", "keen::ItemInfo@size",
                                                             "keen::NotDumped.x"],
                                                 "enums": ["keen::ecs::PlayerInputType.Sprint"]}
        self.assertEqual(self.run_check(), 0, self.out)
        self.assertEqual(self.warns(), [])
        self.manifest["items.read"]["inputs"] = {"enums": ["keen::ecs::PlayerInputType.Walk"]}
        self.assertEqual(self.run_check(), 0, self.out)
        self.assertTrue(any("has no member Walk" in w for w in self.warns()), self.out)

    def test_a_structs_base_classes_lend_their_members(self):
        write(self.root, "sigdb/types/server/b.json", {"types": [
            {"qualifiedName": "keen::ecs::Actor", "kind": 18, "inner": "keen::ecs::BaseActor", "fields": [{"name": "deathSequence"}]},
            {"qualifiedName": "keen::ecs::BaseActor", "kind": 18, "inner": "keen::ecs::Component", "fields": [{"name": "currentState"}]},
            {"qualifiedName": "keen::ecs::Component", "kind": 18, "fields": []},
            {"qualifiedName": "keen::ecs::Partial", "kind": 18, "inner": "keen::ecs::NotDumped", "fields": [{"name": "a"}]},
            {"qualifiedName": "keen::Alias", "kind": 17, "inner": "keen::ItemInfo", "fields": []}]})
        self.manifest["items.read"]["inputs"] = {"layouts": ["keen::ecs::Actor.currentState", "keen::ecs::Actor.deathSequence",
                                                             "keen::ecs::Partial.fromTheUndumpedBase"]}
        self.assertEqual(self.run_check(), 0, self.out)
        self.assertEqual(self.warns(), [])
        self.manifest["items.read"]["inputs"] = {"layouts": ["keen::ecs::Actor.nowhere"]}
        self.run_check()
        self.assertTrue(any("keen::ecs::Actor has no member nowhere" in w for w in self.warns()), self.out)
        self.manifest["items.read"]["inputs"] = {"layouts": ["keen::Alias.maxStackSize"]}  # a typedef's inner is no base
        self.run_check()
        self.assertTrue(any("keen::Alias has no member maxStackSize" in w for w in self.warns()), self.out)


class Classes(Fixture):
    def test_class_must_be_1_to_4(self):
        for bad in (0, 5, "3", True):
            self.manifest["items.read"]["class"] = bad
            self.assertError("class must be 1 (read)")

    def test_class_1_has_no_hooks_or_writes(self):
        self.manifest["items.read"]["writes"] = [{"what": "x"}]
        self.assertError("class 1 (read) has no hooks and no writes")

    def test_class_2_hooks_only_observe(self):
        self.manifest["ui.frame"]["hooks"][0]["mode"] = "steer"
        self.assertError("class 2 (observe hook) has only observe hooks")
        self.manifest["ui.frame"]["hooks"] = []
        self.assertError("class 2 (observe hook) names its hooks")

    def test_checked_class_3_and_4_name_their_writes(self):
        self.manifest["items.write"]["writes"] = []
        self.assertError("a checked class 3/4 row names its writes or its steering hooks")
        self.manifest["items.write"]["class"] = 3
        self.manifest["items.write"]["hooks"] = [{"symbol": "items/Write", "mode": "steer"}]
        self.assertEqual(self.run_check(), 0, self.out)
        self.manifest["items.write"]["class"] = 4
        self.manifest["items.write"]["writes"] = [{"what": "x", "via": ["items/Write"]}]
        self.assertError("a checked class 4 row names the layout")

    def test_a_game_false_row_names_nothing_of_the_game(self):
        self.manifest["tasks.pool"]["inputs"] = {"capabilities": ["kiln.items"]}  # Kiln rows are fine
        self.assertEqual(self.run_check(), 0, self.out)
        self.manifest["tasks.pool"]["inputs"] = {"constants": ["base.off"]}
        self.assertError("game false (always on) but it names game inputs: constants")
        self.manifest["tasks.pool"]["inputs"] = {}
        self.manifest["tasks.pool"].update({"class": 3, "hooks": [{"symbol": "Base", "mode": "steer"}]})
        self.assertError("a hook on a sigdb symbol")
        self.manifest["tasks.pool"]["hooks"] = [{"site": "a loader's DLL", "mode": "steer"}]  # outside the game
        self.assertEqual(self.run_check(), 0, self.out)
        self.manifest["items.base"]["game"] = False  # its feature lists the symbol Base
        self.assertError("its sigdb feature's symbols or constants")

    def test_guess_needs_a_note_and_checked_needs_evidence(self):
        self.manifest["items.read"]["confidence"] = "guess"
        self.assertError('confidence "guess" needs a note')
        self.manifest["items.read"].update(confidence="checked", evidence=[])
        self.assertError('confidence "checked" needs evidence')

    def test_checked_write_can_name_runtime_engine_profile_data(self):
        self.manifest['items.write']['writes'] = [{'what': 'gate', 'engineProfile': ['ecsWriteLayout']}]
        self.assertEqual(self.run_check(), 0, self.out)

    def test_write_engine_profile_sections_are_checked(self):
        self.manifest['items.write']['writes'] = [{'what': 'gate', 'engineProfile': ['notAProfileSection']}]
        self.assertError('engine profile section notAProfileSection')

    def test_literals_cite_a_line(self):
        w = self.manifest["items.write"]["writes"][0]
        w["literals"] = ["native/services/items/items.cpp:2 kSize = 0xb20"]
        self.assertEqual(self.run_check(), 0, self.out)
        w["literals"] = ["kSize = 0xb20"]
        self.assertError('literal "kSize = 0xb20"')
        w["literals"] = ["native/services/items/items.cpp:99 kSize"]
        self.assertError("evidence native/services/items/items.cpp:99: the file has")

    def test_a_read_may_name_its_literals_too(self):
        self.manifest["items.read"]["inputs"] = {"literals": ["native/services/items/items.cpp:2 out[0x24]"]}
        self.assertEqual(self.run_check(), 0, self.out)
        self.manifest["items.read"]["inputs"] = {"literals": ["out[0x24]"]}
        self.assertError('literal "out[0x24]"')


class Format(Fixture):
    def test_evidence_must_be_a_real_line(self):
        self.manifest["items.read"]["evidence"] = ["native/services/items/items.cpp:1-3"]
        self.assertEqual(self.run_check(), 0, self.out)
        self.manifest["items.read"]["evidence"] = ["native/services/items/items.cpp:40"]
        self.assertError("the file has")
        self.manifest["items.read"]["evidence"] = ["native/services/items/nope.cpp:1"]
        self.assertError("no such file")
        self.manifest["items.read"]["evidence"] = ["items.cpp"]
        self.assertError('"<repo path>:<line>"')

    def test_unknown_keys_and_bad_sides(self):
        self.manifest["items.read"]["optionalFeatures"] = []
        self.assertError("unknown keys ['optionalFeatures']")
        del self.manifest["items.read"]["optionalFeatures"]
        self.manifest["items.read"]["sides"] = ["host"]
        self.assertError('sides: a non-empty list')

    def test_area_must_match_the_file_and_names_are_unique_across_files(self):
        write(self.root, "sigdb/capabilities/other.json", {"format": 1, "area": "wrong", "capabilities": {
            "items.read": entry()}})
        self.assertEqual(self.run_check(), 1)
        self.assertTrue(any('"area" must be the file stem "other"' in e for e in self.errors()), self.out)
        self.assertTrue(any("items.read: also in" in e for e in self.errors()), self.out)


class Cycles(Fixture):
    def test_capability_edge_to_nothing_is_an_error(self):
        self.manifest["items.read"]["inputs"] = {"capabilities": ["pets.follow"]}
        self.assertError("capability pets.follow: no manifest entry")

    def test_cycle_through_capability_edges(self):
        self.manifest["items.write"]["inputs"] = {"capabilities": ["kiln.items"]}
        self.assertError("capability cycle: kiln.items -> items.write -> kiln.items")

    def test_cycle_through_sigdb_requires(self):
        self.manifest["items.base"]["inputs"] = {"capabilities": ["items.read"]}  # items.read requires items.base
        self.assertError("capability cycle: items.base -> items.read -> items.base")

    def test_find_cycle_on_a_dag_is_none(self):
        self.assertIsNone(capdeps.find_cycle({"a": {"b", "c"}, "b": {"c"}, "c": set()}))
        self.assertEqual(capdeps.find_cycle({"a": {"a"}}), ["a", "a"])


class SchemaInSync(unittest.TestCase):
    def test_schema_enums_match_the_checker(self):
        with open(os.path.join(REPO, "schema/capability-deps.schema.json"), encoding="utf-8") as fh:
            s = json.load(fh)
        e = s["$defs"]["entry"]["properties"]
        self.assertEqual(tuple(e["kind"]["enum"]), capdeps.KINDS)
        self.assertEqual(e["class"]["enum"], [1, 2, 3, 4])
        self.assertEqual(tuple(e["confidence"]["enum"]), capdeps.CONFIDENCE)
        self.assertEqual(tuple(e["hooks"]["items"]["properties"]["mode"]["enum"]), capdeps.HOOK_MODES)
        self.assertEqual(tuple(e["sides"]["items"]["enum"]), capdeps.SIDES)
        self.assertEqual(set(e), set(capdeps.ENTRY_KEYS))
        self.assertEqual(tuple(e["inputs"]["properties"]), capdeps.INPUT_KEYS)
        self.assertEqual(set(e["writes"]["items"]["properties"]), set(capdeps.WRITE_KEYS))


class Repository(unittest.TestCase):
    def test_the_committed_manifest_has_no_errors(self):
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = capdeps.run(REPO, quiet=True)
        self.assertEqual(rc, 0, buf.getvalue()[-4000:])


if __name__ == "__main__":
    unittest.main()
