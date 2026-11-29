// SPDX-License-Identifier: MIT
// Kiln.Admin's persistent spawners and raids (0.2.0-dev.31.33, Ops.Spawners.cs / Ops.Raids.cs) on a lab server with no
// players. Prints "spawner-test: PASS ..." / "FAIL ..." / "INFO ..." lines and "spawner-test: DONE <pass> <fail>".
// Kiln.Admin is driven through its file bridge (requests/<id>.json -> results/<id>.json), as an outside tool would;
// spawned player characters stand in for players (the lab switch, written by run.sh). The checks:
//   - a spawner sleeps while the only player character is outside its radius (inside radius x 1.25);
//   - one within the radius wakes it: count creatures, Transient (DoNotSave), the level, health and damage asked for;
//   - a killed creature comes back after the respawn delay;
//   - the creatures go 2 minutes after the last player character went away;
//   - a raid launch spawns the group at the place, it is listed as running, raid_stop takes its creatures away;
//   - a reload of Kiln.Admin (reload-test kiln-admin 2) takes the old creatures away, leaks no context, and the kept
//     spawner wakes again after it.
using System.Text.Json;
using System.Text.Json.Nodes;
using Kiln;

namespace SpawnerTest;

public sealed class SpawnerTestMod : Mod
{
    private const string Me = "spawner-test";
    private const string Vukah = "Enemy_Vukah_Melee";
    private const string SpawnerTag = "kiln-admin:spawner:lab-vukahs";
    private const string RaidTag = "kiln-admin:raid:";
    // the lab world's ground 60 m from the base (mods/tests/creatures-test)
    private static readonly WorldPosition Spot = new(3865.8, 833.0, 1433.8);
    private int _pass, _fail, _n;
    private readonly List<EntityId> _mine = [];
    private string _bridge = "", _control = "";

    private void Info(string s) => Log.Info($"{Me}: INFO {s}");

    private bool Check(bool ok, string what)
    {
        if (ok) _pass++;
        else _fail++;
        Log.Info($"{Me}: {(ok ? "PASS" : "FAIL")} {what}");
        return ok;
    }

    public override void OnLoad() => _ = RunGuarded();

    public override void OnUnload()
    {
        foreach (var e in _mine)
            try { Spawn.Destroy(e); } catch { }
        _mine.Clear();
    }

    private async Task Steps(int n)
    {
        for (var i = 0; i < n; i++) await Context.Scheduler.NextTick();
    }

    private async Task Seconds(double s)
    {
        var until = Environment.TickCount64 + (long)(s * 1000);
        while (Environment.TickCount64 < until) await Steps(1);
    }

    private async Task RunGuarded()
    {
        try
        {
            await Run();
        }
        catch (Exception e)
        {
            Check(false, $"the run threw: {e}");
        }
        finally
        {
            OnUnload();
            Log.Info($"{Me}: DONE {_pass} {_fail}");
        }
    }

    // ---- Kiln.Admin through its file bridge ----

    private async Task<JsonNode?> Op(string op, JsonObject? args = null, bool mayFail = false)
    {
        var id = $"st-{Environment.ProcessId}-{++_n}";
        var req = args?.DeepClone().AsObject() ?? new JsonObject();
        req["op"] = op;
        var tmp = Path.Combine(_bridge, "requests", id + ".tmp");
        File.WriteAllText(tmp, req.ToJsonString());
        File.Move(tmp, Path.Combine(_bridge, "requests", id + ".json"));
        var result = Path.Combine(_bridge, "results", id + ".json");
        for (var i = 0; i < 600; i++)
        {
            await Steps(2);
            if (!File.Exists(result)) continue;
            JsonObject r;
            try
            {
                r = (JsonObject)JsonNode.Parse(File.ReadAllText(result))!;
            }
            catch (Exception) when (i < 599)
            {
                continue;
            }
            File.Delete(result);
            if (r["ok"]?.GetValue<bool>() != true)
            {
                if (!mayFail) Check(false, $"{op} answered: {r["error"]}");
                return null;
            }
            return r["data"];
        }
        Check(false, $"{op}: no answer from Kiln.Admin's file bridge in {_bridge}");
        return null;
    }

