// SPDX-License-Identifier: MIT
// PvP (Ops.Pvp.cs): hostility groups follow teams, players with no team stand alone, friendly fire per team, safe zones
// always win, arena mode, off clears everything, players who leave; and the settings file.
using Xunit;

namespace Kiln.Admin.Tests;

public sealed class PvpTests : AdminTest
{
    private const ulong Ann = 76561198000000001, Bo = 76561198000000002, Cy = 76561198000000003;
    private static readonly EntityId A = new(11), B = new(12), C = new(13);
    private readonly TeamStore _teams;
    private readonly HostilityFake _h = new();
    private readonly List<(WorldPosition Center, double R, bool Safe)> _zones = [];
    private readonly PvpEngine _pvp;
    private readonly Dictionary<EntityId, WorldPosition?> _at = new() { [A] = new(0, 0, 0), [B] = new(5, 0, 0), [C] = new(10, 0, 0) };

    public PvpTests()
    {
        _teams = new TeamStore(Path.Combine(Dir, "teams.json"));
        _pvp = new PvpEngine(_h, _teams, p => (_zones.Any(z => z.Safe && p.DistanceTo(z.Center) <= z.R), _zones.Any(z => !z.Safe && p.DistanceTo(z.Center) <= z.R)));
    }

    private void Step(params EntityId[] who)
    {
        var ids = who.Length > 0 ? who : [A, B, C];
        _pvp.Step([.. ids.Select(e => new PvpPlayer(e, e == A ? Ann : e == B ? Bo : Cy, e.ToString(), _at[e]))]);
    }

    private void Mode(PvpMode m) => _pvp.Settings = _pvp.Settings with { Mode = m };

    [Fact]
    public void Off_by_default_nothing_reaches_Kiln()
    {
        Step();
        Assert.Equal(PvpMode.Off, _pvp.Settings.Mode);
        Assert.Equal(0, _h.Calls);
        Assert.False(_h.Hostile(A, B));
    }

    [Fact]
    public void Everywhere_players_without_a_team_each_have_a_group_and_can_hit_each_other()
    {
        Mode(PvpMode.Everywhere);
        Step();
        Assert.Equal(PvpEngine.SoloBase + 11, _h.Groups[A]);
        Assert.True(_h.Hostile(A, B) && _h.Hostile(B, C) && _h.Hostile(A, C));
        var calls = _h.Calls;
        Step();
        Assert.Equal(calls, _h.Calls);  // only differences reach Kiln
    }

    [Fact]
    public void A_team_is_one_group_friendly_fire_makes_it_hostile_to_itself()
    {
        Mode(PvpMode.Everywhere);
        var red = _teams.Set(J.O($$"""{"name":"Red","members":["{{Ann}}","{{Bo}}"]}"""));
        Step();
        Assert.Equal(_h.Groups[A], _h.Groups[B]);
        Assert.Equal(_pvp.TeamGroup(red.Id), _h.Groups[A]);
        Assert.False(_h.Hostile(A, B));
        Assert.True(_h.Hostile(A, C) && _h.Hostile(B, C));
        _teams.Set(J.O($$"""{"id":"{{red.Id}}","name":"Red","friendlyFire":true}"""));
        Step();
        Assert.True(_h.Hostile(A, B));
        // the team goes: its members stand alone again, its friendly-fire pair is withdrawn
        var g = _pvp.TeamGroup(red.Id);
        Assert.Contains((g, g), _h.Pairs);
        _teams.Remove(red.Id);
        Step();
        Assert.NotEqual(_h.Groups[A], _h.Groups[B]);
        Assert.True(_h.Hostile(A, B));
        Assert.DoesNotContain((g, g), _h.Pairs);
    }

