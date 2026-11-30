// SPDX-License-Identifier: MIT
// Safe-zone effects (Ops.ZoneEffects.cs, Kilnwarden kw-zones K1): heal zones (the highest rate, never a revive, never a
// full player), calm zones (shelter in, release out, leave, entity reuse, no shelter here), zones_add's heal and calm
// (kept when left out), zones_list and gameplay_status, zones.json both ways.
using System.Text.Json;
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Admin.Tests;

internal sealed class ShelterFake : IShelter
{
    public bool Available { get; set; } = true;
    public string? Reason => Available ? null : "combat.shelter is unavailable (test)";
    public bool Throws;
    public readonly Dictionary<EntityId, int> Held = [];
    public int Calls;
    // per player: bumped when the native side ends every hold on them, so the handles from before do nothing
    private readonly Dictionary<EntityId, int> _epoch = [];

    public IDisposable Shelter(EntityId player)
    {
        Calls++;
        if (Throws) throw new KilnUnavailableException("combat.shelter", "no shelter (test)");
        Held[player] = Held.GetValueOrDefault(player) + 1;
        return new Hold(this, player, _epoch.GetValueOrDefault(player));
    }

    public bool IsSheltered(EntityId player) => Held.ContainsKey(player);

    /// <summary>kiln.combat.shelter ends every hold on the player on its own (the entity gone at a scan, the server world
    /// closing): Combat.IsSheltered is false, and disposing an ended hold does nothing.</summary>
    public void EndNative(EntityId player)
    {
        Held.Remove(player);
        _epoch[player] = _epoch.GetValueOrDefault(player) + 1;
    }

    private sealed class Hold(ShelterFake f, EntityId e, int epoch) : IDisposable
    {
        private bool _done;
        public void Dispose()
        {
            if (_done) return;
            _done = true;
            if (f._epoch.GetValueOrDefault(e) != epoch) return;
            if (--f.Held[e] == 0) f.Held.Remove(e);
        }
    }
}

internal sealed class ZoneHealFake : IZoneHeal
{
    public bool Available { get; set; } = true;
    public readonly Dictionary<EntityId, Health> Hp = [];
    public readonly List<(EntityId, int)> Heals = [];
    public bool TryGetHealth(EntityId entity, out Health health) => Hp.TryGetValue(entity, out health);
    public int Heal(EntityId entity, int amount)
    {
        Heals.Add((entity, amount));
        var h = Hp[entity];
        var add = Math.Min(amount, h.Max - h.Current);
        Hp[entity] = h with { Current = h.Current + add };
        return add;
    }
}

public sealed class ZoneEffectsTests : AdminTest
{
    private const ulong Ann = 76561198000000001, Bo = 76561198000000002, Cy = 76561198000000003;
    private static readonly EntityId A = new(11), B = new(12), C = new(13);
    private readonly ZoneFactoryFake _made = new();
    private readonly ShelterFake _shelter = new();
    private readonly ZoneHealFake _heal = new();
    private readonly ZoneEffects _fx;

    public ZoneEffectsTests()
    {
        Ops.DataDirectory = Dir;
        Ops.ZoneFactory = _made.Make;
        Ops.ReloadZonesForTests(Log);
        _fx = Ops.StartZoneEffects(_shelter, _heal);
    }

    public override void Dispose()
    {
        Ops.ZoneEffectsUnload();
        Ops.ReloadZonesForTests(Log);
        base.Dispose();
    }

    private static PvpPlayer P(EntityId e, ulong steam, double x) => new(e, steam, e.ToString(), new WorldPosition(x, 0, 0));

    private static JsonObject Zone(string name) => Ops.ZonesJson().Single(z => z!["name"]!.GetValue<string>() == name)!.AsObject();

