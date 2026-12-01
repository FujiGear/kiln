// SPDX-License-Identifier: MIT
// Lab test of saved worlds across storage.craftingStock changes (dev.32 review of registry-r3c, owner 11-27: the game's own
// Magic chests may be taken out of crafting stock; the world must load and every chest keep its items). Four starts of one
// dedicated server with no player, on a lab save with a base; the lab script puts sections/phase-b.json into the deployed
// mod's content/ for start B only:
//   A (no section): places a Tier 1 Magic chest and an ordinary chest in the base, gives both items, sets the Magic chest's
//     own deposit switch (DynamicInventoryCraftingStock: override set, off), records every Magic chest of the world with
//     what it holds; the stop (SIGINT) saves.
//   A2 (no section, the control): a plain restart keeps both chests, their items and the Magic chest's own switch.
//   B (the five Magic chests out of crafting stock, the ordinary T1 chest in, no areaDeposit edit): the world loaded with
//     both chests and every recorded Magic chest at its place holding what it held; the stock lists follow the section; the
//     ordinary chest takes no area deposits until a mod says so; whether a chest made crafting stock, saved or placed now,
//     has the per-chest deposit switch, and that a player's switch set on does not give it deposits (the game's rule: the
//     switch only turns them off; 0.2.0-dev.32.3). The stop saves this world.
//   C (no section again): every chest still holds what it held, the stock lists are the game's again, and what became of
//     the per-chest switches. Removes what it placed.
// "storage-saves-test: PASS/FAIL/INFO ..." and "storage-saves-test: SUMMARY <phase> <pass> passed, <fail> failed" in kiln.log.
using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Nodes;
using Kiln;

namespace StorageSavesTest;

public sealed class StorageSavesTestMod : Mod
{
    private const string Dyn = "DynamicInventoryCraftingStock";
    private static readonly Guid Chest = Guid.Parse("65baa890-022a-454b-9cb7-b92cb8c06cd4");   // Prop_Decoration_T1_Storage_24
    private static readonly Guid Magic1 = Guid.Parse("955ba32f-08ea-414d-bd98-ac75990aef04");  // Prop_Decoration_T1_Storage_24_Magic
    private static readonly Guid[] Magics =
    {
        Magic1,
        Guid.Parse("35258d2b-393e-4d04-9392-bd990be5ae61"),  // T2_Storage_32_Magic
        Guid.Parse("439225f1-191d-415c-a335-013419b202e7"),  // T3_Storage_40_Magic
        Guid.Parse("bc9da485-1665-46fa-aa45-c40911719925"),  // T4_Storage_56_Magic
        Guid.Parse("bc834cbd-58f1-494a-97fb-0dc0248eb738"),  // T6_Storage_72_Magic
    };
    private const string ChestName = "Prop_Decoration_T1_Storage_24", Magic1Name = "Prop_Decoration_T1_Storage_24_Magic";
    private const string Logs = "Material_T1_Wood_Logs", Charcoal = "Material_T1_Charcoal";
    private static readonly BuildOptions InBases = new() { Flags = BuildFlags.InBases };
    private readonly List<EntityId> _remove = new();
    private int _pass, _fail;
    private string _phase = "?";

    public override void OnLoad()
    {
        if (Mods.Side != ModSide.Server) return;
        _ = Run();
    }

    private bool Check(bool ok, string what)
    {
        if (ok) { _pass++; Log.Info($"storage-saves-test: PASS {what}"); }
        else { _fail++; Log.Warn($"storage-saves-test: FAIL {what}"); }
        return ok;
    }
    private void Info(string what) => Log.Info($"storage-saves-test: INFO {what}");

    private async Task Steps(int n)
    {
        for (var i = 0; i < n; i++) await Context.Scheduler.NextTick();
    }

    private async Task Seconds(double s)
    {
        var sw = Stopwatch.StartNew();
        while (sw.Elapsed.TotalSeconds < s) await Context.Scheduler.NextTick();
    }

    private static ItemId Id(string item) => new(Content.Items.Get(item)?.Id ?? throw new InvalidOperationException($"no item {item}"));
    private static int Count(EntityId e, string item) => Items.Read(e)?.Count(Id(item)) ?? -1;
    private static int Total(EntityId e) => Items.Read(e)?.Slots.Sum(s => s.Count) ?? -1;
    private static string Hex(EntityId e) => World.ReadBytes(e, Dyn) is { } x ? Convert.ToHexString(x) : "none";
    private static JsonObject Pos(WorldPosition p) => new() { ["x"] = p.X, ["y"] = p.Y, ["z"] = p.Z };
    private static WorldPosition PosOf(JsonNode n) => new((double)n["x"]!, (double)n["y"]!, (double)n["z"]!);

