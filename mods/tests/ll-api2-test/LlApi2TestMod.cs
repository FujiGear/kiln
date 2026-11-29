// SPDX-License-Identifier: MIT
// Lab test of Living Legends' Sidekicks asks (0.2.0-dev.31.33, lane ll-api2), for a lab server with no player:
//   F  Survivors.FindBedAt: a bed placed by its survivor's home found again by its place (and a step off it); the altar's
//      place and an empty place give null;
//   H  Villager.SetHome: villagers.home is on (kiln.creatures declared its tracked writes); a home 12 m away is written
//      (Written, then Unchanged), Villager.Home and Survivors.Find(id).Home read it, the villager has not moved, and the
//      game's bed upkeep keeps his bed; a home 90 m from the bed makes the game drop the bed (it goes by the new home);
//      the home back and the bed reassigned; (0, 0, 0) is refused;
//   P  Players.JoinedOrPresent with nobody in game raises nothing.
// Output: "ll-api2-test: PASS <what>" / "FAIL <what>: <why>" in kiln/logs/kiln.log, then "ll-api2-test done: N PASS, M FAIL".
using System.Diagnostics;
using Kiln;

namespace LlApi2Test;

public sealed class LlApi2TestMod : Mod
{
    private int _pass, _fail, _arrived;
    private bool _running;
    private readonly List<SurvivorAssignmentChangedEvent> _beds = new();
    private readonly List<EntityId> _placed = new();

    private void Info(string s) => Log.Info($"ll-api2-test: INFO {s}");
    private bool Check(bool ok, string what, string why = "")
    {
        if (ok) { _pass++; Log.Info($"ll-api2-test: PASS {what}"); }
        else { _fail++; Log.Error($"ll-api2-test: FAIL {what}: {why}"); }
        return ok;
    }

