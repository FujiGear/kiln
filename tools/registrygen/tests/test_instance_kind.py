#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Tests of registrygen's instance kind (the Gate, DESIGN 2.1-2.3): a schema with "kind": "instance" and a key is checked by its own
rules (holds, cadence, holdLimit, save, side, replicates, actions; no entries, ids, raw or regmap rows), gets ids.lock rows, the
binders' native descriptors (gate_schema.g.h), Kiln.Gate's GateField<T> statics and a page, and never reaches the definitions
outputs (schema.g.h, Kiln.Registry, the data-pack section schema, the hints).

    python3 -I tools/registrygen/tests/test_instance_kind.py        (exit 0 = every test passed)
"""
import copy
import json
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
sys.path.insert(0, str(HERE.parent))
sys.path.insert(0, str(HERE))

import registrygen as rg  # noqa: E402
import regmap_check  # noqa: E402
from test_registrygen import MINI, Tree  # noqa: E402

CREATURE = {
    "registrySchema": 1, "registry": "creatureState", "version": "0.1.0", "stability": "experimental", "experimentalId": "KILNX032",
    "doc": "One creature's live values.", "kind": "instance", "key": "entity",
    "fields": {
        "health": {"type": "int", "min": 0, "max": 1000000, "ops": "number", "holds": ["pin", "min", "max"], "cadence": "step",
                   "holdLimit": "step", "replicates": "game", "doc": "Health points.", "state": "proven"},
        "healthMax": {"type": "int", "min": 0, "max": 1000000, "readOnly": True},
        "attributes": {"type": "struct", "fields": {
            "stamina": {"type": "float", "min": 0, "max": 100000, "ops": "number", "holds": ["pin", "min", "max", "range"], "cadence": "step"}}},
        "invulnerable": {"type": "bool", "ops": "set", "holds": ["pin"], "cadence": "inline", "save": "session"},
        "faction": {"type": "enum", "values": ["wild", "friendly"], "ops": "set", "reason": "the faction's write is not traced yet"},
        "buffs": {"type": "list", "of": {"type": "struct", "fields": {"buff": {"type": "ref", "registry": "things", "ops": "set"}}}, "ops": "list"},
    },
    "actions": {"damage": {"doc": "Damages the creature through the game's own code.", "arguments": {"amount": {"type": "number"}}}},
}


class InstanceKind(unittest.TestCase):
    def tree(self, inst=None):
        t = Tree(MINI)
        t.write(inst or CREATURE, "creatureState")
        return t

    def errors_of(self, inst):
        t = self.tree(inst)
        try:
            return rg.load(t.root).errors
        finally:
            t.close()

    def test_a_good_instance_registry_loads(self):
        self.assertEqual(self.errors_of(CREATURE), [])
        t = self.tree()
        try:
            m = rg.load(t.root)
            reg = m.registries["creatureState"]
            self.assertTrue(reg.instance)
            self.assertFalse(m.registries["things"].instance)
            self.assertTrue(all(r.applies == "now" for r in reg.rows))  # applies defaults to now for a live value
        finally:
            t.close()

    def test_its_own_rules(self):
        def bad(change, needle):
            s = copy.deepcopy(CREATURE)
            change(s)
            errs = self.errors_of(s)
            self.assertTrue(any(needle in e for e in errs), f"{needle!r} not in {errs}")
        bad(lambda s: s.update(key="horse"), "key is one of")
        bad(lambda s: s.pop("key"), '"key" is missing')
        bad(lambda s: s.update(entry={"add": True, "remove": False}), "unknown key \"entry\"")
        bad(lambda s: s.update(raw="allowed"), "unknown key \"raw\"")
        bad(lambda s: s.update(side="both"), "side is server")
        bad(lambda s: s["fields"]["health"].update(holds=["pin", "hug"]), "holds is a list of")
        bad(lambda s: s["fields"]["health"].pop("cadence"), "needs its cadence")
        bad(lambda s: s["fields"]["healthMax"].update(holds=["pin"], cadence="step"), "only a writable number")
        bad(lambda s: s["fields"]["invulnerable"].update(holds=["min"]), "held by pin only")
        bad(lambda s: s["fields"]["faction"].update(cadence="step"), "cadence is for a field with holds")
        bad(lambda s: s["fields"]["health"].update(applies="worldLoad"), "applies now")
        bad(lambda s: s["fields"]["health"].update(holdLimit="tick"), "holdLimit")
        bad(lambda s: s["fields"]["health"].update(save="forever"), "save is world or session")
        bad(lambda s: s["fields"]["health"].update(replicates="maybe"), "replicates is game")
        bad(lambda s: s["fields"]["health"].update(state="probably"), "state is proven")
        bad(lambda s: s["fields"]["health"].update(reason="x"), "reason is the text of an unproven field")
        bad(lambda s: s["actions"].update(health={"doc": "x"}), "share a name")
        bad(lambda s: s["actions"].update(heal={"doc": "x", "cost": 1}), "doc and arguments only")
        # a definitions registry still takes none of it
        d = copy.deepcopy(MINI)
        d["kind"] = "sometimes"
        t = Tree(d)
        try:
            self.assertTrue(any("kind is definitions or instance" in e for e in rg.load(t.root).errors))
        finally:
            t.close()

    def test_outputs(self):
        t = self.tree()
        try:
            rg.update_lock(t.root)
            m = rg.load(t.root)
            lock = t.lock()
            self.assertEqual(lock["registries"]["creatureState"]["kind"], "instance")
            self.assertIn("attributes.stamina", lock["registries"]["creatureState"]["fields"])
            out = rg.render(m, lock)
            # never in the definitions outputs
            self.assertNotIn("creatureState", out[rg.NATIVE])
            self.assertNotIn("creatureState", out[f"{rg.CS_DIR}/RegistrySchema.gen.cs"])
            self.assertNotIn("creatureState", out[rg.SECTION])
            self.assertNotIn(f"{rg.CS_DIR}/CreatureState.gen.cs", out)
            # the binders' descriptors
            native = out[rg.GATE_NATIVE]
            self.assertIn('inline constexpr const char kCreatureStateRegistry[] = "creatureState";', native)
            self.assertIn("inline constexpr uint32_t kCreatureStateKey = KILN_GATE_KEY_ENTITY;", native)
            self.assertIn('{{"health", 6}, KILN_REGISTRY_TYPE_INT, KILN_REGISTRY_APPLIES_NOW, (1u << KILN_GATE_PIN) | (1u << KILN_GATE_MIN) | (1u << KILN_GATE_MAX), KILN_GATE_CADENCE_STEP,', native)
            self.assertIn("KILN_GATE_F_SAVED | KILN_GATE_F_GAME_REPLICATES | KILN_GATE_F_HOLD_STEP_LIMIT, KILN_GATE_SAVE_WORLD, KILN_REGISTRY_MAPPED,", native)
            self.assertIn('{{"healthMax", 9}, KILN_REGISTRY_TYPE_INT', native)
            self.assertIn("KILN_GATE_F_READ_ONLY", native)
            self.assertIn('KILN_GATE_SAVE_SESSION, KILN_REGISTRY_UNPROVEN', native)  # invulnerable: session, unproven by default
            self.assertIn('"the faction\'s write is not traced yet"', native)
            self.assertIn("0.0, 1000000.0", native)
            self.assertIn("1.0, 0.0", native)  # a field without a range: min above max
            self.assertNotIn("buffs[].buff", native)  # a list element's leaf is not a field of its own
            self.assertIn("KILN_GATE_F_LIST", native)
            # Kiln.Gate's statics
            cs = out[f"{rg.GATE_CS_DIR}/CreatureState.gen.cs"]
            self.assertIn('[global::System.Diagnostics.CodeAnalysis.Experimental("KILNX032")]\npublic static class CreatureState', cs)
            self.assertIn('public static readonly global::Kiln.GateField<int> Health = new("creatureState", "health");', cs)
            self.assertIn("public static class Attributes", cs)
            self.assertIn('public static readonly global::Kiln.GateField<double> Stamina = new("creatureState", "attributes.stamina");', cs)
            self.assertIn('global::Kiln.GateField<bool> Invulnerable', cs)
            self.assertIn('global::Kiln.GateField<string> Faction', cs)
            self.assertIn("a hold restores it after the step", cs)
            self.assertIn('public static global::Kiln.GateAction Damage(global::Kiln.GateKey key, string arguments) =>', cs)
            self.assertIn('new("creatureState[" + key + "].damage", arguments);', cs)
            # its page
            doc = out[f"{rg.DOCS}/creatureState.md"]
            self.assertIn("# creatureState (instance registry)", doc)
            self.assertIn("| `health` | int", doc)
            self.assertIn("pin, min, max | step | world |", doc)
            self.assertIn("unproven: writes refused (the faction's write is not traced yet)", doc)
            self.assertIn("| `damage` | `amount` |", doc)
            # deterministic
            self.assertEqual(out, rg.render(rg.load(t.root), t.lock()))
        finally:
            t.close()

    def test_no_regmap_rows(self):
        t = self.tree()
        try:
            res = regmap_check.Result()
            (t.root / "regmap" / "common").mkdir(parents=True)
            (t.root / "regmap" / "common" / "creatureState.json").write_text(json.dumps({"registry": "creatureState", "rows": {}}))
            errs = [e for e in regmap_check.check(t.root, None).errors if "creatureState" in e]
            self.assertTrue(any("an instance registry has no regmap rows" in e for e in errs), errs)
            (t.root / "regmap" / "common" / "creatureState.json").unlink()
            errs = [e for e in regmap_check.check(t.root, None).errors if "creatureState" in e]
            self.assertEqual(errs, [])
            del res
        finally:
            t.close()

    def test_the_repository_is_unchanged(self):
        """No instance schema is committed by G2 (G7-G9 add them): the repository's outputs are the definitions' only."""
        m = rg.load(REPO)
        self.assertEqual(m.errors, [])
        out = rg.render(m, rg.read_lock(REPO))
        self.assertEqual([], rg.stale(REPO, out))


if __name__ == "__main__":
    unittest.main(verbosity=1)
