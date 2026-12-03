// SPDX-License-Identifier: MIT
// World.KeepAreaLoaded and Queries.WaterAt / WaterDepth / WaterArea (0.2.0-dev.32.14) on a dedicated lab server.
// Prints "keep-area-lab: PASS|FAIL|INFO ..." lines.
// Alone (once the world runs, no player): the rows, nothing hooked before a lease, the parts a lease without a player
// gets, the per-mod limit, PlayerSlot and PlayerTaken, a bad radius, off the tick thread, expiry, renew, release on and
// off the tick thread, and a water read in the air. Ends with "keep-area-lab: alone done".
// With a player (kiln/control/keep-area-lab.player, a lab bot in game): a far point that is not loaded loads for the
// bot's slot (relevance); the cells round the bot's spawn stay loaded while a lease holds them after the bot is moved
// away, and unload after the release; a water scan round the bot; then "keep-area-lab: ready for leave" and, once the
// bot left, its lease ends PlayerLeft; one lease stays held so the server's stop ends it (kiln.log: "the server world
// stops; its leases ended"). Ends with "keep-area-lab: DONE pass=<n> fail=<n>".
// Loaded is judged by the entities within 100 m (the scene cells' entities): a voxel ray answered NotLoaded on a dedicated
// lab server even where the bot stood (run 1), so a ray says nothing about scene cells.
using System.Diagnostics;
using Kiln;

namespace KeepAreaLab;

public sealed class KeepAreaLabMod : Mod
{
    private const string Me = "keep-area-lab";
    // the plateau queries-test and build-test use, about 780 m from a new world's spawn
    private static readonly WorldPosition Plateau = new(3024, 903, 1548);
    private const KeepAreaParts NoPlayerParts = KeepAreaParts.Cells | KeepAreaParts.Creatures;
    private int _pass, _fail;
    private string _control = "";

    public override void OnLoad()
    {
        _control = Path.Combine(Path.GetDirectoryName(Path.GetDirectoryName(Context.DataDirectory)!)!, "control");
        _ = Run();
    }

    private void Check(bool ok, string name, string detail)
    {
        if (ok) { _pass++; Context.Log.Info($"{Me}: PASS {name} {detail}"); }
        else { _fail++; Context.Log.Warn($"{Me}: FAIL {name} {detail}"); }
    }

    private void Info(string m) => Context.Log.Info($"{Me}: INFO {m}");

    private async Task Next() => await Context.Scheduler.NextTick();

    private async Task Wait(double seconds)
    {
        var until = Stopwatch.GetTimestamp() + (long)(seconds * Stopwatch.Frequency);
        while (Stopwatch.GetTimestamp() < until) await Next();
    }

    private static string S(KeepAreaStatus s) =>
        $"parts={s.Parts} hooked={s.Hooked} leases={s.Leases} hot={s.HotPoints} hotSkipped={s.HotSkipped} creatures={s.CreaturePoints} " +
        $"creatureSkipped={s.CreatureSkipped} cellsKept={s.CellsKept} faults={s.Faults}";

    private static KeepAreaResult Keep(WorldPosition at, double radius, int? slot = null, double? seconds = null) =>
        World.KeepAreaLoaded(at, radius, slot, seconds is { } s ? TimeSpan.FromSeconds(s) : null);

    private async Task Run()
    {
        try
        {
            for (var i = 0; i < 24 * 600 && !Spawn.WorldRunning; i++) await Next();
            await Wait(3);
            await Alone();
            Context.Log.Info($"{Me}: alone done pass={_pass} fail={_fail}");
            var go = Path.Combine(_control, "keep-area-lab.player");
            while (!File.Exists(go)) await Wait(1);
            await WithPlayer();
        }
        catch (Exception e)
        {
            Check(false, "run", e.ToString());
        }
        finally
        {
            Context.Log.Info($"{Me}: DONE pass={_pass} fail={_fail} status {S(World.KeepAreaStatus)}");
        }
    }

