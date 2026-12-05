// SPDX-License-Identifier: MIT
// bases_place_altar and bases_remove_altar (since 0.2.0-dev.32.17, Kilnwarden's KILN-ASK item 2): the game's own placement
// checks answer with a refusal code and place nothing; dryRun answers the same without placing; a placed altar's base is
// founded with its owner in the server step the base first shows; the owner is checked before anything is placed; the
// remove takes the altar and its owner record together, and asks only for what it uses (since 0.2.0-dev.32.18: a read of
// the bases now and, for a standing altar, kiln.build; not the placement checks or the item data). The game is a fake
// (IAltarGame), the bases BaseWorldFake.
using System.Numerics;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Admin.Tests;

public sealed class AltarPlaceTests : AdminTest
{
    private const ulong Ann = 76561198000000001, Bo = 76561198000000002;
    private static readonly Guid Old = Guid.Parse("10000000-0000-0000-0000-000000000001"), New = Guid.Parse("20000000-0000-0000-0000-000000000002");
    private readonly BaseWorldFake _world = new();
    private readonly BaseMembersFake _members = new();
    private readonly AltarGameFake _game = new();
    private readonly TeamStore _teams;
    private readonly BaseStore _store;
    private readonly BaseProtector _guard;
    private readonly AltarPlacer _placer;
    private long _now = 1_700_000_000_000;

    public AltarPlaceTests()
    {
        Ops.ZoneFactory = new ZoneFactoryFake().Make;
        _teams = new TeamStore(Path.Combine(Dir, "teams.json"));
        _store = new BaseStore(Path.Combine(Dir, "bases.json"));
        _guard = new BaseProtector(_world, _store, _teams, () => _now, Log, _members);
        // an existing base at the origin, 40 m wide
        _world.Bases!.Add(BaseWorldFake.Base(Old, 300, new WorldPosition(-20, 80, -20), new WorldPosition(20, 120, 20)));
        _placer = new AltarPlacer(_game, _store, _guard, id => _teams.Get(id) is not null, Log);
        _guard.Sync();
        // the base of an altar the game placed shows after two steps (the game makes its zone, then Kiln.Blocks reads it)
        _game.OnStep = steps =>
        {
            if (steps == 2 && _game.Placed.Count > 0)
            {
                var (_, at, _) = _game.Placed[^1];
                _world.Bases!.Add(BaseWorldFake.Base(New, _game.LastEntity, new WorldPosition(at.X - 20, at.Y - 20, at.Z - 20),
                    new WorldPosition(at.X + 20, at.Y + 20, at.Z + 20)));
            }
        };
    }

    private JsonObject Place(string json) => _placer.Place(J.O(json)).GetAwaiter().GetResult();

    [Fact]
    public void A_dry_run_answers_as_a_placement_would_and_places_nothing()
    {
        var a = Place("""{"x":30,"z":0,"y":100,"yaw":90,"dryRun":true}""");
        Assert.True(a["ok"]!.GetValue<bool>(), a.ToJsonString());
        Assert.Null(a["refusal"]);
        Assert.True(a["dryRun"]!.GetValue<bool>());
        Assert.Null(a["entity"]);
        Assert.Null(a["altar"]);
        Assert.Equal((30d, 100d, 0d), (a["pos"]!["x"]!.GetValue<double>(), a["pos"]!["y"]!.GetValue<double>(), a["pos"]!["z"]!.GetValue<double>()));
        // the level-1 zone's half size from the game's table, the count and limits as the game has them
        Assert.Equal(20f, a["half"]!["x"]!.GetValue<float>());
        Assert.Equal((2, 4, 16, 2), (a["count"]!.GetValue<int>(), a["limit"]!.GetValue<int>(), a["hard"]!.GetValue<int>(), a["world"]!.GetValue<int>()));
        Assert.Equal("AltarItem", a["item"]!.GetValue<string>());
        Assert.Empty(a["zones"]!.AsArray());
        // its 40 m zone at x 30 reaches the base at the origin: listed, not refused (the game merges them)
        var t = Assert.Single(a["touches"]!.AsArray())!;
        Assert.Equal(Old.ToString(), t["altars"]![0]!.GetValue<string>());
        Assert.False(t["owned"]!.GetValue<bool>());
        Assert.Equal(["slope", "shroud", "player"], a["unchecked"]!.AsArray().Select(n => n!.GetValue<string>()));
        Assert.Empty(_game.Placed);
        // the check ran with the request's spot and yaw
        var (_, at, rot) = _game.Checked[^1];
        Assert.Equal(new WorldPosition(30, 100, 0), at);
        Assert.Equal(Quaternion.CreateFromAxisAngle(Vector3.UnitY, MathF.PI / 2), rot);
    }

    [Theory]
    [InlineData(PlacementZones.OutsidePlayableArea, "outside")]
    [InlineData(PlacementZones.NoBuild, "no_build")]
    [InlineData(PlacementZones.NoBuildStrict, "no_build")]
    public void The_game_s_zone_checks_refuse_with_their_code(PlacementZones refused, string code)
    {
        _game.Refused = refused;
        var a = Place("""{"x":500,"z":500,"y":100}""");
        Assert.False(a["ok"]!.GetValue<bool>());
        Assert.Equal(code, a["refusal"]!.GetValue<string>());
        Assert.False(string.IsNullOrEmpty(a["reason"]!.GetValue<string>()));
        Assert.Empty(_game.Placed);
    }

    [Fact]
    public void The_altar_limit_refuses_unless_the_admin_places_past_it()
    {
        _game.Count = 4;
        var a = Place("""{"x":500,"z":500,"y":100}""");
        Assert.Equal("limit", a["refusal"]!.GetValue<string>());
        Assert.Contains("pastLimit", a["reason"]!.GetValue<string>());
        Assert.Empty(_game.Placed);
        // pastLimit: the admin's choice, no Kiln cap
        _game.Count = 9;
        a = Place("""{"x":500,"z":500,"y":100,"pastLimit":true}""");
        Assert.True(a["ok"]!.GetValue<bool>(), a.ToJsonString());
        Assert.Single(_game.Placed);
        Assert.True(a["pastLimit"]!.GetValue<bool>());
        // a limit that cannot be read: refused without pastLimit (said why), placed with it
        _game.Count = -1;
        Assert.Contains("cannot be read", Assert.Throws<AdminError>(() => Place("""{"x":600,"z":600,"y":100}""")).Message);
        Assert.True(Place("""{"x":600,"z":600,"y":100,"pastLimit":true}""")["ok"]!.GetValue<bool>());
    }

    [Fact]
    public void The_game_s_base_structures_refuse_even_past_the_limit_until_a_mod_raised_the_limit_past_them()
    {
        _game.World = 16;
        var a = Place("""{"x":500,"z":500,"y":100,"pastLimit":true}""");
        Assert.Equal("game_limit", a["refusal"]!.GetValue<string>());
        Assert.Empty(_game.Placed);
        // a running limit above them (a mod's): the game lets players past them, so does this
        _game.Limit = 20;
        _game.Count = 16;
        Assert.True(Place("""{"x":500,"z":500,"y":100}""")["ok"]!.GetValue<bool>());
        // not known here: not checked
        _game.Limit = 4; _game.Count = 2; _game.Hard = -1;
        Assert.True(Place("""{"x":700,"z":700,"y":100}""")["ok"]!.GetValue<bool>());
    }

    [Fact]
    public void Water_refuses_only_an_item_that_does_not_allow_it()
    {
        _game.WaterThere = true;
        Assert.True(Place("""{"x":500,"z":500,"y":100,"dryRun":true}""")["ok"]!.GetValue<bool>());  // the Flame Altar allows water
        _game.WaterAllowed = false;
        Assert.Equal("water", Place("""{"x":500,"z":500,"y":100}""")["refusal"]!.GetValue<string>());
        _game.WaterThere = null;  // cannot be read: not refused
        Assert.True(Place("""{"x":500,"z":500,"y":100,"dryRun":true}""")["ok"]!.GetValue<bool>());
        Assert.Empty(_game.Placed);
    }

