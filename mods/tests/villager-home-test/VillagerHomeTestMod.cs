// SPDX-License-Identifier: MIT
// Villager home lab test (0.2.0-dev.31.32, Living Legends: a follower lost his bed), for a lab server with no player.
// Run 1 (no state file): a recruited survivor in a spawned base with a bed, then
//   - the cause: the game's Reset (Villager.Teleport, the command Follow's catch-up and Stay() sent before this fix) 120 m
//     away moves the home and the game's bed upkeep drops the bed, seen as a game-origin SurvivorAssignmentChangedEvent;
//     the home back alone does not bring the bed back, AssignBed does (the workaround);
//   - the fix: Follow catches up 120 m away and Stay holds him there, the home and the bed stay, the leash layer is on
//     his private ActiveNpcState copy and goes with StopFollowing;
//   - then a Follow far from home is left running and the world is saved: stop the server (it saves) and start it again.
// Run 2 (state file there): the home and the bed are what they were, the template is the shared one again; then the lab
// world is put back. Output: "villager-home-test: PASS <what>" / "FAIL <what>: <why>" lines in kiln.log, then
// "done: N PASS, M FAIL". No player means the villager stays in state Start: the game's leash and GoTo do not run here,
// the bed upkeep and the engine's teleport do.
using System.Globalization;
using System.Text.Json;
using Kiln;

namespace VillagerHomeTest;

public sealed class VillagerHomeTestMod : Mod
{
    private const string BedRadius = "ActiveNpcState.searchTargetSetup.bedRadius";
    private static readonly WorldPosition AltarAt = new(3800, 835, 1500), Home = new(3806, 835, 1504), BedAt = new(3808, 835, 1504),
        Far = new(3806, 835, 1624);

    private int _pass, _fail;
    private bool _running, _done;
    private ulong _start;
    private readonly List<SurvivorEvent> _events = [];

    private void Pass(string what) { _pass++; Log.Info($"villager-home-test: PASS {what}"); }
    private void Fail(string what, string why) { _fail++; Log.Error($"villager-home-test: FAIL {what}: {why}"); }
    private bool Check(bool ok, string what, string why = "") { if (ok) Pass(what); else Fail(what, why); return ok; }
    private void Note(string s) => Log.Info($"villager-home-test: {s}");
    private string StateFile => Path.Combine(Context.DataDirectory, "run1.json");

    private sealed record Saved(uint Survivor, double HomeX, double HomeY, double HomeZ, double BedX, double BedY, double BedZ,
        double FarX, double FarY, double FarZ, uint Unlock);

    public override void OnLoad()
    {
        Events.On<SurvivorAssignmentChangedEvent>(e =>
        {
            lock (_events) _events.Add(e);
            Note($"event: {e} home {e.After.Home}");
        });
        Context.Tick.Pre += OnPre;
    }

    private void OnPre(in TickInfo tick)
    {
        if (_start == 0) _start = tick.Step;
        var ready = Lifecycle.IsServerRunning && tick.Step >= Lifecycle.StartedAtStep + 50 && Knowledge.Status is { Applying: true, Npcs: > 0 };
        if (_done || _running || !(ready || tick.Step - _start > 12000)) return;
        _running = true;
        _ = (File.Exists(StateFile) ? Run2() : Run1()).ContinueWith(t =>
        {
            if (t.Exception is { } e) Fail("run", e.GetBaseException().ToString());
            Note($"done: {_pass} PASS, {_fail} FAIL");
            _done = true;
        }, TaskScheduler.Current);
    }

    private async Task Steps(int n)
    {
        for (var i = 0; i < n; i++) await Context.Scheduler.NextTick();
    }

    private async Task<bool> Until(Func<bool> ok, int steps)
    {
        for (var i = 0; i < steps; i++)
        {
            if (ok()) return true;
            await Context.Scheduler.NextTick();
        }
        return ok();
    }

    private static double Dist(WorldPosition a, WorldPosition b)
    {
        double dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
        return Math.Sqrt(dx * dx + dy * dy + dz * dz);
    }

    private static string R(SurvivorResult r) =>
        $"{r.Completion} ok={r.Ok} effects={r.Effects} reason={r.Reason ?? "-"} bed {r.Before.Bed}->{r.After.Bed} home {r.After.Home}";

    private string Radius(EntityId e)
    {
        try { return $"{Creatures.Of(e).Ai.Get(BedRadius, out var priv)} ({(priv ? "private copy" : "shared template")})"; }
        catch (Exception x) when (x is ArgumentException or KilnUnavailableException or InvalidOperationException) { return $"unreadable: {x.Message}"; }
    }

    private (double Value, bool Private) RadiusOf(EntityId e)
    {
        var s = Creatures.Of(e).Ai.Get(BedRadius, out var priv);
        return (double.Parse(s, CultureInfo.InvariantCulture), priv);
    }

