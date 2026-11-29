// SPDX-License-Identifier: MIT
// Lab test of Living Legends' Kiln asks (0.2.0-dev.31.33, mod API 0.2.30), for a lab server with no player:
//   S  a station cycle the game starts by itself (a filled, not stopped charcoal kiln) and stops by itself (out of logs):
//      StationStateChangedEvent -> Running and Running -> another state, ByMod null;
//   B  ApplyBuff by the game's buff id (Rested 0xcdbe9c80, then a frost slow by id) on a spawned creature: in BuffsOf;
//   R  a survivor's bed radius: a bed 86 m from home is refused, SetRanges(bed: 120) takes it, the game's bed upkeep keeps
//      it, ResetRanges gives the template's radius back (and the upkeep frees it);
//   M  the biome map: its extent, the biome at the base and at the altar, and the whole map written to the mod's data
//      folder (biome-map.bin) to look at;
//   N  notices with no client: the row, NotInGame for an entity that is no player, ShowAll reaches nobody;
//   H  a hold on the summoned survivor: CanHold, IsHeld, Release (no player: the villager stays in Start, so only that),
//      and a hold 200 m from home widening his bed radius over a SetRanges, back to the mod's after the release.
// Output: "ll-api-test: PASS <what>" / "FAIL <what>: <why>" in kiln/logs/kiln.log, then "ll-api-test done: N PASS, M FAIL".
using System.Diagnostics;
using Kiln;

namespace LlApiTest;

public sealed class LlApiTestMod : Mod
{
    private const uint Rested = 0xcdbe9c80;
    private int _pass, _fail;
    private bool _running;
    private readonly List<StationStateChangedEvent> _states = new();
    private readonly List<SurvivorAssignmentChangedEvent> _beds = new();
    private EntityId _kiln;
    private readonly List<EntityId> _placed = new();
    private static readonly BuildOptions InBases = new() { Flags = BuildFlags.InBases };

    private void Info(string s) => Log.Info($"ll-api-test: INFO {s}");
    private bool Check(bool ok, string what, string why = "")
    {
        if (ok) { _pass++; Log.Info($"ll-api-test: PASS {what}"); }
        else { _fail++; Log.Error($"ll-api-test: FAIL {what}: {why}"); }
        return ok;
    }

    public override void OnLoad()
    {
        Events.On<StationStateChangedEvent>(e => { if (e.Station == _kiln) { _states.Add(e); Info($"station event: {e}"); } });
        Events.On<SurvivorAssignmentChangedEvent>(e => { lock (_beds) _beds.Add(e); Info($"bed event: {e}"); });
        Context.Tick.Pre += OnPre;
    }

    private void OnPre(in TickInfo tick)
    {
        if (_running || !Lifecycle.IsServerRunning || tick.Step < Lifecycle.StartedAtStep + 100) return;
        _running = true;
        _ = Run();
    }

    private async Task Steps(int n)
    {
        for (var i = 0; i < n; i++) await Context.Scheduler.NextTick();
    }

    private async Task<bool> Until(Func<bool> cond, double seconds)
    {
        var sw = Stopwatch.StartNew();
        while (!cond())
        {
            if (sw.Elapsed.TotalSeconds > seconds) return false;
            await Steps(1);
        }
        return true;
    }

    private async Task Run()
    {
        var sw = Stopwatch.StartNew();
        while (!(Spawn.WorldRunning && Build.Available && Stations.Available && Knowledge.Status is { Applying: true, Npcs: > 0 })
               && sw.Elapsed.TotalSeconds < 240) await Steps(1);
        await Steps(150);
        // a lab script may run one part only: its name's start in the mod's data folder, only.txt
        var onlyFile = Path.Combine(Context.DataDirectory, "only.txt");
        var only = File.Exists(onlyFile) ? File.ReadAllText(onlyFile).Trim() : null;
        foreach (var (name, part) in new (string, Func<Task>)[] { ("biome map", Map), ("notices", NoticesNoClient), ("buff by id", BuffById),
                     ("station cycle", StationCycle), ("bed radius and holds", BedRadius) })
        {
            if (only is { Length: > 0 } && !name.StartsWith(only, StringComparison.Ordinal)) continue;
            try { await part(); }
            catch (Exception e) { Check(false, $"{name}: no exception", e.ToString()); }
        }
        foreach (var e in _placed)
            try { if (World.Exists(e)) { if (Stations.IsStation(e) || Build.Available) Build.RemoveProp(e, InBases); } }
            catch (Exception x) { Info($"remove {e}: {x.Message}"); }
        await Steps(3);
        Log.Info($"ll-api-test done: {_pass} PASS, {_fail} FAIL");
    }