    [Fact]
    public void Heal_zones_heal_living_hurt_players_inside_by_the_highest_rate_and_never_revive()
    {
        Ops.ZonesAdd(J.O("""{"name":"Spring","x":0,"y":0,"z":0,"radius":20,"deny":[],"heal":4}"""), Log);
        Ops.ZonesAdd(J.O("""{"name":"Shrine","x":10,"y":0,"z":0,"radius":5,"deny":[],"heal":10}"""), Log);
        Assert.Empty(_made.Made);  // heal zones that refuse nothing have no Kiln.Gameplay zone
        Assert.Equal(4, Ops.HealAt(new WorldPosition(0, 0, 0)));
        Assert.Equal(10, Ops.HealAt(new WorldPosition(10, 0, 0)));  // overlap: the highest, not 14
        Assert.Null(Ops.HealAt(new WorldPosition(50, 0, 0)));
        _heal.Hp[A] = new Health(50, 200, false, true, false);   // inside Spring: 4 % of 200 = 8
        _heal.Hp[B] = new Health(50, 95, false, true, false);    // inside both: 10 % of 95 = 9.5 -> 10
        _heal.Hp[C] = new Health(0, 100, true, true, false);     // dead inside: never revived
        var d = new EntityId(14);
        _heal.Hp[d] = new Health(100, 100, false, true, false);  // full: nothing
        var e = new EntityId(15);
        _heal.Hp[e] = new Health(10, 100, false, true, false);   // outside
        var players = new[] { P(A, Ann, 0), P(B, Bo, 10), P(C, Cy, 1), new PvpPlayer(d, 76561198000000004, "d", new(2, 0, 0)),
            new PvpPlayer(e, 76561198000000005, "e", new(60, 0, 0)) };
        Assert.Equal(2, _fx.HealStep(players));
        Assert.Equal([(A, 8), (B, 10)], _heal.Heals);
        Assert.Equal((58, 60), (_heal.Hp[A].Current, _heal.Hp[B].Current));
        Assert.Equal(0, _heal.Hp[C].Current);
        // up to the maximum, then nothing
        _heal.Hp[B] = new Health(94, 95, false, true, false);
        _heal.Heals.Clear();
        _fx.HealStep([P(B, Bo, 10)]);
        Assert.Equal(95, _heal.Hp[B].Current);
        _fx.HealStep([P(B, Bo, 10)]);
        Assert.Single(_heal.Heals);
        // the zone's heal cleared: nobody heals
        Ops.ZonesAdd(J.O("""{"name":"Shrine","x":10,"y":0,"z":0,"radius":5,"heal":null,"pvp":"safe"}"""), Log);
        Assert.Equal(4, Ops.HealAt(new WorldPosition(10, 0, 0)));
        // no Kiln.Combat: nothing
        _heal.Available = false;
        _heal.Heals.Clear();
        Assert.Equal(0, _fx.HealStep(players));
        Assert.Empty(_heal.Heals);
    }

    [Fact]
    public void Heal_runs_every_49_steps_only_while_a_heal_zone_exists()
    {
        Assert.Equal(49, ZoneEffects.HealEverySteps);
        Ops.ZonesAdd(J.O("""{"name":"Spring","x":0,"y":0,"z":0,"radius":20,"deny":["build"]}"""), Log);
        Assert.Null(Ops.HealAt(new WorldPosition(0, 0, 0)));
        Ops.ZoneHealStep(49);  // no heal zone: no player read (no Kiln.Players here either), nothing healed
        Assert.Empty(_heal.Heals);
    }

    [Fact]
    public void Calm_zones_shelter_players_inside_and_let_go_when_they_step_out_leave_or_the_zone_goes()
    {
        Ops.ZonesAdd(J.O("""{"name":"Haven","x":0,"y":0,"z":0,"radius":10,"deny":[],"calm":true}"""), Log);
        Assert.True(Ops.CalmAt(new WorldPosition(5, 0, 0)));
        Assert.False(Ops.CalmAt(new WorldPosition(15, 0, 0)));
        _fx.CalmStep([P(A, Ann, 0), P(B, Bo, 30)], anyCalm: true);
        Assert.Equal([A], _shelter.Held.Keys);
        Assert.True(_fx.IsSheltered(A));
        var calls = _shelter.Calls;
        _fx.CalmStep([P(A, Ann, 1), P(B, Bo, 30)], anyCalm: true);
        Assert.Equal(calls, _shelter.Calls);  // only changes reach Kiln
        // A steps out, B steps in
        _fx.CalmStep([P(A, Ann, 30), P(B, Bo, 2)], anyCalm: true);
        Assert.Equal([B], _shelter.Held.Keys);
        // B leaves the game: let go at once
        _fx.Forget(B);
        Assert.Empty(_shelter.Held);
        // B's entity id is someone else's now: the new player is sheltered on their own account
        _fx.CalmStep([P(B, Bo, 2)], anyCalm: true);
        _fx.CalmStep([P(B, Cy, 2)], anyCalm: true);
        Assert.Equal(1, _shelter.Held[B]);
        // not in the list any more (left between passes): let go
        _fx.CalmStep([], anyCalm: true);
        Assert.Empty(_shelter.Held);
        // the zone's calm turned off, through the step the PvP pass runs
        _fx.CalmStep([P(A, Ann, 0)], anyCalm: true);
        Ops.ZonesAdd(J.O("""{"name":"Haven","x":0,"y":0,"z":0,"radius":10,"calm":false,"heal":5}"""), Log);
        Ops.CalmStep([P(A, Ann, 0)]);
        Assert.Empty(_shelter.Held);
        // and back on, then removed
        Ops.ZonesAdd(J.O("""{"name":"Haven","x":0,"y":0,"z":0,"radius":10,"calm":true}"""), Log);
        Ops.CalmStep([P(A, Ann, 0)]);
        Assert.Single(_shelter.Held);
        Ops.ZonesRemove(J.O("""{"name":"Haven"}"""), Log);
        Ops.CalmStep([P(A, Ann, 0)]);
        Assert.Empty(_shelter.Held);
    }

