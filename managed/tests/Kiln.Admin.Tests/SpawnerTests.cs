// SPDX-License-Identifier: MIT
// Persistent spawners (Ops.Spawners.cs): activation by a player within the radius, respawn after the delay while
// active, despawn 2 minutes after the last player left radius + 25 %, the shared budget (256 alive, 16 per pass),
// edits, reset, removal, refusals, the kept file, and the requests' ranges.
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Admin.Tests;

public sealed class SpawnerTests : AdminTest
{
    private readonly CreatureHostFake _host = new();
    private readonly CreatureBudget _budget = new();
    private readonly Dictionary<string, WorldPosition> _places = new(StringComparer.OrdinalIgnoreCase);
    private readonly SpawnerEngine _engine;

    public SpawnerTests() => _engine = new SpawnerEngine(_host, _budget, n => _places.TryGetValue(n, out var p) ? p : null, new Random(1));

    private static SpawnerSpec Spec(string json) => SpawnerSpec.Parse((JsonObject)JsonNode.Parse(json)!);

    private SpawnerSpec Wolves(int count = 3, int respawn = 60, string extra = "") =>
        Spec($$"""{"id":"wolves","name":"Wolves","what":"Enemy_Wolf","x":0,"y":0,"z":0,"count":{{count}},"respawnSeconds":{{respawn}},"radius":100{{extra}}}""");

    private void Pass(int n = 1)
    {
        for (var i = 0; i < n; i++)
        {
            _budget.NewPass();
            _engine.Step(_host.Activators());
            _host.Wait(1);
        }
    }

    private SpawnerStatus Status => _engine.Status("wolves");

    [Fact]
    public void A_large_spawner_allocates_slots_only_as_it_uses_them()
    {
        var spec = Wolves(100_000);
        var before = GC.GetAllocatedBytesForCurrentThread();
        _engine.Put(spec);
        Assert.InRange(GC.GetAllocatedBytesForCurrentThread() - before, 0, 512_000);
        _engine.Put(spec with { Count = int.MaxValue });
        _host.At(0, 0, 0);
        Pass();
        Assert.Equal(CreatureBudget.PerPass, Status.Alive);
    }

    [Fact]
    public void Nothing_spawns_until_a_player_is_within_the_radius()
    {
        _engine.Put(Wolves());
        Pass(3);
        Assert.Empty(_host.Orders);
        _host.At(110, 0, 0);  // within radius x 1.25, not within the radius
        Pass(3);
        Assert.Empty(_host.Orders);
        Assert.False(Status.Active);
        _host.At(90, 0, 0);
        Pass();
        Assert.Equal(3, _host.Orders.Count);
        Assert.Equal(3, Status.Alive);
        Assert.True(Status.Active);
        Assert.Null(Status.NextRespawnAt);
        Assert.All(_host.Orders, o =>
        {
            Assert.True(o.Transient);
            Assert.True(o.DespawnOnUnload);
            Assert.Equal("kiln-admin:spawner:wolves", o.Tag);
            Assert.True(Math.Sqrt(CreatureOrders.Distance2(o.At, new WorldPosition(0, 0, 0))) <= 4.0001);
            Assert.Equal(0, o.At.Y);
        });
    }

    [Fact]
    public void A_dead_creature_comes_back_after_the_delay_while_a_player_is_near()
    {
        _engine.Put(Wolves(respawn: 60));
        _host.At(10, 0, 0);
        Pass();
        var first = _engine.Creatures("wolves")[0];
        _host.Kill(first);
        Pass();
        Assert.Equal(2, Status.Alive);
        var next = Status.NextRespawnAt!.Value;
        Assert.InRange(next - _host.UnixMs, 58_000, 60_000);
        Pass(57);
        Assert.Equal(2, Status.Alive);
        Pass(3);
        Assert.Equal(3, Status.Alive);
        Assert.Equal(4, _host.Orders.Count);
        Assert.DoesNotContain(first, _engine.Creatures("wolves"));
    }