    private static List<string> ComponentsOf(Guid template)
    {
        var t = ReflectedResources.Get(template, "keen::ecs::TemplateResource");
        if (t is not { Exists: true }) return new List<string>();
        return Enumerable.Range(0, t.Count("components")).Select(i => t.VariantType($"components[{i}]")?.Name ?? "?")
            .Select(x => x[(x.LastIndexOf(':') + 1)..]).ToList();
    }

    private static object? AreaDepositOf(Guid template)
    {
        var t = ReflectedResources.Get(template, "keen::ecs::TemplateResource");
        var types = ComponentsOf(template);
        var at = types.IndexOf("InventoryCraftingStock");
        return t is { Exists: true } && at >= 0 ? t[$"components[{at}].canReceiveAreaDeposit"] : null;
    }

    /// <summary>The entity of a template at a recorded place (a placed chest does not move; the lab save's Magic chests stand 0.8 m
    /// apart, so the radius is smaller than that), or none.</summary>
    private static EntityId At(Guid template, WorldPosition p)
    {
        var found = Spawn.Find(template, p, 0.3, 4);
        return found.Count == 1 ? found[0] : EntityId.None;
    }

    private static IReadOnlyList<EntityId> StockOf(EntityId e, bool deposit = false) =>
        Bases.Of(e) is { } b ? Bases.Storage(b.Id, deposit) : Array.Empty<EntityId>();

    /// <summary>Every Magic chest of the world with its place and what it holds.</summary>
    private static JsonArray AllMagic()
    {
        var a = new JsonArray();
        foreach (var g in Magics)
            foreach (var e in Spawn.Find(g, null, 0, 256))
                if (World.Position(e) is { } p)
                    a.Add(new JsonObject { ["template"] = g.ToString(), ["pos"] = Pos(p), ["total"] = Total(e), ["dyn"] = Hex(e) });
        return a;
    }

    private async Task<EntityId> Place(string template, WorldPosition at)
    {
        EntityId e;
        try { e = Build.PlaceProp(template, at, null, 0, InBases); }
        catch (Exception x) { Info($"place {template}: {x.Message}"); return EntityId.None; }
        await Steps(10);
        return e;
    }

    private async Task Run()
    {
        var marker = Path.Combine(Context.DataDirectory, "saves-state.json");
        try
        {
            var sw = Stopwatch.StartNew();
            while (!(Spawn.WorldRunning && Build.Available && Stations.Available) && sw.Elapsed.TotalSeconds < 240) await Context.Scheduler.NextTick();
            await Steps(150);
            Directory.CreateDirectory(Context.DataDirectory);
            var state = File.Exists(marker) ? JsonNode.Parse(File.ReadAllText(marker))!.AsObject() : null;
            _phase = (string?)state?["phase"] switch { null => "A", "A" => "A2", "A2" => "B", "B" => "C", var p => $"after {p}" };
            Info($"start {_phase}");
            switch (_phase)
            {
                case "A": await PhaseA(marker); break;
                case "A2": await PhaseA2(marker, state!); break;
                case "B": await PhaseB(marker, state!); break;
                case "C": await PhaseC(marker, state!); break;
                default: Check(false, $"a start after the test ended ({_phase}): delete {marker}"); break;
            }
        }
        catch (Exception e)
        {
            Check(false, $"the test threw: {e.GetType().Name}: {e.Message}");
        }
        foreach (var e in _remove)
            try { if (World.Exists(e)) Build.RemoveProp(e, InBases); }
            catch (Exception x) { Info($"remove {e}: {x.Message}"); }
        await Steps(3);
        Log.Info($"storage-saves-test: SUMMARY {_phase} {_pass} passed, {_fail} failed");
    }