    [Fact]
    public void Without_y_the_ground_is_searched_and_no_ground_or_unloaded_tiles_refuse()
    {
        _game.GroundY = 77;
        var a = Place("""{"x":500,"z":500,"dryRun":true,"from":900,"timeoutMs":2500}""");
        Assert.Equal(77, a["pos"]!["y"]!.GetValue<double>());
        Assert.Equal((500d, 500d, (double?)900, TimeSpan.FromMilliseconds(2500)), _game.GroundAsked[^1]);
        _game.GroundY = null;
        a = Place("""{"x":500,"z":500}""");
        Assert.Equal("no_ground", a["refusal"]!.GetValue<string>());
        Assert.Null(a["zones"]);
        // y given: no search
        var asked = _game.GroundAsked.Count;
        _game.Loads = false;
        a = Place("""{"x":500,"z":500,"y":100}""");
        Assert.Equal("unloaded", a["refusal"]!.GetValue<string>());
        Assert.Equal(asked, _game.GroundAsked.Count);
        Assert.Empty(_game.Placed);
    }

    [Fact]
    public void A_placed_altar_founds_its_base_with_its_owner_in_the_step_the_base_first_shows()
    {
        var steps = new List<(int Step, bool Listed, bool Recorded, bool Given)>();
        var first = _game.OnStep!;
        _game.OnStep = n =>
        {
            first(n);
            steps.Add((n, _world.Bases!.Count == 2, _store.Get(New.ToString()) is not null, _members.Records.ContainsKey(New.ToString())));
        };
        var a = Place($$$"""{"x":500,"z":500,"y":100,"owner":{"players":["{{{Ann}}}"],"founder":"{{{Bo}}}"}}""");
        Assert.True(a["ok"]!.GetValue<bool>(), a.ToJsonString());
        Assert.Equal(_game.LastEntity, a["entity"]!.GetValue<uint>());
        Assert.Equal(New.ToString(), a["altar"]!.GetValue<string>());
        Assert.False(string.IsNullOrEmpty(a["base"]!.GetValue<string>()));
        Assert.Equal(Ann.ToString(), a["owner"]!["players"]![0]!.GetValue<string>());
        // the bases listed the altar in step 2: the record was not there before it, and the same step's read wrote it
        Assert.Equal([(1, false, false, false), (2, true, false, false)], steps);
        Assert.Equal([Ann], _store.Get(New.ToString())!.Players);
        Assert.Equal(Bo, _store.FounderOf(New.ToString()));
        Assert.Equal([Ann], _members.Records[New.ToString()].Members);  // Kiln's base members in that same step
        Assert.True(Backend.Logged($"Flame Altar {New} (entity {_game.LastEntity}) founded base"));
        // no placement guess of a founder over the admin's
        _guard.Placed(Ann, new WorldPosition(500, 100, 500));
        _guard.Sync();
        Assert.Equal(Bo, _store.FounderOf(New.ToString()));
    }

    [Fact]
    public void A_team_owner_and_no_owner_found_the_base_as_asked()
    {
        var red = _teams.Set(J.O("""{"name":"Red"}"""));
        var a = Place($$$"""{"x":500,"z":500,"y":100,"owner":{"team":"{{{red.Id}}}"}}""");
        Assert.Equal(red.Id, _store.Get(New.ToString())!.Team);
        Assert.Null(_store.FounderOf(New.ToString()));
        Assert.Equal(red.Id, a["owner"]!["team"]!.GetValue<string>());
        _world.Bases!.RemoveAt(1);
        _store.Remove(New.ToString());
        a = Place("""{"x":500,"z":500,"y":100}""");
        Assert.Equal(New.ToString(), a["altar"]!.GetValue<string>());
        Assert.Null(a["owner"]);
        Assert.Null(_store.Get(New.ToString()));
    }

    [Theory]
    [InlineData("""{"team":"t-none"}""", "no team")]
    [InlineData("""{"team":"t-none","players":["76561198000000001"]}""", "not both")]
    [InlineData("""{"players":["12"]}""", "SteamID64")]
    [InlineData("""{"players":[]}""", "owner:")]
    [InlineData("""{"founder":"76561198000000001"}""", "owner:")]
    [InlineData("""{"players":"76561198000000001"}""", "list")]
    public void The_owner_is_checked_before_anything_is_placed(string owner, string error)
    {
        var e = Assert.Throws<AdminError>(() => Place($$$"""{"x":500,"z":500,"y":100,"owner":{{{owner}}}}"""));
        Assert.Contains(error, e.Message);
        Assert.Empty(_game.Placed);
        Assert.Empty(_game.Checked);
    }

    [Theory]
    [InlineData("""{"z":1,"y":1}""", "x must be a number")]
    [InlineData("""{"x":1,"z":1,"timeoutMs":0}""", "timeoutMs")]
    [InlineData("""{"x":1,"z":1,"owner":"me"}""", "owner:")]
    [InlineData("""{"x":1,"z":1,"pastLimit":"yes"}""", "pastLimit")]
    public void A_request_without_meaning_is_an_error(string json, string error) =>
        Assert.Contains(error, Assert.Throws<AdminError>(() => Place(json)).Message);

    [Fact]
    public void An_item_that_founds_no_base_or_a_build_without_the_checks_is_an_error()
    {
        _game.RequiresAltarSlot = false;
        Assert.Contains("founds no base", Assert.Throws<AdminError>(() => Place("""{"x":1,"z":1,"y":1,"item":"Chair"}""")).Message);
        _game.Item = null;
        Assert.Contains("founds a base", Assert.Throws<AdminError>(() => Place("""{"x":1,"z":1,"y":1}""")).Message);
        _game.OffWhy = "the game's placement checks are off on this server build";
        Assert.Contains("off on this server", Assert.Throws<AdminError>(() => Place("""{"x":1,"z":1,"y":1}""")).Message);
        Assert.Empty(_game.Placed);
    }

    [Fact]
    public void A_base_that_shows_after_the_wait_still_gets_its_requested_owner_and_founder()
    {
        _game.OnStep = _ => { };
        var a = Place($$$"""{"x":500,"z":500,"y":100,"timeoutMs":1,"owner":{"players":["{{{Ann}}}"],"founder":"{{{Bo}}}"}}""");
        Assert.True(a["ok"]!.GetValue<bool>());
        Assert.Null(a["altar"]);
        Assert.True(Backend.Logged("its base did not show"));
        _world.Bases!.Add(BaseWorldFake.Base(New, _game.LastEntity, new WorldPosition(480, 80, 480), new WorldPosition(520, 120, 520)));
        _guard.Sync();
        Assert.Equal([Ann], _store.Get(New.ToString())!.Players);
        Assert.Equal(Bo, _store.FounderOf(New.ToString()));
        Assert.Equal([Ann], _members.Records[New.ToString()].Members);
        Assert.NotNull(_guard.Founded(new EntityId(_game.LastEntity)));
        var again = new BaseStore(Path.Combine(Dir, "bases.json"));
        again.Load(Log);
        Assert.Equal([Ann], again.Get(New.ToString())!.Players);
        Assert.Equal(Bo, again.FounderOf(New.ToString()));
    }