    [Fact]
    public void A_delay_that_ends_while_nobody_is_near_waits_for_the_next_player()
    {
        _engine.Put(Wolves(respawn: 10));
        _host.At(10, 0, 0);
        Pass();
        _host.Kill(_engine.Creatures("wolves")[0]);
        _host.At(500, 0, 0);
        Pass(20);
        Assert.Equal(2, Status.Alive);
        Assert.Equal(3, _host.Orders.Count);
        _host.At(10, 0, 0);
        Pass();
        Assert.Equal(3, Status.Alive);
    }

    [Fact]
    public void The_creatures_go_two_minutes_after_the_last_player_left_the_radius_and_a_quarter()
    {
        _engine.Put(Wolves());
        _host.At(10, 0, 0);
        Pass();
        _host.At(120, 0, 0);  // inside radius x 1.25: keeps them, wakes nothing
        Pass(200);
        Assert.Equal(3, Status.Alive);
        Assert.False(Status.Active);
        _host.At(126, 0, 0);
        Pass(119);
        Assert.Equal(3, Status.Alive);
        Pass(2);
        Assert.Equal(0, Status.Alive);
        Assert.Equal(3, _host.Destroyed.Count);
        Assert.Null(Status.NextRespawnAt);  // gone, not dead: back at once with the next player
        Assert.Equal(0, _budget.Alive);
        _host.At(0, 0, 0);
        Pass();
        Assert.Equal(3, Status.Alive);
    }

    [Fact]
    public void The_dead_keep_their_timers_through_a_despawn()
    {
        _engine.Put(Wolves(respawn: 600));
        _host.At(10, 0, 0);
        Pass();
        _host.Kill(_engine.Creatures("wolves")[0]);
        _host.Nobody();
        Pass(125);
        Assert.Equal(0, Status.Alive);
        _host.At(10, 0, 0);
        Pass();
        Assert.Equal(2, Status.Alive);  // the killed one waits for its 600 s
        Assert.NotNull(Status.NextRespawnAt);
    }

    [Fact]
    public void Spawns_are_paced_but_more_than_256_can_stay_alive()
    {
        for (var i = 0; i < 14; i++)
            _engine.Put(Spec($$"""{"id":"s{{i}}","name":"S{{i}}","what":"Enemy_Wolf","x":0,"y":0,"z":0,"count":20,"radius":100}"""));
        _host.At(0, 0, 0);
        Pass();
        Assert.Equal(CreatureBudget.PerPass, _host.Orders.Count);
        Pass(40);
        Assert.Equal(280, _host.Orders.Count);
        Assert.Equal(280, _engine.Alive);
        Assert.Equal(280, _budget.Alive);
        _host.Kill(_engine.Creatures("s0")[0]);
        Pass();
        // The dead one waits for its delay; every other slot was already filled.
        Assert.Equal(279, _budget.Alive);
        Assert.Equal(280, _host.Orders.Count);
    }

    [Fact]
    public void More_than_64_spawners_are_kept()
    {
        for (var i = 0; i < SpawnerSpec.Max; i++)
            _engine.Put(Spec($$"""{"id":"s{{i}}","name":"S","what":"w","x":0,"y":0,"z":0}"""));
        _engine.Put(Spec("""{"id":"one-more","name":"S","what":"w","x":0,"y":0,"z":0}"""));
        Assert.Equal(65, _engine.Specs.Count());
        _engine.Put(Spec("""{"id":"s3","name":"renamed","what":"w","x":0,"y":0,"z":0}"""));  // an edit is fine
    }

    [Fact]
    public void An_edit_of_what_they_are_replaces_the_creatures_and_other_edits_keep_them()
    {
        _engine.Put(Wolves());
        _host.At(10, 0, 0);
        Pass();
        _engine.Put(Wolves(respawn: 900) with { Name = "Big wolves", Radius = 200 });
        Pass();
        Assert.Empty(_host.Destroyed);
        Assert.Equal(3, Status.Alive);
        _engine.Put(Wolves(respawn: 900, extra: ""","level":20"""));
        Assert.Equal(3, _host.Destroyed.Count);
        Pass();
        Assert.Equal(3, Status.Alive);
        Assert.All(_host.Orders.Skip(3), o => Assert.Equal(20, o.Level));
        _engine.Put(Wolves(count: 5, respawn: 900, extra: ""","level":20"""));
        Pass();
        Assert.Equal(5, Status.Alive);
    }

