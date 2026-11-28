// SPDX-License-Identifier: MIT
// Lab test of the storage registry (dev.32 registry-r3c): what the game reads after this mod's registry section
// (content/registry.json) at start, a dedicated server with no player:
//   - the served templates: the ordinary storage chest (Prop_Decoration_T1_Storage_24) holds the crafting stock component
//     (storage.craftingStock true, written by the boot back-end before the game read the templates) and its area deposit
//     switch is on (storage.areaDeposit true, the live back-end at the world load); the Tier 2 Magic chest holds none
//     (craftingStock false); the Tier 1 Magic chest is the game's (control);
//   - with a base in the lab world (a save that has one): an ordinary chest and a Tier 2 Magic chest placed in it, and the game's
//     own base stock lists (Kiln.Blocks Bases.Storage: RebuildBaseStock's list, every server frame) list the first and not the
//     second; Bases.Storage(deposit: true) lists the first. Without a base those lines are INCONCLUSIVE.
// "storage-effect-test: PASS/FAIL/INCONCLUSIVE ..." and "storage-effect-test: SUMMARY <pass> passed, <fail> failed" in kiln.log.
using System.Diagnostics;
using Kiln;

namespace StorageEffectTest;

public sealed class StorageEffectTestMod : Mod
{
    private static readonly Guid Chest = Guid.Parse("65baa890-022a-454b-9cb7-b92cb8c06cd4");      // Prop_Decoration_T1_Storage_24
    private static readonly Guid Magic1 = Guid.Parse("955ba32f-08ea-414d-bd98-ac75990aef04");     // Prop_Decoration_T1_Storage_24_Magic
    private static readonly Guid Magic2 = Guid.Parse("35258d2b-393e-4d04-9392-bd990be5ae61");     // Prop_Decoration_T2_Storage_32_Magic
    private const string ChestName = "Prop_Decoration_T1_Storage_24", Magic2Name = "Prop_Decoration_T2_Storage_32_Magic";
    private static readonly BuildOptions InBases = new() { Flags = BuildFlags.InBases };
    private readonly List<EntityId> _placed = new();
    private int _pass, _fail;

    public override void OnLoad()
    {
        if (Mods.Side != ModSide.Server) return;
        _ = Run();
    }

    private void Check(bool ok, string what)
    {
        if (ok) { _pass++; Log.Info($"storage-effect-test: PASS {what}"); }
        else { _fail++; Log.Warn($"storage-effect-test: FAIL {what}"); }
    }
    private void Inconclusive(string what) => Log.Info($"storage-effect-test: INCONCLUSIVE {what}");

    private static List<string> ComponentsOf(ReflectedResource t)
    {
        var n = t.Count("components");
        return Enumerable.Range(0, n).Select(i => t.VariantType($"components[{i}]")?.Name ?? "?").Select(x => x[(x.LastIndexOf(':') + 1)..]).ToList();
    }

    private async Task Steps(int n)
    {
        for (var i = 0; i < n; i++) await Context.Scheduler.NextTick();
    }

    private void Templates()
    {
        var chest = ReflectedResources.Get(Chest, "keen::ecs::TemplateResource");
        if (chest is not { Exists: true }) { Check(false, $"{ChestName} is served"); return; }
        var types = ComponentsOf(chest);
        var at = types.IndexOf("InventoryCraftingStock");
        Check(at >= 0, $"storage.craftingStock true: the served {ChestName} holds the crafting stock component ({string.Join(", ", types)})");
        Check(at >= 0 && chest[$"components[{at}].canReceiveAreaDeposit"] is true,
              $"storage.areaDeposit true: its area deposit switch is on ({(at >= 0 ? chest[$"components[{at}].canReceiveAreaDeposit"] : "-")})");
        Check(types.SequenceEqual(types.Order(StringComparer.Ordinal)), "its component list is sorted by type name, as the game's are");
        var m2 = ReflectedResources.Get(Magic2, "keen::ecs::TemplateResource");
        Check(m2 is { Exists: true } && !ComponentsOf(m2).Contains("InventoryCraftingStock") && ComponentsOf(m2).Contains("InventorySetup"),
              $"storage.craftingStock false: the served {Magic2Name} holds no crafting stock component, its inventory stays");
        var m1 = ReflectedResources.Get(Magic1, "keen::ecs::TemplateResource");
        Check(m1 is { Exists: true } && ComponentsOf(m1).Contains("InventoryCraftingStock"), "control: the Tier 1 Magic chest is the game's (crafting stock)");
    }

    private async Task<EntityId> Place(string template, WorldPosition at)
    {
        EntityId e;
        try { e = Build.PlaceProp(template, at, null, 0, InBases); }
        catch (Exception x) { Log.Info($"storage-effect-test: INFO place {template}: {x.Message}"); return EntityId.None; }
        if (!e.IsNone) _placed.Add(e);
        await Steps(10);
        return e;
    }

    private async Task BaseStock()
    {
        var bases = Bases.All;
        if (bases.Count == 0) { Inconclusive("the lab world has no base: the game's base stock lists were not asked (a save with a base shows them)"); return; }
        var home = bases[0];
        WorldPosition? spot = null;
        if (home.Altars.Count > 0 && World.Position(home.Altars[0].Entity) is { } altar) spot = new WorldPosition(altar.X + 4, altar.Y, altar.Z);
        if (spot is null) { Inconclusive($"no spot in base {home.Id}"); return; }
        var at = spot.Value;
        var chest = await Place(ChestName, new WorldPosition(at.X, at.Y, at.Z + 3));
        var magic2 = await Place(Magic2Name, new WorldPosition(at.X + 2, at.Y, at.Z + 3));
        if (chest.IsNone || magic2.IsNone) { Inconclusive("the chests could not be placed in the base"); return; }
        await Steps(40);  // RebuildBaseStock runs every server frame
        var b = Bases.Of(chest);
        if (b is null) { Inconclusive("the placed chest stands in no base"); return; }
        var stock = Bases.Storage(b.Id);
        Check(stock.Contains(chest), $"effect: the game's base stock lists the ordinary chest (storage.craftingStock true; {stock.Count} containers)");
        Check(!stock.Contains(magic2), "effect: ...and not the Tier 2 Magic chest (storage.craftingStock false)");
        var deposit = Bases.Storage(b.Id, deposit: true);
        Check(deposit.Contains(chest), "effect: the ordinary chest takes area deposits (storage.areaDeposit true)");
    }

    private async Task Run()
    {
        try
        {
            var sw = Stopwatch.StartNew();
            while (!(Spawn.WorldRunning && Build.Available) && sw.Elapsed.TotalSeconds < 240) await Context.Scheduler.NextTick();
            await Steps(150);
            Templates();
            await BaseStock();
        }
        catch (Exception e)
        {
            Check(false, $"the test threw: {e.GetType().Name}: {e.Message}");
        }
        foreach (var e in _placed)
            try { if (World.Exists(e)) Build.RemoveProp(e, InBases); }
            catch (Exception x) { Log.Info($"storage-effect-test: INFO remove {e}: {x.Message}"); }
        await Steps(3);
        Log.Info($"storage-effect-test: SUMMARY {_pass} passed, {_fail} failed");
    }
}