    [Fact]
    public void A_hold_the_native_side_ended_is_taken_again_at_the_next_calm_pass()
    {
        Ops.ZonesAdd(J.O("""{"name":"Haven","x":0,"y":0,"z":0,"radius":10,"deny":[],"calm":true}"""), Log);
        _fx.CalmStep([P(A, Ann, 0), P(B, Bo, 1)], anyCalm: true);
        Assert.Equal(2, _shelter.Held.Count);
        var calls = _shelter.Calls;
        // kiln.combat.shelter ended A's holds on its own (the entity gone at a scan, or the server world closed and a new one
        // runs with A at the same id): Kiln.Admin still has A's handle, but A is no longer sheltered
        _shelter.EndNative(A);
        Assert.False(_shelter.IsSheltered(A));
        _fx.CalmStep([P(A, Ann, 0), P(B, Bo, 1)], anyCalm: true);
        Assert.Equal(1, _shelter.Held[A]);  // held again, once
        Assert.Equal(1, _shelter.Held[B]);  // B's hold untouched
        Assert.Equal(calls + 1, _shelter.Calls);
        Assert.True(_fx.IsSheltered(A));
        _fx.CalmStep([P(A, Ann, 0), P(B, Bo, 1)], anyCalm: true);
        Assert.Equal(calls + 1, _shelter.Calls);  // sheltered: nothing more reaches Kiln
        // stepping out lets go of the new hold
        _fx.CalmStep([P(A, Ann, 30), P(B, Bo, 1)], anyCalm: true);
        Assert.False(_shelter.Held.ContainsKey(A));
        // a hold taken again that fails says why and is tried again at the next pass
        _shelter.EndNative(B);
        _shelter.Throws = true;
        _fx.CalmStep([P(B, Bo, 1)], anyCalm: true);
        Assert.Empty(_shelter.Held);
        Assert.False(_fx.IsSheltered(B));
        Assert.NotNull(_fx.LastError);
        _shelter.Throws = false;
        _fx.CalmStep([P(B, Bo, 1)], anyCalm: true);
        Assert.Equal(1, _shelter.Held[B]);
        Assert.Null(_fx.LastError);
    }

    [Fact]
    public void A_reload_or_unload_leaves_nobody_sheltered()
    {
        Ops.ZonesAdd(J.O("""{"name":"Haven","x":0,"y":0,"z":0,"radius":10,"deny":[],"calm":true}"""), Log);
        Ops.CalmStep([P(A, Ann, 0), P(B, Bo, 1)]);
        Assert.Equal(2, _shelter.Held.Count);
        Ops.StartZoneEffects(_shelter, _heal);  // Kiln.Admin loaded again
        Assert.Empty(_shelter.Held);
        Ops.CalmStep([P(A, Ann, 0)]);
        Assert.Single(_shelter.Held);
        Ops.ZoneEffectsUnload();
        Assert.Empty(_shelter.Held);
        Assert.Null(Ops.Effects);
    }