    [Fact]
    public void Switching_off_removing_and_resetting_take_the_creatures_away()
    {
        _engine.Put(Wolves());
        _host.At(10, 0, 0);
        Pass();
        _engine.Put(Wolves(extra: ""","enabled":false"""));
        Pass();
        Assert.Equal(0, Status.Alive);
        Assert.Equal(3, _host.Destroyed.Count);
        _engine.Put(Wolves());
        Pass();
        Assert.Equal(3, Status.Alive);
        _host.Kill(_engine.Creatures("wolves")[0]);
        Pass();
        Assert.NotNull(Status.NextRespawnAt);
        Assert.True(_engine.Reset("wolves"));
        Assert.Equal(0, Status.Alive);
        Pass();
        Assert.Equal(3, Status.Alive);  // timers forgotten: all at once
        Assert.True(_engine.Remove("wolves"));
        Assert.Empty(_host.Living);
        Assert.Equal(0, _budget.Alive);
        Assert.False(_engine.Reset("wolves"));
    }

    [Fact]
    public void A_spawn_on_the_way_when_its_spawner_is_reset_is_destroyed_when_it_lands()
    {
        _host.Hold = true;
        _engine.Put(Wolves(count: 1));
        _host.At(10, 0, 0);
        Pass();
        Assert.Equal(1, _engine.Alive);
        _engine.Reset("wolves");
        _host.Held[0].SetResult(default);
        Pass();
        Assert.Contains(_host.Destroyed, e => e.Id.Value == 5001);
        Assert.Equal(1, _engine.Alive);  // the new one, on its way
    }

    [Fact]
    public void A_refused_spawn_shows_why_and_tries_again_later()
    {
        _host.Refuse = "unknown template";
        _engine.Put(Wolves(count: 1, respawn: 10));
        _host.At(10, 0, 0);
        Pass();
        Assert.Contains("unknown template", Status.Error);
        Assert.Equal(0, _budget.Alive);
        Assert.InRange(Status.NextRespawnAt!.Value - _host.UnixMs, 28_000, 30_000);
        _host.Refuse = null;
        Pass(25);
        Assert.Equal(0, Status.Alive);
        Pass(6);
        Assert.Equal(1, Status.Alive);
        Assert.Null(Status.Error);
    }

    [Fact]
    public void A_spawner_at_a_place_follows_it_and_says_when_it_is_gone()
    {
        _places["Den"] = new WorldPosition(1000, 50, 1000);
        _engine.Put(Spec("""{"id":"wolves","name":"W","what":"w","place":"Den","count":2}"""));
        _host.At(1010, 50, 1000);
        Pass();
        Assert.Equal(2, Status.Alive);
        Assert.All(_host.Orders, o => Assert.Equal(50, o.At.Y));
        _places.Clear();
        Pass();
        Assert.Equal(0, Status.Alive);
        Assert.Contains("place 'Den' is gone", Status.Error);
        Assert.Equal("spawner 'W'", _engine.UsingPlace("den"));
    }

