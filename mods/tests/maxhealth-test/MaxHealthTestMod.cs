// SPDX-License-Identifier: MIT
// Combat.RaiseMaxHealth lab test (creature-maxhealth, 0.2.0-dev.32.11). Prints "maxhealth-test: PASS/FAIL/INFO ..." lines
// to kiln.log. Spawns Vukahs 40 m from the base's flame altar: A (level 1, about 119) raised to at least 400, B at level
// 12 (about 511) "raised" to 400 and left alone, C at half health raised to 600 then released; refusals (a player id,
// 0, an entity without health). Then it waits for the lab bot (the driver spawns it): a player joining changes the
// game's enemy scaling (player count), and A must keep 400 at full health. The replicated NetworkHealth (what every
// vanilla client is sent) is checked after each write; the driver also reads it through the lab channel.
using System.Diagnostics;
using System.Runtime.InteropServices;
using Kiln;

namespace MaxHealthTest;

[StructLayout(LayoutKind.Sequential)]
public struct NetworkHealth
{
    public uint Health, HealthMax;
}

public sealed class MaxHealthTestMod : Mod
{
    private int _pass, _fail;
    private readonly List<EntityId> _spawned = new();

    public override void OnLoad() => _ = RunGuarded();

    public override void OnUnload()
    {
        foreach (var e in _spawned)
            try { Spawn.Destroy(e); } catch { }
    }

    private async Task RunGuarded()
    {
        try
        {
            var sw = Stopwatch.StartNew();
            while (!Spawn.WorldRunning && sw.Elapsed.TotalSeconds < 240) await Context.Scheduler.NextTick();
            Info($"world running after {sw.Elapsed.TotalSeconds:F1} s: {Spawn.WorldRunning}");
            await Steps(100);
            await Run();
        }
        catch (Exception e)
        {
            Fail($"test threw: {e}");
        }
        finally
        {
            foreach (var e in _spawned)
                try { Spawn.Destroy(e); } catch { }
            _spawned.Clear();
        }
        Info($"done, summary: {_pass} PASS, {_fail} FAIL");
    }