    private async Task Alone()
    {
        Info($"rows: world.keep_area={Capabilities.Is("world.keep_area")} ({Capabilities.Why("world.keep_area")}); " +
             $"cells={Capabilities.Is("world.keep_area.cells")} creatures={Capabilities.Is("world.keep_area.creatures")} " +
             $"relevance={Capabilities.Is("world.keep_area.relevance")}; queries.water={Capabilities.Is("queries.water")} ({Capabilities.Why("queries.water")})");
        Check(World.KeepAreaAvailable, "rows.keep_area", Capabilities.Why("world.keep_area"));
        Check(World.KeepAreaParts == (NoPlayerParts | KeepAreaParts.Relevance), "rows.parts", $"{World.KeepAreaParts}");
        Check(World.KeepAreaStatus.Hooked == KeepAreaParts.None, "lazy.before", S(World.KeepAreaStatus));

        var a = Keep(Plateau, 32);
        Check(a.Ok && a.Lease!.Parts == NoPlayerParts && a.Lease.IsActive, "keep.no_player", $"{a.Ok} {a.Reason} {a.Lease?.Parts} {a.Lease?.DisplayName}");
        Check(World.KeepAreaStatus.Hooked == NoPlayerParts, "lazy.first_lease", S(World.KeepAreaStatus));

        var held = new List<AreaLease>();
        if (a.Lease != null) held.Add(a.Lease);
        for (var i = 1; i < World.KeepAreaMaxPerMod; i++)
            if (Keep(new WorldPosition(Plateau.X + i * 10, Plateau.Y, Plateau.Z), 16) is { Ok: true, Lease: { } l }) held.Add(l);
        var ninth = Keep(Plateau, 16);
        Check(held.Count == World.KeepAreaMaxPerMod && !ninth.Ok && ninth.Reason == "OwnerLimit", "limit.per_mod", $"held {held.Count}, ninth {ninth.Ok} {ninth.Reason}");
        foreach (var l in held) l.Dispose();
        Check(held.All(l => l.End == AreaLeaseEnd.Released) && World.KeepAreaStatus.Leases == 0, "release.tick", S(World.KeepAreaStatus));

        try { Keep(Plateau, 300); Check(false, "args.radius", "no exception"); }
        catch (ArgumentException e) { Check(true, "args.radius", e.Message); }
        var offTick = await Task.Run(() =>
        {
            try { Keep(Plateau, 16); return "no exception"; }
            catch (InvalidOperationException e) { return "ok: " + e.Message; }
        });
        Check(offTick.StartsWith("ok"), "args.off_tick", offTick);

        var p99 = Keep(Plateau, 8, 99);
        Check(!p99.Ok && p99.Reason == "PlayerSlot", "refuse.player_slot", $"{p99.Ok} {p99.Reason}");
        var p5 = Keep(Plateau, 8, 5);
        var p5b = Keep(Plateau, 8, 5);
        Check(p5.Ok && p5.Lease!.Parts.HasFlag(KeepAreaParts.Relevance) && !p5b.Ok && p5b.Reason == "PlayerTaken", "refuse.player_taken",
            $"first {p5.Ok} {p5.Lease?.Parts}; second {p5b.Ok} {p5b.Reason}; hooked {World.KeepAreaStatus.Hooked}");
        p5.Lease?.Dispose();

        var e2 = Keep(Plateau, 8, null, 2);
        var r2 = Keep(Plateau, 8, null, 2);
        await Wait(1);
        var renewed = r2.Lease?.Renew(TimeSpan.FromSeconds(10)) ?? false;
        await Wait(2.5);
        Check(e2.Lease?.End == AreaLeaseEnd.Expired && renewed && r2.Lease!.IsActive, "expire.renew",
            $"expired lease {e2.Lease?.End}, renewed {renewed} {r2.Lease?.End} {r2.Lease?.Remaining.TotalSeconds:0.0} s left");
        r2.Lease?.Dispose();
        Check(r2.Lease?.End == AreaLeaseEnd.Released && r2.Lease.Renew() == false, "release.then_renew", $"{r2.Lease?.End}");

        var o = Keep(Plateau, 8).Lease;
        await Task.Run(() => o?.Dispose());
        await Wait(0.5);
        Check(o?.End == AreaLeaseEnd.Released, "release.off_tick", $"{o?.End}");

        WaterInfo("alone", new WorldPosition(Plateau.X, Plateau.Y + 200, Plateau.Z));
    }

    // One read in the air: dry, or a defined refusal (OtherThread is a finding, not a failure).
    private void WaterInfo(string when, WorldPosition air)
    {
        if (!Queries.WaterAvailable) { Check(false, $"water.{when}.available", Capabilities.Why("queries.water")); return; }
        var w = Queries.WaterAt(air);
        Info($"water {when}: {air} Ok={w.Ok} Reason={w.Reason} Wet={w.Wet}");
        if (w.Ok) Check(!w.Wet, $"water.{when}.air_dry", $"{w}");
        else Check(w.Reason is "OtherThread" or "WorldNotReady", $"water.{when}.refusal_defined", $"{w.Reason}");
    }

    private static VoxelRayResult Ray(WorldPosition p) =>
        Queries.RaycastVoxels(new WorldPosition(p.X, p.Y + 100, p.Z), new WorldPosition(p.X, p.Y - 100, p.Z));

    private static int Near(WorldPosition p) => Queries.EntitiesInSphere(p, 100) is { Ok: true } r ? r.Total : -1;

