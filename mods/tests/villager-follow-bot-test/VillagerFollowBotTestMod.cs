// SPDX-License-Identifier: MIT
// Villager follow lab test with a bot player (0.2.0-dev.31.32, Living Legends: a follower lost his bed). A lab server
// with one bot player (tools/labbot, dev.32): with a player near, the villager's routine runs, and with it the game's
// leash (a villager beyond max(targetRadius, bedRadius) + 1 m of home is teleported home). The mod moves the bot itself
// (Kiln's Teleport, as fast travel) and checks:
//   - the leash at run time: a villager put 120 m from home with the player there goes home (the game's own teleport);
//   - Follow 120 m and 400 m out: he catches up and stays with the player (the widened leash holds), home and bed kept;
//   - Stay far away: he stays near the spot while his routine runs, home and bed kept;
//   - StopFollowing far away: the game takes him home, the bed still his.
// Output: "villager-follow-bot-test: PASS/FAIL ..." lines in kiln.log, then "done: N PASS, M FAIL"; the world is put back.
using System.Globalization;
using Kiln;

namespace VillagerFollowBotTest;

public sealed class VillagerFollowBotTestMod : Mod
{
    private const string BedRadius = "ActiveNpcState.searchTargetSetup.bedRadius";
    private static readonly WorldPosition AltarAt = new(3800, 835, 1500), Home = new(3806, 835, 1504), BedAt = new(3808, 835, 1504);

    private int _pass, _fail;
    private bool _running, _done;
    private readonly List<SurvivorEvent> _events = [];

