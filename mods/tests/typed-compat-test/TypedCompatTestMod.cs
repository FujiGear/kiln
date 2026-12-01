// SPDX-License-Identifier: MIT
// typed-compat lab test (docs/kiln/typegen.md §7): Ecs.PickupItem as a mod built against the SDK's Kiln.Game reads it,
// on whatever build the lab runs. Against raw reads of the build's own components: the pickup's DynamicRuntimePickupItem
// (and, where that holds item id 0, the template's RuntimePickupItem through kiln.gamedata) on server 27054986; the
// pickup's PickupItem on server 26430253.
using System.Buffers.Binary;
using System.Diagnostics;
using Kiln;

namespace TypedCompatTest;

public sealed class TypedCompatTestMod : Mod
{
    private const uint WoodLogs = 722268629;  // Material_T1_Wood_Logs (spawn-test's)
    private int _pass, _fail;

    public override void OnLoad() => _ = Run();

    private async Task Run()
    {
        try
        {
            var sw = Stopwatch.StartNew();
            while (!Spawn.WorldRunning && sw.Elapsed.TotalSeconds < 180) await Context.Scheduler.NextTick();
            for (var i = 0; i < 90; i++) await Context.Scheduler.NextTick();
            await Body();
        }
        catch (Exception e) { Fail($"threw {e}"); }
        Info($"summary: {_pass} PASS, {_fail} FAIL");
    }