    // KNOWN GAP (altar-place-throw), not desired behaviour: the real managed Build.PlaceProp can throw after creation
    // without returning the entity to AltarPlacer. This passing characterization records the stopped bug, not a contract;
    // a real fix is free to change these assertions. Changing that recovery contract needs design outside this lane.
    [Fact]
    public void Known_gap_altar_place_throw_leaves_no_entity_for_admin_recovery()
    {
        using var native = new NativePlaceFault();
        _game.PlaceWith = (item, at, rot) => Build.PlaceProp(item, at, rot, options:
            new BuildOptions { Flags = BuildFlags.AllowAltars | BuildFlags.InBases, Label = "admin altar" });
        var e = Assert.Throws<BuildException>(() => Place($$$"""{"x":500,"z":500,"y":100,"owner":{"players":["{{{Ann}}}"]}}"""));
        Assert.Contains("failed (7)", e.Message);
        Assert.True(NativePlaceFault.Created);
        Assert.True(_game.Exists(new EntityId(_game.LastEntity)));
        Assert.Empty(_game.Removed);
        _world.Bases!.Add(BaseWorldFake.Base(New, _game.LastEntity, new WorldPosition(480, 80, 480), new WorldPosition(520, 120, 520)));
        _guard.Sync();
        Assert.Null(_store.Get(New.ToString()));
        Assert.Null(_guard.Founded(new EntityId(_game.LastEntity)));
    }

    // KNOWN GAP (altar-unload-wait), not desired behaviour: retirement drops NextStep's continuation while the altar
    // stands without its pending owner in bases.json. This passing characterization is not a contract; a real fix is
    // free to change it. A durable handoff (or rollback policy including refused removals) needs separate design.
    [Fact]
    public void Known_gap_altar_unload_wait_drops_the_continuation_and_the_pending_owner()
    {
        Ops.DataDirectory = Dir;
        using var bridge = new Bridge(Path.Combine(Dir, "bridge"), Log);
        var context = HostAccess.CreateContext(new ModInfo("kiln-admin", "Admin", "test", Dir), 1, Dir);
        var previous = Ops.TickScheduler;
        Ops.TickScheduler = context.Scheduler;
        _game.NextStepWith = new GameAltars().NextStep;
        JsonObject? result = null;
        try
        {
            Ops.RegisterBases(bridge, Log, _teams, _world, () => _now, _members, _game);
            bridge.Execute(J.O($$$"""{"op":"bases_place_altar","x":500,"z":500,"y":100,"owner":{"players":["{{{Ann}}}"]}}"""), r => result = r);
            Assert.Null(result);
            Assert.Single(context.Pending);
            Ops.ProtectUnload();
            bridge.Abandon();
            context.Retire();
            Assert.Empty(context.Pending);
            Assert.True(_game.Exists(new EntityId(_game.LastEntity)));
            Assert.Empty(_game.Removed);
            _world.Bases!.Add(BaseWorldFake.Base(New, _game.LastEntity, new WorldPosition(480, 80, 480), new WorldPosition(520, 120, 520)));
            var again = new BaseStore(Path.Combine(Dir, "bases.json"));
            again.Load(Log);
            var reloaded = new BaseProtector(_world, again, _teams, () => _now, Log, _members);
            reloaded.Sync();
            Assert.Null(again.Get(New.ToString()));
            Assert.False(_members.Records.ContainsKey(New.ToString()));
            Assert.Null(result);
            reloaded.Dispose();
        }
        finally
        {
            Ops.ProtectUnload();
            context.Retire();
            Ops.TickScheduler = previous;
        }
    }

    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public void A_bases_file_write_failure_answers_failure_not_success(bool refuseRemoval)
    {
        Ops.DataDirectory = Dir;
        using var bridge = new Bridge(Path.Combine(Dir, "bridge"), Log);
        var guard = Ops.RegisterBases(bridge, Log, _teams, _world, () => _now, _members, _game);
        _game.RefuseRemove = refuseRemoval;
        // A directory at the temporary-file path fails the real atomic write on every platform, even as root.
        Directory.CreateDirectory(Path.Combine(Dir, "bases.json.tmp"));
        JsonObject? result = null;
        try
        {
            bridge.Execute(J.O($$$"""{"op":"bases_place_altar","x":500,"z":500,"y":100,"owner":{"players":["{{{Ann}}}"],"founder":"{{{Bo}}}"}}"""), r => result = r);
            Assert.NotNull(result);
            Assert.False(result["ok"]!.GetValue<bool>(), result.ToJsonString());
            Assert.Contains("bases.json.tmp", result["error"]!.GetValue<string>());
            Assert.Contains(refuseRemoval ? "could not be removed" : "removed again", result["error"]!.GetValue<string>());
            Assert.Null(result["data"]);
            Assert.False(File.Exists(Path.Combine(Dir, "bases.json")));
            Assert.Equal(refuseRemoval, _game.Exists(new EntityId(_game.LastEntity)));
            Assert.Null(guard.Founded(new EntityId(_game.LastEntity)));
        }
        finally
        {
            Ops.ProtectUnload();
        }
    }

    [Fact]
    public void Concurrent_placements_keep_their_owners_when_bases_appear_in_reverse_order()
    {
        var waiting = new Queue<TaskCompletionSource>();
        _game.OnStep = null;
        _game.NextStepWith = () =>
        {
            var step = new TaskCompletionSource();
            waiting.Enqueue(step);
            return step.Task;
        };
        var first = _placer.Place(J.O($$$"""{"x":500,"z":500,"y":100,"owner":{"players":["{{{Ann}}}"],"founder":"{{{Bo}}}"}}"""));
        var firstEntity = _game.LastEntity;
        var second = _placer.Place(J.O($$$"""{"x":700,"z":700,"y":100,"owner":{"players":["{{{Bo}}}"],"founder":"{{{Ann}}}"}}"""));
        var secondEntity = _game.LastEntity;
        Assert.False(first.IsCompleted);
        Assert.False(second.IsCompleted);
        var other = Guid.Parse("30000000-0000-0000-0000-000000000003");
        _world.Bases!.Add(BaseWorldFake.Base(other, secondEntity, new(680, 80, 680), new(720, 120, 720)));
        waiting.Dequeue().SetResult();  // the first request's check founds the second request's base
        Assert.False(first.IsCompleted);
        waiting.Dequeue().SetResult();
        Assert.Equal(Bo.ToString(), second.GetAwaiter().GetResult()["owner"]!["players"]![0]!.GetValue<string>());
        _world.Bases.Add(BaseWorldFake.Base(New, firstEntity, new(480, 80, 480), new(520, 120, 520)));
        waiting.Dequeue().SetResult();
        Assert.Equal(Ann.ToString(), first.GetAwaiter().GetResult()["owner"]!["players"]![0]!.GetValue<string>());
        Assert.Empty(waiting);
        Assert.Equal(Bo, _store.FounderOf(New.ToString()));
        Assert.Equal(Ann, _store.FounderOf(other.ToString()));
        Assert.Equal([Ann], _members.Records[New.ToString()].Members);
        Assert.Equal([Bo], _members.Records[other.ToString()].Members);
        // Consumed expectations must not run again or overwrite an admin's later change.
        _store.Set(J.O($$$"""{"players":["{{{Bo}}}"]}"""), New.ToString(), _ => true);
        _guard.Sync();
        Assert.Equal([Bo], _store.Get(New.ToString())!.Players);
    }

    [Fact]
    public void A_timed_out_altar_removed_by_the_admin_leaves_no_owner_for_a_reused_entity()
    {
        _game.OnStep = null;
        Place($$$"""{"x":500,"z":500,"y":100,"timeoutMs":1,"owner":{"players":["{{{Ann}}}"],"founder":"{{{Bo}}}"}}""");
        var entity = _game.LastEntity;
        Assert.True(_placer.Remove(J.O($$$"""{"altar":{{{entity}}}}"""))["removed"]!.GetValue<bool>());
        _world.Bases!.Add(BaseWorldFake.Base(New, entity, new(480, 80, 480), new(520, 120, 520)));
        _guard.Sync();
        Assert.Null(_store.Get(New.ToString()));
        Assert.Null(_store.FounderOf(New.ToString()));
        Assert.Null(_guard.Founded(new EntityId(entity)));
    }

