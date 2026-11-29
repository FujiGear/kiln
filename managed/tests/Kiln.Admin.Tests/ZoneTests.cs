// SPDX-License-Identifier: MIT
// Zones (Ops.Gameplay.cs) since 0.2.0-dev.31.33: kinds, the transfer and altar actions, safe and arena zones, zones that
// follow a base's box, and B3's raids still aiming at a zone's live centre and reach.
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Admin.Tests;

public sealed class ZoneTests : AdminTest
{
    private readonly ZoneFactoryFake _made = new();
    private readonly Dictionary<string, (WorldPosition Min, WorldPosition Max)> _boxes = [];
    private const string Altar = "6f9619ff-8b86-d011-b42d-00c04fc964ff";

    public ZoneTests()
    {
        Ops.DataDirectory = Dir;
        Ops.ZoneFactory = _made.Make;
        Ops.BaseBoxOfAltar = a => _boxes.TryGetValue(a, out var b) ? b : null;
        Ops.ReloadZonesForTests(Log);
    }

    public override void Dispose()
    {
        Ops.ReloadZonesForTests(Log);
        Ops.BaseBoxOfAltar = _ => null;
        base.Dispose();
    }

    [Fact]
    public void Kinds_transfer_and_altar_reach_the_zone()
    {
        Ops.ZonesAdd(J.O("""{"name":"Doors","x":1,"y":2,"z":3,"radius":20,"deny":["interact","transfer","altar"],"kinds":["door","Container"]}"""), Log);
        var z = Assert.Single(_made.Made).Zone;
        Assert.Equal(GameplayActions.Interact | GameplayActions.Transfer | GameplayActions.Altar, z.Deny);
        Assert.Equal(InteractionKinds.Door | InteractionKinds.Container, z.Kinds);
        Assert.Equal(ZoneShape.Sphere, z.Shape);
        Ops.ZonesAdd(J.O("""{"name":"Plain","x":1,"y":2,"z":3,"radius":20}"""), Log);
        Assert.Equal(InteractionKinds.All, _made.Made[1].Zone.Kinds);
        Assert.Contains("unknown kind 'chest'", Assert.Throws<AdminError>(() => Ops.ZonesAdd(J.O("""{"name":"X","x":1,"y":2,"z":3,"radius":20,"kinds":["chest"]}"""), Log)).Message);
        // the enum's own names that are not actions, and numbers, are refused
        Assert.Throws<AdminError>(() => Ops.ZonesAdd(J.O("""{"name":"X","x":1,"y":2,"z":3,"radius":20,"deny":["all"]}"""), Log));
        Assert.Throws<AdminError>(() => Ops.ZonesAdd(J.O("""{"name":"X","x":1,"y":2,"z":3,"radius":20,"deny":["127"]}"""), Log));
        Assert.Throws<AdminError>(() => Ops.ZonesAdd(J.O("""{"name":"X","x":1,"y":2,"z":3,"radius":20,"pvp":"maybe"}"""), Log));
        Assert.Throws<AdminError>(() => Ops.ZonesAdd(J.O("""{"name":"X","x":1,"y":2,"z":3,"radius":20,"deny":[]}"""), Log));
    }

    [Fact]
    public void Safe_and_arena_zones_say_where_PvP_is()
    {
        Ops.ZonesAdd(J.O("""{"name":"Town","x":0,"y":0,"z":0,"radius":10,"deny":[],"pvp":"safe"}"""), Log);
        Ops.ZonesAdd(J.O("""{"name":"Pit","x":100,"y":0,"z":0,"radius":10,"deny":["build"],"pvp":"arena"}"""), Log);
        Assert.Equal((true, false), Ops.PvpZonesAt(new WorldPosition(3, 0, 0)));
        Assert.Equal((false, true), Ops.PvpZonesAt(new WorldPosition(105, 0, 0)));
        Assert.Equal((false, false), Ops.PvpZonesAt(new WorldPosition(50, 0, 0)));
        Assert.True(Ops.PvpDirty);
        var list = Ops.ZonesJson();
        Assert.Equal("safe", list[0]!["pvp"]!.GetValue<string>());
        // Town refuses nothing: no zone in Kiln.Gameplay, only its PvP meaning
        Assert.Equal("Pit", Assert.Single(_made.Made).Zone.Name);
        Assert.Equal(0u, list[0]!["id"]!.GetValue<uint>());
    }