    private async Task Run1()
    {
        // ---- a survivor at home with a bed
        var a = Survivors.List().Where(s => !s.Unlocked && s.SummonTool.Value != 0 && s.Entity.IsNone)
            .OrderByDescending(s => s.Id.Value == 0x672da6c9).FirstOrDefault();
        if (a is null)
        {
            Fail("a locked lab survivor", "none in this world");
            return;
        }
        var unlock = Knowledge.Npcs.FirstOrDefault(n => n.NpcId == a.Id.Value)?.Unlock.Id ?? 0;
        var rec = await Survivors.RecruitWorld(a.Id);
        if (!Check(rec.Ok, $"recruit {a.DebugName} {a.Id}", R(rec))) return;
        await Spawn.Entity("Home_Base_FlameAltar", AltarAt);
        Guid? baseId = null;
        for (var i = 0; i < 100 && baseId is null; i++)
        {
            await Steps(5);
            baseId = Survivors.BaseAt(Home);
        }
        if (!Check(baseId is not null, "a base around the spawned altar")) return;
        var sum = await Survivors.Summon(a.Id, baseId!.Value, Home);
        if (!Check(sum.Ok && !sum.After.Entity.IsNone, "summon at home", R(sum))) return;
        var npc = sum.After.Entity;
        var bed = await Spawn.Entity("Prop_Furniture_Comfort3_T1_Bed", BedAt);
        await Steps(10);
        var asg = await Survivors.AssignBed(a.Id, bed, SurvivorAssignmentOptions.Trusted);
        if (!Check(asg.Ok && asg.After.Bed == bed, "assign the bed", R(asg))) return;
        var v = Villagers.Of(npc);
        if (!Check(v is not null && v.NpcId == a.Id.Value, "Villagers.Of(the survivor) is a villager with its NpcId")) return;
        Note($"villager {v}, bed radius {Radius(npc)}");
        var r0 = RadiusOf(npc);
        Check(!r0.Private && r0.Value is > 0 and < 1000, $"the bed radius is the shared template's ({r0.Value} m)");

        // ---- the cause: the game's Reset far away moves the home; the bed upkeep drops the bed for good
        lock (_events) _events.Clear();
        v!.Teleport(Far);
        await Until(() => Survivors.Find(a.Id) is { Home: { } h } && Dist(h, Far) < 1, 200);
        var moved = Survivors.Find(a.Id)!;
        Check(moved.Home is { } mh && Dist(mh, Far) < 1, $"Reset 120 m away moves the home ({moved.Home})");
        var dropped = await Until(() => Survivors.Find(a.Id) is { Bed.IsNone: true }, 300);
        Check(dropped && Survivors.BedOccupant(bed) is null, "the game's bed upkeep drops the bed, both ends (the cause)",
            $"bed {Survivors.Find(a.Id)?.Bed}, occupant {Survivors.BedOccupant(bed)}");
        SurvivorAssignmentChangedEvent? ev = null;
        await Until(() => { lock (_events) ev = _events.OfType<SurvivorAssignmentChangedEvent>().FirstOrDefault(e => e.Survivor == a.Id && !e.ByKiln); return ev is not null; }, 200);
        Check(ev is not null && ev.OldBed == bed && ev.NewBed.IsNone, "SurvivorAssignmentChangedEvent: by the game, the bed -> None", ev?.ToString() ?? "no event");
        // walking back: the home comes back, the bed does not
        v.Teleport(Home);
        await Until(() => Survivors.Find(a.Id) is { Home: { } h } && Dist(h, Home) < 1, 200);
        await Steps(150);
        Check(Survivors.Find(a.Id) is { Bed.IsNone: true }, "the home back alone does not bring the bed back");
        var fix = await Survivors.AssignBed(a.Id, bed, SurvivorAssignmentOptions.Trusted);
        Check(fix.Ok && fix.After.Bed == bed, "the workaround: Teleport next to the bed, then AssignBed", R(fix));
        var home = Survivors.Find(a.Id)!.Home!.Value;

        // ---- the fix: Follow catches up 120 m away without moving the home
        var target = await Spawn.Entity("Prop_Furniture_Comfort3_T1_Bed", Far);
        await Steps(10);
        var far = World.Position(target) ?? Far;
        lock (_events) _events.Clear();
        v.Follow(target, 4, 40);
        var caught = await Until(() => World.Position(npc) is { } p && Dist(p, far) < 6, 600);
        Check(caught, $"Follow catches up 120 m away ({World.Position(npc)} vs {far})");
        await Steps(150);  // the bed upkeep runs every step
        var f = Survivors.Find(a.Id)!;
        Check(f.Home is { } fh && Dist(fh, home) < 0.05, $"after the catch-up the home is where it was ({f.Home})");
        Check(f.Bed == bed && Survivors.BedOccupant(bed) == a.Id, "after the catch-up the bed is his, both ends", $"bed {f.Bed}");
        var r1 = RadiusOf(npc);
        Check(r1.Private && r1.Value >= Dist(home, far) + 64, $"the leash is widened in his private copy ({r1.Value} m)");
        Check(v.IsFollowing, "IsFollowing");

        // ---- Stay holds him there, home and bed kept
        v.Stay();
        await Steps(150);
        var st = Survivors.Find(a.Id)!;
        Check(!v.IsFollowing && st.Home is { } sh && Dist(sh, home) < 0.05 && st.Bed == bed, "Stay far away: home and bed kept", $"{st.Home} {st.Bed}");
        Check(World.Position(npc) is { } sp && Dist(sp, far) < 6, "Stay: he is still there");
        Check(RadiusOf(npc).Private, "Stay keeps the widened leash");
        v.StopFollowing();
        await Steps(10);
        var r2 = RadiusOf(npc);
        Check(!r2.Private && Math.Abs(r2.Value - r0.Value) < 0.01, $"StopFollowing drops the layer: the shared template again ({r2.Value} m)");
        await Steps(150);
        Check(Survivors.Find(a.Id) is { Bed: var b2 } && b2 == bed, "after StopFollowing the bed is still his");
        bool game;
        lock (_events) game = _events.Any(e => e.Survivor == a.Id && !e.ByKiln);
        Check(!game, "no game-origin bed change during the follow and the stay");

        // ---- a save while following far away
        v.Follow(target, 4, 40);
        await Steps(60);
        Check(RadiusOf(npc).Private && v.IsFollowing, "following again before the save");
        Directory.CreateDirectory(Context.DataDirectory);
        var bp = World.Position(bed) ?? BedAt;
        File.WriteAllText(StateFile, JsonSerializer.Serialize(new Saved(a.Id.Value, home.X, home.Y, home.Z, bp.X, bp.Y, bp.Z, far.X, far.Y, far.Z, unlock)));
        var save = await Saves.Request();
        Note($"save requested while following: {save}; villager at {World.Position(npc)}");
        Note("run 1 over: stop the server and start it again for run 2");
    }

