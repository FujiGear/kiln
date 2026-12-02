// SPDX-License-Identifier: MIT
// SkillRespec.Price (respec-apis): the game's reset price and its payer's sources for a mod that charges itself. The native
// order (kiln-items respec_sources) is host-tested in native/services/items/tests/respec_price_logic_test.cpp; here the
// count by the game's rule, the takes in the payer's order, and the refusals, through the seams.
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace Kiln.StationsTests;

public sealed class SkillRespecTests : IDisposable
{
    private const uint Rune = 0x41a792dc;
    private static readonly EntityId Player = new(3);

    public void Dispose()
    {
        CraftingCore.RespecSourcesHook = null;
        SkillRespec.SnapshotHook = null;
    }

    private static ProgressionSnapshot Snap(int spent, bool skills = true) =>
        new(Player, 20, 25, 0, 100, 0, 40 - spent, 40, spent, 38, 2, 2, 9, 0, true, skills, true, true, false, false, false, 7);

    private static StationsNative.RespecSource Row(uint kind, uint entity, ulong holds) => new() { Kind = kind, Entity = entity, Holds = holds };

    private static void Serve(int rc, bool? free, bool access, bool links, params StationsNative.RespecSource[] rows)
    {
        var info = new StationsNative.RespecPayInfo
        {
            Item = Rune, FreeKnown = free is null ? (byte)0 : (byte)1, FreeSkills = free == true ? (byte)1 : (byte)0,
            BaseAccess = access ? (byte)1 : (byte)0, Links = links ? (byte)1 : (byte)0, Base = 0,
        };
        CraftingCore.RespecSourcesHook = _ => (rc, info, rows);
    }

    [Fact]
    public void The_price_is_the_points_spent_taken_in_the_payers_order()
    {
        using var h = new KilnHarness();
        SkillRespec.SnapshotHook = _ => Snap(12);
        Serve(StationsNative.Ok, false, true, true,
            Row(StationsNative.RespecBag, 3, 5), Row(StationsNative.RespecBaseChest, 100, 4), Row(StationsNative.RespecBaseChest, 101, 9),
            Row(StationsNative.RespecLink, 200, 6));
        var p = h.Run(() => SkillRespec.Price(Player));
        Assert.True(p.Ok);
        Assert.Null(((IKilnResult)p).Reason);
        Assert.Equal((Rune, 12, 12, (bool?)false), (p.Item.Value, p.Count, p.PointsSpent, p.FreeSkills));
        Assert.Equal([SkillRespecSourceKind.Bag, SkillRespecSourceKind.BaseChest, SkillRespecSourceKind.BaseChest, SkillRespecSourceKind.Link],
            p.Sources.Select(s => s.Kind));
        Assert.Equal([5, 4, 3, 0], p.Sources.Select(s => s.Take));  // the bag, then the chests, until 12; the link not needed
        Assert.Equal([3u, 100u, 101u, 200u], p.Sources.Select(s => s.Entity.Value));
        Assert.Equal(24, p.Available);
        Assert.True(p.Affordable);
        Assert.True(p.BaseChestsPay && p.LinksPay);
        Assert.False(string.IsNullOrEmpty(p.ItemDisplayName));
    }

    [Fact]
    public void Short_free_and_nothing_spent_follow_the_game()
    {
        using var h = new KilnHarness();
        SkillRespec.SnapshotHook = _ => Snap(30);
        Serve(StationsNative.Ok, false, true, true, Row(StationsNative.RespecBag, 3, 5), Row(StationsNative.RespecLink, 200, 6));
        var shortOf = h.Run(() => SkillRespec.Price(Player));
        Assert.False(shortOf.Affordable);
        Assert.Equal([0, 0], shortOf.Sources.Select(s => s.Take));  // the game's payment is all or nothing
        Serve(StationsNative.Ok, true, true, true, Row(StationsNative.RespecBag, 3, 5));
        var free = h.Run(() => SkillRespec.Price(Player));
        Assert.Equal((0, 30, (bool?)true, true), (free.Count, free.PointsSpent, free.FreeSkills, free.Affordable));
        Assert.Equal(0, free.Sources.Single().Take);
        Serve(StationsNative.Ok, null, false, false);
        var unknown = h.Run(() => SkillRespec.Price(Player));
        Assert.Equal((30, (bool?)null, false, false), (unknown.Count, unknown.FreeSkills, unknown.BaseChestsPay, unknown.LinksPay));
        SkillRespec.SnapshotHook = _ => Snap(0);
        Assert.True(h.Run(() => SkillRespec.Price(Player)).Affordable);  // nothing spent: the payer takes nothing
    }

    [Fact]
    public void No_player_or_no_points_is_a_price_with_a_reason()
    {
        using var h = new KilnHarness();
        Serve(StationsNative.Ok, false, true, true);
        SkillRespec.SnapshotHook = _ => null;
        var none = h.Run(() => SkillRespec.Price(Player));
        Assert.False(none.Ok);
        Assert.Equal("that entity is not a player in game", ((IKilnResult)none).Reason);
        SkillRespec.SnapshotHook = _ => Snap(4, skills: false);
        Assert.Contains("cannot be read yet", h.Run(() => SkillRespec.Price(Player)).Reason);
    }

    [Fact]
    public void Refusals()
    {
        using var h = new KilnHarness();
        SkillRespec.SnapshotHook = _ => Snap(1);
        Assert.Throws<ArgumentException>(() => h.Run(() => SkillRespec.Price(EntityId.None)));
        Assert.Throws<ArgumentException>(() => h.Run(() => SkillRespec.Price(new EntityId(5000))));
        Serve(StationsNative.Unavailable, null, false, false);
        Assert.Equal("kiln.stations", Assert.Throws<KilnUnavailableException>(() => h.Run(() => SkillRespec.Price(Player))).Capability);
        // the kit's kiln.stations has no respec_sources member: an older native says so
        CraftingCore.RespecSourcesHook = null;
        Assert.Contains("older native", Assert.Throws<KilnUnavailableException>(() => h.Run(() => SkillRespec.Price(Player))).Message);
        Serve(StationsNative.Ok, false, true, true);
        Assert.Throws<InvalidOperationException>(() => SkillRespec.Price(Player));  // off the tick thread
    }

    [Fact]
    public void It_reads_on_the_server_tick()
    {
        var m = typeof(SkillRespec).GetMethod(nameof(SkillRespec.Price))!;
        Assert.NotNull(m.GetCustomAttributes(typeof(TickThreadOnlyAttribute), false).SingleOrDefault());
        Assert.Equal(["kiln.progression", Stations.ReadCapability],
            m.GetCustomAttributes(typeof(RequiresCapabilityAttribute), false).Cast<RequiresCapabilityAttribute>().Select(a => a.Name));
    }
}