    [Fact]
    public void A_timed_out_altar_destroyed_outside_the_admin_leaves_no_owner_for_a_reused_entity()
    {
        _game.OnStep = null;
        Place($$$"""{"x":500,"z":500,"y":100,"timeoutMs":1,"owner":{"players":["{{{Ann}}}"],"founder":"{{{Bo}}}"}}""");
        var entity = _game.LastEntity;
        Assert.True(_game.Remove(new EntityId(entity)));  // a player or another mod, not AltarPlacer.Remove
        _guard.Sync();  // observes that the prop has gone before the entity id is reused
        _world.Bases!.Add(BaseWorldFake.Base(New, entity, new(480, 80, 480), new(520, 120, 520)));
        _guard.Sync();
        Assert.Null(_store.Get(New.ToString()));
        Assert.Null(_store.FounderOf(New.ToString()));
        Assert.Null(_guard.Founded(new EntityId(entity)));
    }

    [Fact]
    public void An_unavailable_prop_read_does_not_forget_a_timed_out_altars_owner()
    {
        _game.OnStep = null;
        Place($$$"""{"x":500,"z":500,"y":100,"timeoutMs":1,"owner":{"players":["{{{Ann}}}"]}}""");
        _game.ExistsThrows = new KilnUnavailableException("kiln.build", "not readable now");
        _guard.Sync();
        _game.ExistsThrows = null;
        _world.Bases!.Add(BaseWorldFake.Base(New, _game.LastEntity, new(480, 80, 480), new(520, 120, 520)));
        _guard.Sync();
        Assert.Equal([Ann], _store.Get(New.ToString())!.Players);
    }

    [Fact]
    public void Kap_keeps_the_timeout_result_shape_and_reports_a_write_failure_as_op_failed()
    {
        Ops.DataDirectory = Dir;
        using var bridge = new Bridge(Path.Combine(Dir, "bridge"), Log);
        Ops.RegisterBases(bridge, Log, _teams, _world, () => _now, _members, _game);
        using var tcp = new TcpAdmin(bridge, Log, Dir, () => ("srv-test", "Test"), "test", "test");
        Assert.True(tcp.Start(0, []));
        try
        {
            using var client = new KapClient(tcp.Port, Path.Combine(Dir, AdminToken.FileName));
            _game.OnStep = null;
            var r = client.Call("bases_place_altar", J.O($$$"""{"x":500,"z":500,"y":100,"timeoutMs":1,"owner":{"players":["{{{Ann}}}"],"founder":"{{{Bo}}}"}}"""), tcp.Drain);
            Assert.Equal("res", r["t"]!.GetValue<string>());
            Assert.Equal("bases_place_altar", r["op"]!.GetValue<string>());
            Assert.True(r["ok"]!.GetValue<bool>(), r.ToJsonString());
            Assert.Null(r["code"]);
            var data = r["data"]!.AsObject();
            Assert.True(data["ok"]!.GetValue<bool>());
            Assert.False(data["dryRun"]!.GetValue<bool>());
            Assert.Equal(_game.LastEntity, data["entity"]!.GetValue<uint>());
            foreach (var key in new[] { "altar", "base", "owner", "refusal", "reason" })
            {
                Assert.True(data.ContainsKey(key));
                Assert.Null(data[key]);
            }
            _world.Bases!.Add(BaseWorldFake.Base(New, _game.LastEntity, new(480, 80, 480), new(520, 120, 520)));
            var listed = client.Call("bases_list", null, tcp.Drain);
            Assert.True(listed["ok"]!.GetValue<bool>());
            var b = Assert.Single(listed["data"]!.AsArray(), b => b!["key"]!.GetValue<string>() == New.ToString())!;
            Assert.Equal(Ann.ToString(), b["players"]![0]!.GetValue<string>());
            Assert.Equal(Bo.ToString(), b["founder"]!.GetValue<string>());
            Assert.False(b["protect"]!["on"]!.GetValue<bool>());
            // A later placement cannot report success or "refused" after its placed altar's owner write fails.
            Directory.CreateDirectory(Path.Combine(Dir, "bases.json.tmp"));
            var other = Guid.Parse("30000000-0000-0000-0000-000000000003");
            _game.OnStep = n =>
            {
                if (n == 1) _world.Bases.Add(BaseWorldFake.Base(other, _game.LastEntity, new(680, 80, 680), new(720, 120, 720)));
            };
            var failed = client.Call("bases_place_altar", J.O($$$"""{"x":700,"z":700,"y":100,"owner":{"players":["{{{Bo}}}"]}}"""), tcp.Drain);
            Assert.False(failed["ok"]!.GetValue<bool>(), failed.ToJsonString());
            Assert.Equal("op_failed", failed["code"]!.GetValue<string>());
            Assert.Null(failed["data"]);
            Assert.Contains("bases.json.tmp", failed["error"]!.GetValue<string>());
            Assert.Contains("removed again", failed["error"]!.GetValue<string>());
        }
        finally
        {
            tcp.Stop("unload");
            Ops.ProtectUnload();
        }
    }

    [Fact]
    public void A_failed_owner_write_leaves_no_live_or_later_persisted_owner_for_a_rolled_back_altar()
    {
        Directory.CreateDirectory(Path.Combine(Dir, "bases.json.tmp"));
        Assert.Throws<AdminError>(() => Place($$$"""{"x":500,"z":500,"y":100,"owner":{"players":["{{{Ann}}}"],"founder":"{{{Bo}}}"}}"""));
        Assert.False(_game.Exists(new EntityId(_game.LastEntity)));
        Assert.Null(_store.Get(New.ToString()));
        Assert.Null(_store.FounderOf(New.ToString()));
        _world.Bases!.RemoveAt(1);  // the next world read no longer lists the removed altar
        _guard.Sync();
        Assert.False(_members.Records.ContainsKey(New.ToString()));
        Directory.Delete(Path.Combine(Dir, "bases.json.tmp"));
        _store.Set(J.O($$$"""{"players":["{{{Bo}}}"]}"""), Old.ToString(), _ => true);
        var again = new BaseStore(Path.Combine(Dir, "bases.json"));
        again.Load(Log);
        Assert.Null(again.Get(New.ToString()));
        Assert.Null(again.FounderOf(New.ToString()));
    }

    [Fact]
    public void A_failed_owner_write_preserves_an_existing_record_and_founder_until_retry_succeeds()
    {
        _store.Set(J.O($$$"""{"players":["{{{Bo}}}"],"founder":"{{{Ann}}}","protect":{"on":true}}"""), New.ToString(), _ => true);
        var previous = _store.Get(New.ToString());
        Directory.CreateDirectory(Path.Combine(Dir, "bases.json.tmp"));
        Assert.NotNull(Record.Exception(() => _store.Found(New.ToString(), null, [Ann], Bo, _now)));
        Assert.Same(previous, _store.Get(New.ToString()));
        Assert.Equal(Ann, _store.FounderOf(New.ToString()));
        Directory.Delete(Path.Combine(Dir, "bases.json.tmp"));
        var rec = _store.Found(New.ToString(), null, [Ann], Bo, _now);
        Assert.Equal([Ann], rec.Players);
        Assert.True(rec.Protect.On);
        var again = new BaseStore(Path.Combine(Dir, "bases.json"));
        again.Load(Log);
        Assert.Equal([Ann], again.Get(New.ToString())!.Players);
        Assert.Equal(Bo, again.FounderOf(New.ToString()));
    }

