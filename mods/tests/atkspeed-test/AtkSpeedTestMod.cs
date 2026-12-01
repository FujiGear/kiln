// SPDX-License-Identifier: MIT
// kiln#172 lab test, player-free. Prints "atkspeed-test: PASS ..." / "FAIL ..." / "INFO ..." lines to kiln.log.
// On the running server: kiln.combat.speed reads the game's weapon categories with the item catalog (the item registry's
// categories, each item's weaponCategoryReference), ActionSpeed lists them, names known items' categories, and a
// one-handed-only layer reaches the native table (the clock's arithmetic per class is host-tested in speed_test), and the
// game's own combo speed of two weapons with their speed skill node, read from the live resources.
using System.Diagnostics;
using Kiln;

namespace AtkSpeedTest;

public sealed class AtkSpeedTestMod : Mod
{
    private int _pass, _fail;

    public override void OnLoad() => _ = RunGuarded();

    private async Task RunGuarded()
    {
        try
        {
            var sw = Stopwatch.StartNew();
            while (!Spawn.WorldRunning && sw.Elapsed.TotalSeconds < 240) await Context.Scheduler.NextTick();
            Info($"world running after {sw.Elapsed.TotalSeconds:F1} s: {Spawn.WorldRunning}");
            // the item catalog is read a little after the world starts; kiln.combat.speed reads the categories with it
            while (ActionSpeed.WeaponCategories.Count == 0 && sw.Elapsed.TotalSeconds < 300) await Context.Scheduler.NextTick();
            Run();
        }
        catch (Exception e)
        {
            Fail($"test threw: {e}");
        }
        Info($"summary: {_pass} PASS, {_fail} FAIL");
    }

    private void Run()
    {
        var status = ActionSpeed.Status;
        Info($"status: sequence {status.Sequence}, graph {status.Graph}, bow {status.BowTiming}, categories {status.WeaponCategories}; reason: {status.Reason ?? "none"}");
        Check(status.WeaponCategories, "Status.WeaponCategories is true once the item catalog was read");
        var cats = ActionSpeed.WeaponCategories;
        Info($"categories ({cats.Count}): {string.Join(", ", cats.Select(c => $"{c.Name} 0x{c.Id:x8}"))}");
        Check(cats.Count >= 10, $"the game's data has the weapon categories ({cats.Count})");
        Check(cats.All(c => c.Name.Length > 0 && c.DisplayName.Length > 0 && c.IsKnown && c.Id != 0), "every category has a name, a display name and the game's id");
        Check(cats.Select(c => c.Id).Distinct().Count() == cats.Count, "the category ids are distinct");
        foreach (var name in new[] { "OneHandSword", "GreatSword", "Dagger", "RangedBow" })
            Check(cats.Contains(new WeaponCategory(name)), $"the game has {name}");
        // known items: their category from the game's data (the names are this test's, not Kiln's)
        foreach (var (item, want) in new[]
                 {
                     ("Weapon_T1_1H_Sword_Craft", "OneHandSword"), ("Weapon_T2_2H_GreatSword_01", "GreatSword"),
                     ("Weapon_T1_2H_Bow_01", "RangedBow"),
                 })
        {
            var info = Items.Lookup(item);
            if (info is null) { Info($"no item {item} on this build"); continue; }
            var got = ActionSpeed.WeaponCategoryOf(info.Id);
            Check(got == new WeaponCategory(want), $"{item} is {want} (got {got?.Name ?? "none"})");
        }
        var axe = Items.Lookup("Tool_T1_Axe_Scrap_Grassland");
        if (axe is not null) Check(ActionSpeed.WeaponCategoryOf(axe.Id) is null || ActionSpeed.WeaponCategoryOf(axe.Id)!.Value.Name.Length > 0,
            $"a tool's category: {ActionSpeed.WeaponCategoryOf(axe.Id)?.Name ?? "none"}");
        // a one-handed-only layer: the native table takes it; the greatsword's effective rate stays the game's
        var p = new EntityId(1);
        ActionSpeed.SetCategoryDefault(new WeaponCategory("OneHandSword"), 1.15);
        Check(Math.Abs(ActionSpeed.GetEffective(p, ActionKind.Melee, new WeaponCategory("OneHandSword")) - 1.15) < 1e-9, "one-handed swords at 1.15");
        Check(ActionSpeed.GetEffective(p, ActionKind.Melee, new WeaponCategory("GreatSword")) == 1.0, "greatswords at the game's timing");
        Check(ActionSpeed.Get(p, ActionKind.Melee) == 1.0, "the Melee kind alone untouched");
        ActionSpeed.SetCategoryDefault(new WeaponCategory("NoSuchWeapon"), 2.0);  // logged once, changes nothing
        var after = ActionSpeed.Status;
        Check(after.Sequence && after.WeaponCategories, $"status after the layer: {after.Reason ?? "no reason"}");
        ActionSpeed.ClearCategoryDefault(new WeaponCategory("NoSuchWeapon"));
        ActionSpeed.ClearCategoryDefault(new WeaponCategory("OneHandSword"));
        Check(ActionSpeed.GetEffective(p, ActionKind.Melee, new WeaponCategory("OneHandSword")) == 1.0, "cleared: one-handed swords at the game's timing again");
        Combo();
    }