    private static string Loaded(WorldPosition p)
    {
        var r = Ray(p);
        return $"ray {(r.Ok ? (r.Hit is { } h ? $"hit y={h.Position.Y:0.0}" : "clear") : r.Reason)}, {Near(p)} entities within 100 m";
    }

    private static double Dist(WorldPosition a, WorldPosition b) => Math.Sqrt((a.X - b.X) * (a.X - b.X) + (a.Z - b.Z) * (a.Z - b.Z));

    private async Task WithPlayer()
    {
        Player? bot = null;
        for (var i = 0; i < 60 && bot == null; i++)
        {
            bot = Players.All.FirstOrDefault(p => p.State == PlayerState.InGame && p.Position != null);
            if (bot == null) await Wait(1);
        }
        if (bot == null) { Check(false, "player.found", "no player in game"); return; }
        var spawn = bot.Position!.Value;
        var far = Dist(spawn, Plateau) >= 600 ? Plateau : new WorldPosition(spawn.X + 800, spawn.Y, spawn.Z);
        Info($"player slot {bot.Slot} at {spawn}; far point {far} ({Dist(spawn, far):0} m away)");

        // relevance: a far area that is not loaded loads round the lease for the bot's slot
        var before = Loaded(far);
        var nearBefore = Near(far);
        Info($"far point before: {before}");
        var hot0 = World.KeepAreaStatus.HotPoints;
        var rel = Keep(far, 64, bot.Slot, 600);
        Check(rel.Ok && rel.Lease!.Parts.HasFlag(KeepAreaParts.Relevance), "relevance.keep", $"{rel.Ok} {rel.Reason} {rel.Lease?.Parts}");
        var t0 = Stopwatch.GetTimestamp();
        string now = before;
        var loaded = false;
        for (var i = 0; i < 60 && !loaded; i++)
        {
            await Wait(1);
            loaded = Near(far) >= Math.Max(50, 10 * nearBefore);
            now = Loaded(far);
        }
        Check(loaded && World.KeepAreaStatus.HotPoints > hot0, "relevance.loads_far_area",
            $"before: {before}; after {Stopwatch.GetElapsedTime(t0).TotalSeconds:0} s: {now}; hot points set {World.KeepAreaStatus.HotPoints - hot0}");

        // cells: the spawn area stays loaded while a lease without a player holds it, and unloads after the release
        var nearSpawn = Near(spawn);
        var cells = Keep(spawn, 64);
        Check(cells.Ok && cells.Lease!.Parts == NoPlayerParts, "cells.keep", $"{cells.Ok} {cells.Reason} {cells.Lease?.Parts}; spawn: {Loaded(spawn)}");
        var ground = Ray(far) is { Ok: true, Hit: { } g } ? g.Position.Y + 1 : far.Y + 2;
        var moved = await Teleport.To(bot.Entity, new WorldPosition(far.X, ground, far.Z), new TeleportOptions { FindGround = true });
        Check(moved.Ok, "player.moved_far", $"{moved.Status} {moved.Position}");
        var kept0 = World.KeepAreaStatus.CellsKept;
        await Wait(40);
        var heldView = Loaded(spawn);
        var kept = World.KeepAreaStatus.CellsKept - kept0;
        var nearHeld = Near(spawn);
        Check(kept > 0 && nearSpawn > 50 && nearHeld >= nearSpawn / 2, "cells.kept_while_held",
            $"before the move {nearSpawn} entities; 40 s after the bot left: {heldView}; unloads refused {kept}");
        cells.Lease?.Dispose();
        var released = Stopwatch.GetTimestamp();
        var gone = false;
        string after = heldView;
        for (var i = 0; i < 90 && !gone; i++)
        {
            await Wait(1);
            after = Loaded(spawn);
            gone = Near(spawn) < Math.Max(1, nearHeld / 10);
        }
        var keptAfter = World.KeepAreaStatus.CellsKept - kept0;
        Check(gone, "cells.unload_after_release", $"after {Stopwatch.GetElapsedTime(released).TotalSeconds:0} s: {after}; unloads refused in all {keptAfter}");
        Info($"creatures: {S(World.KeepAreaStatus)}");

        await WaterScan(bot);

        // player left: the relevance lease ends PlayerLeft once the bot is gone
        Context.Log.Info($"{Me}: ready for leave");
        var left = false;
        for (var i = 0; i < 120 && !left; i++)
        {
            await Wait(1);
            left = rel.Lease?.End == AreaLeaseEnd.PlayerLeft;
        }
        Check(left, "relevance.player_left", $"{rel.Lease?.End}");
        Check(World.KeepAreaStatus.Faults == 0, "faults", S(World.KeepAreaStatus));
        var last = Keep(far, 32);
        Info($"held into the server's stop: {last.Ok} {last.Lease?.DisplayName}");
    }