    [Fact]
    public void Without_combat_shelter_calm_is_inactive_with_a_reason_and_nobody_is_held()
    {
        Ops.ZonesAdd(J.O("""{"name":"Haven","x":0,"y":0,"z":0,"radius":10,"deny":[],"calm":true}"""), Log);
        Ops.ZonesAdd(J.O("""{"name":"Plain","x":50,"y":0,"z":0,"radius":10,"deny":["build"]}"""), Log);
        var haven = Zone("Haven");
        Assert.True(haven["calm"]!.GetValue<bool>() && haven["calmActive"]!.GetValue<bool>());
        Assert.Null(haven["calmReason"]);
        Assert.False(Zone("Plain")["calmActive"]!.GetValue<bool>());
        Ops.CalmStep([P(A, Ann, 0)]);
        Assert.Single(_shelter.Held);
        _shelter.Available = false;
        Ops.CalmStep([P(A, Ann, 0)]);
        Assert.Empty(_shelter.Held);
        haven = Zone("Haven");
        Assert.False(haven["calmActive"]!.GetValue<bool>());
        Assert.Contains("combat.shelter", haven["calmReason"]!.GetValue<string>());
        Assert.Null(Zone("Plain")["calmReason"]);
        var status = Ops.GameplayStateJson(null);
        Assert.Equal(["heal", "calm"], status["zoneEffects"]!.AsArray().Select(n => n!.GetValue<string>()));
        Assert.False(status["calmActive"]!.GetValue<bool>());
        Assert.Contains("combat.shelter", status["calmReason"]!.GetValue<string>());
        // the row is there but the call refuses: inactive with the call's reason
        _shelter.Available = true;
        _shelter.Throws = true;
        Ops.CalmStep([P(A, Ann, 0)]);
        Assert.Empty(_shelter.Held);
        Assert.Contains("no shelter (test)", Zone("Haven")["calmReason"]!.GetValue<string>());
        _shelter.Throws = false;
        Ops.CalmStep([P(A, Ann, 0)]);
        Assert.True(Zone("Haven")["calmActive"]!.GetValue<bool>());
        Assert.True(Ops.GameplayStateJson(null)["calmActive"]!.GetValue<bool>());
        // a refusal is forgotten once no calm zone is left
        _shelter.Throws = true;
        Ops.CalmStep([P(A, Ann, 30), P(B, Bo, 0)]);
        Assert.False(Ops.GameplayStateJson(null)["calmActive"]!.GetValue<bool>());
        Ops.ZonesRemove(J.O("""{"name":"Haven"}"""), Log);
        Ops.CalmStep([P(B, Bo, 0)]);
        Assert.True(Ops.GameplayStateJson(null)["calmActive"]!.GetValue<bool>());
    }

    [Fact]
    public void The_game_s_shelter_is_off_without_the_combat_shelter_row()
    {
        // no native host in the tests, so no combat.shelter row: calm reports why (GameShelter in Ops.ZoneShelter.cs)
        Ops.StartZoneEffects(heal: _heal);
        Ops.ZonesAdd(J.O("""{"name":"Haven","x":0,"y":0,"z":0,"radius":10,"deny":[],"calm":true}"""), Log);
        Ops.CalmStep([P(A, Ann, 0)]);
        var haven = Zone("Haven");
        Assert.False(haven["calmActive"]!.GetValue<bool>());
        Assert.Contains("combat.shelter", haven["calmReason"]!.GetValue<string>());
        Assert.Equal(0, Ops.Effects!.Sheltered);
    }

    [Fact]
    public void Zones_add_takes_heal_and_calm_keeps_them_when_left_out_and_null_clears()
    {
        foreach (var bad in new[] { "0", "26", "\"4\"", "true" })
            Assert.Contains("heal must be", Assert.Throws<AdminError>(() =>
                Ops.ZonesAdd(J.O($$"""{"name":"X","x":0,"y":0,"z":0,"radius":10,"deny":[],"heal":{{bad}}}"""), Log)).Message);
        Assert.Contains("calm must be", Assert.Throws<AdminError>(() =>
            Ops.ZonesAdd(J.O("""{"name":"X","x":0,"y":0,"z":0,"radius":10,"deny":[],"calm":"yes"}"""), Log)).Message);
        // "a zone must do something": deny, pvp, heal or calm
        Assert.Contains("heals or is calm", Assert.Throws<AdminError>(() =>
            Ops.ZonesAdd(J.O("""{"name":"X","x":0,"y":0,"z":0,"radius":10,"deny":[],"calm":false,"heal":null}"""), Log)).Message);
        Ops.ZonesAdd(J.O("""{"name":"Heals","x":0,"y":0,"z":0,"radius":10,"deny":[],"heal":2.5}"""), Log);
        Ops.ZonesAdd(J.O("""{"name":"Calm","x":50,"y":0,"z":0,"radius":10,"deny":[],"calm":true}"""), Log);
        // the Kilnwarden preset: a safe zone that heals and is calm
        Ops.ZonesAdd(J.O("""{"name":"Safe","x":100,"y":0,"z":0,"radius":10,"deny":[],"owners":[],"allowAdmins":true,"kinds":null,"base":null,"pvp":"safe","heal":4,"calm":true}"""), Log);
        Assert.Equal((2.5, false), (Zone("Heals")["heal"]!.GetValue<double>(), Zone("Heals")["calm"]!.GetValue<bool>()));
        Assert.Null(Zone("Calm")["heal"]);
        Assert.True(Zone("Calm")["calm"]!.GetValue<bool>());
        // an older client's edit (no heal, no calm, no deny) keeps all three
        Ops.ZonesAdd(J.O("""{"name":"Safe","x":100,"y":0,"z":0,"radius":30,"owners":[],"allowAdmins":true}"""), Log);
        var safe = Zone("Safe");
        Assert.Equal((4.0, true, "safe", 30.0), (safe["heal"]!.GetValue<double>(), safe["calm"]!.GetValue<bool>(),
            safe["pvp"]!.GetValue<string>(), safe["radius"]!.GetValue<double>()));
        Assert.Empty(safe["deny"]!.AsArray());
        Assert.True(Backend.Logged("heals 4% every 2 s, calm"));
        // null clears heal, null or false clears calm; with pvp still set the zone still does something
        Ops.ZonesAdd(J.O("""{"name":"Safe","x":100,"y":0,"z":0,"radius":30,"heal":null,"calm":null}"""), Log);
        safe = Zone("Safe");
        Assert.Null(safe["heal"]);
        Assert.False(safe["calm"]!.GetValue<bool>());
        // a zone that only heals cannot lose its heal and do nothing
        Assert.Throws<AdminError>(() => Ops.ZonesAdd(J.O("""{"name":"Heals","x":0,"y":0,"z":0,"radius":10,"heal":null}"""), Log));
        Assert.Equal(2.5, Zone("Heals")["heal"]!.GetValue<double>());
    }

