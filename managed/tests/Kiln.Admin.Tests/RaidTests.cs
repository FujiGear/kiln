// SPDX-License-Identifier: MIT
// Group templates and raids (Ops.Raids.cs): the requests' ranges, a launch now (warning, spawns, the threat event at
// the nearest player inside, the end when all are dead or after 15 minutes), schedules that wait for a player, stops,
// and the kept files.
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Admin.Tests;

public sealed class RaidTests : AdminTest
{
    private readonly CreatureHostFake _host = new();
    private readonly CreatureBudget _budget = new();
    private readonly Dictionary<string, GroupSpec> _groups = new(StringComparer.OrdinalIgnoreCase);
    private readonly RaidEngine _engine;
    private static readonly RaidTarget Base = new(new WorldPosition(500, 40, 500), 30, "zone 'Base'");

    public RaidTests()
    {
        _engine = new RaidEngine(_host, _budget, g => _groups.GetValueOrDefault(g),
            (zone, place) => zone == "Base" ? Base : place == "Gate" ? new RaidTarget(new WorldPosition(0, 0, 0), RaidEngine.PlaceRadius, "place 'Gate'") : null,
            new Random(2));
        _groups["Pack"] = GroupSpec.Parse(Obj("""{"name":"Pack","lines":[{"what":"Enemy_Wolf","count":3,"level":10},{"what":"Enemy_Vukah","count":2,"loot":"none","health":2}]}"""));
    }

    private static JsonObject Obj(string json) => (JsonObject)JsonNode.Parse(json)!;

    private void Pass(int n = 1)
    {
        for (var i = 0; i < n; i++)
        {
            _budget.NewPass();
            _engine.Step(_host.Activators());
            _host.Wait(1);
        }
    }

    private RaidEngine.RunState Run => Assert.Single(_engine.Active);

    [Fact]
    public void Group_totals_can_span_multiple_Int32_lines_without_expanding_the_queue()
    {
        _groups["Pack"] = GroupSpec.Parse(Obj("""{"name":"Pack","lines":[{"what":"a","count":2},{"what":"b","count":2147483647}]}"""));
        const long total = (long)int.MaxValue + 2;
        Assert.Equal(total, _groups["Pack"].Size);
        var run = _engine.Launch(null, "Pack", "Pack", "Base", null, 0);
        Pass();
        Assert.Equal(CreatureBudget.PerPass, _host.Orders.Count);
        Assert.Equal("b", _host.Orders[2].What);
        Assert.Equal(total - CreatureBudget.PerPass, _engine.RunJson(run)["pending"]!.GetValue<long>());
    }

    [Fact]
    public void Groups_have_no_line_or_count_ceiling_and_their_loot_is_game_none_or_labels()
    {
        var g = _groups["Pack"];
        Assert.Equal(5, g.Size);
        Assert.Equal(("game", 10), (g.Lines[0].Loot, g.Lines[0].Level!.Value));
        Assert.Equal(("none", 2.0), (g.Lines[1].Loot, g.Lines[1].Health!.Value));
        var labels = GroupSpec.Parse(Obj("""{"name":"L","lines":[{"what":"w","loot":"FA76A666-CD5A-4A69-8A0D-ADA7072B9EDE"}]}"""));
        Assert.Equal("fa76a666-cd5a-4a69-8a0d-ada7072b9ede", labels.Lines[0].Loot);
        Assert.Equal(1, labels.Lines[0].Count);
        Assert.Contains("lines", Assert.Throws<AdminError>(() => GroupSpec.Parse(Obj("""{"name":"G","lines":[]}"""))).Message);
        var seventeen = new JsonArray([.. Enumerable.Range(0, 17).Select(_ => (JsonNode)Obj("""{"what":"w"}"""))]);
        Assert.Equal(17, GroupSpec.Parse(new JsonObject { ["name"] = "G", ["lines"] = seventeen }).Lines.Count);
        Assert.Equal(21, GroupLine.Parse(Obj("""{"what":"w","count":21}""")).Count);
        Assert.Contains("line 2: count", Assert.Throws<AdminError>(() => GroupSpec.Parse(Obj("""{"name":"G","lines":[{"what":"w"},{"what":"w","count":0}]}"""))).Message);
        Assert.Contains("loot", Assert.Throws<AdminError>(() => GroupSpec.Parse(Obj("""{"name":"G","lines":[{"what":"w","loot":"lots"}]}"""))).Message);
    }