    private async Task Body()
    {
        var dynamic = GameTypes.Find("keen::ecs::DynamicRuntimePickupItem") is not null;
        Info($"build: {(dynamic ? "pickups in DynamicRuntimePickupItem (27054986 shape)" : "pickups in PickupItem (26430253 shape)")}; " +
             $"Ecs.PickupItem is the game's {Name<Ecs.PickupItem>()}");
        Check(Ecs.Supports<Ecs.PickupItem>(), $"Ecs.Supports<Ecs.PickupItem>() (WhyNot: {Ecs.WhyNot<Ecs.PickupItem>() ?? "null"})");
        Check(Name<Ecs.PickupItem>() == (dynamic ? "DynamicRuntimePickupItem" : "PickupItem"), "typed access goes to the build's per-entity pickup component");
        WorldPosition? at = null;
        foreach (var f in new[] { "FlameAltar", "Altar", "Townsfolk" })
        {
            foreach (var id in Spawn.FindByName(f, max: 4)) if (Spawn.Inspect(id) is { } info) { at = info.Position; break; }
            if (at is not null) break;
        }
        if (!Check(at is not null, $"anchor point {at}")) return;
        var a = at!.Value;
        var spawned = new List<EntityId>();
        try
        {
            // a dropped item: kiln.spawn writes it into the build's own pickup component
            var drop = await Spawn.Item(WoodLogs, 5, new WorldPosition(a.X - 4, a.Y + 2, a.Z + 2), options: new SpawnOptions { Tag = "typed-compat-test" });
            spawned.Add(drop);
            // pickups placed from templates: their item is the template's
            var tpls = Spawn.Templates.Where(t => t.LoadedByGame && t.Kind == TemplateKind.Pickup && t.Name.StartsWith("LootPickup_Ammo_Arrow", StringComparison.Ordinal))
                .OrderBy(t => t.Name, StringComparer.Ordinal).Take(4).ToList();
            var k = 0;
            foreach (var t in tpls)
                spawned.Add(await Spawn.Entity(t.Id, new WorldPosition(a.X - 6 - ++k, a.Y + 2, a.Z - 3), 0, new SpawnOptions { Tag = "typed-compat-test" }));
            for (var i = 0; i < 30; i++) await Context.Scheduler.NextTick();

            Check(Ecs.TryGet<Ecs.PickupItem>(drop, out var p), $"Ecs.TryGet<Ecs.PickupItem>(dropped wood logs {drop})");
            uint id = p.itemId;
            Check(id == WoodLogs && p.pickupAmount == 5 && p.rarity == Ecs.ItemRarity.Common,
                $"the dropped pickup reads itemId {id}, pickupAmount {p.pickupAmount}, rarity {p.rarity} (spawned {WoodLogs} x5, Common)");
            var raw = World.ReadBytes(drop, dynamic ? "DynamicRuntimePickupItem" : "PickupItem");
            Check(raw is { Length: >= 4 } && BinaryPrimitives.ReadUInt32LittleEndian(raw) == id, $"the same item id as the raw component bytes ({Hex(raw)})");
            Check(Ecs.Has<Ecs.PickupItem>(drop) && Ecs.All<Ecs.PickupItem>().Contains(drop), "Ecs.Has and Ecs.All find the dropped pickup");

            var wait = Stopwatch.StartNew();
            while (Content.GameDataAvailable && !Content.Ready && wait.Elapsed.TotalSeconds < 120) await Context.Scheduler.NextTick();
            var content = Content.GameDataAvailable && Content.Ready;
            Info($"kiln.gamedata {(content ? "ready" : "NOT ready: template values not compared")}");
            foreach (var e in spawned.Skip(1))
            {
                var info = Spawn.Inspect(e);
                if (!Check(Ecs.TryGet<Ecs.PickupItem>(e, out var q), $"Ecs.TryGet<Ecs.PickupItem>({info?.TemplateName} {e})")) continue;
                uint qid = q.itemId;
                var own = World.ReadBytes(e, dynamic ? "DynamicRuntimePickupItem" : "PickupItem");
                var item = Items.Available ? Items.Get(new ItemId(qid)) : null;
                Info($"{info?.TemplateName} {e}: itemId {qid} ({item?.Name ?? "?"}), pickupAmount {q.pickupAmount}, rarity {q.rarity}; own bytes {Hex(own)}");
                Check(qid != 0 && q.pickupAmount >= 1, $"{info?.TemplateName}: a nonzero item ({qid}) and amount ({q.pickupAmount})");
                if (Items.Available) Check(item is not null, $"{info?.TemplateName}: item {qid} is in the item catalog ({item?.Name})");
                if (content && dynamic && info?.Template is { } tg && Content.Templates.Get(tg) is { } tpl)
                {
                    try
                    {
                        // the paths of server 27054986's templates (the analyzer checks literals against the SDK's game data)
                        var want = (uint)tpl.GetNumber(string.Join('.', "RuntimePickupItem", "data", "itemId", "value"));
                        var amount = (int)tpl.GetNumber(string.Join('.', "RuntimePickupItem", "data", "pickupAmount"));
                        var ownZero = own is { Length: >= 4 } && BinaryPrimitives.ReadUInt32LittleEndian(own) == 0;
                        Check(qid == want && q.pickupAmount == amount,
                            $"{info.TemplateName}: the template's RuntimePickupItem (kiln.gamedata: itemId {want}, pickupAmount {amount}); " +
                            $"its own DynamicRuntimePickupItem holds item {(ownZero ? "0: the alias fell back to the template" : "its own")}");
                    }
                    catch (Exception x) { Info($"{info.TemplateName}: the template's values could not be read from kiln.gamedata ({x.GetType().Name}: {x.Message})"); }
                }
            }
        }
        finally
        {
            foreach (var e in spawned) Spawn.Destroy(e);
        }
    }

    private static string Name<T>() where T : unmanaged, IGameComponent<T> => T.Name;
    private static string Hex(byte[]? b) => b is null ? "-" : Convert.ToHexStringLower(b);

    private bool Check(bool ok, string what)
    {
        if (ok) { _pass++; Log.Info($"typed-compat-test: PASS {what}"); }
        else { _fail++; Log.Error($"typed-compat-test: FAIL {what}"); }
        return ok;
    }

    private void Fail(string s) { _fail++; Log.Error($"typed-compat-test: FAIL {s}"); }
    private void Info(string s) => Log.Info($"typed-compat-test: INFO {s}");
}