    private async Task PhaseA(string marker)
    {
        var bases = Bases.All;
        if (!Check(bases.Count > 0, $"the lab world has a base ({bases.Count})")) return;
        var home = bases[0];
        if (!Check(home.Altars.Count > 0 && World.Position(home.Altars[0].Entity) is not null, $"base {home.Id} has an altar")) return;
        var altar = World.Position(home.Altars[0].Entity)!.Value;
        var magicAt = new WorldPosition(altar.X - 4, altar.Y, altar.Z - 3);
        var chestAt = new WorldPosition(altar.X - 6, altar.Y, altar.Z - 3);
        var magic = await Place(Magic1Name, magicAt);
        var chest = await Place(ChestName, chestAt);
        if (!Check(!magic.IsNone && !chest.IsNone, $"a Magic chest ({magic}) and an ordinary chest ({chest}) are placed in the base")) return;
        await Steps(40);  // RebuildBaseStock runs every server frame
        Check(StockOf(magic).Contains(magic) && !StockOf(chest).Contains(chest), "the game's stock lists the Magic chest, not the ordinary one");
        Info($"{Dyn}: the Magic chest {Hex(magic)}, the ordinary chest {Hex(chest)}");
        Check(World.ReadBytes(magic, Dyn) is not null, $"a placed Magic chest has the per-chest deposit switch ({Dyn}: {Hex(magic)})");
        Check(World.ReadBytes(chest, Dyn) is null, $"an ordinary chest has none ({Hex(chest)})");
        Info($"give the Magic chest: {await Items.Give(magic, Logs, 37)}; {await Items.Give(magic, Charcoal, 11)}");
        Info($"give the ordinary chest: {await Items.Give(chest, Logs, 23)}");
        Check(Count(magic, Logs) == 37 && Count(magic, Charcoal) == 11 && Count(chest, Logs) == 23,
              $"both chests hold what they were given ({Count(magic, Logs)} logs + {Count(magic, Charcoal)} charcoal; {Count(chest, Logs)} logs)");
        var set = await World.WriteField(magic, Dyn, "canReceiveAreaDepositOverrideIsSet", true);
        var off = await World.WriteField(magic, Dyn, "canReceiveAreaDepositOverride", false);
        await Steps(5);
        Check(set.Ok && off.Ok && Hex(magic) == "0100", $"the Magic chest's own deposit switch is set off ({set.Status} {off.Status}, {Hex(magic)})");
        Check(!StockOf(magic, deposit: true).Contains(magic) && StockOf(magic).Contains(magic), "...so it takes no area deposits, and stays crafting stock");
        var all = AllMagic();
        Info($"{all.Count} Magic chests in the world: {all.ToJsonString()}");
        File.WriteAllText(marker, new JsonObject
        {
            ["phase"] = "A",
            ["magic"] = Pos(World.Position(magic)!.Value),
            ["chest"] = Pos(World.Position(chest)!.Value),
            ["all"] = all,
        }.ToJsonString());
        await Seconds(35);  // an autosave (every 30 s) holds it too; the stop's own save comes after
        Info("start A done: stop the server (SIGINT saves the world)");
    }

    private void SameChests(JsonObject state, string when)
    {
        var all = state["all"]!.AsArray();
        var kept = 0;
        foreach (var n in all)
        {
            var g = Guid.Parse((string)n!["template"]!);
            var p = PosOf(n["pos"]!);
            var e = At(g, p);
            if (!e.IsNone && Total(e) == (int)n["total"]!) kept++;
            else Info($"{when}: the Magic chest at {p} ({g}): {(e.IsNone ? "not found" : $"holds {Total(e)}, held {(int)n["total"]!}")}");
        }
        Check(all.Count > 0 && kept == all.Count, $"{when}: every Magic chest of the world is at its place holding what it held ({kept} of {all.Count})");
    }

    // the control: a plain restart (no section) keeps the Magic chest, its items and its own deposit switch
    private async Task PhaseA2(string marker, JsonObject state)
    {
        var magic = At(Magic1, PosOf(state["magic"]!));
        var chest = At(Chest, PosOf(state["chest"]!));
        if (!Check(!magic.IsNone && !chest.IsNone, $"control, a plain restart: both chests are at their places ({magic}, {chest})")) return;
        Check(Count(magic, Logs) == 37 && Count(magic, Charcoal) == 11 && Count(chest, Logs) == 23, "control: both kept their items");
        Check(Hex(magic) == "0100", $"control: the Magic chest's own deposit switch is kept across a plain restart ({Hex(magic)})");
        SameChests(state, "control");
        state["phase"] = "A2";
        File.WriteAllText(marker, state.ToJsonString());
        await Seconds(35);
        Info("start A2 done: stop the server (SIGINT saves the world)");
    }

