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
        var t = Absorbed(records);
        t.StartMatching();
        return t;
    }

    /// <summary>A loaded save whose 10-minute matching window is not running (as after it ended): no timed pass.</summary>
    private static EntityTable Absorbed(params (Guid template, double x, string tag)[] records)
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

    // ---- review of 33-saves-nearest ----

    [Theory]
    [InlineData(true, 10u, 11u)]
    [InlineData(false, 10u, 11u)]
    [InlineData(true, 11u, 10u)]
    [InlineData(false, 11u, 10u)]
    public void ARecordAsNearToTwoBareChestsGoesToTheSameOneWhicheverIsReadFirstAndWhateverTheirIds(bool leftFirst, uint left, uint right)
    {
        // Equal distances: the first read took it (and the timed pass chose by entity id, which changes every run).
        var read = Loaded((Chest, 0, "mid"));
        var l = Place(left, Chest, -0.3);
        var r = Place(right, Chest, 0.3);
        if (leftFirst) Assert.Equal("mid", Tag(read.FindOrMatch(l)));
        Assert.Null(read.FindOrMatch(r));
        Assert.Equal("mid", Tag(read.FindOrMatch(l)));

        var timed = Loaded((Chest, 0, "mid"));
        timed.Tick();
        Assert.Equal("mid", Tag(timed.Find(l)));
        Assert.Null(timed.Find(r));
    }

    [Fact]
    public void ANeighbourWithItsOwnExactRecordDoesNotHoldBackAStrayRecordFromABareChest()
    {
        // The stray record (0.2) is nearer to the neighbour (0.3), but the neighbour has its own record exactly on it:
        // the timed pass gives the stray to the bare chest, and so must a read of the bare chest made first.
        var t = Loaded((Chest, 0.2, "stray"), (Chest, 0.3, "b"));
        var bare = Place(10, Chest, 0);
        var b = Place(11, Chest, 0.3);
        Assert.Equal("stray", Tag(t.FindOrMatch(bare)));
        Assert.Equal("b", Tag(t.FindOrMatch(b)));

        var timed = Loaded((Chest, 0.2, "stray"), (Chest, 0.3, "b"));
        timed.Tick();
        Assert.Equal("stray", Tag(timed.Find(bare)));
        Assert.Equal("b", Tag(timed.Find(b)));
    }

    [Fact]
    public void AReadNeverSkipsToAFartherRecordThanTheTimedPassWouldGive()
    {
        // The chest at 0.4 is read first. Its nearest record (0.1) is nearer to the chest at 0, but that chest takes its own
        // record (exactly on it). Skipping the 0.1 record because a nearer chest exists handed the read chest the 0.75 one,
        // the timed pass hands it the 0.1 one: the read order decided which data the chest kept.
        var t = Loaded((Chest, 0, "own"), (Chest, 0.1, "near"), (Chest, 0.75, "far"));
        var owner = Place(10, Chest, 0);
        var read = Place(11, Chest, 0.4);
        Assert.Equal("near", Tag(t.FindOrMatch(read)));
        Assert.Equal("own", Tag(t.FindOrMatch(owner)));

        var timed = Loaded((Chest, 0, "own"), (Chest, 0.1, "near"), (Chest, 0.75, "far"));
        timed.Tick();
        Assert.Equal("near", Tag(timed.Find(read)));
        Assert.Equal("own", Tag(timed.Find(owner)));
        Assert.Equal(1, timed.UnresolvedCount);  // "far" waits
    }

    [Fact]
    public void ANearerBareChestKeepsAStrayRecordWhenEachIsTheOthersNearest()
    {
        // The stray at 0.1 and the bare chest at 0 are each other's nearest: theirs. The chest at 0.4 takes the next one.
        var t = Loaded((Chest, 0.1, "near"), (Chest, 0.75, "far"));
        var o = Place(10, Chest, 0);
        var e = Place(11, Chest, 0.4);
        Assert.Equal("far", Tag(t.FindOrMatch(e)));
        Assert.Equal("near", Tag(t.FindOrMatch(o)));
    }

    [Theory]
    [InlineData(0, 1, 2)]
    [InlineData(2, 1, 0)]
    [InlineData(1, 2, 0)]
    public void AReadWorksOutARecordThatDependsOnTheNeighboursLikeTheTimedPass(int first, int second, int third)
    {
        // p (-0.15) and o (0) both want w (-0.1); o's next one is u (0.1), which e (0.45) wants too: who gets u depends
        // on p and o. The timed pass gives p w, o u, e f; reads in any order give the same.
        (Guid, double, string)[] save = [(Chest, -0.1, "w"), (Chest, 0.1, "u"), (Chest, 0.85, "f")];
        var chests = new[] { Place(10, Chest, -0.15), Place(11, Chest, 0), Place(12, Chest, 0.45) };
        string[] expected = ["w", "u", "f"];

        var timed = Loaded(save);
        timed.Tick();
        for (var i = 0; i < 3; i++) Assert.Equal(expected[i], Tag(timed.Find(chests[i])));

        var reads = Loaded(save);
        foreach (var i in new[] { first, second, third }) Assert.Equal(expected[i], Tag(reads.FindOrMatch(chests[i])));
    }

    [Fact]
    public void AnExplicitAttachTakesTheRecordTheTimedPassWouldGive()
    {
        // Skipping each record a nearer chest could take and taking the next one gives f here, rightly (p takes w, o takes
        // u). With o's own record exactly at 0, o takes that one and u is e's: then it must not give e f.
        var t = Loaded((Chest, -0.1, "w"), (Chest, 0.1, "u"), (Chest, 0.85, "f"));
        Place(10, Chest, -0.15);
        Place(11, Chest, 0);
        var e = Place(12, Chest, 0.45);
        Assert.Equal("f", Tag(t.Attach(e)));

        var owned = Loaded((Chest, 0, "own"), (Chest, 0.1, "u"), (Chest, 0.75, "f"));
        TestWorld.World.Clear();
        Place(11, Chest, 0);
        var e2 = Place(12, Chest, 0.4);
        Assert.Equal("u", Tag(owned.Attach(e2)));
    }

    [Theory]
    [InlineData(true)]
    [InlineData(false)]
    public void AReadOfAHugeTangleOfStrayRecordsLeavesItToATimedPassEvenAfterTheWindow(bool inWindow)
    {
        // 40 bare chests 0.3 m apart with 40 stray records between them: one neighbourhood of 80, past the 64 a read works
        // out. The read waits (null) and asks for a timed pass, which runs on the next tick even after the 10-minute window.
        var save = Enumerable.Range(0, 40).Select(i => (Chest, i * 0.3 + 0.12, $"s{i}")).ToArray();
        var t = inWindow ? Loaded(save) : Absorbed(save);
        var chests = Enumerable.Range(0, 40).Select(i => Place((uint)(100 + i), Chest, i * 0.3)).ToArray();
        if (!inWindow)
        {
            t.Tick();
            Assert.Equal(40, t.UnresolvedCount);  // no window: no pass by itself
        }
        Assert.Null(t.FindOrMatch(chests[20]));
        Assert.Null(t.FindOrMatch(chests[21]));   // a pass is due: no second working out meanwhile
        Assert.Equal(40, t.UnresolvedCount);
        t.Tick();
        Assert.Equal(0, t.UnresolvedCount);
        for (var i = 0; i < 40; i++) Assert.Equal($"s{i}", Tag(t.Find(chests[i])));
    }

    [Fact]
    public void AnExplicitAttachInAHugeTangleRunsThePassInsteadOfStartingANewRecord()
    {
        // Past the read's 64, an attach cannot wait for the timed pass: a new record now would keep the chest from its
        // saved one for the whole session (no window running here, as after the 10 minutes).
        var t = Absorbed(Enumerable.Range(0, 40).Select(i => (Chest, i * 0.3 + 0.12, $"s{i}")).ToArray());
        var chests = Enumerable.Range(0, 40).Select(i => Place((uint)(100 + i), Chest, i * 0.3)).ToArray();
        Assert.Equal("s21", Tag(t.Attach(chests[21])));
        Assert.Equal(0, t.UnresolvedCount);
        Assert.Equal(40, t.LiveCount);
        Assert.Equal("s20", Tag(t.Find(chests[20])));
    }

    [Fact]
    public void ANearerEntityOfAnotherKindHoldsNothingBack()
    {
        var t = Loaded((Chest, 0.3, "chest"));
        var chest = Place(10, Chest, 0);
        Place(11, Barrel, 0.3);
        Assert.Equal("chest", Tag(t.FindOrMatch(chest)));
    }

    [Fact]
    public void ACreatureStillTakesItsNearestRecordWhenAnotherIsNearerToIt()
    {
        // Creatures wander: the one nearer to the saved place now is no better a guess (unchanged by this fix).
        var wolf = Guid.Parse("00000004-0000-0000-0000-000000000004");
        TestWorld.Templates[wolf] = new(1, 9, "Wolf");
        var t = Loaded((wolf, 0, "w0"), (wolf, 10, "w10"));
        var far = Place(10, wolf, 3);
        Place(11, wolf, 1);
        Assert.Equal("w0", Tag(t.FindOrMatch(far)));
    }

    [Fact]
    public void ALookupThatFailsDuringTheTimedPassLosesNoRecord()
    {
        var t = Loaded((Chest, 0, "a"), (Chest, 0.3, "b"));
        var a = Place(10, Chest, 0);
        Place(11, Chest, 0.3);
        TestWorld.InspectResult = 5;  // kiln.spawn cannot tell right now
        Assert.Throws<InvalidOperationException>(t.Tick);
        Assert.Equal(2, t.UnresolvedCount);
        Assert.Equal(0, t.LiveCount);
        TestWorld.InspectResult = 0;
        Assert.Equal("a", Tag(t.FindOrMatch(a)));
    }

    [Fact]
    public void TimedPassMatchesAThousandChestsInOneGo()
    {
        var rng = new Random(7);
        var slots = Enumerable.Range(0, 1000).ToArray();
        var t = Loaded(slots.OrderBy(_ => rng.Next()).Select(i => (Chest, i * 0.3, $"c{i}")).ToArray());
        var chests = slots.ToDictionary(i => i, i => Place((uint)(5000 - i), Chest, i * 0.3));
        t.Tick();
        Assert.Equal(0, t.UnresolvedCount);
        Assert.Equal(1000, t.LiveCount);
        foreach (var (i, chest) in chests) Assert.Equal($"c{i}", Tag(t.Find(chest)));
    }

    [Theory]
    [InlineData(1)]
    [InlineData(2)]
    [InlineData(3)]
    [InlineData(4)]
    [InlineData(5)]
    [InlineData(6)]
    [InlineData(7)]
    [InlineData(8)]
    public void ReadsInAnyOrderEndWhereTheTimedPassEnds(int seed)
    {
        // Chests and saved records on a 0.1 m line (records with no chest on their spot are strays): reads in any order,
        // then the timed pass, give every chest what the timed pass alone gives it, whatever the file order and entity ids.
        var rng = new Random(seed);
        var chestSlots = Enumerable.Range(0, 40).Where(_ => rng.NextDouble() < 0.5).ToArray();
        var recordSlots = Enumerable.Range(0, 40).Where(_ => rng.NextDouble() < 0.5).ToArray();

        Dictionary<int, string?> Run(int[] fileOrder, Func<int, uint> idOf, int[]? reads)
        {
            TestWorld.World.Clear();
            var t = Loaded(fileOrder.Select(s => (Chest, s * 0.1, $"r{s}")).ToArray());
            var chests = chestSlots.ToDictionary(s => s, s => Place(idOf(s), Chest, s * 0.1));
            foreach (var s in reads ?? []) t.FindOrMatch(chests[s]);
            t.Tick();
            return chestSlots.ToDictionary(s => s, s => Tag(t.Find(chests[s])));
        }

        var expected = Run(recordSlots, s => (uint)(100 + s), null);
        for (var round = 0; round < 6; round++)
        {
            var reads = chestSlots.OrderBy(_ => rng.Next()).ToArray();
            var fileOrder = recordSlots.OrderBy(_ => rng.Next()).ToArray();
            Assert.Equal(expected, Run(fileOrder, s => (uint)(1000 - s), reads));
            Assert.Equal(expected, Run(fileOrder, s => (uint)(1000 - s), null));
        }
    }

    // ---- second review of 33-saves-nearest ----

    private static EntityId Place(uint id, Guid template, WorldPosition at)
    {
        var entity = new EntityId(id);
        TestWorld.World[id] = new SpawnLink.Ent(entity, template, null, at, 0);
        return entity;
    }

    private static EntityTable Loaded(IEnumerable<(Guid template, WorldPosition at, string tag)> records)
    {
        var list = new JsonArray();
        foreach (var (template, at, tag) in records)
            list.Add(new JsonObject
            {
                ["template"] = template.ToString(),
                ["pos"] = new JsonArray(at.X, at.Y, at.Z),
                ["keys"] = new JsonObject { ["tag"] = tag },
            });
        var t = new EntityTable();
        t.Absorb("test", JsonNode.Parse(new JsonObject { ["entities"] = list }.ToJsonString())!.AsObject());
        t.StartMatching();
        return t;
    }

    [Theory]
    [InlineData(true)]
    [InlineData(false)]
    public void TwoRecordsExactlyOnOneChestDoNotHideTheOtherOneFromABareChest(bool attach)
    {
        // Two records 1.2 cm apart (not merged) both within 1 cm of the chest at 0.003: the chest takes the nearer, the
        // other one is free for the bare chest at 0.312 (0.3 m), before the 0.712 one (0.4 m). The read must not skip it
        // because some chest sits exactly on it.
        (Guid, double, string)[] save = [(Chest, 0, "a"), (Chest, 0.012, "b"), (Chest, 0.712, "c")];
        var timed = Loaded(save);
        var y = Place(10, Chest, 0.003);
        var z = Place(11, Chest, 0.312);
        timed.Tick();
        Assert.Equal("a", Tag(timed.Find(y)));
        Assert.Equal("b", Tag(timed.Find(z)));

        var reads = Loaded(save);
        Assert.Equal("b", Tag(attach ? reads.Attach(z) : reads.FindOrMatch(z)));
        Assert.Equal("a", Tag(reads.FindOrMatch(y)));
    }

    [Fact]
    public void OfTwoChestsExactlyOnOneRecordTheNearerOneGetsItWhicheverIsReadFirst()
    {
        // Overlapping copies 4 mm apart: the timed pass gives the record to the one nearer to its place, so must a read of
        // the other one made first.
        var timed = Loaded((Chest, 0, "a"));
        var near = Place(10, Chest, 0.002);
        var far = Place(11, Chest, 0.006);
        timed.Tick();
        Assert.Equal("a", Tag(timed.Find(near)));
        Assert.Null(timed.Find(far));

        var reads = Loaded((Chest, 0, "a"));
        Assert.Null(reads.FindOrMatch(far));
        Assert.Null(Tag(reads.Attach(far)));
        Assert.Equal("a", Tag(reads.FindOrMatch(near)));
    }

    [Theory]
    [InlineData(1)]
    [InlineData(2)]
    [InlineData(3)]
    [InlineData(4)]
    [InlineData(5)]
    [InlineData(6)]
    [InlineData(7)]
    [InlineData(8)]
    [InlineData(9)]
    [InlineData(10)]
    [InlineData(11)]
    [InlineData(12)]
    public void EveryReadAndAttachInAPackedRoomGivesWhatTheTimedPassGives(int seed)
    {
        // A packed 1.2 x 0.6 x 0.6 m storage room: chests (and barrels: another kind) on their saved place, a few
        // millimetres off it (still exact), a few centimetres off it, overlapping copies, bare chests and stray records.
        // Whatever order entities are read or attached in, with timed passes in between, each read gives what the timed
        // pass gives (or nothing yet), each attach exactly what it gives, and the end state is the timed pass's.
        var rng = new Random(seed);
        double[] offsets = [0, 0, 0, 0.002, 0.006, 0.009, 0.012, 0.02, 0.05, 0.15, 0.3];
        WorldPosition Off(WorldPosition p, double d)
        {
            var (a, b) = (rng.NextDouble() * Math.PI * 2, Math.Acos(rng.NextDouble() * 2 - 1));
            return new(p.X + d * Math.Sin(b) * Math.Cos(a), p.Y + d * Math.Sin(b) * Math.Sin(a), p.Z + d * Math.Cos(b));
        }
        var records = new List<(Guid, WorldPosition, string)>();
        var entities = new List<(Guid kind, WorldPosition at)>();
        for (var i = 0; i < 12 + seed * 4; i++)  // up to 60 places: the larger rooms go past the 64 a read works out
        {
            var kind = rng.NextDouble() < 0.8 ? Chest : Barrel;
            var at = new WorldPosition(Math.Round(rng.NextDouble() * 1.2, 3), Math.Round(rng.NextDouble() * 0.6, 3), Math.Round(rng.NextDouble() * 0.6, 3));
            var roll = rng.NextDouble();
            if (roll < 0.75) records.Add((kind, at, $"r{i}"));
            if (roll >= 0.15) entities.Add((kind, Off(at, offsets[rng.Next(offsets.Length)])));
            if (rng.NextDouble() < 0.15) entities.Add((kind, Off(at, offsets[3 + rng.Next(offsets.Length - 3)])));  // a copy
            if (rng.NextDouble() < 0.1) records.Add((kind, Off(at, 0.011 + rng.NextDouble() * 0.01), $"d{i}"));      // a near one
        }

        Dictionary<int, string?> Timed(uint firstId)
        {
            TestWorld.World.Clear();
            var t = Loaded(records);
            var ids = entities.Select((e, i) => Place(firstId + (uint)i, e.kind, e.at)).ToArray();
            t.Tick();
            return Enumerable.Range(0, ids.Length).ToDictionary(i => i, i => Tag(t.Find(ids[i])));
        }

        var expected = Timed(100);
        Assert.Equal(expected, Timed(5000));
        for (var round = 0; round < 8; round++)
        {
            TestWorld.World.Clear();
            var t = Loaded(records);
            var ids = entities.Select((e, i) => Place(900 - (uint)i * 3, e.kind, e.at)).ToArray();
            foreach (var i in Enumerable.Range(0, ids.Length).OrderBy(_ => rng.Next()))
            {
                var roll = rng.NextDouble();
                if (roll < 0.1) t.Tick();
                if (roll < 0.6)
                {
                    var read = t.FindOrMatch(ids[i]);
                    Assert.True(read is null || Tag(read) == expected[i], $"seed {seed} round {round}: read of entity {i} gave {Tag(read)}, the timed pass {expected[i]}");
                }
                else
                    Assert.True(Tag(t.Attach(ids[i])) == expected[i], $"seed {seed} round {round}: attach of entity {i} gave {Tag(t.Find(ids[i]))}, the timed pass {expected[i]}");
            }
            t.Tick();
            Assert.Equal(expected, Enumerable.Range(0, ids.Length).ToDictionary(i => i, i => Tag(t.Find(ids[i]))));
        }
    }
}
