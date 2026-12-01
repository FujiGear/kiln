// SPDX-License-Identifier: MIT
// Zone shapes (Ops.Gameplay.cs, since 0.2.0-dev.32.3; AlphaNovaLight): a zone is a sphere (centre and radius) or a box of
// its own (centre and a size per side), besides a base's box. A box is axis-aligned: Kiln.Gameplay gets it as its Min..Max
// box (centre ± size / 2), which the game's own code asks natively. zones.json keeps "Size" for boxes only, so an older
// file is rewritten byte for byte; a client that knows only radius (an older Kilnwarden, the Kiln Launcher) keeps a box a
// box and cannot change its size through radius.
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using Xunit;

namespace Kiln.Admin.Tests;

public sealed class ZoneShapeTests : AdminTest
{
    private readonly ZoneFactoryFake _made = new();
    private readonly Dictionary<string, (WorldPosition Min, WorldPosition Max)> _boxes = [];
    private const string Altar = "6f9619ff-8b86-d011-b42d-00c04fc964ff";
    private string File_ => Path.Combine(Dir, "zones.json");

    public ZoneShapeTests()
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

    private static JsonObject Row(string name) => (JsonObject)Ops.ZonesJson().Single(z => z!["name"]!.GetValue<string>() == name)!;
    private ProtectionZone Live(string name) => _made.Live.Single(z => z.Zone.Name == name).Zone;
    private static (double, double, double) Xyz(JsonNode? n) => (n!["x"]!.GetValue<double>(), n["y"]!.GetValue<double>(), n["z"]!.GetValue<double>());
    private static string Refused(string json, ZoneShapeTests t) => Assert.Throws<AdminError>(() => Ops.ZonesAdd(J.O(json), t.Log)).Message;

    private const string Gate = """{"name":"Gate","x":100,"y":40,"z":-50,"shape":"box","size":{"x":40,"y":20,"z":10},"deny":["build"],"pvp":"safe"}""";

    [Fact]
    public void A_box_zone_is_its_centre_and_size_and_reaches_the_game_as_its_min_max_box()
    {
        Ops.ZonesAdd(J.O(Gate), Log);
        // Kiln.Gameplay's axis-aligned box, which the game's building, terraforming and spawning code asks natively
        var z = Live("Gate");
        Assert.Equal((ZoneShape.Box, new WorldPosition(80, 30, -55), new WorldPosition(120, 50, -45)), (z.Shape, z.Min, z.Max));
        var row = Row("Gate");
        Assert.Equal("box", row["shape"]!.GetValue<string>());
        Assert.Equal((40.0, 20.0, 10.0), Xyz(row["size"]));
        Assert.Equal((100.0, 40.0, -50.0), Xyz(row["pos"]));
        Assert.Equal((80.0, 30.0, -55.0), Xyz(row["min"]));
        Assert.Equal((120.0, 50.0, -45.0), Xyz(row["max"]));
        Assert.Null(row["base"]);
        // radius: half the floor's diagonal, as a base zone's (raids aim at the centre with that reach)
        Assert.Equal(Math.Sqrt(40 * 40 + 10 * 10) / 2, row["radius"]!.GetValue<double>(), 6);
        var t = Ops.RaidTargetOf("gate", null)!.Value;
        Assert.Equal((new WorldPosition(100, 40, -50), Math.Sqrt(1700) / 2), (t.Center, t.Radius));
        Assert.True(Backend.Logged("zone 'Gate' set: box 40 x 20 x 10 m at (100, 40, -50)"));
        // a sphere lists no size, a base zone its box's
        Ops.ZonesAdd(J.O("""{"name":"Ball","x":0,"y":0,"z":0,"radius":10}"""), Log);
        Assert.Null(Row("Ball")["size"]);
        Assert.Equal("sphere", Row("Ball")["shape"]!.GetValue<string>());
        _boxes[Altar] = (new WorldPosition(0, 10, 0), new WorldPosition(40, 50, 30));
        Ops.ZonesAdd(J.O($$"""{"name":"Home","base":"{{Altar}}","deny":["build"]}"""), Log);
        Assert.Equal((40.0, 40.0, 30.0), Xyz(Row("Home")["size"]));
        // the shapes this Kiln.Admin takes: a client offers a box only where "box" is listed
        Assert.Equal(["sphere", "box"], Ops.GameplayStateJson(null)["zoneShapes"]!.AsArray().Select(n => n!.GetValue<string>()));
    }