    [Fact]
    public void Zones_json_keeps_heal_and_calm_older_files_load_and_an_older_Kiln_Admin_reads_the_new_file()
    {
        Ops.ZonesAdd(J.O("""{"name":"Safe","x":1,"y":2,"z":3,"radius":10,"deny":["build"],"pvp":"safe","heal":4,"calm":true}"""), Log);
        Ops.ZonesAdd(J.O("""{"name":"Plain","x":50,"y":0,"z":0,"radius":10}"""), Log);
        var file = Path.Combine(Dir, "zones.json");
        var text = File.ReadAllText(file);
        Assert.Contains("\"Heal\": 4", text);
        Assert.Contains("\"Calm\": true", text);
        Ops.ReloadZonesForTests(Log);
        var safe = Zone("Safe");
        Assert.Equal((4.0, true), (safe["heal"]!.GetValue<double>(), safe["calm"]!.GetValue<bool>()));
        Assert.True(Ops.CalmAt(new WorldPosition(1, 2, 3)));
        Assert.Null(Zone("Plain")["heal"]);
        Assert.False(Zone("Plain")["calm"]!.GetValue<bool>());
        // Kiln.Admin 0.2.0-dev.31.33's SavedZone reads this file whole, skipping the new fields (System.Text.Json's default)
        var older = JsonSerializer.Deserialize<OlderSavedZone[]>(text)!;
        Assert.Equal(["Safe", "Plain"], older.Select(z => z.Name));
        Assert.Equal(("safe", 10.0), (older[0].Pvp, older[0].Radius));
        Assert.Equal(["build"], older[0].Deny);
        // a zones.json from before the effects: no heal, not calm
        File.WriteAllText(file, """[{"Name":"Legacy","X":1,"Y":2,"Z":3,"Radius":9,"Deny":["build"],"Owners":[],"AllowAdmins":true,"Pvp":"safe"}]""");
        Ops.ReloadZonesForTests(Log);
        var legacy = Zone("Legacy");
        Assert.Null(legacy["heal"]);
        Assert.False(legacy["calm"]!.GetValue<bool>());
        Assert.Equal("safe", legacy["pvp"]!.GetValue<string>());
    }

    [Fact]
    public void A_raid_on_a_calm_zone_is_a_warning_not_a_refusal()
    {
        Ops.ZonesAdd(J.O("""{"name":"Haven","x":0,"y":0,"z":0,"radius":10,"deny":[],"calm":true}"""), Log);
        Ops.ZonesAdd(J.O("""{"name":"Fort","x":50,"y":0,"z":0,"radius":10}"""), Log);
        Assert.Contains("calm zone", Ops.CalmRaidWarning("haven"));
        Assert.Null(Ops.CalmRaidWarning("Fort"));
        Assert.Null(Ops.CalmRaidWarning(null));
    }

    /// <summary>SavedZone as Kiln.Admin 0.2.0-dev.31.33 had it.</summary>
    private sealed record OlderSavedZone(string Name, double X, double Y, double Z, double Radius, string[] Deny, ulong[] Owners,
        bool AllowAdmins)
    {
        public string[]? Kinds { get; init; }
        public string? Pvp { get; init; }
        public string? Base { get; init; }
        public double[]? Min { get; init; }
        public double[]? Max { get; init; }
    }
}