    [Fact]
    public void A_write_failure_in_an_earlier_base_check_cannot_turn_placement_into_success()
    {
        Ops.DataDirectory = Dir;
        using var bridge = new Bridge(Path.Combine(Dir, "bridge"), Log);
        var guard = Ops.RegisterBases(bridge, Log, _teams, _world, () => _now, _members, _game);
        Directory.CreateDirectory(Path.Combine(Dir, "bases.json.tmp"));
        var first = _game.OnStep!;
        Exception? earlierFailure = null;
        _game.OnStep = n =>
        {
            if (n != 1) return;
            first(2);  // the base appears before the placement's next check
            // BasesChangedEvent's handler also calls Sync; Events catches its exception and continues the step.
            earlierFailure = Record.Exception(() => guard.Sync());
        };
        JsonObject? result = null;
        try
        {
            bridge.Execute(J.O($$$"""{"op":"bases_place_altar","x":500,"z":500,"y":100,"timeoutMs":1,"owner":{"players":["{{{Ann}}}"]}}"""), r => result = r);
            Assert.NotNull(earlierFailure);
            Assert.NotNull(result);
            Assert.False(result["ok"]!.GetValue<bool>(), result.ToJsonString());
            Assert.Contains("bases.json.tmp", result["error"]!.GetValue<string>());
            Assert.False(File.Exists(Path.Combine(Dir, "bases.json")));
        }
        finally
        {
            Ops.ProtectUnload();
        }
    }

    [Fact]
    public void A_late_bases_owner_write_is_retried_after_the_disk_recovers()
    {
        _game.OnStep = _ => { };
        Place($$$"""{"x":500,"z":500,"y":100,"timeoutMs":1,"owner":{"players":["{{{Ann}}}"],"founder":"{{{Bo}}}"}}""");
        _world.Bases!.Add(BaseWorldFake.Base(New, _game.LastEntity, new WorldPosition(480, 80, 480), new WorldPosition(520, 120, 520)));
        var blocked = Path.Combine(Dir, "bases.json.tmp");
        Directory.CreateDirectory(blocked);
        Assert.NotNull(Record.Exception(() => _guard.Sync()));
        Directory.Delete(blocked);
        _guard.Sync();
        Assert.NotNull(_guard.Founded(new EntityId(_game.LastEntity)));
        var again = new BaseStore(Path.Combine(Dir, "bases.json"));
        again.Load(Log);
        Assert.Equal([Ann], again.Get(New.ToString())!.Players);
        Assert.Equal(Bo, again.FounderOf(New.ToString()));
        Assert.Equal([Ann], _members.Records[New.ToString()].Members);
    }

    // 32.18: the wait for the base added timeoutMs to the clock. A timeoutMs past the year 9999 (KAP takes any a TimeSpan
    // holds; 9e14 ms is about 28,500 years) threw ArgumentOutOfRangeException there, after the altar was placed: the caller
    // got an error for an altar that stood. Old code: Place throws, so this fails at its first line. The deadline is held
    // inside DateTime's range now (never reached), and the base is founded with its owner in the step it shows.
    [Fact]
    public void A_wait_longer_than_a_date_can_hold_founds_the_base_with_its_owner()
    {
        var a = Place($$$"""{"x":500,"z":500,"y":100,"timeoutMs":900000000000000,"owner":{"players":["{{{Ann}}}"]}}""");
        Assert.True(a["ok"]!.GetValue<bool>(), a.ToJsonString());
        Assert.Equal(New.ToString(), a["altar"]!.GetValue<string>());
        Assert.Equal(Ann.ToString(), a["owner"]!["players"]![0]!.GetValue<string>());
        Assert.Equal([Ann], _store.Get(New.ToString())!.Players);
        Assert.Single(_game.Placed);
        Assert.Empty(_game.Removed);
    }

    // 32.18: a throw after the altar was placed and before its base was founded left the altar standing, with the caller
    // told only the bare error (and a later bases check could still give it the owner). Old code: the step's
    // InvalidOperationException comes out as it is (not an AdminError) and nothing is removed, so Assert.Throws<AdminError>
    // fails, as would the Removed and record checks. Now the altar is taken away again and nothing waits for its base.
    [Fact]
    public void A_failure_before_the_base_shows_takes_the_altar_away_again()
    {
        _game.OnStep = _ => throw new InvalidOperationException("the step broke");
        var e = Assert.Throws<AdminError>(() => Place($$$"""{"x":500,"z":500,"y":100,"owner":{"players":["{{{Ann}}}"]}}"""));
        Assert.Contains("removed again", e.Message);
        Assert.Contains("the step broke", e.Message);
        var entity = _game.LastEntity;
        Assert.Equal([entity], _game.Removed);
        Assert.False(_game.Exists(new EntityId(entity)));
        Assert.True(Backend.Logged($"Flame Altar entity {entity}: removed again"));
        // nothing waits for it: a base that lists that entity later is founded with no record
        _world.Bases!.Add(BaseWorldFake.Base(New, entity, new WorldPosition(480, 80, 480), new WorldPosition(520, 120, 520)));
        _guard.Sync();
        Assert.Null(_store.Get(New.ToString()));
        Assert.Null(_guard.Founded(new EntityId(entity)));
    }

    // 32.18: when the altar cannot be taken away again (a mod refused the removal), it stays expected, so the bases check
    // that first lists it founds its base with the request's owner, and the error says so. Old code: the bare
    // InvalidOperationException (Assert.Throws<AdminError> fails); the expectation was left by accident there, so the record
    // part alone would pass on the old code.
    [Fact]
    public void A_failure_whose_altar_cannot_be_removed_still_founds_its_base_with_the_requests_owner()
    {
        _game.OnStep = _ => throw new InvalidOperationException("the step broke");
        _game.RefuseRemove = true;
        var e = Assert.Throws<AdminError>(() => Place($$$"""{"x":500,"z":500,"y":100,"owner":{"players":["{{{Ann}}}"],"founder":"{{{Bo}}}"}}"""));
        Assert.Contains("could not be removed", e.Message);
        Assert.Contains("the step broke", e.Message);
        var entity = _game.LastEntity;
        Assert.Empty(_game.Removed);
        Assert.True(_game.Exists(new EntityId(entity)));
        _world.Bases!.Add(BaseWorldFake.Base(New, entity, new WorldPosition(480, 80, 480), new WorldPosition(520, 120, 520)));
        _guard.Sync();
        Assert.Equal([Ann], _store.Get(New.ToString())!.Players);
        Assert.Equal(Bo, _store.FounderOf(New.ToString()));
        Assert.NotNull(_guard.Founded(new EntityId(entity)));
    }

    // 32.18 (kap-timeouts review): the removal after a failure may itself throw once the altar is gone (the game failed
    // part way). Gone is gone: nothing may stay expected for that entity, or a later base listing it would get the request's
    // owner. Before this review the throw alone counted as "not removed": the error said the altar stands and the entity
    // stayed expected, so the message and record asserts fail on that code.
    [Fact]
    public void A_removal_that_throws_after_the_altar_went_leaves_nothing_expected()
    {
        _game.OnStep = _ => throw new InvalidOperationException("the step broke");
        _game.RemoveThrows = new BuildException("remove prop: the game's destroy failed", -1);
        var e = Assert.Throws<AdminError>(() => Place($$$"""{"x":500,"z":500,"y":100,"owner":{"players":["{{{Ann}}}"]}}"""));
        Assert.Contains("removed again", e.Message);
        Assert.Contains("the step broke", e.Message);
        var entity = _game.LastEntity;
        Assert.False(_game.Exists(new EntityId(entity)));
        _world.Bases!.Add(BaseWorldFake.Base(New, entity, new WorldPosition(480, 80, 480), new WorldPosition(520, 120, 520)));
        _guard.Sync();
        Assert.Null(_store.Get(New.ToString()));
        Assert.Null(_guard.Founded(new EntityId(entity)));
    }

