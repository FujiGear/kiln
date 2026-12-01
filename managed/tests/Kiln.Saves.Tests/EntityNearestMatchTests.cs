// SPDX-License-Identifier: MIT
// 0.2.0-dev.32.3 (Oryx593's report: Flamebound Ledger chests "missing" after a restart): entities of one kind standing
// within 0.5 m of each other (stacked chests, a packed storage wall) must each get their own saved attachments back,
// whatever order they are read in. A loaded record goes to the nearest unclaimed match, never to two entities.
using System.Text.Json;
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln;

[Collection("entity identity")]
public sealed class EntityNearestMatchTests
{
    private static readonly Guid Chest = Guid.Parse("00000002-0000-0000-0000-000000000002");
    private static readonly Guid Barrel = Guid.Parse("00000003-0000-0000-0000-000000000003");

    public EntityNearestMatchTests()
    {
        TestWorld.Reset();
        TestWorld.Templates[Chest] = new(3, 9, "PropChest");
        TestWorld.Templates[Barrel] = new(3, 9, "PropBarrel");
    }

    private static EntityId Place(uint id, Guid template, double x)
    {
        var entity = new EntityId(id);
        TestWorld.World[id] = new SpawnLink.Ent(entity, template, null, new WorldPosition(x, 0, 0), 0);
        return entity;
    }

    /// <summary>A loaded save: one record per (template, x, tag), in this order.</summary>
    private static EntityTable Loaded(params (Guid template, double x, string tag)[] records)
    {
        var list = new JsonArray();
        foreach (var (template, x, tag) in records)
            list.Add(new JsonObject
            {
                ["template"] = template.ToString(),
                ["pos"] = new JsonArray(x, 0, 0),
                ["keys"] = new JsonObject { ["tag"] = tag },
            });
        var t = new EntityTable();
        // Through text, like a sidecar read from disk.
        t.Absorb("test", JsonNode.Parse(new JsonObject { ["entities"] = list }.ToJsonString())!.AsObject());
        t.StartMatching();
        return t;
    }

    private static string? Tag(EntityTable.Rec? r) =>
        r is not null && r.ByMod.TryGetValue("test", out var keys) && keys.TryGetValue("tag", out var s)
            ? JsonSerializer.Deserialize<string>(s.Json!)
            : null;

    [Fact]
    public void TwoChestsCloseTogetherReadInTheWrongOrderEachGetTheirOwnRecord()
    {
        var t = Loaded((Chest, 0, "a"), (Chest, 0.3, "b"));
        var a = Place(10, Chest, 0);
        var b = Place(11, Chest, 0.3);
        Assert.Equal("b", Tag(t.FindOrMatch(b)));
        Assert.Equal("a", Tag(t.FindOrMatch(a)));
        Assert.Equal(0, t.UnresolvedCount);
        Assert.Equal(2, t.Matched);
    }

    [Fact]
    public void ExactRecordWinsAndAClaimedRecordIsNeverGivenTwice()
    {
        // The 0.2 m record comes first in the file and is within reach of the 0 m chest too.
        var t = Loaded((Chest, 0.2, "near"), (Chest, 0, "exact"));
        var exact = Place(10, Chest, 0);
        var near = Place(11, Chest, 0.2);
        var first = t.FindOrMatch(exact);
        Assert.Equal("exact", Tag(first));
        Assert.Same(first, t.FindOrMatch(exact));
        Assert.Equal("near", Tag(t.FindOrMatch(near)));
        // A third chest at the same spot: both records are claimed, so it gets none.
        var third = Place(12, Chest, 0);
        Assert.Null(t.FindOrMatch(third));
        Assert.Equal("exact", Tag(t.Find(exact)));
        Assert.Equal("near", Tag(t.Find(near)));
    }

    [Fact]
    public void ARecordStaysWithItsOwnLoadedEntity()
    {
        // The chest at 0 has no saved data; its neighbour at 0.3 m does and is loaded. Reading the bare chest first
        // must not take the neighbour's record (explicit attach neither).
        var t = Loaded((Chest, 0.3, "b"));
        var bare = Place(10, Chest, 0);
        var b = Place(11, Chest, 0.3);
        Assert.Null(t.FindOrMatch(bare));
        Assert.Null(Tag(t.Attach(bare)));
        Assert.Equal("b", Tag(t.FindOrMatch(b)));
    }

    [Theory]
    [InlineData(2, 1, 0)]
    [InlineData(1, 2, 0)]
    [InlineData(1, 0, 2)]
    [InlineData(0, 1, 2)]
    public void ThreeChestsInARowEachGetTheirOwnRecord(int first, int second, int third)
    {
        var t = Loaded((Chest, 0, "c0"), (Chest, 0.3, "c1"), (Chest, 0.6, "c2"));
        var chests = new[] { Place(10, Chest, 0), Place(11, Chest, 0.3), Place(12, Chest, 0.6) };
        foreach (var i in new[] { first, second, third })
            Assert.Equal($"c{i}", Tag(t.FindOrMatch(chests[i])));
        Assert.Equal(0, t.UnresolvedCount);
    }

    [Fact]
    public void DifferentKindsNeverMatch()
    {
        var t = Loaded((Barrel, 0, "barrel"), (Chest, 0.3, "chest"));
        var chest = Place(10, Chest, 0.3);
        var barrel = Place(11, Barrel, 0);
        var lone = Place(12, Chest, 0);
        Assert.Equal("chest", Tag(t.FindOrMatch(chest)));
        Assert.Null(t.FindOrMatch(lone));          // the barrel's record sits exactly here, but it is not a chest
        Assert.Equal("barrel", Tag(t.FindOrMatch(barrel)));
    }

    [Fact]
    public void TimedPassGivesTheExactRecordToItsEntityWhateverTheRecordOrder()
    {
        // A record of a chest not loaded yet (0.25 m) comes first and is nearest to the chest at 0.3 m, whose own
        // record sits exactly on it: the exact pair is matched first.
        var t = Loaded((Chest, 0.25, "other"), (Chest, 0.3, "b"));
        var a = Place(10, Chest, 0);
        var b = Place(11, Chest, 0.3);
        t.Tick();
        Assert.Equal("b", Tag(t.Find(b)));
        Assert.Equal("other", Tag(t.Find(a)));
    }

    [Fact]
    public void TimedPassMatchesChestsCloseTogetherToTheirOwnRecords()
    {
        var t = Loaded((Chest, 0, "c0"), (Chest, 0.3, "c1"), (Chest, 0.6, "c2"));
        var chests = new[] { Place(12, Chest, 0.6), Place(11, Chest, 0.3), Place(10, Chest, 0) };
        t.Tick();
        Assert.Equal("c2", Tag(t.Find(chests[0])));
        Assert.Equal("c1", Tag(t.Find(chests[1])));
        Assert.Equal("c0", Tag(t.Find(chests[2])));
        Assert.Equal(0, t.UnresolvedCount);
    }
}