    // The step's budget on a dry point (one test each): 4096 answered, then BudgetExceeded; the time of one test.
    private async Task DryBudget(WorldPosition air)
    {
        await Next();
        int ok = 0, refused = 0;
        string? reason = null;
        var sw = Stopwatch.StartNew();
        for (var i = 0; i < 4200; i++)
        {
            var r = Queries.WaterAt(air);
            if (r.Ok) ok++;
            else { refused++; reason ??= r.Reason; }
        }
        sw.Stop();
        Check(ok == 4096 && refused == 104 && reason == "BudgetExceeded", "water.budget_dry",
            $"{ok} answered, {refused} refused ({reason}) in one step; {sw.Elapsed.TotalMilliseconds:0.0} ms in all, {sw.Elapsed.TotalMilliseconds * 1000 / Math.Max(1, ok):0.0} us a test");
    }

    // Water round the bot: planes of points 10 m apart over 300 m, 30 m below to 10 m above it; the first wet point is
    // measured (depth, and the surface checked from both sides), then the step budget is spent on purpose.
    private async Task WaterScan(Player bot)
    {
        var at = Players.All.FirstOrDefault(p => p.Slot == bot.Slot)?.Position ?? bot.Position!.Value;
        WaterInfo("player", new WorldPosition(at.X, at.Y + 150, at.Z));
        if (!Queries.WaterAvailable) return;
        WaterReading? wet = null;
        int points = 0, calls = 0;
        var sw = Stopwatch.StartNew();
        for (var y = at.Y - 30; y <= at.Y + 10 && wet == null; y += 2)
        {
            await Next();
            var area = Queries.WaterArea(new WorldPosition(at.X, y, at.Z), 150, 10);
            calls++;
            points += area.Samples.Count;
            if (!area.Ok)
            {
                Info($"water scan refused at y={y:0}: {area.Reason}");
                if (area.Reason == "OtherThread") return;
                continue;
            }
            wet = area.Samples.FirstOrDefault(s => s.Wet);
        }
        Info($"water scan: {points} points in {calls} calls, {sw.Elapsed.TotalMilliseconds:0} ms in all (one in-water test each)");
        if (wet == null)
        {
            // wider: 960 m squares round the far point and the spawn, 60 m below to 10 m above
            foreach (var c in new[] { at, Plateau, new WorldPosition(3704, 905, 1171) })
                for (var y = c.Y - 60; y <= c.Y + 10 && wet == null; y += 2)
                {
                    await Next();
                    var area = Queries.WaterArea(new WorldPosition(c.X, y, c.Z), 480, 32);
                    calls++;
                    points += area.Samples.Count;
                    if (area.Ok) wet = area.Samples.FirstOrDefault(s => s.Wet);
                }
            Info($"water scan, wider: {points} points in {calls} calls in all; wet {(wet == null ? "none" : wet.At.ToString())}");
        }
        await DryBudget(new WorldPosition(at.X, at.Y + 150, at.Z));
        if (wet == null) { Info("water scan: no water found: wet answers not seen"); return; }
        await Next();
        var d = Queries.WaterDepth(wet.At, 16);
        Info($"water: wet at {wet.At}: depth {d.Depth:0.00} m, surface found {d.SurfaceFound}");
        if (d.Ok && d.SurfaceFound)
        {
            var under = Queries.WaterAt(new WorldPosition(wet.At.X, wet.At.Y + d.Depth - 0.05, wet.At.Z));
            var over = Queries.WaterAt(new WorldPosition(wet.At.X, wet.At.Y + d.Depth + 0.1, wet.At.Z));
            Check(under.Ok && under.Wet && over.Ok && !over.Wet, "water.surface", $"5 cm under: {under.Wet}, 10 cm over: {over.Wet}");
        }
        else Check(d.Ok && d.Wet, "water.depth", $"{d}");
        // the step's budget: 4096 in-water tests for everyone; 69 at most per 16 m depth
        await Next();
        int ok = 0, refused = 0;
        string? reason = null;
        var bsw = Stopwatch.StartNew();
        for (var i = 0; i < 80; i++)
        {
            var r = Queries.WaterDepth(wet.At, 16);
            if (r.Ok) ok++;
            else { refused++; reason ??= r.Reason; }
        }
        Check(ok > 0 && ok <= 4096 / 21 && refused > 0 && reason == "BudgetExceeded", "water.budget",
            $"{ok} answered, {refused} refused ({reason}) in one step, {bsw.Elapsed.TotalMilliseconds:0.0} ms");
    }
}
