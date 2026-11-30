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

    private ProtectionZone Live(string name) => _made.Live.Single(z => z.Zone.Name == name).Zone;

    [Fact]
    public void Older_zones_files_load_whole_with_all_numbers_and_comma_lists_and_nothing_is_lost()
    {
        // 31.31 took every spelling its enum parser did: "All", a number, "Build, Loot"
        var file = Path.Combine(Dir, "zones.json");
        File.WriteAllText(file, """
            [{"Name":"Everything","X":0,"Y":0,"Z":0,"Radius":10,"Deny":["All"],"Owners":[],"AllowAdmins":true},
             {"Name":"Numbered","X":50,"Y":0,"Z":0,"Radius":10,"Deny":["17"],"Owners":[],"AllowAdmins":false},
             {"Name":"Listed","X":100,"Y":0,"Z":0,"Radius":10,"Deny":["Build, Loot"],"Owners":[76561198000000001],"AllowAdmins":true},
             {"Name":"Broken","X":150,"Y":0,"Z":0,"Radius":10,"Deny":["bogus"],"Owners":[],"AllowAdmins":true},
             {"Name":"Last","X":200,"Y":0,"Z":0,"Radius":10,"Deny":["craft"],"Owners":[],"AllowAdmins":true}]
            """);
        Ops.ReloadZonesForTests(Log);
        Assert.Equal(["Everything", "Numbered", "Listed", "Last"], Ops.ZonesJson().Select(z => z!["name"]!.GetValue<string>()));
        Assert.Equal(GameplayActions.All, Live("Everything").Deny);  // 0x7F: 31.31's seven actions (not transfer or altar)
        Assert.Equal(GameplayActions.Build | GameplayActions.Loot, Live("Numbered").Deny);  // 17 = 0x11
        Assert.False(Live("Numbered").AllowAdmins);
        Assert.Equal(GameplayActions.Build | GameplayActions.Loot, Live("Listed").Deny);
        Assert.Equal(GameplayActions.Craft, Live("Last").Deny);
        // the page gets names it knows
        Assert.Equal(["build", "break", "terraform", "interact", "loot", "craft", "spawn"],
            Ops.ZonesJson()[0]!["deny"]!.AsArray().Select(n => n!.GetValue<string>()));
        // the zone this Kiln.Admin cannot read: the file as it was is kept beside it, and stays when the next change
        // rewrites zones.json
        var aside = Assert.Single(Directory.GetFiles(Dir, "zones.json.unreadable-*"));
        Assert.Contains("bogus", File.ReadAllText(aside));
        Ops.ZonesAdd(J.O("""{"name":"New","x":1,"y":2,"z":3,"radius":5}"""), Log);
        Assert.Contains("bogus", File.ReadAllText(aside));
        Assert.Contains("\"terraform\"", File.ReadAllText(file));
        // a file that is not JSON at all is moved aside, not overwritten by the next change
        foreach (var f in Directory.GetFiles(Dir, "zones.json.unreadable-*")) File.Delete(f);
        File.WriteAllText(file, "[{\"Name\":\"Half");
        Ops.ReloadZonesForTests(Log);
        Assert.Empty(Ops.ZonesJson());
        Assert.Contains("Half", File.ReadAllText(Assert.Single(Directory.GetFiles(Dir, "zones.json.unreadable-*"))));
    }

    [Fact]
    public void Zones_add_without_deny_keeps_the_zone_s_deny_list()
    {
        // K3 (Kilnwarden kw-zones): an edit that leaves deny out (a client that sends only what it changes, a preset's switch) kept
        // nothing: the zone went back to the five default denies
        Ops.ZonesAdd(J.O("""{"name":"Shop","x":0,"y":0,"z":0,"radius":10,"deny":["loot","transfer"]}"""), Log);
        Ops.ZonesAdd(J.O("""{"name":"Shop","x":0,"y":0,"z":0,"radius":25}"""), Log);
        var shop = Assert.Single(Ops.ZonesJson())!;
        Assert.Equal(["loot", "transfer"], shop["deny"]!.AsArray().Select(n => n!.GetValue<string>()));
        Assert.Equal(25, shop["radius"]!.GetValue<double>());
        Assert.Equal(GameplayActions.Loot | GameplayActions.Transfer, Live("Shop").Deny);
        // a zone with an empty deny list (a safe zone) keeps it empty
        Ops.ZonesAdd(J.O("""{"name":"Town","x":50,"y":0,"z":0,"radius":10,"deny":[],"pvp":"safe"}"""), Log);
        Ops.ZonesAdd(J.O("""{"name":"Town","x":50,"y":0,"z":0,"radius":12}"""), Log);
        Assert.Empty(Ops.ZonesJson().Single(z => z!["name"]!.GetValue<string>() == "Town")!["deny"]!.AsArray());
        Assert.Single(_made.Live);  // still no Kiln.Gameplay zone for Town
        // a new zone without deny still gets the defaults
        Ops.ZonesAdd(J.O("""{"name":"Fresh","x":100,"y":0,"z":0,"radius":10}"""), Log);
        Assert.Equal(GameplayActions.Build | GameplayActions.Break | GameplayActions.Terraform | GameplayActions.Interact | GameplayActions.Loot,
            Live("Fresh").Deny);
    }

    [Fact]
    public void Zones_add_on_a_zone_that_is_there_keeps_every_key_the_request_leaves_out()
    {
        // after K3 (deny), the same class of bug: owners went back to none and allowAdmins to true when an edit left them
        // out, and the centre and radius had to be sent again. A partial edit (a preset's switch, the radius alone) must
        // never change the rest of the zone.
        const string Ann = "76561198000000001", Bo = "76561198000000002";
        Ops.ZonesAdd(J.O($$"""{"name":"Shop","x":5,"y":6,"z":7,"radius":15,"deny":["loot"],"owners":["{{Ann}}","{{Bo}}"],"allowAdmins":false,"kinds":["container"],"pvp":"safe"}"""), Log);
        // an edit with the centre and radius only (an older client's radius edit, a preset's switch)
        Ops.ZonesAdd(J.O("""{"name":"Shop","x":5,"y":6,"z":7,"radius":20}"""), Log);
        var shop = Assert.Single(Ops.ZonesJson())!;
        Assert.Equal([Ann, Bo], shop["owners"]!.AsArray().Select(n => n!.GetValue<string>()));
        Assert.False(shop["allowAdmins"]!.GetValue<bool>());
        // the radius alone keeps the centre too
        Ops.ZonesAdd(J.O("""{"name":"Shop","radius":25}"""), Log);
        shop = Assert.Single(Ops.ZonesJson())!;
        Assert.Equal([Ann, Bo], shop["owners"]!.AsArray().Select(n => n!.GetValue<string>()));
        Assert.False(shop["allowAdmins"]!.GetValue<bool>());
        Assert.Equal((5.0, 6.0, 7.0, 25.0), (shop["pos"]!["x"]!.GetValue<double>(), shop["pos"]!["y"]!.GetValue<double>(),
            shop["pos"]!["z"]!.GetValue<double>(), shop["radius"]!.GetValue<double>()));
        Assert.Equal(["loot"], shop["deny"]!.AsArray().Select(n => n!.GetValue<string>()));
        Assert.Equal(("safe", "container"), (shop["pvp"]!.GetValue<string>(), shop["kinds"]![0]!.GetValue<string>()));
        var z = Live("Shop");
        Assert.Equal([ulong.Parse(Ann), ulong.Parse(Bo)], z.AllowedSteamIds);
        Assert.Equal((new WorldPosition(5, 6, 7), 25.0, false), (z.Center, z.Radius, z.AllowAdmins));
        // a move alone keeps the height, the radius, the owners and the admins switch
        Ops.ZonesAdd(J.O("""{"name":"Shop","x":50,"z":60}"""), Log);
        z = Live("Shop");
        Assert.Equal((new WorldPosition(50, 6, 60), 25.0, false, 2), (z.Center, z.Radius, z.AllowAdmins, z.AllowedSteamIds.Count));
        // null or an empty list clears the owners; allowAdmins null is the default (true)
        Ops.ZonesAdd(J.O("""{"name":"Shop","owners":null,"allowAdmins":null}"""), Log);
        z = Live("Shop");
        Assert.Equal((0, true), (z.AllowedSteamIds.Count, z.AllowAdmins));
        Ops.ZonesAdd(J.O($$"""{"name":"Shop","owners":["{{Ann}}"],"allowAdmins":false}"""), Log);
        Ops.ZonesAdd(J.O("""{"name":"Shop","owners":[]}"""), Log);
        Assert.Equal((0, false), (Live("Shop").AllowedSteamIds.Count, Live("Shop").AllowAdmins));
        // a value the key does not take is refused (it cleared the owners, or failed without saying why); the zone stays
        Assert.Contains("owners must be", Assert.Throws<AdminError>(() => Ops.ZonesAdd(J.O($$"""{"name":"Shop","owners":"{{Ann}}"}"""), Log)).Message);
        Assert.Contains("allowAdmins must be", Assert.Throws<AdminError>(() => Ops.ZonesAdd(J.O("""{"name":"Shop","allowAdmins":"yes"}"""), Log)).Message);
        Assert.False(Live("Shop").AllowAdmins);
        // a base zone's edit without owners keeps them too
        _boxes[Altar] = (new WorldPosition(0, 0, 0), new WorldPosition(40, 20, 40));
        Ops.ZonesAdd(J.O($$"""{"name":"Home","base":"{{Altar}}","deny":["build"],"owners":["{{Bo}}"],"allowAdmins":false}"""), Log);
        Ops.ZonesAdd(J.O("""{"name":"Home","pvp":"safe"}"""), Log);
        Assert.Equal([ulong.Parse(Bo)], Live("Home").AllowedSteamIds);
        Assert.Equal((false, ZoneShape.Box, "safe"), (Live("Home").AllowAdmins, Live("Home").Shape,
            Ops.ZonesJson().Single(x => x!["name"]!.GetValue<string>() == "Home")!["pvp"]!.GetValue<string>()));
        // a new zone still needs its centre and radius, and gets no owners with admins allowed
        Assert.Throws<AdminError>(() => Ops.ZonesAdd(J.O("""{"name":"Fresh","radius":10}"""), Log));
        Ops.ZonesAdd(J.O("""{"name":"Fresh","x":0,"y":0,"z":0,"radius":10}"""), Log);
        Assert.Equal((0, true), (Live("Fresh").AllowedSteamIds.Count, Live("Fresh").AllowAdmins));
    }

    [Fact]
    public void A_client_that_sends_only_the_older_fields_keeps_a_zone_s_kinds_pvp_and_base()
    {
        _boxes[Altar] = (new WorldPosition(0, 0, 0), new WorldPosition(40, 20, 40));
        Ops.ZonesAdd(J.O($$"""{"name":"Home","base":"{{Altar}}","deny":["interact"],"kinds":["door"],"pvp":"safe"}"""), Log);
        // the Kiln Launcher's Zones page and the map's radius edit send name, x, y, z, radius, deny, owners, allowAdmins
        Ops.ZonesAdd(J.O("""{"name":"Home","x":20,"y":10,"z":20,"radius":30,"deny":["interact","build"],"owners":[],"allowAdmins":true}"""), Log);
        var home = Assert.Single(Ops.ZonesJson())!;
        Assert.Equal(("safe", Altar, "box"), (home["pvp"]?.GetValue<string>(), home["base"]?.GetValue<string>(), home["shape"]!.GetValue<string>()));
        Assert.Equal("door", home["kinds"]?[0]?.GetValue<string>());
        Assert.Equal((true, false), Ops.PvpZonesAt(new WorldPosition(39, 5, 39)));
        var z = Live("Home");
        Assert.Equal((GameplayActions.Interact | GameplayActions.Build, InteractionKinds.Door, ZoneShape.Box), (z.Deny, z.Kinds, z.Shape));
        // the base is not there for a while: an edit still keeps the zone on its last box
        _boxes.Clear();
        Ops.ZonesAdd(J.O("""{"name":"Home","x":20,"y":10,"z":20,"radius":30,"deny":["build"]}"""), Log);
        Assert.Equal((ZoneShape.Box, new WorldPosition(40, 20, 40)), (Live("Home").Shape, Live("Home").Max));
        // null clears each of them
        Ops.ZonesAdd(J.O("""{"name":"Home","x":20,"y":10,"z":20,"radius":30,"deny":["build"],"kinds":null,"pvp":null,"base":null}"""), Log);
        home = Assert.Single(Ops.ZonesJson())!;
        Assert.Null(home["pvp"]);
        Assert.Null(home["base"]);
        Assert.Null(home["kinds"]);
        Assert.Equal("sphere", home["shape"]!.GetValue<string>());
        Assert.Equal((false, false), Ops.PvpZonesAt(new WorldPosition(20, 10, 20)));
        Assert.Equal(InteractionKinds.All, Live("Home").Kinds);
    }
}