    [Fact]
    public void A_box_s_edges_are_inside_and_a_step_past_them_is_not()
    {
        Ops.ZonesAdd(J.O("""{"name":"Cell","x":0,"y":0,"z":0,"shape":"box","size":{"x":10,"y":4,"z":6},"deny":["build"],"pvp":"safe","heal":5}"""), Log);
        var z = Live("Cell");
        // |dx| <= x/2, |dy| <= y/2, |dz| <= z/2: the faces and the corners count as inside (closed, as the native box)
        WorldPosition[] inside = [new(0, 0, 0), new(5, 0, 0), new(-5, 0, 0), new(0, 2, 0), new(0, -2, 0), new(0, 0, 3), new(0, 0, -3), new(5, 2, 3), new(-5, -2, -3)];
        WorldPosition[] outside = [new(5.001, 0, 0), new(-5.001, 0, 0), new(0, 2.001, 0), new(0, -2.001, 0), new(0, 0, 3.001), new(0, 0, -3.001), new(5.001, 2, 3)];
        foreach (var p in inside)
        {
            Assert.True(Ops.PvpZonesAt(p).Safe, $"PvP {p}");
            Assert.Equal((double?)5.0, Ops.HealAt(p));
            Assert.True(z.Contains(p), $"native box {p}");
        }
        foreach (var p in outside)
        {
            Assert.False(Ops.PvpZonesAt(p).Safe, $"PvP {p}");
            Assert.Null(Ops.HealAt(p));
            Assert.False(z.Contains(p), $"native box {p}");
        }
        // not the circle an older client draws (radius = half the floor's diagonal, 5.83 m)
        Assert.False(Ops.PvpZonesAt(new WorldPosition(0, 0, 5)).Safe);
    }

    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public void All_box_effects_use_the_same_closed_corners_as_protection(bool followsBase)
    {
        if (followsBase)
        {
            _boxes[Altar] = (new WorldPosition(8.55, 18.55, 28.55), new WorldPosition(11.65, 21.65, 31.65));
            Ops.ZonesAdd(J.O($$"""{"name":"Cell","base":"{{Altar}}","deny":["build"],"pvp":"safe","heal":5,"calm":true}"""), Log);
        }
        else
            Ops.ZonesAdd(J.O("""{"name":"Cell","x":10.1,"y":20.1,"z":30.1,"shape":"box","size":{"x":3.1,"y":3.1,"z":3.1},"deny":["build"],"pvp":"safe","heal":5,"calm":true}"""), Log);
        var z = Live("Cell");
        var c = z.Center;
        WorldPosition[] faces = [z.Min, z.Max, c with { X = z.Min.X }, c with { X = z.Max.X },
            c with { Y = z.Min.Y }, c with { Y = z.Max.Y }, c with { Z = z.Min.Z }, c with { Z = z.Max.Z }];
        foreach (var p in faces)
        {
            Assert.True(z.Contains(p));
            Assert.True(Ops.PvpZonesAt(p).Safe, $"PvP face {p}");
            Assert.Equal((double?)5, Ops.HealAt(p));
            Assert.True(Ops.CalmAt(p), $"calm face {p}");
        }
        WorldPosition[] outside = [c with { X = Math.BitDecrement(z.Min.X) }, c with { X = Math.BitIncrement(z.Max.X) },
            c with { Y = Math.BitDecrement(z.Min.Y) }, c with { Y = Math.BitIncrement(z.Max.Y) },
            c with { Z = Math.BitDecrement(z.Min.Z) }, c with { Z = Math.BitIncrement(z.Max.Z) }];
        foreach (var p in outside)
        {
            Assert.False(z.Contains(p));
            Assert.False(Ops.PvpZonesAt(p).Safe);
            Assert.Null(Ops.HealAt(p));
            Assert.False(Ops.CalmAt(p));
        }
        // The same holds after the saved corners have been read again.
        Ops.ReloadZonesForTests(Log);
        Assert.True(Ops.PvpZonesAt(z.Max).Safe);
        Assert.Equal((double?)5, Ops.HealAt(z.Max));
        Assert.True(Ops.CalmAt(z.Max));
    }