    [Fact]
    public void Raids_need_exactly_one_target_and_their_schedule_and_warning_in_range()
    {
        var r = RaidSpec.Parse(Obj("""{"name":"Night","group":"Pack","zone":"Base"}"""));
        Assert.StartsWith("r-", r.Id);
        Assert.Equal((null, true, 30, true), (r.EveryMinutes, r.OnlyWhenOccupied, r.WarnSeconds, r.Enabled));
        Assert.Throws<AdminError>(() => RaidSpec.Parse(Obj("""{"name":"N","group":"Pack"}""")));
        Assert.Throws<AdminError>(() => RaidSpec.Parse(Obj("""{"name":"N","group":"Pack","zone":"Base","place":"Gate"}""")));
        Assert.Equal(1, RaidSpec.Parse(Obj("""{"name":"N","group":"Pack","zone":"Base","everyMinutes":1}""")).EveryMinutes);
        Assert.Equal(1441, RaidSpec.Parse(Obj("""{"name":"N","group":"Pack","zone":"Base","everyMinutes":1441}""")).EveryMinutes);
        Assert.Equal(301, RaidSpec.Parse(Obj("""{"name":"N","group":"Pack","zone":"Base","warnSeconds":301}""")).WarnSeconds);
    }

    [Fact]
    public void A_launch_now_spawns_the_group_sends_it_at_the_nearest_player_and_ends_when_all_are_dead()
    {
        _host.Players.Add(new PlayerSpot(new EntityId(7), new WorldPosition(520, 40, 500)));
        _host.Players.Add(new PlayerSpot(new EntityId(8), new WorldPosition(505, 40, 500)));  // the nearest to the centre
        _host.Players.Add(new PlayerSpot(new EntityId(9), new WorldPosition(900, 40, 900)));  // far away: not a target
        var run = _engine.Launch("night", "Night", "Pack", "Base", null, 0);
        Assert.Empty(_host.Said);
        Pass();
        Assert.Equal(5, _host.Orders.Count);
        Assert.Equal(RaidEngine.Phase.Fighting, run.Phase);
        Assert.Equal(3, _host.Orders.Count(o => o.What == "Enemy_Wolf" && o.Level == 10 && o.Loot == "game"));
        Assert.Equal(2, _host.Orders.Count(o => o.What == "Enemy_Vukah" && o.Health == 2 && o.Loot == "none"));
        Assert.All(_host.Orders, o =>
        {
            Assert.True(o.Transient);
            Assert.True(o.DespawnOnUnload);
            Assert.Equal("kiln-admin:raid:night", o.Tag);
            Assert.True(Math.Sqrt(CreatureOrders.Distance2(o.At, Base.Center)) <= RaidEngine.SpawnSpread + 0.001);
        });
        Assert.Equal(5, _host.Attacks.Count);
        Assert.All(_host.Attacks, a => Assert.Equal(8u, a.Target.Value));
        Pass(5);
        Assert.Equal(5, _host.Attacks.Count);  // again only after 10 s
        Pass(6);
        Assert.Equal(10, _host.Attacks.Count);
        Assert.Contains("already running", Assert.Throws<AdminError>(() => _engine.Launch("night", "Night", "Pack", "Base", null, 0)).Message);
        foreach (var e in _host.Living.ToList()) _host.Kill(e);
        Pass();
        Assert.Empty(_engine.Active);
        Assert.Equal("all dead", Assert.Single(_engine.Recent).EndReason);
        Assert.Equal(5, run.Killed);
        Assert.Equal(0, _budget.Alive);
        Assert.Contains(_host.Said, s => s.Contains("over"));
    }

    [Fact]
    public void A_warning_is_broadcast_first_and_the_creatures_come_after_it()
    {
        _host.At(500, 40, 500);
        _engine.Launch(null, "Pack", "Pack", null, "Gate", 30);
        Assert.Contains("in 30 seconds", Assert.Single(_host.Said));
        Assert.Contains("place 'Gate'", _host.Said[0]);
        Pass(29);
        Assert.Empty(_host.Orders);
        Assert.Equal(RaidEngine.Phase.Warning, Run.Phase);
        Pass(2);
        Assert.Equal(5, _host.Orders.Count);
        Assert.Empty(_host.Attacks);  // the player is far outside the place's 64 m + 48 m
    }