    private static JsonObject J(string json) => (JsonObject)JsonNode.Parse(json)!;

    private async Task<JsonNode?> Status() =>
        (await Op("spawners_list"))?.AsArray().FirstOrDefault(s => s?["id"]?.GetValue<string>() == "lab-vukahs")?["status"];

    /// <summary>The living creatures with this tag (a killed one's body stays in the world until the game takes it).</summary>
    private static List<EntityId> Tagged(string tagPrefix) =>
        [.. Spawn.Tracked.Where(t => t.IsLive && t.Tag is { } tag && tag.StartsWith(tagPrefix, StringComparison.Ordinal))
            .Select(t => t.Entity).Where(e => Creatures.Of(e).Inspect() is { Dead: false })];

    private static int Bodies(string tagPrefix) =>
        Spawn.Tracked.Count(t => t.IsLive && t.Tag is { } tag && tag.StartsWith(tagPrefix, StringComparison.Ordinal) && Creatures.Of(t.Entity).Inspect() is { Dead: true });

    private async Task<EntityId> Character(WorldPosition at)
    {
        var e = await Spawn.Entity("1_Player", at with { Y = at.Y + 1 }, 0, new SpawnOptions { Tag = Me, Flags = SpawnFlags.Transient });
        _mine.Add(e);
        return e;
    }

    private void Gone(EntityId e)
    {
        try { Spawn.Destroy(e); } catch { }
        _mine.Remove(e);
    }