    private WorldPosition BaseSpot()
    {
        var b = Bases.All.FirstOrDefault();
        if (b is not null && b.Altars.Count > 0 && World.Position(b.Altars[0].Entity) is { } altar) return new WorldPosition(altar.X + 4, altar.Y, altar.Z + 3);
        return new WorldPosition(3800, 835, 1500);
    }

    // ---- M: the biome map
    private Task Map()
    {
        try
        {
            var raw = Assets.ReadResource(new AssetKey(new Guid("509feadb-4c60-425f-9c7c-deeefd9b6920"), 0x6287e034u));
            if (raw is not null)
            {
                Directory.CreateDirectory(Context.DataDirectory);
                var dump = Path.Combine(Context.DataDirectory, "biome-map.bin");
                File.WriteAllBytes(dump, raw);
                Info($"biome map resource: {raw.Length} bytes, head {Convert.ToHexString(raw.AsSpan(0, Math.Min(64, raw.Length)))}, written to {dump}");
            }
            else Info("biome map resource: not there");
        }
        catch (Exception e) { Info($"biome map resource not read: {e.Message}"); }
        Check(Biomes.Available, $"Biomes.Available ({Capabilities.Why(Biomes.Capability)})");
        if (Biomes.Extent is not { } x) return Task.CompletedTask;
        Info($"biome map: corner ({x.MinX}, {x.MinZ}), {x.Columns} x {x.Rows} cells of {x.CellSize} m");
        Check(x.Columns == 1280 && x.Rows == 1280 && x.CellSize == 8, $"the map is 1280 x 1280 cells of 8 m: {x}");
        var spot = BaseSpot();
        var here = Biomes.At(spot);
        Info($"biome at the lab base {spot}: {here}; at (3800, 1500): {Biomes.At(new WorldPosition(3800, 835, 1500))}");
        // the transposed reading, for the comparison in docs/re: the same point with X and Z swapped
        Info($"transposed (Z as X) at the lab base: {Biomes.At(new WorldPosition(spot.Z, 0, spot.X))}");
        Check(here is not null, $"the lab base lies on the map: {here}");
        foreach (var (px, pz) in new[] { (1000.0, 1000.0), (5000.0, 5000.0), (9000.0, 2000.0), (2000.0, 9000.0), (9000.0, 9000.0) })
            Info($"biome at ({px}, {pz}): {Biomes.At(new WorldPosition(px, 0, pz))}");
        return Task.CompletedTask;
    }

    // ---- N: notices with no client
    private Task NoticesNoClient()
    {
        Check(Capabilities.Is(Notices.Capability), $"{Notices.Capability} is available ({Capabilities.Why(Notices.Capability)})");
        var r = Notices.Show(new EntityId(9), "hello");
        Check(!r.Ok && r.Reason!.StartsWith("NotInGame"), $"a notice to an entity that is no player: {r}");
        Check(Notices.ShowAll("hello everyone") == 0, "ShowAll with no player in the world reaches nobody");
        Check(!Notices.CanShow(new EntityId(9)), "CanShow of no player is false");
        try
        {
            Notices.Show(new EntityId(9), "");
            Check(false, "an empty notice throws", "no exception");
        }
        catch (ArgumentException) { Check(true, "an empty notice throws ArgumentException"); }
        return Task.CompletedTask;
    }

    // ---- B: ApplyBuff by id
    private async Task BuffById()
    {
        var spot = BaseSpot();
        var target = await Spawn.Entity("Enemy_Vukah_Melee", new WorldPosition(spot.X + 30, spot.Y, spot.Z + 30));
        _placedSpawns.Add(target);
        await Steps(10);
        Info($"buffs of the Vukah before: {string.Join(", ", Abilities.BuffsOf(target).Select(b => $"0x{b.Id:x8} {b.Slot}"))}");
        var impact = await Abilities.ApplyBuffById(target, Rested, TimeSpan.FromSeconds(60));
        await Steps(6);
        var after = Abilities.BuffsOf(target);
        Info($"ApplyBuffById(Rested): impact {impact}; buffs now {string.Join(", ", after.Select(b => $"0x{b.Id:x8} {b.Slot} {b.Remaining}"))}");
        Check(!impact.IsNone, $"ApplyBuffById ran the game's applyBuff (impact {impact})");
        Check(after.Any(b => b.Is(Rested)), "the Vukah has Rested (0xcdbe9c80) by its id");
        var removed = await Abilities.RemoveBuff(target, Rested);
        Check(removed.Ok, $"RemoveBuff by id takes it off again: {removed}");
        try { Spawn.Destroy(target); } catch (Exception) { }
    }