    // the game's own combo speed, read from the live resources (kiln#172): Heavy Hitter (node 0xC9513401) on the greatsword,
    // Swift Blades (0x958028F4) on the one-handed sword (the node ids are this test's data: docs/re/action-speed.md)
    private void Combo()
    {
        foreach (var (item, node, want, nodeName) in new[]
                 {
                     ("Weapon_T2_2H_GreatSword_01", 0xC9513401u, 3032.0 / 2732.0, "Heavy Hitter"),
                     ("Weapon_T1_1H_Sword_Craft", 0x958028F4u, 1900.0 / 1660.0, "Swift Blades"),
                 })
        {
            var info = Items.Lookup(item);
            if (info is null) { Info($"no item {item} on this build"); continue; }
            var none = ActionSpeed.GameComboSpeedWith(info.Id, []);
            var with = ActionSpeed.GameComboSpeedWith(info.Id, [node]);
            Info($"{item}: default {Describe(none)}; with {nodeName} {Describe(with)}");
            Check(none is { Factor: 1.0 } && none.Links == 3, $"{item}: the default combo has 3 links and factor 1");
            Check(with is not null && Math.Abs(with.Factor - want) < 1e-6, $"{item}: {nodeName}'s factor is {want:0.####} (got {with?.Factor:0.####})");
            Check(with is not null && with.SkillNodes.Contains(node) && with.SkillNames.Count == with.SkillNodes.Count,
                $"{item}: the combo took {nodeName}'s hand-overs ({string.Join(", ", with?.SkillNames ?? [])})");
        }
        var nothing = Items.Lookup("Tool_T1_Axe_Scrap_Grassland");
        if (nothing is not null)
            Info($"an axe's light-attack combo: {Describe(ActionSpeed.GameComboSpeedWith(nothing.Id, []))}");
    }

    private static string Describe(GameComboSpeed? c) =>
        c is null ? "none" : $"factor {c.Factor:0.####}, {c.Links} links ({c.DefaultLinks} default), {c.Combo.TotalSeconds:0.###} s against {c.DefaultCombo.TotalSeconds:0.###} s";

    private void Check(bool ok, string what)
    {
        if (ok) { _pass++; Log.Info($"atkspeed-test: PASS {what}"); }
        else { _fail++; Log.Error($"atkspeed-test: FAIL {what}"); }
    }

    private void Fail(string s) { _fail++; Log.Error($"atkspeed-test: FAIL {s}"); }
    private void Info(string s) => Log.Info($"atkspeed-test: INFO {s}");
}