    private async Task Run()
    {
        var server = Path.GetFullPath(Path.Combine(Context.Info.Directory, "..", "..", ".."));
        _bridge = Path.Combine(server, "shroudforge", "exports", "emberwatch");
        _control = Path.Combine(server, "kiln", "control");
        for (var i = 0; i < 240 && !(Spawn.WorldRunning && Creatures.Available); i++) await Seconds(1);
        if (!Check(Spawn.WorldRunning && Creatures.Available, "the world runs and Kiln.Creatures is there")) return;
        await Seconds(5);  // Kiln.Admin's bridge is up
        if (!Check((await Op("places_list")) is JsonArray, "Kiln.Admin answers places_list")) return;

        // ---- set-up ----
        await Op("spawners_remove", J("""{"id":"lab-vukahs"}"""), mayFail: true);
        await Op("raid_stop", mayFail: true);
        await Op("places_remove", J("""{"name":"Lab spot"}"""), mayFail: true);
        await Op("places_set", new JsonObject { ["name"] = "Lab spot", ["x"] = JsonValue.Create(Spot.X), ["y"] = JsonValue.Create(Spot.Y), ["z"] = JsonValue.Create(Spot.Z), ["note"] = "spawner-test" });
        var set = await Op("spawners_set", J("""
            {"id":"lab-vukahs","name":"Lab Vukahs","what":"Enemy_Vukah_Melee","place":"Lab spot","count":3,"level":12,"health":2,
             "damage":1.5,"respawnSeconds":15,"radius":32,"spread":3,"enabled":true}
            """));
        Check(set is JsonArray a && a.Count >= 1, "spawners_set answers the list");
        Check((await Op("places_remove", J("""{"name":"Lab spot"}"""), mayFail: true)) is null, "a place a spawner uses is not removed");

        // ---- asleep: a player character at 38 m (inside 1.25 x 32 m, outside 32 m) ----
        var far = await Character(Spot with { X = Spot.X + 38 });
        await Seconds(4);
        var st = await Status();
        Check(st?["alive"]?.GetValue<int>() == 0 && st?["active"]?.GetValue<bool>() == false, $"asleep with a player character at 38 m: {st?.ToJsonString()}");
        Check(Tagged(SpawnerTag).Count == 0, "and nothing of it in the world");

        // ---- awake ----
        var near = await Character(Spot with { X = Spot.X + 6 });
        await Seconds(4);
        st = await Status();
        var mine = Tagged(SpawnerTag);
        Check(st?["alive"]?.GetValue<int>() == 3 && st?["active"]?.GetValue<bool>() == true && mine.Count == 3,
            $"awake with one at 6 m: {st?.ToJsonString()}, {mine.Count} tagged");
        Check(mine.All(e => World.Has(e, "DoNotSave")), "its creatures are Transient (DoNotSave: never in the save)");
        var plain = await Creatures.Spawn(Vukah, Spot with { X = Spot.X - 10 }, 0, new CreatureSpawnOptions { Tag = Me });
        _mine.Add(plain);
        await Steps(5);
        if (mine.Count > 0 && Creatures.Of(mine[0]).Inspect() is { } ci && Creatures.Of(plain).Inspect() is { } pi)
        {
            Check(ci.Level == 12, $"level 12 asked, {ci.Level} (plain: {pi.Level}); health {ci.Health}/{ci.HealthMax}");
            Check(Math.Abs(ci.DamageMultiplier - 1.5 * pi.DamageMultiplier) < 0.01, $"damage x1.5: {ci.DamageMultiplier:0.###} vs plain {pi.DamageMultiplier:0.###}");
            var kinds = new[] { DamageKind.Physical, DamageKind.Pierce, DamageKind.Fire };
            Check(kinds.All(k => Math.Abs(Creatures.Of(mine[0]).Resistance[k] - Creatures.Of(plain).Resistance[k]) < 0.001),
                "health leaves the susceptibilities as the game has them: " +
                string.Join(", ", kinds.Select(k => $"{k} {Creatures.Of(mine[0]).Resistance[k]:0.###}/{Creatures.Of(plain).Resistance[k]:0.###}")));
            // health x2 = half of each hit's damage, through Kiln.Admin's EntityHurtEvent handler: a Kiln.Combat hit
            // (posted inside the call) through the damage op ...
            var h0 = Combat.GetHealth(mine[0])?.Current ?? 0;
            var p0 = Combat.GetHealth(plain)?.Current ?? 0;
            var hit = await Op("damage", new JsonObject { ["entity"] = mine[0].Value, ["amount"] = 40 });
            var hitPlain = await Op("damage", new JsonObject { ["entity"] = plain.Value, ["amount"] = 40 });
            var lost = h0 - (hit?["health"]?.GetValue<int>() ?? h0);
            var lostPlain = p0 - (hitPlain?["health"]?.GetValue<int>() ?? p0);
            Check(lost == 20 && lostPlain == 40, $"health x2: a 40-point hit takes {lost} from the spawner's creature, {lostPlain} from the plain one");
            // ... and a hit held and reported like the engine's own (weapons, spells, AI attacks): the path player hits take
            if (mine.Count > 1 && Combat.GetHealth(mine[1]) is { } g0)
            {
                var r = await Combat.Damage(mine[1], 40, EntityId.None, new DamageOptions { AsGameHit = true, NoCredit = true });
                Check(r.State == HitState.Applied && r.HealthBefore - r.HealthAfter == 20,
                    $"health x2 on a hit held like the game's: {r.State}, {r.HealthBefore} -> {r.HealthAfter} (was {g0.Current}/{g0.Max})");
            }
            else Check(false, "a second spawner creature for the game-hit check");
        }
        Gone(plain);

        // ---- a death comes back after 15 s ----
        var victim = mine.FirstOrDefault();
        if (!victim.IsNone) await Op("kill", new JsonObject { ["entity"] = victim.Value });
        await Seconds(3);
        st = await Status();
        Check(st?["alive"]?.GetValue<int>() == 2 && st?["nextRespawnAt"] is JsonValue, $"after a kill: {st?.ToJsonString()}");
        await Seconds(15);
        st = await Status();
        Check(st?["alive"]?.GetValue<int>() == 3 && Tagged(SpawnerTag).Count == 3, $"back after the 15 s delay: {st?.ToJsonString()}");

        // ---- everyone leaves: gone after 2 minutes ----
        Gone(near);
        Gone(far);
        await Seconds(100);
        st = await Status();
        Check(st?["alive"]?.GetValue<int>() == 3, $"still there 100 s after the last player character left: {st?.ToJsonString()}");
        await Seconds(25);
        st = await Status();
        Check(st?["alive"]?.GetValue<int>() == 0 && Tagged(SpawnerTag).Count == 0, $"gone 125 s after: {st?.ToJsonString()}, {Tagged(SpawnerTag).Count} tagged");
        Info($"bodies of killed spawner creatures still in the world (the game's to take): {Bodies(SpawnerTag)}");

        // ---- a raid ----
        await Op("groups_set", J("""{"name":"Lab pack","lines":[{"what":"Enemy_Vukah_Melee","count":2,"level":8,"loot":"none"}]}"""));
        var defender = await Character(Spot with { Z = Spot.Z + 10 });
        var run = await Op("raid_launch", J("""{"group":"Lab pack","place":"Lab spot","warnSeconds":0}"""));
        Check(run?["total"]?.GetValue<int>() == 2, $"raid_launch: {run?.ToJsonString()}");
        await Seconds(3);
        var raids = await Op("raids_list");
        var active = raids?["active"]?.AsArray();
        Check(active?.Count == 1 && active[0]?["alive"]?.GetValue<int>() == 2, $"listed as running with 2 up: {active?.ToJsonString()}");
        var raiders = Tagged(RaidTag);
        Check(raiders.Count == 2 && raiders.All(e => World.Has(e, "DoNotSave")), $"{raiders.Count} raid creatures in the world, Transient");
        await Seconds(3);
        foreach (var e in raiders) Info($"raider {e}: target {Creatures.Of(e).Inspect()?.Target}, state {Creatures.Of(e).Inspect()?.State} (the defender is {defender})");
        await Op("raid_stop");
        await Seconds(2);
        Check(Tagged(RaidTag).Count == 0 && (await Op("raids_list"))?["active"]?.AsArray().Count == 0, "raid_stop takes them away");
        await Op("groups_remove", J("""{"name":"Lab pack"}"""));

        // ---- a reload of Kiln.Admin ----
        await Seconds(3);  // the defender wakes the spawner
        var before = Tagged(SpawnerTag);
        Check(before.Count == 3, $"awake again before the reload ({before.Count})");
        var refs = before.Select(EntityRef.Of).ToList();
        Directory.CreateDirectory(_control);
        var result = Path.Combine(_control, "spawner-test-reload.result.json");
        File.Delete(result);
        File.WriteAllText(Path.Combine(_control, "spawner-test-reload.cmd"), "reload-test kiln-admin 2");
        for (var i = 0; i < 120 && !File.Exists(result); i++) await Seconds(1);
        var rr = File.Exists(result) ? JsonNode.Parse(File.ReadAllText(result)) : null;
        Check(rr?["ok"]?.GetValue<bool>() == true, $"reload-test kiln-admin 2: {rr?["message"]}");
        Check(refs.All(r => !r.IsAlive), "the old instance's creatures are gone");
        await Seconds(6);
        st = await Status();
        Check(st?["alive"]?.GetValue<int>() == 3 && Tagged(SpawnerTag).Count == 3, $"the kept spawner is back after the reload: {st?.ToJsonString()}");

        // ---- clean up ----
        await Op("spawners_remove", J("""{"id":"lab-vukahs"}"""));
        await Seconds(2);
        Check(Tagged(SpawnerTag).Count == 0, "spawners_remove takes its creatures away");
        await Op("places_remove", J("""{"name":"Lab spot"}"""));
        Gone(defender);
    }
}