    private readonly List<EntityId> _placedSpawns = new();

    // ---- S: a station cycle the game starts and stops
    private async Task StationCycle()
    {
        var at = BaseSpot();
        var magic = Place("Prop_Decoration_T1_Storage_24_Magic", new WorldPosition(at.X, at.Y, at.Z + 4));
        _kiln = Place("T1_Charcoal_Kiln_Factory", new WorldPosition(at.X + 3, at.Y, at.Z + 4));
        await Steps(40);
        if (!Check(!_kiln.IsNone && !magic.IsNone, "a kiln and a Magic chest placed in the lab base")) return;
        var charcoal = new ItemId(Content.Items.Get("Material_T1_Charcoal")!.Id);
        var logs = new ItemId(Content.Items.Get("Material_T1_Wood_Logs")!.Id);
        var recipe = Stations.RecipesOf(_kiln).Select(Stations.Recipe).FirstOrDefault(r => r is not null && r.Outputs.Any(o => o.Item == charcoal));
        if (!Check(recipe is not null, $"the kiln makes charcoal: {recipe}")) return;
        var sel = await Stations.Select(_kiln, recipe!.Id, keepStopped: false, allowLocked: true);
        var per = Stations.ResolveInputs(recipe.Id).FirstOrDefault(i => i.Item == logs).Count;
        foreach (var i in Stations.ResolveInputs(recipe.Id)) await Items.Give(magic, i.Item, i.Count);  // exactly one craft
        await Steps(10);
        lock (_states) _states.Clear();
        Info($"select {sel}; one craft ({per} logs) in the Magic chest; recipe {recipe.Duration.TotalSeconds} s");
        var fill = await Stations.Fill(_kiln, new FillOptions { Crafts = 1 });
        Info($"fill {fill}");
        var started = await Until(() => _states.Any(e => e.After == StationState.Running && e.Before != StationState.Running), 30);
        Check(started, $"StationStateChangedEvent: the cycle started (-> Running) ({string.Join("; ", _states)})");
        var start = _states.FirstOrDefault(e => e.After == StationState.Running);
        Check(start is not null && start.ByMod is null && start.Player is null, $"the start is the game's own: ByMod {start?.ByMod}, Player {start?.Player}");
        var stopped = await Until(() => _states.Any(e => e.Before == StationState.Running && e.After != StationState.Running),
            Math.Max(60, recipe.Duration.TotalSeconds * 3 + 20));
        var stop = _states.LastOrDefault(e => e.Before == StationState.Running);
        Check(stopped, $"StationStateChangedEvent: the cycle stopped (Running -> {stop?.After}) ({string.Join("; ", _states)})");
        Check(stop is not null && stop.ByMod is null, $"the stop is the game's own (out of logs): {stop}");
        Info($"kiln now: {Stations.Read(_kiln)}");
    }

    private EntityId Place(string template, WorldPosition at)
    {
        try
        {
            var e = Build.PlaceProp(template, at, null, 0, InBases);
            if (!e.IsNone) _placed.Add(e);
            return e;
        }
        catch (Exception x)
        {
            Info($"place {template}: {x.Message}");
            return EntityId.None;
        }
    }

    private static string R(SurvivorResult r) => $"{r.Completion} ok={r.Ok} reason={r.Reason ?? "-"} bed {r.Before.Bed}->{r.After.Bed}";