    [Fact]
    public void Requests_take_defaults_and_refuse_values_out_of_range()
    {
        var s = Spec("""{"name":"W","what":"Enemy_Wolf","x":1,"y":2,"z":3}""");
        Assert.StartsWith("s-", s.Id);
        Assert.Equal((1, 300, 128.0, 4.0, true), (s.Count, s.RespawnSeconds, s.Radius, s.Spread, s.Enabled));
        Assert.Null(Spec("""{"name":"W","what":"w","x":1,"y":2,"z":3,"health":1,"damage":1}""").Health);
        foreach (var (field, bad) in new[]
        {
            ("count", "0"), ("count", "1.5"), ("level", "0"), ("level", "1.5"), ("level", "3e9"), ("health", "0"),
            ("health", "-2"), ("damage", "0"), ("damage", "-1"), ("damage", "1e39"), ("respawnSeconds", "-1"), ("radius", "-1"),
            ("spread", "-1"), ("enabled", "1"), ("id", "\"Bad Id\""),
        })
        {
            var e = Assert.Throws<AdminError>(() => Spec($$"""{"name":"W","what":"w","x":1,"y":2,"z":3,"{{field}}":{{bad}}}"""));
            Assert.Contains(field, e.Message);
        }
        var large = Spec("""{"name":"W","what":"w","x":1,"y":2,"z":3,"count":21,"respawnSeconds":86401,"radius":513,"spread":65}""");
        Assert.Equal((21, 86401, 513.0, 65.0), (large.Count, large.RespawnSeconds, large.Radius, large.Spread));
        Assert.Equal(0, Spec("""{"name":"W","what":"w","x":1,"y":2,"z":3,"respawnSeconds":0,"radius":0}""").RespawnSeconds);
        // no ceiling of Kiln's on strength (0.2.0-dev.32.17): boss tiers far past the old 100 / x10 / x10
        var boss = Spec("""{"name":"W","what":"w","x":1,"y":2,"z":3,"level":250,"health":100,"damage":20}""");
        Assert.Equal((250, 100.0, 20.0), (boss.Level, boss.Health, boss.Damage));
        var tiny = Spec("""{"name":"W","what":"w","x":1,"y":2,"z":3,"health":0.01,"damage":0.001}""");
        Assert.Equal((0.01, 0.001), (tiny.Health, tiny.Damage));
        Assert.Throws<AdminError>(() => Spec("""{"name":"W","x":1,"y":2,"z":3}"""));
        Assert.Throws<AdminError>(() => Spec("""{"name":"W","what":"w"}"""));
        Assert.Equal("Den", Spec("""{"name":"W","what":"w","place":" Den "}""").Place);
    }

    [Fact]
    public void A_server_check_of_what_refuses_unknown_creatures()
    {
        CreatureOrders.CheckWhat = w => w == "Enemy_Wolf" ? null : $"no creature variant or template '{w}'";
        try
        {
            Spec("""{"name":"W","what":"Enemy_Wolf","x":1,"y":2,"z":3}""");
            Assert.Contains("no creature", Assert.Throws<AdminError>(() => Spec("""{"name":"W","what":"Enemy_Wolfe","x":1,"y":2,"z":3}""")).Message);
        }
        finally
        {
            CreatureOrders.CheckWhat = null;
        }
    }

    [Fact]
    public void Spawners_are_kept_and_come_back_with_their_status()
    {
        var file = Path.Combine(Dir, "spawners.json");
        var store = new SpawnerStore(file, _engine);
        Assert.Contains("no place", Assert.Throws<AdminError>(() =>
            store.Set((JsonObject)JsonNode.Parse("""{"name":"W","what":"w","place":"Nowhere"}""")!, _ => false)).Message);
        store.Set((JsonObject)JsonNode.Parse("""{"id":"wolves","name":"Wolves","what":"Enemy_Wolf","x":5,"y":6,"z":7,"count":2,"level":12,"health":2.5}""")!, _ => true);
        var root = JsonNode.Parse(File.ReadAllText(file))!;
        Assert.Equal(1, root["format"]!.GetValue<int>());
        Assert.Equal(12, root["spawners"]![0]!["level"]!.GetValue<int>());

        var engine2 = new SpawnerEngine(_host, new CreatureBudget(), _ => null);
        var again = new SpawnerStore(file, engine2);
        again.Load(Log);
        var s = engine2.Get("wolves")!;
        Assert.Equal((2, 12, 2.5, new WorldPosition(5, 6, 7)), (s.Count, s.Level!.Value, s.Health!.Value, s.Position));
        var list = again.ToJson();
        Assert.Equal(0, list[0]!["status"]!["alive"]!.GetValue<int>());
        Assert.Equal(5, list[0]!["pos"]!["x"]!.GetValue<double>());
        var topic = again.StatusJson(123);
        Assert.Equal(123, topic["at"]!.GetValue<long>());
        Assert.Equal("wolves", topic["spawners"]![0]!["id"]!.GetValue<string>());
        again.Remove("wolves");
        Assert.Empty(JsonNode.Parse(File.ReadAllText(file))!["spawners"]!.AsArray());
        Assert.Throws<AdminError>(() => again.Remove("wolves"));
    }

    [Fact]
    public void Unload_takes_every_creature_away()
    {
        _engine.Put(Wolves());
        _engine.Put(Wolves() with { Id = "more" });
        _host.At(0, 0, 0);
        Pass();
        Assert.Equal(6, _host.Living.Count);
        _engine.Stop();
        Assert.Empty(_host.Living);
    }
}