    [Fact]
    public void A_safe_zone_always_wins()
    {
        Mode(PvpMode.Everywhere);
        _zones.Add((new WorldPosition(0, 0, 0), 3, true));
        Step();
        Assert.False(_h.Groups.ContainsKey(A));
        Assert.False(_h.Hostile(A, B));
        Assert.True(_h.Hostile(B, C));
        Assert.Equal(PvpWhere.Safe, _pvp.WhereOf(A));
        // a safe zone inside an arena: still safe
        Mode(PvpMode.Arenas);
        _zones.Add((new WorldPosition(0, 0, 0), 50, false));
        Step();
        Assert.False(_h.Hostile(A, B));
        Assert.True(_h.Hostile(B, C));
    }

    [Fact]
    public void Arena_mode_only_inside_arena_zones()
    {
        Mode(PvpMode.Arenas);
        _zones.Add((new WorldPosition(7.5, 0, 0), 3, false));  // B (5) and C (10) inside, A (0) outside
        Step();
        Assert.False(_h.Groups.ContainsKey(A));
        Assert.True(_h.Hostile(B, C));
        Assert.False(_h.Hostile(A, B));
        _at[A] = new WorldPosition(7, 0, 0);  // A walks in
        Step();
        Assert.True(_h.Hostile(A, B));
        _at[A] = null;  // no position: no group
        Step();
        Assert.False(_h.Groups.ContainsKey(A));
        Assert.Equal(1, _h.Pairs.Count);
    }

    [Fact]
    public void Turning_it_off_clears_every_group_and_pair()
    {
        Mode(PvpMode.Everywhere);
        Step();
        Assert.NotEmpty(_h.Pairs);
        Mode(PvpMode.Off);
        Step();
        Assert.Equal(1, _h.Clears);
        Assert.Empty(_h.Groups);
        Assert.Empty(_h.Pairs);
        Step();
        Assert.Equal(1, _h.Clears);
    }

    [Fact]
    public void A_player_who_left_is_dropped_and_their_pairs_withdrawn()
    {
        Mode(PvpMode.Everywhere);
        Step();
        Step(A, B);
        Assert.False(_h.Groups.ContainsKey(C));
        Assert.Single(_h.Pairs);
        // the same entity id for another player later: their group is set again
        _pvp.Forget(A);
        Step(A, B);
        Assert.True(_h.Hostile(A, B));
    }

    [Fact]
    public void Without_Kiln_PlayerHostility_nothing_is_set_and_the_reason_is_kept()
    {
        _h.Available = false;
        Mode(PvpMode.Everywhere);
        Step();
        Assert.Equal(0, _h.Calls);
        Assert.Contains("not available", _pvp.LastError);
    }

    [Fact]
    public void Pvp_set_saves_the_settings_and_refuses_on_without_the_service()
    {
        Ops.DataDirectory = Dir;
        using var bridge = new Bridge(Path.Combine(Dir, "bridge"), Log);
        var engine = Ops.RegisterPvp(bridge, Log, _teams, _h, () => []);
        System.Text.Json.Nodes.JsonObject? r = null;
        bridge.Execute(J.O("""{"op":"pvp_set","mode":"arenas","playersMayCreateTeams":true}"""), x => r = x);
        Assert.True(r!["ok"]!.GetValue<bool>(), r.ToJsonString());
        Assert.Equal("arenas", r["data"]!["mode"]!.GetValue<string>());
        Assert.Equal(new PvpSettings(PvpMode.Arenas, true), PvpSettings.Load(Path.Combine(Dir, "pvp.json"), Log));
        bridge.Execute(J.O("""{"op":"pvp_set","mode":"sometimes"}"""), x => r = x);
        Assert.False(r!["ok"]!.GetValue<bool>());
        _h.Available = false;
        bridge.Execute(J.O("""{"op":"pvp_set","mode":"everywhere"}"""), x => r = x);
        Assert.Contains("not available", r!["error"]!.GetValue<string>());
        bridge.Execute(J.O("""{"op":"pvp_get"}"""), x => r = x);
        Assert.Equal("arenas", r!["data"]!["mode"]!.GetValue<string>());
        Assert.Equal(PvpMode.Arenas, engine.Settings.Mode);
        Assert.Equal(PvpSettings.Default, PvpSettings.Load(Path.Combine(Dir, "nothing.json"), Log));
    }
}