    // ---- R and H: a survivor's bed radius, and a hold on it
    private async Task BedRadius()
    {
        var a = Survivors.List().FirstOrDefault(s => !s.Unlocked && s.SummonTool.Value != 0 && s.Entity.IsNone && s.Id.Value == 0x672da6c9)
                ?? Survivors.List().FirstOrDefault(s => !s.Unlocked && s.SummonTool.Value != 0 && s.Entity.IsNone);
        if (!Check(a is not null, "a locked survivor to summon")) return;
        var altarAt = new WorldPosition(3800, 835, 1500);
        var altar = await Spawn.Entity("Home_Base_FlameAltar", altarAt);
        _placedSpawns.Add(altar);
        Guid? baseId = null;
        for (var i = 0; i < 100 && baseId is null; i++)
        {
            await Steps(5);
            baseId = Survivors.BaseAt(new WorldPosition(3802, 835, 1500));
        }
        if (!Check(baseId is not null, "a base for the survivor")) return;
        var home = new WorldPosition(3802, 835, 1500);
        var sum = await Survivors.Summon(a!.Id, baseId!.Value, home, 0);
        if (!Check(sum.Ok && !sum.After.Entity.IsNone, $"summon: {R(sum)}")) return;
        await Steps(20);
        var v = Villagers.Of(sum.After.Entity);
        if (!Check(v is not null, "the survivor is a villager")) return;
        var before = v!.Ranges;
        Info($"ranges before: {before}");
        Check(before is { Bed: > 0, Work: > 0 }, $"Villager.Ranges reads the template: {before}");
        var far = await Spawn.Entity("Prop_Furniture_Comfort3_T1_Bed", new WorldPosition(3806, 835, 1590));
        _placedSpawns.Add(far);
        await Steps(5);
        var refused = await Survivors.AssignBed(a.Id, far, SurvivorAssignmentOptions.Trusted);
        Check(!refused.Ok && refused.Reason!.StartsWith("BedOutOfHomeRange"), $"a bed 86 m away with the template's radius: {R(refused)}");
        v.SetRanges(bed: 120, work: 20);
        await Steps(2);
        Check(v.Ranges is { Bed: 120, Work: 20 }, $"SetRanges: Ranges reads 120 / 20: {v.Ranges}");
        var taken = await Survivors.AssignBed(a.Id, far, SurvivorAssignmentOptions.Trusted);
        Check(taken.Ok && taken.After.Bed == far, $"the same bed with a bed radius of 120 m: {R(taken)}");
        lock (_beds) _beds.Clear();
        await Steps(400);
        lock (_beds)
            Check(!_beds.Any(e => !e.ByKiln && e.OldBed == far) && Survivors.Find(a.Id)?.Bed == far,
                $"the game's bed upkeep keeps the far bed for 400 steps ({string.Join("; ", _beds)})");
        // H: a hold, with no player near (the villager stays in Start: only the managed side and the native hold show)
        Info($"villagers.hold: {Villagers.CanHold} ({Capabilities.Why(Villagers.HoldCapability)})");
        if (Check(Villagers.CanHold, "villagers.hold is on"))
        {
            v.HoldAt(new WorldPosition(3804, 835, 1502), TimeSpan.FromSeconds(30));
            Check(v.IsHeld, "HoldAt: IsHeld");
            await Steps(30);
            v.Release();
            Check(!v.IsHeld, "Release ends it");
            // review: a spot 200 m from home widens the game's leash for him alone while the hold lasts (Kiln's own layer
            // on his private ActiveNpcState copy), and stays on top of a SetRanges written meanwhile
            v.HoldAt(new WorldPosition(3802, 835, 1700), TimeSpan.FromSeconds(30));
            await Steps(2);
            Check(v.Ranges is { Bed: >= 256.0 }, $"HoldAt 200 m from home widens his bed radius: {v.Ranges}");
            v.SetRanges(bed: 100);
            await Steps(2);
            Check(v.Ranges is { Bed: >= 256.0 }, $"a SetRanges during the hold leaves Kiln's wider layer on top: {v.Ranges}");
            v.Release();
            await Steps(2);
            Check(v.Ranges is { Bed: 100.0 }, $"Release: the mod's own 100 m again: {v.Ranges}");
            v.SetRanges(bed: 120);
            v.Follow(far);
            Check(v.IsHeld && v.IsFollowing, "a Follow holds the villager too");
            v.Release();
            Check(!v.IsHeld && !v.IsFollowing, "Release ends a Follow");
        }
        v.ResetRanges();
        await Steps(2);
        Check(v.Ranges == before, $"ResetRanges: the template's ranges again: {v.Ranges}");
        var freed = false;
        for (var i = 0; i < 600 && !freed; i++)
        {
            await Steps(1);
            lock (_beds) freed = _beds.Any(e => !e.ByKiln && e.OldBed == far);
        }
        Info($"after the reset the game's upkeep {(freed ? "freed" : "kept")} the far bed ({string.Join("; ", _beds)})");
        Check(freed || Survivors.Find(a.Id)?.Bed != far, "with the template's radius again, the game frees the far bed", "it kept it for 600 steps");
        try { await Survivors.UnassignBed(a.Id, SurvivorAssignmentOptions.Trusted); } catch (Exception) { }
        foreach (var e in _placedSpawns) try { Spawn.Destroy(e); } catch (Exception) { }
        try { Spawn.Destroy(sum.After.Entity); } catch (Exception) { }
    }
}