    private async Task Run()
    {
        Info($"capability combat.max_health: {Capabilities.Get("combat.max_health")}");
        var (anchor, what) = FindAnchor();
        if (!Check(anchor is not null, $"anchor: {what} at {anchor}")) return;
        var a = anchor!.Value;
        // next to the anchor, on its height (s2: 40 m away the creatures fell or drowned once a player came near)
        WorldPosition At(double dx, double dz) => new(a.X + 5 + dx, a.Y + 0.5, a.Z + 3 + dz);
        var vukah = Spawn.Lookup("Enemy_Vukah_Melee");
        if (!Check(vukah is not null, $"template Enemy_Vukah_Melee {vukah?.Id}")) return;
        async Task<EntityId> Make(double dx, int level)
        {
            var e = await Spawn.Entity(vukah!.Id, At(dx, 0), 0, new SpawnOptions { Tag = "maxhealth-test", Flags = SpawnFlags.Transient, Level = level });
            _spawned.Add(e);
            return e;
        }
        var A = await Make(0, 0);
        var B = await Make(3, 12);
        var C = await Make(6, 0);
        await Steps(150);  // enemy_scaling sets the level's health within its interval
        var ha = Combat.GetHealth(A);
        var hb = Combat.GetHealth(B);
        var hc = Combat.GetHealth(C);
        Info($"spawned A {A} {ha}, B {B} (level 12) {hb}, C {C} {hc}");
        if (!Check(ha is { Max: > 0 } && hb is { Max: > 0 } && hc is { Max: > 0 }, "the three Vukahs have health")) return;

        // Get: no raise yet
        var g = Combat.GetMaxHealth(A);
        Check(g.Ok && g.Bonus == 0 && g.Natural == ha!.Value.Max && g.Target == 0, $"GetMaxHealth before any raise: {g}");

        // A: raised to at least 400, full stays full
        var natA = ha!.Value.Max;
        var r = Combat.RaiseMaxHealth(A, 400);
        Check(r.Ok && r.Max == 400 && r.Natural == natA && r.Bonus == 400 - natA && r.Target == 400 && r.OwnTarget == 400,
            $"RaiseMaxHealth(A, 400): {r}");
        Check(r.Current == 400, $"A was full and stays full: current {r.Current}");
        var h = Combat.GetHealth(A);
        Check(h is { Max: 400, Current: 400 }, $"Combat.GetHealth(A) reads the raise: {h}");
        await Steps(3);
        var nh = ReadNetworkHealth(A);
        Check(nh is { HealthMax: 400, Health: 400 }, $"NetworkHealth(A), what clients are sent: {nh?.Health}/{nh?.HealthMax}");

        // B: naturally stronger, unchanged
        var natB = hb!.Value.Max;
        var rb = Combat.RaiseMaxHealth(B, 400);
        Check(natB > 400, $"B's own max {natB} is above 400 (level 12)");
        Check(rb.Ok && rb.Max == natB && rb.Bonus == 0 && rb.Natural == natB, $"RaiseMaxHealth(B, 400) leaves a stronger creature as it is: {rb}");
        await Steps(3);
        nh = ReadNetworkHealth(B);
        Check(nh is { } n0 && n0.HealthMax == (uint)natB, $"NetworkHealth(B) unchanged: {nh?.Health}/{nh?.HealthMax}");

        // C: at half health raised to 600: the share stays; then released: back to its own max, share kept
        var natC = hc!.Value.Max;
        Combat.SetHealth(C, natC / 2);
        var share = (double)(natC / 2) / natC;
        var rc = Combat.RaiseMaxHealth(C, 600);
        Check(rc.Ok && rc.Max == 600 && Math.Abs(rc.Current - share * 600) <= 2, $"C at half health raised to 600: {rc} (share {share:F3})");
        // replace the mod's own value: 300 (still above natural), then 600 again
        var rc2 = Combat.RaiseMaxHealth(C, 300);
        Check(rc2.Ok && rc2.Max == 300 && rc2.OwnTarget == 300, $"a second raise replaces the mod's own: {rc2}");
        Combat.RaiseMaxHealth(C, 600);
        var rel = Combat.ReleaseMaxHealth(C);
        Check(rel.Ok && rel.Max == natC && rel.Bonus == 0 && rel.Target == 0 && Math.Abs(rel.Current - share * natC) <= 2,
            $"ReleaseMaxHealth(C): back to {natC}, share kept: {rel}");
        var rel2 = Combat.ReleaseMaxHealth(C);
        Check(rel2.Ok && rel2.Max == natC, $"a second release is Ok and changes nothing: {rel2}");
        await Steps(3);
        nh = ReadNetworkHealth(C);
        Check(nh is { } n1 && n1.HealthMax == (uint)natC, $"NetworkHealth(C) back to {natC}: {nh?.Health}/{nh?.HealthMax}");

        // refusals
        var p = Combat.RaiseMaxHealth(new EntityId(1), 400);
        Check(!p.Ok && p.Refusal == MaxHealthRefusal.Player, $"a player id is refused: {p.Refusal} ({p.Reason})");
        var z = Combat.RaiseMaxHealth(A, 0);
        Check(!z.Ok && z.Refusal == MaxHealthRefusal.InvalidValue, $"0 is refused: {z.Refusal}");
        var big = Combat.RaiseMaxHealth(A, 1_000_000_001);
        Check(!big.Ok && big.Refusal == MaxHealthRefusal.InvalidValue, $"over 1,000,000,000 is refused: {big.Refusal}");
        var none = Combat.RaiseMaxHealth(new EntityId(0x7FFFFF00), 400);
        Check(!none.Ok && none.Refusal == MaxHealthRefusal.NoHealth, $"an entity that does not exist: {none.Refusal}");
        Check(Combat.GetMaxHealth(A) is { Ok: true, Max: 400, Bonus: var bonusA } && bonusA == 400 - natA, "A still 400 after the refusals");

        // A takes a hit and keeps its raised max
        var hit = await Combat.Damage(A, 50, default, new DamageOptions { Silent = true });
        Check(hit.Applied && Combat.GetHealth(A) is { Max: 400, Current: 350 }, $"a 50 hit on A: {Combat.GetHealth(A)}");
        Combat.SetHealth(A, 400);

        // the game's enemy scaling re-bases A's health: a level change (Kiln.Creatures forces the scaling's next update)
        var r1 = Combat.RaiseMaxHealth(A, 1000);
        Check(r1.Ok && r1.Max == 1000 && r1.Current == 1000, $"A raised to 1000: {r1}");
        Creatures.Of(A).Level = 10;
        var re = await Until(() => Combat.GetMaxHealth(A).Natural != natA, 250);
        var after10 = Combat.GetMaxHealth(A);
        Info($"A at level 10 after {re} steps: {after10}");
        Check(after10.Natural > natA && after10.Max == Math.Max(1000, after10.Natural), $"level 10: the natural max moved ({natA} -> {after10.Natural}), Kiln keeps 1000: {after10}");
        await Steps(3);
        after10 = Combat.GetMaxHealth(A);
        Check(after10.Current >= after10.Max - 2, $"the game's re-base of the current health was put back at full: {after10.Current}/{after10.Max}");
        nh = ReadNetworkHealth(A);
        Check(nh is { } n3 && n3.HealthMax == (uint)after10.Max && n3.Health >= (uint)after10.Max - 2, $"NetworkHealth(A) after the re-base: {nh?.Health}/{nh?.HealthMax}");
        // half health, then back to level 1: the share is kept through the game's re-base
        Combat.SetHealth(A, after10.Max / 2);
        Creatures.Of(A).Reset();
        re = await Until(() => Combat.GetMaxHealth(A).Natural == natA, 250);
        await Steps(3);
        var back = Combat.GetMaxHealth(A);
        Info($"A back at level 1 after {re} steps: {back}");
        // the game keeps the share as an integer of the base (trunc(119 x 500/1000) = 59), so it is exact to 1000/119 points
        Check(back.Natural == natA && back.Max == 1000 && Math.Abs(back.Current - 500) <= 1000 / natA + 1, $"level 1 again at half health: still 1000, half kept: {back}");
        var r2 = Combat.RaiseMaxHealth(A, 400);
        Combat.SetHealth(A, 400);
        Check(r2.Ok && r2.Max == 400 && Combat.GetHealth(A) is { Max: 400, Current: 400 }, $"A at 400 again: {Combat.GetHealth(A)}");

        // the lab bot joins (the driver reads A's NetworkHealth through the lab channel first, then moves the bot next to it)
        await Steps(3);
        var posA = Spawn.Inspect(A)?.Position;
        Info($"entity A {A.Value} raised at {posA?.X:F1} {posA?.Y:F1} {posA?.Z:F1}; waiting for the lab bot");
        var sw = Stopwatch.StartNew();
        EntityId bot = default;
        while (sw.Elapsed.TotalSeconds < 300 && bot.IsNone)
        {
            await Steps(25);
            for (uint i = 1; i < 1024 && bot.IsNone; ++i)
                if (Combat.GetHealth(new EntityId(i)) is { Max: > 0 }) bot = new EntityId(i);
        }
        if (!Check(!bot.IsNone, $"a player is in game: {bot} {Combat.GetHealth(bot)}")) return;
        var pg = Combat.GetMaxHealth(bot);
        Check(pg.Ok && pg.Bonus == 0, $"GetMaxHealth of the player reads it: {pg}");
        var pr = Combat.RaiseMaxHealth(bot, 100000);
        Check(!pr.Ok && pr.Refusal == MaxHealthRefusal.Player, $"raising the player is refused: {pr.Refusal}");
        int lastMaxB = natB, lastNatA = natA;
        for (var i = 0; i < 40; ++i)  // ~40 s: the scaling interval, the next player count
        {
            await Steps(25);
            var ga = Combat.GetMaxHealth(A);
            var gb = Combat.GetMaxHealth(B);
            if (ga.Natural != lastNatA || gb.Max != lastMaxB)
                Info($"t+{i + 1}s A {ga} | B {gb}");
            lastNatA = ga.Natural;
            lastMaxB = gb.Max;
        }
        var fa = Combat.GetMaxHealth(A);
        var fb = Combat.GetMaxHealth(B);
        Info($"after the join: A {fa} at {Spawn.Inspect(A)?.Position}, B {fb} at {Spawn.Inspect(B)?.Position}");
        if (fa.Natural != natA || fb.Max != natB)
            Info($"the game re-scaled: A natural {natA} -> {fa.Natural}, B {natB} -> {fb.Max}");
        else
            Info("the game's enemy scaling did not change these creatures' health with the bot (no re-base to check)");
        Check(fa.Ok && fa.Max == Math.Max(400, fa.Natural), $"A is still at least 400 (natural {fa.Natural}): {fa.Max}");
        Check(fa.Current >= fa.Max - 2, $"A is still at full health: {fa.Current}/{fa.Max}");
        Check(fb.Ok && fb.Bonus == 0 || fb.Natural < 400, $"B gets nothing while its own max is above 400: {fb}");
        await Steps(3);
        nh = ReadNetworkHealth(A);
        Check(nh is { } n2 && n2.HealthMax == (uint)fa.Max && n2.Health >= (uint)fa.Max - 2, $"NetworkHealth(A) with a player in game: {nh?.Health}/{nh?.HealthMax}");
        Info($"entity A {A.Value} final {nh?.Health}/{nh?.HealthMax}");
        await Steps(250);  // the driver reads NetworkHealth(A) through the lab channel meanwhile

        // the end: release A, its max goes back
        var ra = Combat.ReleaseMaxHealth(A);
        Check(ra.Ok && ra.Bonus == 0 && ra.Max == ra.Natural, $"ReleaseMaxHealth(A): {ra}");
        await Steps(50);
        Info("the driver may leave now");
        await Steps(25);
    }