    private async Task Run2()
    {
        var s = JsonSerializer.Deserialize<Saved>(File.ReadAllText(StateFile))!;
        var id = new SurvivorId(s.Survivor);
        SurvivorInfo? a = null;
        for (var i = 0; i < 200 && a is not { Entity.IsNone: false, Bed.IsNone: false }; i++)
        {
            a = Survivors.Find(id);
            await Steps(5);
        }
        Note($"run 2: {a}, at {(a is null ? null : World.Position(a.Entity))}, bed radius {(a is null ? "-" : Radius(a.Entity))}");
        var home = new WorldPosition(s.HomeX, s.HomeY, s.HomeZ);
        Check(a is { Entity.IsNone: false }, "reload: the survivor is in the world");
        Check(a is { Home: { } h } && Dist(h, home) < 0.05, $"reload: the saved home is the home before the follow ({a?.Home})");
        Check(a is { Bed.IsNone: false } && World.Position(a.Bed) is { } p && Dist(p, new WorldPosition(s.BedX, s.BedY, s.BedZ)) < 0.5 &&
              Survivors.BedOccupant(a.Bed) == id, "reload: his bed is the same bed, both ends", $"{a?.Bed}");
        if (a is { Entity.IsNone: false })
        {
            var r = RadiusOf(a.Entity);
            Check(!r.Private, $"reload: the template is the shared one ({r.Value} m)");
            Check(Villagers.Of(a.Entity) is { IsFollowing: false }, "reload: no follow survives the reload");
        }
        // put back
        if (a is not null)
        {
            var un = await Survivors.UnassignBed(id, SurvivorAssignmentOptions.Trusted);
            Check(un.Ok, "cleanup: unassign", R(un));
            if (!a.Bed.IsNone) Spawn.Destroy(a.Bed);
            if (!a.Entity.IsNone) Spawn.Destroy(a.Entity);
        }
        if (s.Unlock != 0) await Knowledge.World.Revoke(s.Unlock);
        foreach (var e in Spawn.FindByName("Home_Base_FlameAltar", AltarAt, 5)) Spawn.Destroy(e);
        foreach (var e in Spawn.FindByName("Prop_Furniture_Comfort3_T1_Bed", BedAt, 20)) Spawn.Destroy(e);
        foreach (var e in Spawn.FindByName("Prop_Furniture_Comfort3_T1_Bed", new WorldPosition(s.FarX, s.FarY, s.FarZ), 20)) Spawn.Destroy(e);
        File.Delete(StateFile);
        Note("run 2 over: the lab world is put back");
    }
}