    [Fact]
    public void Sphere_effects_still_use_the_closed_spherical_distance()
    {
        Ops.ZonesAdd(J.O("""{"name":"Ball","x":10,"y":20,"z":30,"radius":5,"pvp":"arena","heal":5,"calm":true}"""), Log);
        foreach (var p in new[] { new WorldPosition(10, 20, 30), new WorldPosition(13, 24, 30), new WorldPosition(10, 20, 35), new WorldPosition(13.001, 24, 30), new WorldPosition(15, 25, 35) })
        {
            var inside = Live("Ball").Contains(p);
            Assert.Equal(inside, Ops.PvpZonesAt(p).Arena);
            Assert.Equal(inside ? (double?)5 : null, Ops.HealAt(p));
            Assert.Equal(inside, Ops.CalmAt(p));
        }
    }

    [Fact]
    public void Zones_add_refuses_a_size_out_of_range_and_says_how_a_box_is_given()
    {
        const string Range = "size must be {x, y, z}, each 1 to 4000 metres";
        foreach (var size in new[] { """{"x":0.5,"y":2,"z":2}""", """{"x":2,"y":4001,"z":2}""", """{"x":2,"y":2}""", """{"x":2,"y":"2","z":2}""", "[2,2,2]", "5" })
            Assert.Contains(Range, Refused("""{"name":"B","x":0,"y":0,"z":0,"shape":"box","size":""" + size + "}", this));
        // the limits themselves are fine
        Ops.ZonesAdd(J.O("""{"name":"Thin","x":0,"y":0,"z":0,"shape":"box","size":{"x":1,"y":4000,"z":1}}"""), Log);
        Assert.Equal((1.0, 4000.0, 1.0), Xyz(Row("Thin")["size"]));
        Assert.Contains("a box zone needs size {x, y, z}", Refused("""{"name":"B","x":0,"y":0,"z":0,"shape":"box"}""", this));
        Assert.Contains("a box has a size per side, not a radius", Refused("""{"name":"B","x":0,"y":0,"z":0,"radius":10,"shape":"box","size":{"x":2,"y":2,"z":2}}""", this));
        Assert.Contains("shape must be \"sphere\", \"box\" or null", Refused("""{"name":"B","x":0,"y":0,"z":0,"radius":10,"shape":"cube"}""", this));
        Assert.Contains("size is for a box zone", Refused("""{"name":"B","x":0,"y":0,"z":0,"radius":10,"size":{"x":2,"y":2,"z":2}}""", this));
        Assert.Contains("size is for a box zone", Refused("""{"name":"B","x":0,"y":0,"z":0,"radius":10,"shape":"sphere","size":{"x":2,"y":2,"z":2}}""", this));
        // a base zone's shape and size are its base's
        _boxes[Altar] = (new WorldPosition(0, 0, 0), new WorldPosition(10, 10, 10));
        Assert.Contains("send base: null", Refused($$"""{"name":"H","base":"{{Altar}}","shape":"sphere"}""", this));
        Assert.Contains("send base: null", Refused($$"""{"name":"H","base":"{{Altar}}","size":{"x":2,"y":2,"z":2} }""", this));
        Ops.ZonesAdd(J.O($$"""{"name":"H","base":"{{Altar}}","shape":"box"}"""), Log);  // a base zone is a box
        Assert.Equal(Altar, Row("H")["base"]!.GetValue<string>());
        // nothing refused was stored
        Assert.Equal(["Thin", "H"], Ops.ZonesJson().Select(z => z!["name"]!.GetValue<string>()));
    }