    [Fact]
    public void A_base_zone_follows_the_base_and_raids_aim_at_where_it_is_now()
    {
        Assert.Contains("no base has", Assert.Throws<AdminError>(() => Ops.ZonesAdd(J.O($$"""{"name":"Home","base":"{{Altar}}"}"""), Log)).Message);
        _boxes[Altar] = (new WorldPosition(0, 10, 0), new WorldPosition(40, 50, 30));
        Ops.ZonesAdd(J.O($$"""{"name":"Home","base":"{{Altar.ToUpperInvariant()}}","deny":["build"],"pvp":"safe"}"""), Log);
        var fake = Assert.Single(_made.Made);
        Assert.Equal(ZoneShape.Box, fake.Zone.Shape);
        Assert.Equal((new WorldPosition(0, 10, 0), new WorldPosition(40, 50, 30)), (fake.Zone.Min, fake.Zone.Max));
        var t = Ops.RaidTargetOf("home", null)!.Value;
        Assert.Equal(new WorldPosition(20, 30, 15), t.Center);
        Assert.Equal(25, t.Radius, 3);  // half the floor's diagonal (40 x 30)
        Assert.Equal((true, false), Ops.PvpZonesAt(new WorldPosition(39, 20, 29)));
        Assert.Equal((false, false), Ops.PvpZonesAt(new WorldPosition(41, 20, 29)));
        Assert.Equal(0, Ops.SyncBaseZones(Log));  // nothing moved
        // the base grows (an overlapping altar): the zone moves, and so does the raids' target
        _boxes[Altar] = (new WorldPosition(-60, 10, 0), new WorldPosition(40, 50, 30));
        Assert.Equal(1, Ops.SyncBaseZones(Log));
        Assert.Equal(1, fake.Updates);
        Assert.Equal(new WorldPosition(-60, 10, 0), fake.Zone.Min);
        t = Ops.RaidTargetOf("Home", null)!.Value;
        Assert.Equal(new WorldPosition(-10, 30, 15), t.Center);
        Assert.Equal(Math.Sqrt(100 * 100 + 30 * 30) / 2, t.Radius, 3);
        Assert.Equal((true, false), Ops.PvpZonesAt(new WorldPosition(-50, 20, 5)));
        Assert.True(Backend.Logged("zone 'Home' follows its base"));
        // the base is not there (altar gone, or not read yet): the zone keeps its last box
        _boxes.Clear();
        Assert.Equal(0, Ops.SyncBaseZones(Log));
        Assert.False(Ops.ZonesJson()[0]!["baseFound"]!.GetValue<bool>());
        Assert.Equal(new WorldPosition(-10, 30, 15), Ops.RaidTargetOf("Home", null)!.Value.Center);
    }

    [Fact]
    public void Zones_json_keeps_the_new_fields_and_still_reads_older_files()
    {
        _boxes[Altar] = (new WorldPosition(0, 0, 0), new WorldPosition(10, 10, 10));
        Ops.ZonesAdd(J.O($$"""{"name":"Home","base":"{{Altar}}","kinds":["door"],"pvp":"arena","deny":["interact"]}"""), Log);
        Ops.ZonesAdd(J.O("""{"name":"Old style","x":1,"y":2,"z":3,"radius":5}"""), Log);
        Ops.ReloadZonesForTests(Log);
        var list = Ops.ZonesJson();
        Assert.Equal(2, list.Count);
        var home = list.Single(z => z!["name"]!.GetValue<string>() == "Home")!;
        Assert.Equal(("arena", Altar, "box"), (home["pvp"]!.GetValue<string>(), home["base"]!.GetValue<string>(), home["shape"]!.GetValue<string>()));
        Assert.Equal("door", home["kinds"]![0]!.GetValue<string>());
        var last = _made.Made[^2];
        Assert.Equal((ZoneShape.Box, InteractionKinds.Door), (last.Zone.Shape, last.Zone.Kinds));
        // a zones.json written before 0.2.0-dev.31.33
        File.WriteAllText(Path.Combine(Dir, "zones.json"), """[{"Name":"Legacy","X":1,"Y":2,"Z":3,"Radius":9,"Deny":["build","loot"],"Owners":[76561198000000001],"AllowAdmins":true}]""");
        Ops.ReloadZonesForTests(Log);
        var legacy = Assert.Single(Ops.ZonesJson())!;
        Assert.Equal(("sphere", 9.0), (legacy["shape"]!.GetValue<string>(), legacy["radius"]!.GetValue<double>()));
        Assert.Null(legacy["pvp"]);
        Assert.Equal(InteractionKinds.All, _made.Made[^1].Zone.Kinds);
        Assert.Equal(new WorldPosition(1, 2, 3), Ops.RaidTargetOf("legacy", null)!.Value.Center);
    }
}
