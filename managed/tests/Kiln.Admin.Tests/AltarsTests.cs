// SPDX-License-Identifier: MIT
// (0.2.0-dev.31.32, AlphaNovaLight) altars_list: the placed Flame Altars for the admin map. Each altar is one build zone
// of Kiln.Build's base list, with what the other services add when they read here: its base (Kiln.Blocks), the name a
// player gave it (Kiln.Items), its own position (Kiln.World), its level from the zone's size and the world's Flame level
// (Build.BaseLimits). The game keeps no owner or builder of an altar, so there is none to list.
using System.Numerics;
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Admin.Tests;

public sealed class AltarsTests : AdminTest
{
    // the game's own full sizes at altar levels 1 to 5 (docs/re/build.md section 11): 4 and 5 share 160 m
    private static readonly AltarSize[] Sizes =
    [
        new(1, new Vector3(40)), new(2, new Vector3(80)), new(3, new Vector3(120)), new(4, new Vector3(160)), new(5, new Vector3(160)),
    ];

    private static PlayerBase Zone(uint altar, double x, double z, float half, bool abandoned = false) =>
        new(new EntityId(altar), new WorldPosition(x, 100, z), new Vector3(half), abandoned);

    [Fact]
    public void Each_zone_is_an_altar_with_its_base_name_position_and_level()
    {
        var baseA = Guid.Parse("0f0e0d0c-0b0a-0908-0706-050403020100");
        var own = Guid.Parse("11111111-2222-3333-4444-555555555555");
        var o = Ops.AltarsJson(new Ops.AltarSources(
            [Zone(1025, 3800, 1434, 60), Zone(1030, -20, 50.5, 80, abandoned: true), Zone(1040, 10, 10, 33)],
            Bases: [new Ops.AltarBase(1025, own, baseA)],
            Name: e => e.Value == 1025 ? "Home" : null,
            Position: e => e.Value == 1025 ? new WorldPosition(3801, 832.5, 1433) : null,
            FlameLevel: 4, Limit: 6, Sizes: Sizes));

        Assert.Equal(4, o["flameLevel"]!.GetValue<int>());
        Assert.Equal(6, o["limit"]!.GetValue<int>());
        var list = o["altars"]!.AsArray();
        Assert.Equal(3, list.Count);

        var home = list[0]!.AsObject();
        Assert.Equal(1025u, home["entity"]!.GetValue<uint>());
        Assert.Equal("Home", home["name"]!.GetValue<string>());
        Assert.Equal(own.ToString(), home["id"]!.GetValue<string>());
        Assert.Equal(baseA.ToString(), home["base"]!.GetValue<string>());
        Assert.Equal(3801, home["pos"]!["x"]!.GetValue<double>());   // the altar's own position (Kiln.World)
        Assert.Equal(832.5, home["pos"]!["y"]!.GetValue<double>());
        Assert.Equal(3800, home["center"]!["x"]!.GetValue<double>());  // the zone's centre
        Assert.Equal(60f, home["half"]!["x"]!.GetValue<float>());
        Assert.Equal(3, home["level"]!.GetValue<int>());              // 120 m: level 3
        Assert.False(home["abandoned"]!.GetValue<bool>());

        var second = list[1]!.AsObject();
        Assert.Null(second["name"]);
        Assert.Null(second["base"]);
        Assert.Equal(-20, second["pos"]!["x"]!.GetValue<double>());   // no position read: the zone's centre
        Assert.Null(second["level"]);                                  // 160 m is level 4 or 5: not told apart
        Assert.True(second["abandoned"]!.GetValue<bool>());

        Assert.Null(list[2]!["level"]);                                // a size the table has not (another mod's zone)
    }

    [Fact]
    public void Without_the_optional_reads_the_zones_still_list()
    {
        var o = Ops.AltarsJson(new Ops.AltarSources([Zone(7, 1, 2, 20)], null, null, null, null, null, null));
        Assert.Null(o["flameLevel"]);
        Assert.Null(o["limit"]);
        var a = o["altars"]!.AsArray().Single()!.AsObject();
        Assert.Equal(7u, a["entity"]!.GetValue<uint>());
        Assert.Equal(1, a["pos"]!["x"]!.GetValue<double>());
        Assert.Null(a["level"]);
        Assert.False(a.ContainsKey("owner"), "the game keeps no owner of an altar");
    }

    [Fact]
    public void A_name_that_cannot_be_read_leaves_the_altar_listed()
    {
        var o = Ops.AltarsJson(new Ops.AltarSources([Zone(7, 1, 2, 20), Zone(8, 5, 5, 20)], null,
            e => e.Value == 7 ? throw new KilnUnavailableException("items.names", "off") : "Shed", null, null, null, Sizes));
        var list = o["altars"]!.AsArray();
        Assert.Equal(2, list.Count);
        Assert.Null(list[0]!["name"]);
        Assert.Equal("Shed", list[1]!["name"]!.GetValue<string>());
        Assert.Equal(1, list[0]!["level"]!.GetValue<int>());
    }

    [Fact]
    public void The_op_is_listed_and_says_why_when_kiln_build_is_not_here()
    {
        var bridge = new Bridge(Dir, Log);
        Ops.RegisterAltars(bridge, Log);
        JsonObject? r = null;
        bridge.Execute(new JsonObject { ["op"] = "altars_list" }, x => r = x);
        Assert.NotNull(r);
        Assert.False(r!["ok"]!.GetValue<bool>());
        Assert.Contains("kiln.build", r["error"]!.GetValue<string>());
    }
}