    [Fact]
    public void An_older_client_keeps_a_box_a_box_and_a_radius_change_is_refused()
    {
        const string Ann = "76561198000000001";
        Ops.ZonesAdd(J.O(Gate), Log);
        var radius = Row("Gate")["radius"]!.GetValue<double>();
        // the Kiln Launcher's Zones page and an older Kilnwarden send name, x, y, z, radius (the zone's own, untouched),
        // deny, owners, allowAdmins (and Kilnwarden's kinds, pvp, base null): no shape, so the zone stays a box
        Ops.ZonesAdd(J.O($$"""{"name":"Gate","x":100,"y":40,"z":-50,"radius":{{radius.ToString("R", System.Globalization.CultureInfo.InvariantCulture)}},"deny":["build","loot"],"owners":["{{Ann}}"],"allowAdmins":true,"kinds":null,"pvp":"safe","base":null}"""), Log);
        var row = Row("Gate");
        Assert.Equal(("box", 40.0, 10.0), (row["shape"]!.GetValue<string>(), row["size"]!["x"]!.GetValue<double>(), row["size"]!["z"]!.GetValue<double>()));
        Assert.Equal(["build", "loot"], row["deny"]!.AsArray().Select(n => n!.GetValue<string>()));
        Assert.Equal((ZoneShape.Box, new WorldPosition(80, 30, -55), 1), (Live("Gate").Shape, Live("Gate").Min, Live("Gate").AllowedSteamIds.Count));
        // a move keeps the size
        Ops.ZonesAdd(J.O($$"""{"name":"Gate","x":110,"y":40,"z":-50,"radius":{{radius.ToString("R", System.Globalization.CultureInfo.InvariantCulture)}}}"""), Log);
        Assert.Equal((new WorldPosition(90, 30, -55), new WorldPosition(130, 50, -45)), (Live("Gate").Min, Live("Gate").Max));
        // the map's "Change radius" (or the form's radius slider): refused, with what to do instead; the zone stays
        var e = Refused("""{"name":"Gate","x":110,"y":40,"z":-50,"radius":30,"deny":["build","loot"],"owners":[],"allowAdmins":true}""", this);
        Assert.Contains("zone 'Gate' is a box (40 x 20 x 10 m)", e);
        Assert.Contains("not with radius", e);
        Assert.Equal((new WorldPosition(90, 30, -55), 1), (Live("Gate").Min, Live("Gate").AllowedSteamIds.Count));
        Assert.Equal(radius, Row("Gate")["radius"]!.GetValue<double>());
    }

    [Theory]
    [InlineData(0.005)]
    [InlineData(-0.005)]
    public void An_older_client_must_send_the_listed_box_radius_exactly(double change)
    {
        Ops.ZonesAdd(J.O(Gate), Log);
        var radius = Row("Gate")["radius"]!.GetValue<double>();
        var before = File.ReadAllBytes(File_);
        // JSON numbers carry doubles: the listed radius survives a client's JSON round-trip unchanged.
        var untouched = J.O(JsonSerializer.Serialize(new { name = "Gate", radius }));
        Ops.ZonesAdd(untouched, Log);
        Assert.Equal(before, File.ReadAllBytes(File_));
        // A small intentional change is still a radius edit, not an untouched older form submission.
        var edit = J.O(JsonSerializer.Serialize(new { name = "Gate", radius = radius + change, x = 200, deny = new[] { "loot" } }));
        Assert.Contains("not with radius", Assert.Throws<AdminError>(() => Ops.ZonesAdd(edit, Log)).Message);
        Assert.Equal(before, File.ReadAllBytes(File_));
        Assert.Equal(new WorldPosition(80, 30, -55), Live("Gate").Min);
        Assert.Equal(GameplayActions.Build, Live("Gate").Deny);
    }