    [Fact]
    public void A_raid_is_over_after_15_minutes_and_what_is_left_is_taken_away()
    {
        _engine.Launch("night", "Night", "Pack", "Base", null, 0);
        Pass();
        Pass(898);
        Assert.Single(_engine.Active);
        Pass(2);
        Assert.Empty(_engine.Active);
        Assert.Equal("time", _engine.Recent[0].EndReason);
        Assert.Equal(5, _host.Destroyed.Count);
        Assert.Empty(_host.Living);
        Assert.Equal(0, _budget.Alive);
    }

    [Fact]
    public void A_big_group_spawns_16_a_pass_within_the_budget()
    {
        _groups["Horde"] = GroupSpec.Parse(new JsonObject
        {
            ["name"] = "Horde", ["lines"] = new JsonArray([.. Enumerable.Range(0, 16).Select(_ => (JsonNode)Obj("""{"what":"w","count":20}"""))]),
        });
        _budget.Alive = CreatureBudget.Cap - 40;  // spawners hold most of it
        var run = _engine.Launch(null, "Horde", "Horde", "Base", null, 0);
        Pass();
        Assert.Equal(16, _host.Orders.Count);
        Assert.Equal(RaidEngine.Phase.Spawning, run.Phase);
        Pass(5);
        Assert.Equal(96, _host.Orders.Count);
        Assert.Equal(CreatureBudget.Cap - 40 + 96, _budget.Alive);
        Assert.Equal(320 - 96, _engine.RunJson(run)["pending"]!.GetValue<long>());
    }

    [Fact]
    public void A_schedule_waits_for_a_player_inside_when_asked_to()
    {
        _engine.Put(RaidSpec.Parse(Obj("""{"id":"night","name":"Night","group":"Pack","zone":"Base","everyMinutes":15,"warnSeconds":0}""")));
        Pass();
        var (due, waiting) = _engine.ScheduleOf("night");
        Assert.InRange(due!.Value - _host.UnixMs, 14 * 60_000, 15 * 60_000);
        Assert.False(waiting);
        Pass(15 * 60);
        Assert.Empty(_engine.Active);
        Assert.True(_engine.ScheduleOf("night").Waiting);
        _host.At(510, 40, 500);
        Pass();
        Assert.Equal("night", Run.RaidId);
        Assert.False(_engine.ScheduleOf("night").Waiting);
        foreach (var e in _host.Living.ToList()) _host.Kill(e);
        Pass(2);
        Assert.Empty(_engine.Active);
        Pass(15 * 60);
        Assert.Single(_engine.Active);  // the player is still there
    }

    [Fact]
    public void A_schedule_without_the_occupied_rule_runs_on_time_and_switching_it_off_stops_it()
    {
        _engine.Put(RaidSpec.Parse(Obj("""{"id":"night","name":"Night","group":"Pack","place":"Gate","everyMinutes":15,"onlyWhenOccupied":false,"warnSeconds":0}""")));
        Pass(15 * 60 + 1);
        Assert.Single(_engine.Active);
        _engine.Stop("night");
        Assert.Empty(_engine.Active);
        Assert.Equal("stopped", _engine.Recent[0].EndReason);
        _engine.Put(RaidSpec.Parse(Obj("""{"id":"night","name":"Night","group":"Pack","place":"Gate","everyMinutes":15,"onlyWhenOccupied":false,"enabled":false}""")));
        Pass(16 * 60);
        Assert.Empty(_engine.Active);
        Assert.Null(_engine.ScheduleOf("night").DueUnix);
    }

    [Fact]
    public void Launches_need_a_known_group_and_target_and_removal_ends_the_run()
    {
        Assert.Contains("no group", Assert.Throws<AdminError>(() => _engine.Launch(null, "x", "Nope", "Base", null, 0)).Message);
        Assert.Contains("no zone", Assert.Throws<AdminError>(() => _engine.Launch(null, "x", "Pack", "Elsewhere", null, 0)).Message);
        Assert.Contains("no place", Assert.Throws<AdminError>(() => _engine.Launch(null, "x", "Pack", null, "Nowhere", 0)).Message);
        _engine.Put(RaidSpec.Parse(Obj("""{"id":"night","name":"Night","group":"Pack","place":"Gate"}""")));
        _engine.Launch("night", "Night", "Pack", null, "Gate", 0);
        Pass();
        Assert.Equal("raid 'Night'", _engine.UsingGroup("pack"));
        Assert.Equal("raid 'Night'", _engine.UsingPlace("gate"));
        Assert.True(_engine.Remove("night"));
        Assert.Empty(_engine.Active);
        Assert.Empty(_host.Living);
        Assert.Equal(0, _engine.Stop(null));
    }