    private void Pass(string what) { _pass++; Log.Info($"villager-follow-bot-test: PASS {what}"); }
    private void Fail(string what, string why) { _fail++; Log.Error($"villager-follow-bot-test: FAIL {what}: {why}"); }
    private bool Check(bool ok, string what, string why = "") { if (ok) Pass(what); else Fail(what, why); return ok; }
    private void Note(string s) => Log.Info($"villager-follow-bot-test: {s}");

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
        if (_done || _running || !Lifecycle.IsServerRunning || Knowledge.Status is not { Applying: true, Npcs: > 0 }) return;
        if (Players.All.FirstOrDefault() is null) return;  // waits for the bot
        _running = true;
        _ = Run().ContinueWith(t =>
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

    // Across the ground: a bot moved to a spot with no ground within 10 m hangs where it was put (no physics), and the
    // villager teleported next to it lands on the ground below (seen 39 m under it at the 120 m spot).
    private static double Flat(WorldPosition a, WorldPosition b)
    {
        double dx = a.X - b.X, dz = a.Z - b.Z;
        return Math.Sqrt(dx * dx + dz * dz);
    }

    private static string R(SurvivorResult r) =>
        $"{r.Completion} ok={r.Ok} effects={r.Effects} reason={r.Reason ?? "-"} bed {r.Before.Bed}->{r.After.Bed} home {r.After.Home}";

    private (double Value, bool Private) RadiusOf(EntityId e)
    {
        var s = Creatures.Of(e).Ai.Get(BedRadius, out var priv);
        return (double.Parse(s, CultureInfo.InvariantCulture), priv);
    }

    private async Task<bool> MovePlayer(EntityId player, WorldPosition to)
    {
        var r = await Teleport.To(player, to, new TeleportOptions { FindGround = true, Checkpoint = true });
        Note($"player: {r}");
        await Steps(25);  // the world around the new spot, and the villager's next decisions
        return r.Moved;
    }

    // Samples the villager's distance across the ground to `to` and to home every 10 steps for `steps`: the largest
    // distance to `to`, and whether he was ever back home.
    private async Task<(double MaxAway, bool WentHome)> Watch(EntityId npc, Func<WorldPosition> to, WorldPosition home, int steps)
    {
        double max = 0;
        var wentHome = false;
        for (var i = 0; i < steps; i += 10)
        {
            await Steps(10);
            if (World.Position(npc) is not { } p) continue;
            max = Math.Max(max, Flat(p, to()));
            if (Flat(p, home) < 8) wentHome = true;
        }
        return (max, wentHome);
    }

    private async Task Run()
    {
        var player = Players.All.First();
        Note($"player {player.Name} {player.Entity}");
        // ---- a survivor at home with a bed, the player next to it
        var a = Survivors.List().Where(s => !s.Unlocked && s.SummonTool.Value != 0 && s.Entity.IsNone)
            .OrderByDescending(s => s.Id.Value == 0x672da6c9).FirstOrDefault();
        if (a is null)
        {
            Fail("a locked lab survivor", "none in this world");
            return;
        }
        var unlock = Knowledge.Npcs.FirstOrDefault(n => n.NpcId == a.Id.Value)?.Unlock.Id ?? 0;
        if (!Check((await Survivors.RecruitWorld(a.Id)).Ok, $"recruit {a.DebugName}")) return;
        var altar = await Spawn.Entity("Home_Base_FlameAltar", AltarAt);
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
        var v = Villagers.Of(npc)!;
        await MovePlayer(player.Entity, Home with { X = Home.X + 4 });
        var awake = await Until(() => v.State is not VillagerState.Start and not VillagerState.Invalid, 600);
        Check(awake, $"with the player near the villager's routine runs (state {v.State})");
        var home = Survivors.Find(a.Id)!.Home!.Value;
        var r0 = RadiusOf(npc);
        Note($"villager {v}, home {home}, bed radius {r0.Value} ({(r0.Private ? "private" : "shared")})");

        // ---- the game's leash at run time: 120 m from home with the player there, he goes home
        var far = home with { Z = home.Z + 120 };
        await MovePlayer(player.Entity, far with { X = far.X + 4 });
        var moved = await Teleport.To(npc, far, new TeleportOptions { FindGround = true });
        Note($"villager put 120 m out: {moved}");
        var leashed = await Until(() => World.Position(npc) is { } p && Dist(p, home) < 8, 400);
        Check(leashed, $"the game's leash takes a villager 120 m from home back home (now {World.Position(npc)}, state {v.State})");
        Check(Survivors.Find(a.Id) is { Bed: var b0 } && b0 == bed, "the bed is still his after the leash");

        // ---- Follow 120 m and 400 m out
        await MovePlayer(player.Entity, Home with { X = Home.X + 4 });
        lock (_events) _events.Clear();
        v.Follow(player.Entity, 4, 40);
        await Steps(50);
        bool Near(WorldPosition to) => World.Position(npc) is { } p && Flat(p, World.Position(player.Entity) ?? to) < 15;
        await MovePlayer(player.Entity, far with { X = far.X + 4 });
        Check(await Until(() => Near(far), 400), $"Follow 120 m out: he catches up ({World.Position(npc)})");
        var w1 = await Watch(npc, () => World.Position(player.Entity) ?? far, home, 900);
        Check(!w1.WentHome && w1.MaxAway < 40 && Near(far),
            $"Follow 120 m out: he stays with the player for 900 steps, not pulled home (farthest {w1.MaxAway:F1} m, home seen {w1.WentHome}, now {World.Position(npc)})");
        var far2 = home with { Z = home.Z + 400 };
        await MovePlayer(player.Entity, far2);
        Check(await Until(() => Near(far2), 400), $"Follow 400 m out: he catches up ({World.Position(npc)})");
        var w2 = await Watch(npc, () => World.Position(player.Entity) ?? far2, home, 900);
        Check(!w2.WentHome && w2.MaxAway < 40 && Near(far2),
            $"Follow 400 m out: he stays with the player for 900 steps, not pulled home (farthest {w2.MaxAway:F1} m, home seen {w2.WentHome}, now {World.Position(npc)})");
        var f = Survivors.Find(a.Id)!;
        Check(f.Home is { } fh && Dist(fh, home) < 0.05 && f.Bed == bed && Survivors.BedOccupant(bed) == a.Id,
            $"while following 400 m out: home and bed kept ({f.Home}, bed {f.Bed})");
        var r1 = RadiusOf(npc);
        Check(r1.Private && r1.Value >= 400 + 64, $"the leash is widened in his private copy ({r1.Value} m)");
        Note($"state while following: {v.State}");

        // ---- Stay far away while his routine runs
        v.Stay();
        var spot = World.Position(npc)!.Value;
        await MovePlayer(player.Entity, spot with { X = spot.X + 10 });
        var w3 = await Watch(npc, () => spot, home, 900);
        Check(!w3.WentHome && World.Position(npc) is { } p3 && Dist(p3, spot) <= 6,
            $"Stay 400 m out: he stays near the spot for 900 steps while his routine runs (farthest {w3.MaxAway:F1} m, now {World.Position(npc)})");
        var st = Survivors.Find(a.Id)!;
        Check(st.Home is { } sh && Dist(sh, home) < 0.05 && st.Bed == bed, $"Stay: home and bed kept ({st.Home}, bed {st.Bed})");

        // ---- StopFollowing far away: the game takes him home
        v.StopFollowing();
        var back = await Until(() => World.Position(npc) is { } p && Dist(p, home) < 8, 600);
        Check(back, $"StopFollowing 400 m out: the game takes him home (now {World.Position(npc)})");
        await Steps(100);
        var e = Survivors.Find(a.Id)!;
        Check(e.Home is { } eh && Dist(eh, home) < 0.05 && e.Bed == bed && Survivors.BedOccupant(bed) == a.Id,
            $"back home: home and bed as they were ({e.Home}, bed {e.Bed})");
        Check(!RadiusOf(npc).Private, "the shared template again");
        bool game;
        lock (_events) game = _events.Any(x => x.Survivor == a.Id && !x.ByKiln);
        Check(!game, "no game-origin bed change during the follow, the stay and the way home");

        // ---- put back
        await MovePlayer(player.Entity, Home with { X = Home.X + 4 });
        var un = await Survivors.UnassignBed(a.Id, SurvivorAssignmentOptions.Trusted);
        Check(un.Ok, "cleanup: unassign", R(un));
        Spawn.Destroy(bed);
        Spawn.Destroy(npc);
        Spawn.Destroy(altar);
        if (unlock != 0) await Knowledge.World.Revoke(unlock);
        Note("the lab world is put back");
    }
}