    private async Task<int> Until(Func<bool> done, int maxSteps)
    {
        for (var i = 0; i < maxSteps; ++i)
        {
            if (done()) return i;
            await Context.Scheduler.NextTick();
        }
        return -1;
    }

    private NetworkHealth? ReadNetworkHealth(EntityId e) => World.TryRead<NetworkHealth>(e, "NetworkHealth", out var v) ? v : null;

    private async Task Steps(int n)
    {
        for (var i = 0; i < n; ++i) await Context.Scheduler.NextTick();
    }

    private (WorldPosition?, string) FindAnchor()
    {
        foreach (var filter in new[] { "FlameAltar", "Altar", "Townsfolk" })
            foreach (var id in Spawn.FindByName(filter, max: 4))
                if (Spawn.Inspect(id) is { } info)
                    return (info.Position, $"{info.TemplateName} (entity {id})");
        return (null, "none");
    }

    private bool Check(bool ok, string what)
    {
        if (ok) Pass(what); else Fail(what);
        return ok;
    }

    private void Pass(string s) { _pass++; Log.Info($"maxhealth-test: PASS {s}"); }
    private void Fail(string s) { _fail++; Log.Error($"maxhealth-test: FAIL {s}"); }
    private void Info(string s) => Log.Info($"maxhealth-test: INFO {s}");
}