    // 32.18: a throw after the base was founded (here the answer's counts) keeps the altar and its owner record: undoing
    // then would leave a record without its altar. The error names the altar and says its owner is recorded, so a caller
    // does not place it again. Old code: the bare InvalidOperationException (Assert.Throws<AdminError> fails).
    [Fact]
    public void A_failure_after_the_base_is_founded_keeps_the_altar_and_its_owner_and_says_so()
    {
        var first = _game.OnStep!;
        _game.OnStep = n =>
        {
            first(n);
            if (n == 2) _game.CountsThrow = new InvalidOperationException("the counts broke");
        };
        var e = Assert.Throws<AdminError>(() => Place($$$"""{"x":500,"z":500,"y":100,"owner":{"players":["{{{Ann}}}"]}}"""));
        Assert.Contains($"the Flame Altar {New} was placed", e.Message);
        Assert.Contains("founded with its owner", e.Message);
        Assert.Contains("the counts broke", e.Message);
        Assert.Empty(_game.Removed);
        Assert.Equal([Ann], _store.Get(New.ToString())!.Players);
    }

    // 32.18: KAP/1 gave bases_place_altar the 30 s every op gets, while the op waits up to its timeoutMs three times (the
    // ground search, the tiles' load, the new base): a placement still waiting was answered "timeout" at 30 s, and its
    // answer (the altar's id and owner) dropped while the altar went on to be placed. Old code: 30 000 for every request
    // here, so the first four asserts fail.
    [Fact]
    public void Over_kap_the_answer_waits_for_the_requests_three_waits()
    {
        static JsonObject Args(string json) => (JsonObject)JsonNode.Parse(json)!;
        Assert.Equal(30_000 + 3 * 60_000, TcpAdmin.BudgetMs("bases_place_altar", Args("""{"x":1,"z":2,"timeoutMs":60000}""")));
        Assert.Equal(30_000 + 3 * AltarPlaceRequest.DefaultTimeoutMs, TcpAdmin.BudgetMs("bases_place_altar", Args("""{"x":1,"z":2}""")));
        Assert.Equal(30_000 + 3 * 1, TcpAdmin.BudgetMs("bases_place_altar", Args("""{"x":1,"z":2,"timeoutMs":0.5}""")));
        Assert.Equal(30_000 + 3 * 900_000_000_000_000L,
            TcpAdmin.BudgetMs("bases_place_altar", Args("""{"x":1,"z":2,"timeoutMs":900000000000000}""")));
        // what the op refuses adds nothing: it answers that at once
        Assert.Equal(30_000, TcpAdmin.BudgetMs("bases_place_altar", Args("""{"x":1,"z":2,"timeoutMs":0}""")));
        Assert.Equal(30_000, TcpAdmin.BudgetMs("bases_place_altar", Args("""{"x":1,"z":2,"timeoutMs":"60000"}""")));
        Assert.Equal(30_000, TcpAdmin.BudgetMs("bases_place_altar", Args("""{"x":1,"z":2,"timeoutMs":1e300}""")));
        // world_ground keeps its own: its timeoutMs once, its 10 s default inside the 30 s
        Assert.Equal(30_000 + 60_000, TcpAdmin.BudgetMs("world_ground", Args("""{"x":1,"z":2,"timeoutMs":60000}""")));
        Assert.Equal(30_000, TcpAdmin.BudgetMs("world_ground", Args("""{"x":1,"z":2}""")));
    }

    [Fact]
    public void Removing_an_altar_takes_its_owner_record_and_founder_with_it()
    {
        Place($$$"""{"x":500,"z":500,"y":100,"owner":{"players":["{{{Ann}}}"],"founder":"{{{Bo}}}"}}""");
        var entity = _game.LastEntity;
        var r = _placer.Remove(J.O($$$"""{"altar":"{{{New}}}"}"""));
        Assert.True(r["removed"]!.GetValue<bool>());
        Assert.True(r["record"]!.GetValue<bool>());
        Assert.Equal(entity, r["entity"]!.GetValue<uint>());
        Assert.Equal([entity], _game.Removed);
        Assert.Null(_store.Get(New.ToString()));
        Assert.Null(_store.FounderOf(New.ToString()));
        // by entity too
        _store.Set(J.O($$$"""{"players":["{{{Ann}}}"]}"""), Old.ToString(), _ => true);
        r = _placer.Remove(J.O("""{"altar":300}"""));
        Assert.Equal(Old.ToString(), r["altar"]!.GetValue<string>());
        Assert.Null(_store.Get(Old.ToString()));
    }

    [Fact]
    public void An_altar_already_gone_has_its_stale_record_removed_and_a_refused_removal_keeps_it()
    {
        var gone = Guid.NewGuid().ToString();
        _store.Set(J.O($$$"""{"players":["{{{Ann}}}"]}"""), gone, _ => true);
        var r = _placer.Remove(J.O($$$"""{"altar":"{{{gone}}}"}"""));
        Assert.False(r["removed"]!.GetValue<bool>());
        Assert.True(r["record"]!.GetValue<bool>());
        Assert.Null(_store.Get(gone));
        Assert.Contains("no base has", Assert.Throws<AdminError>(() => _placer.Remove(J.O($$$"""{"altar":"{{{Guid.NewGuid()}}}"}"""))).Message);
        // a mod refused the removal: the altar stays with its record
        _store.Set(J.O($$$"""{"players":["{{{Ann}}}"]}"""), Old.ToString(), _ => true);
        _game.RefuseRemove = true;
        Assert.Contains("not removed", Assert.Throws<AdminError>(() => _placer.Remove(J.O($$$"""{"altar":"{{{Old}}}"}"""))).Message);
        Assert.NotNull(_store.Get(Old.ToString()));
        Assert.Contains("altar:", Assert.Throws<AdminError>(() => _placer.Remove(J.O("""{"altar":"x"}"""))).Message);
    }

    [Fact]
    public void Removing_one_altar_of_a_merged_base_moves_the_base_s_record_to_the_next()
    {
        var other = Guid.Parse("30000000-0000-0000-0000-000000000003");
        _world.Bases![0] = BaseWorldFake.Base(Old, 300, new WorldPosition(-20, 80, -20), new WorldPosition(60, 120, 20), (other, 301));
        _guard.Sync();
        _store.Set(J.O($$$"""{"players":["{{{Ann}}}"]}"""), Old.ToString(), _ => true);
        var r = _placer.Remove(J.O($$$"""{"altar":"{{{Old}}}"}"""));
        Assert.Equal(other.ToString(), r["movedTo"]!.GetValue<string>());
        Assert.Null(_store.Get(Old.ToString()));
        Assert.Equal([Ann], _store.Get(other.ToString())!.Players);
    }

    // Removal asks only for what it uses (0.2.0-dev.32.18). The reasons are the ones GameAltars.Off gives when placing can't
    // run (build.placement off; no item data). Fails on 0.2.0-dev.32.17: its Remove asked Off() first and threw that reason
    // before it read anything, so neither remove below ran.
    [Theory]
    [InlineData("the game's placement checks are off on this server build (build.placement: the game's no-build query does not resolve on this game build)")]
    [InlineData("kiln.gamedata is unavailable: the altar's item data can't be read")]
    public void Removing_needs_neither_the_placement_checks_nor_the_item_data(string placingOff)
    {
        var other = Guid.Parse("30000000-0000-0000-0000-000000000003");
        _world.Bases!.Add(BaseWorldFake.Base(other, 301, new WorldPosition(480, 80, 480), new WorldPosition(520, 120, 520)));
        _guard.Sync();
        _store.Set(J.O($$$"""{"players":["{{{Ann}}}"],"founder":"{{{Bo}}}"}"""), Old.ToString(), _ => true);
        _game.OffWhy = placingOff;
        // placing refuses with it, as before
        Assert.Equal(placingOff, Assert.Throws<AdminError>(() => Place("""{"x":500,"z":500,"y":100}""")).Message);
        Assert.Empty(_game.Placed);
        // removing uses neither: the altar goes with its owner record and founder, by id ...
        var r = _placer.Remove(J.O($$$"""{"altar":"{{{Old}}}"}"""));
        Assert.True(r["removed"]!.GetValue<bool>(), r.ToJsonString());
        Assert.True(r["record"]!.GetValue<bool>());
        Assert.Null(_store.Get(Old.ToString()));
        Assert.Null(_store.FounderOf(Old.ToString()));
        // ... and by entity
        r = _placer.Remove(J.O("""{"altar":301}"""));
        Assert.True(r["removed"]!.GetValue<bool>(), r.ToJsonString());
        Assert.Equal(other.ToString(), r["altar"]!.GetValue<string>());
        Assert.Equal([300u, 301u], _game.Removed);
    }