    private async Task PhaseB(string marker, JsonObject state)
    {
        Check(!ComponentsOf(Magic1).Contains("InventoryCraftingStock") && ComponentsOf(Magic1).Contains("InventorySetup"),
              "the section is in: the served Tier 1 Magic chest has no crafting stock component, its inventory stays");
        Check(ComponentsOf(Chest).Contains("InventoryCraftingStock") && AreaDepositOf(Chest) is false,
              $"...and the ordinary chest is crafting stock with area deposit off, as it starts (owner 11-27) ({AreaDepositOf(Chest)})");
        var magic = At(Magic1, PosOf(state["magic"]!));
        var chest = At(Chest, PosOf(state["chest"]!));
        if (!Check(!magic.IsNone && !chest.IsNone, $"the world loaded with both chests at their places ({magic}, {chest})")) return;
        Check(Count(magic, Logs) == 37 && Count(magic, Charcoal) == 11, $"the Magic chest kept its items ({Count(magic, Logs)} logs, {Count(magic, Charcoal)} charcoal)");
        Check(Count(chest, Logs) == 23, $"the ordinary chest kept its items ({Count(chest, Logs)} logs)");
        SameChests(state, "start B");
        await Steps(40);
        Check(!StockOf(magic).Contains(magic), $"the Magic chest is out of the base's crafting stock ({StockOf(magic).Count} containers)");
        Check(StockOf(chest).Contains(chest), "the ordinary chest is in it");
        Check(!StockOf(chest, deposit: true).Contains(chest), "...and takes no area deposits (none until a mod sets storage.areaDeposit)");
        Info($"{Dyn} after the change: the Magic chest {Hex(magic)} (saved 0100), the ordinary chest {Hex(chest)}");
        var fresh = await Place(ChestName, new WorldPosition(PosOf(state["chest"]!).X - 2, PosOf(state["chest"]!).Y, PosOf(state["chest"]!).Z));
        if (!fresh.IsNone) _remove.Add(fresh);
        Info($"{Dyn} of an ordinary chest placed now: {(fresh.IsNone ? "not placed" : Hex(fresh))}");
        Check(World.ReadBytes(chest, Dyn) is not null, $"a saved ordinary chest made crafting stock has the per-chest deposit switch ({Hex(chest)})");
        Check(fresh.IsNone || World.ReadBytes(fresh, Dyn) is not null, $"...and so has one placed now ({(fresh.IsNone ? "-" : Hex(fresh))})");
        if (World.ReadBytes(chest, Dyn) is not null)
        {
            var set = await World.WriteField(chest, Dyn, "canReceiveAreaDepositOverrideIsSet", true);
            var on = await World.WriteField(chest, Dyn, "canReceiveAreaDepositOverride", true);
            await Steps(5);
            // 0.2.0-dev.32.3: the game's area deposit takes from a container only when its template's canReceiveAreaDeposit is
            // true; a player's switch can only turn deposits off (docs/re/stations.md section 16). Kiln follows that rule.
            Check(set.Ok && on.Ok && !StockOf(chest, deposit: true).Contains(chest),
                  $"a player's own deposit switch set on does not turn them on (its template's value is off) ({set.Status} {on.Status}, {Hex(chest)})");
        }
        state["phase"] = "B";
        state["magicDynB"] = Hex(magic);
        state["chestDynB"] = Hex(chest);
        File.WriteAllText(marker, state.ToJsonString());
        await Seconds(35);
        Info("start B done: stop the server (SIGINT saves the world)");
    }

    private async Task PhaseC(string marker, JsonObject state)
    {
        Check(ComponentsOf(Magic1).Contains("InventoryCraftingStock") && !ComponentsOf(Chest).Contains("InventoryCraftingStock"),
              "no section: the served templates are the game's again");
        var magic = At(Magic1, PosOf(state["magic"]!));
        var chest = At(Chest, PosOf(state["chest"]!));
        if (!Check(!magic.IsNone && !chest.IsNone, $"the world saved without the Magic chests' crafting stock loaded with both chests ({magic}, {chest})")) return;
        _remove.Add(magic);
        _remove.Add(chest);
        Check(Count(magic, Logs) == 37 && Count(magic, Charcoal) == 11, $"the Magic chest still holds its items ({Count(magic, Logs)} logs, {Count(magic, Charcoal)} charcoal)");
        Check(Count(chest, Logs) == 23, $"the ordinary chest still holds its items ({Count(chest, Logs)} logs)");
        SameChests(state, "start C");
        await Steps(40);
        Check(StockOf(magic).Contains(magic) && !StockOf(chest).Contains(chest), "the stock lists are the game's again");
        Info($"{Dyn} back: the Magic chest {Hex(magic)} (start A 0100, start B {(string?)state["magicDynB"]}), the ordinary chest {Hex(chest)} (start B {(string?)state["chestDynB"]})");
        Info($"the Magic chest's own deposit switch after the round trip: {(Hex(magic) == "0100" ? "kept (set, off)" : $"not kept ({Hex(magic)})")}; " +
             $"takes area deposits: {StockOf(magic, deposit: true).Contains(magic)}");
        File.Delete(marker);
    }
}