    public override void OnLoad()
    {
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

    private static string R(SurvivorResult r) => $"{r.Completion} ok={r.Ok} reason={r.Reason ?? "-"} bed {r.Before.Bed}->{r.After.Bed}";
    private static double D(WorldPosition? a, WorldPosition b) => a is { } x ? x.DistanceTo(b) : double.PositiveInfinity;

    private async Task Run()
    {
        var sw = Stopwatch.StartNew();
        while (!(Spawn.WorldRunning && Knowledge.Status is { Applying: true, Npcs: > 0 }) && sw.Elapsed.TotalSeconds < 240) await Steps(1);
        await Steps(150);
        try { await Part(); }
        catch (Exception e) { Check(false, "no exception", e.ToString()); }
        foreach (var e in _placed) try { Spawn.Destroy(e); } catch (Exception) { }
        await Steps(3);
        Log.Info($"ll-api2-test done: {_pass} PASS, {_fail} FAIL");
    }

    private async Task Part()
    {
        // P: nobody is in game, so the pass raises nothing
        Players.JoinedOrPresent += _ => _arrived++;
        await Steps(5);
        Check(_arrived == Players.All.Count, $"JoinedOrPresent passes over the {Players.All.Count} player(s) in game: {_arrived}");

        var a = Survivors.List().FirstOrDefault(s => !s.Unlocked && s.SummonTool.Value != 0 && s.Entity.IsNone && s.Id.Value == 0x672da6c9)
                ?? Survivors.List().FirstOrDefault(s => !s.Unlocked && s.SummonTool.Value != 0 && s.Entity.IsNone);
        if (!Check(a is not null, "a locked survivor to summon")) return;
        var altarAt = new WorldPosition(3800, 835, 1500);
        var altar = await Spawn.Entity("Home_Base_FlameAltar", altarAt);
        _placed.Add(altar);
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
        _placed.Add(sum.After.Entity);
        await Steps(20);
        var v = Villagers.Of(sum.After.Entity);
        if (!Check(v is not null, "the survivor is a villager")) return;
        var bed = await Spawn.Entity("Prop_Furniture_Comfort3_T1_Bed", new WorldPosition(3806, 835, 1503));
        _placed.Add(bed);
        await Steps(5);
        var given = await Survivors.AssignBed(a.Id, bed, SurvivorAssignmentOptions.Trusted);
        if (!Check(given.Ok && given.After.Bed == bed, $"a bed by his home: {R(given)}")) return;

        // F
        if (!Check(World.TryGetPosition(bed, out var bedAt), "the bed's place")) return;
        Check(Survivors.FindBedAt(bedAt) == bed, $"FindBedAt(the bed's place {bedAt}) is the bed: {Survivors.FindBedAt(bedAt)}");
        var near = new WorldPosition(bedAt.X + 0.2, bedAt.Y, bedAt.Z);
        Check(Survivors.FindBedAt(near) == bed, $"FindBedAt 0.2 m off is the bed: {Survivors.FindBedAt(near)}");
        if (World.TryGetPosition(altar, out var altarPos))
            Check(Survivors.FindBedAt(altarPos) is null, $"FindBedAt(the altar's place) is null: {Survivors.FindBedAt(altarPos)}");
        var empty = new WorldPosition(home.X, home.Y, home.Z + 40);
        Check(Survivors.FindBedAt(empty) is null, $"FindBedAt(an empty place) is null: {Survivors.FindBedAt(empty)}");

        // H
        Info($"villagers.home: {Villagers.CanSetHome} ({Capabilities.Why(Villagers.HomeCapability)})");
        if (!Check(Villagers.CanSetHome, "villagers.home is on")) return;
        var was = v!.Home;
        Info($"home before: {was}, survivor's {Survivors.Find(a.Id)?.Home}, at {v.Position}");
        Check(D(was, home) < 1, $"Villager.Home reads the summoned home: {was}");
        var stood = v.Position!.Value;
        var near12 = new WorldPosition(home.X, home.Y, home.Z + 12);
        var w = await v.SetHome(near12);
        Check(w.Ok && w.Status == WorldWriteStatus.Written, $"SetHome 12 m away: {w}");
        await Steps(3);
        Check(D(v.Home, near12) < 0.05, $"Villager.Home reads it: {v.Home}");
        Check(D(Survivors.Find(a.Id)?.Home, near12) < 0.05, $"Survivors.Find(id).Home reads it: {Survivors.Find(a.Id)?.Home}");
        Check(D(v.Position, stood) < 0.5, $"he has not moved: {v.Position} (was {stood})");
        var again = await v.SetHome(near12);
        Check(again.Ok && again.Status == WorldWriteStatus.Unchanged, $"SetHome to the same home: {again}");
        lock (_beds) _beds.Clear();
        await Steps(300);
        lock (_beds)
            Check(!_beds.Any(e => e.OldBed == bed) && Survivors.Find(a.Id)?.Bed == bed, $"the game keeps his bed 300 steps ({string.Join("; ", _beds)})");
        // a home 90 m from his bed: the game's bed upkeep goes by the new home and drops the bed (bed radius 50 m)
        var far = new WorldPosition(home.X, home.Y, home.Z + 90);
        var wf = await v.SetHome(far);
        Check(wf.Ok, $"SetHome 90 m away: {wf}");
        var dropped = false;
        for (var i = 0; i < 600 && !dropped; i++)
        {
            await Steps(1);
            lock (_beds) dropped = _beds.Any(e => !e.ByKiln && e.OldBed == bed);
        }
        Check(dropped, "the game's bed upkeep drops a bed 90 m from the new home", $"kept for 600 steps ({string.Join("; ", _beds)})");
        Check(D(v.Position, stood) < 0.5, $"still where he stood: {v.Position}");
        Check(D(Survivors.Find(a.Id)?.Home, far) < 0.05, $"the survivor's home is the new one: {Survivors.Find(a.Id)?.Home}");
        var back = await v.SetHome(home);
        Check(back.Ok, $"SetHome back: {back}");
        await Steps(3);
        var regiven = await Survivors.AssignBed(a.Id, bed, SurvivorAssignmentOptions.Trusted);
        Check(regiven.Ok && regiven.After.Bed == bed, $"the bed again by the home put back: {R(regiven)}");
        try
        {
            await v.SetHome(new WorldPosition(0, 0, 0));
            Check(false, "SetHome(0, 0, 0) is refused", "it was taken");
        }
        catch (ArgumentException) { Check(true, "SetHome(0, 0, 0) is refused"); }
        try { await Survivors.UnassignBed(a.Id, SurvivorAssignmentOptions.Trusted); } catch (Exception) { }
    }
}