    // kiln.build is what removes a standing altar (Build.RemoveProp, Build.Prop): without it the refusal names it, and the
    // altar keeps its record. Fails on 0.2.0-dev.32.17: its Remove never asked about kiln.build on its own (only inside
    // placing's Off(), which this fake answers null), so it removed the altar here instead of refusing.
    [Fact]
    public void Without_kiln_build_a_standing_altar_is_refused_by_name_and_one_already_gone_still_loses_its_record()
    {
        _store.Set(J.O($$$"""{"players":["{{{Ann}}}"]}"""), Old.ToString(), _ => true);
        _game.RemoveOffWhy = "kiln.build is unavailable on this server build: Flame Altars can't be removed";
        Assert.Equal(_game.RemoveOffWhy, Assert.Throws<AdminError>(() => _placer.Remove(J.O($$$"""{"altar":"{{{Old}}}"}"""))).Message);
        Assert.Equal(_game.RemoveOffWhy, Assert.Throws<AdminError>(() => _placer.Remove(J.O("""{"altar":300}"""))).Message);
        Assert.Empty(_game.Removed);
        Assert.NotNull(_store.Get(Old.ToString()));  // the altar stands, so its record stays with it
        // an altar the bases no longer list has no prop to remove: its record is Kiln.Admin's own and goes without kiln.build
        var gone = Guid.NewGuid().ToString();
        _store.Set(J.O($$$"""{"players":["{{{Ann}}}"]}"""), gone, _ => true);
        var r = _placer.Remove(J.O($$$"""{"altar":"{{{gone}}}"}"""));
        Assert.False(r["removed"]!.GetValue<bool>());
        Assert.True(r["record"]!.GetValue<bool>());
        Assert.Null(_store.Get(gone));
    }

    // Which base holds the altar (and whether it still stands) comes from a read of the bases now. Fails on
    // 0.2.0-dev.32.17: its Remove ignored a failed read and worked from the guard's last one (the base at the origin, read
    // when the test began), so it removed entity 300 with Old's record, and called the unlisted altar already gone and
    // dropped its record, all while the bases could not be read.
    [Fact]
    public void Without_a_read_of_the_bases_nothing_is_removed_and_the_error_says_why()
    {
        var unlisted = Guid.NewGuid().ToString();
        _store.Set(J.O($$$"""{"players":["{{{Ann}}}"]}"""), Old.ToString(), _ => true);
        _store.Set(J.O($$$"""{"players":["{{{Bo}}}"]}"""), unlisted, _ => true);
        _world.Bases = null;  // stations.read off, or no server world: the guard still has its last read
        foreach (var altar in new[] { $"\"{Old}\"", "300", $"\"{unlisted}\"" })
        {
            var e = Assert.Throws<AdminError>(() => _placer.Remove(J.O($$$"""{"altar":{{{altar}}}}""")));
            Assert.Contains("the bases cannot be read", e.Message);
            Assert.Contains("stations.read", e.Message);
            Assert.Contains("nothing was removed", e.Message);
        }
        Assert.Empty(_game.Removed);
        Assert.NotNull(_store.Get(Old.ToString()));
        Assert.NotNull(_store.Get(unlisted));
        // a request without meaning is still answered as such
        Assert.Contains("altar:", Assert.Throws<AdminError>(() => _placer.Remove(J.O("""{"altar":"x"}"""))).Message);
    }

    // The op through the bridge (KAP's res is this result plus id). Fails on 0.2.0-dev.32.17: bases_remove_altar answered
    // placing's reason as its error and removed nothing, and no result carried code "refused".
    [Fact]
    public void Bases_remove_altar_answers_through_the_bridge_with_the_placement_checks_off()
    {
        Ops.DataDirectory = Dir;
        using var bridge = new Bridge(Path.Combine(Dir, "bridge"), Log);
        var teams = Ops.RegisterTeams(bridge, Log);
        var game = new AltarGameFake { OffWhy = "the game's placement checks are off on this server build (build.placement: the game's no-build query does not resolve on this game build)" };
        Ops.RegisterBases(bridge, Log, teams, _world, () => _now, _members, game);
        JsonObject? r = null;
        bridge.Execute(J.O($$$"""{"op":"bases_remove_altar","altar":"{{{Old}}}"}"""), x => r = x);
        Assert.True(r!["ok"]!.GetValue<bool>(), r.ToJsonString());
        Assert.True(r["data"]!["removed"]!.GetValue<bool>());
        Assert.Equal([300u], game.Removed);
        Assert.Null(r["code"]);
        // kiln.build off: the error names it, and says nothing changed (code refused)
        game.RemoveOffWhy = "kiln.build is unavailable on this server build: Flame Altars can't be removed";
        bridge.Execute(J.O("""{"op":"bases_remove_altar","altar":301}"""), x => r = x);
        Assert.False(r!["ok"]!.GetValue<bool>());
        Assert.Contains("kiln.build is unavailable", r["error"]!.GetValue<string>());
        Assert.Equal("refused", r["code"]!.GetValue<string>());
        // the bases not readable: the same
        _world.Bases = null;
        bridge.Execute(J.O("""{"op":"bases_remove_altar","altar":301}"""), x => r = x);
        Assert.Contains("the bases cannot be read", r!["error"]!.GetValue<string>());
        Assert.Equal("refused", r["code"]!.GetValue<string>());
        Assert.Equal([300u], game.Removed);
    }

    // An altar the bases do not list yet can still be expected: bases_place_altar keeps it so when a failure after placing
    // could not take it away again (since 0.2.0-dev.32.18; in 0.2.0-dev.32.17 any throw there left it so). Removing that
    // altar ends the expectation, or the next base that lists its entity would be founded with the old request's owner.
    // Fails before the altar-remove review: Remove left the expectation, so the record assert fails.
    [Fact]
    public void Removing_an_altar_still_expected_ends_the_expectation()
    {
        _game.OnStep = _ => throw new InvalidOperationException("the step broke");
        _game.RefuseRemove = true;
        Assert.ThrowsAny<Exception>(() => Place($$$"""{"x":500,"z":500,"y":100,"owner":{"players":["{{{Ann}}}"]}}"""));
        var entity = _game.LastEntity;
        Assert.True(_game.Exists(new EntityId(entity)));
        _game.RefuseRemove = false;
        var r = _placer.Remove(J.O($$$"""{"altar":{{{entity}}}}"""));
        Assert.True(r["removed"]!.GetValue<bool>(), r.ToJsonString());
        Assert.Null(r["altar"]);
        // a base that lists that entity now (another altar that got it) is founded with no record
        _world.Bases!.Add(BaseWorldFake.Base(New, entity, new WorldPosition(480, 80, 480), new WorldPosition(520, 120, 520)));
        _guard.Sync();
        Assert.Null(_store.Get(New.ToString()));
        Assert.Null(_guard.Founded(new EntityId(entity)));
    }

    [Fact]
    public void Bases_with_owners_have_no_Kiln_cap()
    {
        for (var i = 0; i < 300; i++) _store.Set(J.O($$$"""{"players":["{{{Ann}}}"]}"""), Guid.NewGuid().ToString(), _ => true);
        Assert.Equal(300, _store.All.Count());
        var again = new BaseStore(Path.Combine(Dir, "bases.json"));
        again.Load(Log);
        Assert.Equal(300, again.All.Count());
    }