    [Fact]
    public void A_zone_changes_shape_only_when_told_and_keeps_what_the_request_leaves_out()
    {
        // a sphere becomes a box at its centre; a box's size alone resizes it (a newer client's edit)
        Ops.ZonesAdd(J.O("""{"name":"Z","x":10,"y":20,"z":30,"radius":15,"deny":["build"]}"""), Log);
        Assert.Contains("a box zone needs size", Refused("""{"name":"Z","shape":"box"}""", this));
        Ops.ZonesAdd(J.O("""{"name":"Z","shape":"box","size":{"x":4,"y":6,"z":8}}"""), Log);
        Assert.Equal((new WorldPosition(8, 17, 26), new WorldPosition(12, 23, 34)), (Live("Z").Min, Live("Z").Max));
        Ops.ZonesAdd(J.O("""{"name":"Z","size":{"x":2,"y":2,"z":2}}"""), Log);
        Assert.Equal((ZoneShape.Box, new WorldPosition(9, 19, 29)), (Live("Z").Shape, Live("Z").Min));
        Ops.ZonesAdd(J.O("""{"name":"Z","shape":null,"deny":["loot"]}"""), Log);  // null: the shape it has
        Assert.Equal(("box", 2.0), (Row("Z")["shape"]!.GetValue<string>(), Row("Z")["size"]!["y"]!.GetValue<double>()));
        // back to a sphere: with a radius, or the box's listed reach
        Ops.ZonesAdd(J.O("""{"name":"Z","shape":"sphere"}"""), Log);
        Assert.Equal((ZoneShape.Sphere, new WorldPosition(10, 20, 30), Math.Sqrt(8) / 2), (Live("Z").Shape, Live("Z").Center, Live("Z").Radius));
        Assert.Null(Row("Z")["size"]);
        Ops.ZonesAdd(J.O("""{"name":"Z","radius":12}"""), Log);  // a sphere's radius edit, as before
        Assert.Equal(12, Live("Z").Radius);
        // a base zone leaving its base for a box of its own keeps where the base's box was
        _boxes[Altar] = (new WorldPosition(0, 10, 0), new WorldPosition(40, 50, 30));
        Ops.ZonesAdd(J.O($$"""{"name":"Home","base":"{{Altar}}","deny":["build"]}"""), Log);
        Ops.ZonesAdd(J.O("""{"name":"Home","base":null,"shape":"box"}"""), Log);
        var home = Row("Home");
        Assert.Equal(("box", (40.0, 40.0, 30.0), (20.0, 30.0, 15.0)), (home["shape"]!.GetValue<string>(), Xyz(home["size"]), Xyz(home["pos"])));
        Assert.Null(home["base"]);
        _boxes[Altar] = (new WorldPosition(500, 10, 500), new WorldPosition(540, 50, 530));
        Assert.Equal(0, Ops.SyncBaseZones(Log));  // it follows no base now
        Assert.Equal(new WorldPosition(0, 10, 0), Live("Home").Min);
    }

    [Theory]
    [InlineData(0.5, 2, 2)]
    [InlineData(2, 0.5, 2)]
    [InlineData(2, 2, 0.5)]
    [InlineData(4001, 2, 2)]
    [InlineData(2, 4001, 2)]
    [InlineData(2, 2, 4001)]
    public void Leaving_a_base_cannot_inherit_a_size_that_would_be_skipped_on_reload(double x, double y, double z)
    {
        _boxes[Altar] = (new WorldPosition(0, 0, 0), new WorldPosition(x, y, z));
        Ops.ZonesAdd(J.O($$"""{"name":"Home","base":"{{Altar}}","deny":["build"]}"""), Log);
        var before = File.ReadAllBytes(File_);
        Assert.Contains("size must be", Refused("""{"name":"Home","base":null,"shape":"box"}""", this));
        Assert.Equal(before, File.ReadAllBytes(File_));
        Assert.Equal(Altar, Row("Home")["base"]!.GetValue<string>());
        Assert.Equal(new WorldPosition(x, y, z), Live("Home").Max);
        // An explicit valid size still lets the admin leave this base, and survives a reload.
        Ops.ZonesAdd(J.O("""{"name":"Home","base":null,"shape":"box","size":{"x":2,"y":4,"z":6}}"""), Log);
        Ops.ReloadZonesForTests(Log);
        Assert.Equal((2.0, 4.0, 6.0), Xyz(Row("Home")["size"]));
        Assert.Null(Row("Home")["base"]);
    }

    /// <summary>SavedZone as Kiln.Admin 0.2.0-dev.32.2 has it (the file an admin has today).</summary>
    private sealed record SavedZone322(string Name, double X, double Y, double Z, double Radius, string[] Deny, ulong[] Owners, bool AllowAdmins)
    {
        public string[]? Kinds { get; init; }
        public string? Pvp { get; init; }
        public string? Base { get; init; }
        public double[]? Min { get; init; }
        public double[]? Max { get; init; }
        public double? Heal { get; init; }
        public bool Calm { get; init; }
    }

    private static readonly JsonSerializerOptions Written = new() { WriteIndented = true, DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull };

    [Fact]
    public void A_saved_box_s_centre_and_size_win_over_inconsistent_corners_and_radius()
    {
        File.WriteAllText(File_, """
            [{"Name":"Gate","X":100,"Y":40,"Z":-50,"Radius":999,"Deny":["build"],"Owners":[],"AllowAdmins":true,
              "Size":[40,20,10],"Min":[-999,-999,-999],"Max":[-998,-998,-998],"Pvp":"safe","Heal":5,"Calm":true}]
            """);
        Ops.ReloadZonesForTests(Log);
        var z = Live("Gate");
        Assert.Equal((ZoneShape.Box, new WorldPosition(80, 30, -55), new WorldPosition(120, 50, -45)), (z.Shape, z.Min, z.Max));
        Assert.Equal(Math.Sqrt(1700) / 2, Row("Gate")["radius"]!.GetValue<double>());
        Assert.True(Ops.PvpZonesAt(z.Max).Safe);
        Assert.Equal((double?)5, Ops.HealAt(z.Max));
        Assert.True(Ops.CalmAt(z.Max));
        Assert.False(Ops.PvpZonesAt(new WorldPosition(-999, -999, -999)).Safe);
        // A later save writes only corners and reach derived from the authoritative centre and size.
        Ops.ZonesAdd(J.O("""{"name":"Gate","allowAdmins":false}"""), Log);
        var saved = JsonNode.Parse(File.ReadAllText(File_))![0]!;
        Assert.Equal([80.0, 30.0, -55.0], saved["Min"]!.AsArray().Select(n => n!.GetValue<double>()));
        Assert.Equal([120.0, 50.0, -45.0], saved["Max"]!.AsArray().Select(n => n!.GetValue<double>()));
        Assert.Equal([40.0, 20.0, 10.0], saved["Size"]!.AsArray().Select(n => n!.GetValue<double>()));
        var bytes = File.ReadAllBytes(File_);
        Ops.ReloadZonesForTests(Log);
        Ops.ZonesAdd(J.O("""{"name":"Gate"}"""), Log);
        Assert.Equal(bytes, File.ReadAllBytes(File_));
    }

    [Fact]
    public void Null_shape_keeps_spheres_and_base_boxes()
    {
        Ops.ZonesAdd(J.O("""{"name":"Ball","x":0,"y":0,"z":0,"radius":5,"shape":null}"""), Log);
        Assert.Equal(ZoneShape.Sphere, Live("Ball").Shape);
        Ops.ZonesAdd(J.O("""{"name":"Ball","shape":null,"deny":["loot"]}"""), Log);
        Assert.Equal((ZoneShape.Sphere, 5.0), (Live("Ball").Shape, Live("Ball").Radius));
        _boxes[Altar] = (new WorldPosition(0, 10, 0), new WorldPosition(40, 50, 30));
        Ops.ZonesAdd(J.O($$"""{"name":"Home","base":"{{Altar}}"}"""), Log);
        Ops.ZonesAdd(J.O("""{"name":"Home","shape":null}"""), Log);
        Assert.Equal((ZoneShape.Box, new WorldPosition(0, 10, 0), new WorldPosition(40, 50, 30)), (Live("Home").Shape, Live("Home").Min, Live("Home").Max));
        Assert.Contains("send base: null", Refused("""{"name":"Home","shape":"sphere"}""", this));
        Assert.Contains("send base: null", Refused("""{"name":"Home","size":{"x":2,"y":2,"z":2}}""", this));
    }

    [Fact]
    public void A_tiny_box_lists_a_minimum_one_metre_reach_without_expanding_its_bounds()
    {
        Ops.ZonesAdd(J.O("""{"name":"Tiny","x":0,"y":0,"z":0,"shape":"box","size":{"x":1,"y":1,"z":1}}"""), Log);
        Assert.Equal(1, Row("Tiny")["radius"]!.GetValue<double>());
        Assert.Equal((new WorldPosition(-0.5, -0.5, -0.5), new WorldPosition(0.5, 0.5, 0.5)), (Live("Tiny").Min, Live("Tiny").Max));
    }