    [Fact]
    public void Refused_spawns_are_counted_and_a_raid_of_nothing_ends()
    {
        _host.Refuse = "no such template";
        var run = _engine.Launch(null, "Pack", "Pack", "Base", null, 0);
        Pass();
        Assert.Equal(5, run.Failed);
        Assert.Contains("no such template", run.Error);
        Assert.Equal("nothing spawned", run.EndReason);
        Assert.Equal(0, _budget.Alive);
    }

    [Fact]
    public void Groups_and_raids_are_kept_and_a_used_group_stays()
    {
        var store = new RaidStore(Dir, _engine);
        store.SetGroup(Obj("""{"name":"Pack","lines":[{"what":"Enemy_Wolf","count":4}]}"""));
        Assert.Contains("no group", Assert.Throws<AdminError>(() => store.SetRaid(Obj("""{"name":"N","group":"Other","zone":"Base"}"""), (_, _) => true)).Message);
        Assert.Contains("no zone", Assert.Throws<AdminError>(() => store.SetRaid(Obj("""{"name":"N","group":"Pack","zone":"X"}"""), (_, _) => false)).Message);
        store.SetRaid(Obj("""{"id":"night","name":"Night","group":"pack","zone":"Base","everyMinutes":60}"""), (_, _) => true);
        Assert.Contains("raid 'Night'", Assert.Throws<AdminError>(() => store.RemoveGroup("Pack")).Message);
        var groups = JsonNode.Parse(File.ReadAllText(Path.Combine(Dir, "groups.json")))!;
        Assert.Equal(1, groups["format"]!.GetValue<int>());
        Assert.Equal(4, groups["groups"]![0]!["lines"]![0]!["count"]!.GetValue<int>());
        Assert.Null(groups["groups"]![0]!["size"]);

        var engine2 = new RaidEngine(_host, new CreatureBudget(), _ => null, (_, _) => null);
        var again = new RaidStore(Dir, engine2);
        again.Load(Log);
        Assert.Equal(4, again.Group("pack")!.Size);
        Assert.Equal(60, engine2.Get("night")!.EveryMinutes);
        var list = again.RaidsJson();
        Assert.Equal("night", list["raids"]![0]!["id"]!.GetValue<string>());
        Assert.Empty(list["active"]!.AsArray());
        again.RemoveRaid("night");
        again.RemoveGroup("Pack");
        Assert.Empty(again.GroupsJson());
        for (var i = 0; i < GroupSpec.Max; i++) again.SetGroup(new JsonObject { ["name"] = $"g{i}", ["lines"] = new JsonArray(Obj("""{"what":"w"}""")) });
        again.SetGroup(Obj("""{"name":"more","lines":[{"what":"w"}]}"""));
        Assert.Equal(33, again.Groups.Count());
    }

    [Fact]
    public void A_file_with_more_than_32_groups_loads_them_all()
    {
        var items = new JsonArray([.. Enumerable.Range(0, GroupSpec.Max + 3).Select(i => (JsonNode)new JsonObject
        {
            ["name"] = $"g{i}", ["lines"] = new JsonArray(new JsonObject { ["what"] = "Enemy_Wolf", ["count"] = 2 }),
        })]);
        File.WriteAllText(Path.Combine(Dir, "groups.json"), new JsonObject { ["format"] = 1, ["groups"] = items }.ToJsonString());
        var store = new RaidStore(Dir, _engine);
        store.Load(Log);
        Assert.Equal(35, store.Groups.Count());
        Assert.NotNull(store.Group($"g{GroupSpec.Max}"));
    }

    [Fact]
    public void More_than_64_raids_and_16_running_raids_are_allowed()
    {
        for (var i = 0; i < 65; i++)
            _engine.Put(RaidSpec.Parse(Obj($$"""{"id":"r{{i}}","name":"R","group":"Pack","zone":"Base"}""")));
        Assert.Equal(65, _engine.Count);
        for (var i = 0; i < 17; i++) _engine.Launch(null, "Pack", "Pack", "Base", null, 0);
        Assert.Equal(17, _engine.Active.Count);
    }

    [Fact]
    public void Unload_ends_every_raid()
    {
        _engine.Launch(null, "a", "Pack", "Base", null, 0);
        _engine.Launch(null, "b", "Pack", null, "Gate", 0);
        Pass();
        Assert.Equal(10, _host.Living.Count);
        _engine.StopAll();
        Assert.Empty(_host.Living);
        Assert.Empty(_engine.Active);
    }
}