    [Fact]
    public void The_ops_answer_through_the_bridge()
    {
        Ops.DataDirectory = Dir;
        using var bridge = new Bridge(Path.Combine(Dir, "bridge"), Log);
        var teams = Ops.RegisterTeams(bridge, Log);
        var game = new AltarGameFake();
        Ops.RegisterBases(bridge, Log, teams, _world, () => _now, _members, game);
        JsonObject? r = null;
        bridge.Execute(J.O("""{"op":"bases_place_altar","x":500,"z":500,"y":100,"dryRun":true}"""), x => r = x);
        Assert.True(r!["ok"]!.GetValue<bool>(), r.ToJsonString());
        Assert.True(r["data"]!["ok"]!.GetValue<bool>());
        bridge.Execute(J.O("""{"op":"bases_place_altar","x":500,"z":500}"""), x => r = x);
        Assert.Equal("no_ground", r!["data"]!["refusal"]!.GetValue<string>());
        game.OffWhy = "kiln.build is unavailable on this server build: Flame Altars can't be placed";
        bridge.Execute(J.O("""{"op":"bases_place_altar","x":500,"z":500,"y":1}"""), x => r = x);
        Assert.False(r!["ok"]!.GetValue<bool>());
        Assert.Contains("kiln.build is unavailable", r["error"]!.GetValue<string>());
        game.OffWhy = null;
        game.Throw = new KilnUnavailableException("build.placement", "the game's no-build query does not resolve on this game build");
        bridge.Execute(J.O("""{"op":"bases_place_altar","x":500,"z":500,"y":1}"""), x => r = x);
        Assert.Contains("does not resolve", r!["error"]!.GetValue<string>());
        game.Throw = null;
        bridge.Execute(J.O($$$"""{"op":"bases_remove_altar","altar":"{{{Guid.NewGuid()}}}"}"""), x => r = x);
        Assert.Contains("no base has", r!["error"]!.GetValue<string>());
    }
}

/// <summary>The game for bases_place_altar: one altar item (the Flame Altar's data as the builds have it), the counts, the
/// ground and tiles, and the props it placed and removed.</summary>
internal sealed class AltarGameFake : IAltarGame
{
    public string? OffWhy;
    /// <summary>What <see cref="RemoveOff"/> answers (GameAltars: kiln.build off); <see cref="OffWhy"/> is placing's only.</summary>
    public string? RemoveOffWhy;
    public string? Item = "AltarItem";
    public PlacementZones Refused;
    public bool RequiresAltarSlot = true, WaterAllowed = true, Loads = true, RefuseRemove;
    /// <summary>Set: <see cref="Remove"/> takes the prop away, then throws this (the game failed part way).</summary>
    public Exception? RemoveThrows;
    public bool? WaterThere = false;
    public double? GroundY;
    public int Count = 2, Limit = 4, Hard = 16, World = 2;
    public Exception? Throw, CountsThrow, ExistsThrows;
    public Action<int>? OnStep;
    public Func<string, WorldPosition, Quaternion, EntityId>? PlaceWith;
    public Func<Task>? NextStepWith;
    public uint LastEntity;
    public readonly List<(string Item, WorldPosition At, Quaternion Rotation)> Checked = [];
    public readonly List<(string Item, WorldPosition At, Quaternion Rotation)> Placed = [];
    public readonly List<uint> Removed = [];
    public readonly List<(double X, double Z, double? From, TimeSpan Timeout)> GroundAsked = [];
    private readonly HashSet<uint> _props = [300, 301];
    private int _steps;

    public string? Off() => Throw is { } e ? throw e : OffWhy;
    public string? RemoveOff() => RemoveOffWhy;
    public string? AltarItem(string? item) => item ?? Item;

    public PlacementCheck Check(string item, WorldPosition at, Quaternion rotation)
    {
        Checked.Add((item, at, rotation));
        return new PlacementCheck
        {
            Item = item, ItemId = 3954785428, BoundsMin = new(at.X - 1.75, at.Y - 1, at.Z - 1.75), BoundsMax = new(at.X + 2.25, at.Y + 1, at.Z + 2.25),
            NoBuildMin = new(at.X - 1.75, at.Y - 1, at.Z - 1.75), NoBuildMax = new(at.X + 2.25, at.Y + 2.5, at.Z + 2.25),
            Zones = Refused, Refused = Refused, InhibitCheck = "Strict", RequiresAltarSlot = RequiresAltarSlot, WaterAllowed = WaterAllowed,
        };
    }

    public Task<double?> Ground(double x, double z, double? from, TimeSpan timeout)
    {
        GroundAsked.Add((x, z, from, timeout));
        return Task.FromResult(GroundY);
    }

    public Task<bool> Load(WorldPosition min, WorldPosition max, TimeSpan timeout) => Task.FromResult(Loads);
    public bool? Water(WorldPosition min, WorldPosition max) => WaterThere;
    public AltarCounts Counts() => CountsThrow is { } e ? throw e : new(Count, Limit, Hard, World, new Vector3(40));

    public EntityId Place(string item, WorldPosition at, Quaternion rotation)
    {
        LastEntity = 1000 + (uint)Placed.Count;
        Placed.Add((item, at, rotation));
        _props.Add(LastEntity);
        _steps = 0;
        return PlaceWith?.Invoke(item, at, rotation) ?? new EntityId(LastEntity);
    }

    public bool Remove(EntityId altar)
    {
        if (RemoveThrows is { } thrown)
        {
            _props.Remove(altar.Value);
            throw thrown;
        }
        if (RefuseRemove || !_props.Remove(altar.Value)) return false;
        Removed.Add(altar.Value);
        return true;
    }

    public bool Exists(EntityId entity) => ExistsThrows is { } e ? throw e : _props.Contains(entity.Value);

    public Task NextStep()
    {
        OnStep?.Invoke(++_steps);
        return NextStepWith?.Invoke() ?? Task.CompletedTask;
    }
}

/// <summary>Only the prop-place row of kiln.build, injected into its cached native binding for the fault test.
/// The real managed PlaceProp runs; the native stand-in creates entity 1000, then reports KILN_ERR_INTERNAL.
/// Both cached fields and the allocation are restored on disposal, so other Admin tests never see this table.</summary>
internal sealed unsafe class NativePlaceFault : IDisposable
{
    private readonly FieldInfo _binding = typeof(Build).Assembly.GetType("Kiln.BuildNative")!
        .GetField("_table", BindingFlags.Static | BindingFlags.NonPublic)!;
    private readonly FieldInfo _grid = typeof(Build).GetField("_grid", BindingFlags.Static | BindingFlags.NonPublic)!;
    private readonly object? _previousBinding, _previousGrid;
    private readonly nint _table;
    public static bool Created;

    public NativePlaceFault()
    {
        _previousBinding = _binding.GetValue(null);
        _previousGrid = _grid.GetValue(null);
        _table = Marshal.AllocHGlobal(136);  // kiln_build.h's original v1 prefix; prop_place is at byte 64
        new Span<byte>((void*)_table, 136).Clear();
        *(uint*)_table = 136;
        *((uint*)_table + 1) = 1;
        *(nint*)((byte*)_table + 64) = (nint)(delegate* unmanaged[Cdecl]<void*, uint*, int>)&Place;
        _binding.SetValue(null, Pointer.Box((void*)_table, _binding.FieldType));
        _grid.SetValue(null, new VoxelGrid(0.5, new WorldPosition(0, 0, 0), 32000, 32000, 256, 0));
        Created = false;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Place(void* prop, uint* entity)
    {
        Created = true;
        *entity = 1000;
        return 7;
    }

    public void Dispose()
    {
        _binding.SetValue(null, _previousBinding);
        _grid.SetValue(null, _previousGrid);
        Marshal.FreeHGlobal(_table);
        Created = false;
    }
}