    [Fact]
    public void An_older_zones_file_is_rewritten_byte_for_byte_and_a_box_file_keeps_its_size()
    {
        SavedZone322[] older =
        [
            new("Spawn", 120.5, 40, -300, 30, ["build", "break", "terraform", "interact", "loot"], [76561198000000001], true),
            new("Town", 0, 0, 0, 25.5, [], [], true) { Pvp = "safe", Heal = 4, Calm = true, Kinds = ["door"] },
            new("Home", 20, 30, 15, 25, ["build"], [], false) { Base = Altar, Min = [0, 10, 0], Max = [40, 50, 30], Pvp = "arena" },
        ];
        var bytes = JsonSerializer.SerializeToUtf8Bytes(older, Written);
        File.WriteAllBytes(File_, bytes);
        Ops.ReloadZonesForTests(Log);
        Assert.Equal(3, Ops.ZonesJson().Count);
        // any change rewrites the file: adding and removing a zone leaves the older zones exactly as they were
        Ops.ZonesAdd(J.O("""{"name":"Tmp","x":0,"y":0,"z":0,"radius":5}"""), Log);
        Ops.ZonesRemove(J.O("""{"name":"Tmp"}"""), Log);
        Assert.Equal(bytes, File.ReadAllBytes(File_));
        Assert.DoesNotContain("Size", File.ReadAllText(File_));

        // a box keeps "Size" (and its Min/Max box, which an older Kiln.Admin enforces), and reads back the same
        Ops.ZonesAdd(J.O(Gate), Log);
        var gate = JsonNode.Parse(File.ReadAllText(File_))!.AsArray().Single(z => z!["Name"]!.GetValue<string>() == "Gate")!;
        Assert.Equal([40.0, 20.0, 10.0], gate["Size"]!.AsArray().Select(n => n!.GetValue<double>()));
        Assert.Equal([80.0, 30.0, -55.0], gate["Min"]!.AsArray().Select(n => n!.GetValue<double>()));
        Assert.Equal([120.0, 50.0, -45.0], gate["Max"]!.AsArray().Select(n => n!.GetValue<double>()));
        Assert.Equal((100.0, 40.0, -50.0), (gate["X"]!.GetValue<double>(), gate["Y"]!.GetValue<double>(), gate["Z"]!.GetValue<double>()));
        Ops.ReloadZonesForTests(Log);
        Assert.Equal(("box", (40.0, 20.0, 10.0)), (Row("Gate")["shape"]!.GetValue<string>(), Xyz(Row("Gate")["size"])));
        Assert.Equal((new WorldPosition(80, 30, -55), new WorldPosition(120, 50, -45)), (Live("Gate").Min, Live("Gate").Max));
        // Kiln.Admin 0.2.0-dev.32.2 reads it whole (Size skipped): Gate is its Min..Max box there
        var back = JsonSerializer.Deserialize<SavedZone322[]>(File.ReadAllText(File_))!;
        Assert.Equal([80.0, 30.0, -55.0], back.Single(z => z.Name == "Gate").Min);

        // a box whose Size this Kiln.Admin cannot take is skipped, the file as it was kept aside
        File.WriteAllText(File_, """
            [{"Name":"Bad","X":0,"Y":0,"Z":0,"Radius":1,"Deny":["build"],"Owners":[],"AllowAdmins":true,"Size":[2,2]},
             {"Name":"Huge","X":0,"Y":0,"Z":0,"Radius":1,"Deny":["build"],"Owners":[],"AllowAdmins":true,"Size":[2,2,9000]},
             {"Name":"Good","X":0,"Y":0,"Z":0,"Radius":1,"Deny":["build"],"Owners":[],"AllowAdmins":true,"Size":[2,4,6]}]
            """);
        Ops.ReloadZonesForTests(Log);
        Assert.Equal(["Good"], Ops.ZonesJson().Select(z => z!["name"]!.GetValue<string>()));
        Assert.Equal((new WorldPosition(-1, -2, -3), new WorldPosition(1, 2, 3)), (Live("Good").Min, Live("Good").Max));
        Assert.Single(Directory.GetFiles(Dir, "zones.json.unreadable-*"));

        // a Min/Max box without a base (a file an older Kiln.Admin rewrote) is the same box, now a box of its own
        File.WriteAllText(File_, """[{"Name":"Kept","X":0,"Y":0,"Z":0,"Radius":1,"Deny":["build"],"Owners":[],"AllowAdmins":true,"Min":[0,0,0],"Max":[10,4,6]}]""");
        Ops.ReloadZonesForTests(Log);
        Assert.Equal(("box", (10.0, 4.0, 6.0), (5.0, 2.0, 3.0)), (Row("Kept")["shape"]!.GetValue<string>(), Xyz(Row("Kept")["size"]), Xyz(Row("Kept")["pos"])));
        Assert.Equal((new WorldPosition(0, 0, 0), new WorldPosition(10, 4, 6)), (Live("Kept").Min, Live("Kept").Max));
    }
}
