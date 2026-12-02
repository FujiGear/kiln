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
        SkillRespec.ContainerNameHook = null;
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

    [Theory]
    [InlineData(65535, 65535)]
    [InlineData(65536, 0)]
    [InlineData(65537, 1)]
    public void A_modded_high_cost_tree_uses_the_games_payer_argument_width(int spent, int count)
    {
        using var h = new KilnHarness();
        SkillRespec.SnapshotHook = _ => Snap(spent);
        Serve(StationsNative.Ok, false, false, false, Row(StationsNative.RespecBag, 3, 65537));
        var price = h.Run(() => SkillRespec.Price(Player));
        Assert.Equal(spent, price.PointsSpent);  // the full progression sum is still useful data
        Assert.Equal(count, price.Count);
        Assert.Equal(count, price.Sources.Single().Take);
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
    public void Every_price_and_source_has_a_never_null_display_name_and_source()
    {
        using var h = new KilnHarness();
        SkillRespec.SnapshotHook = _ => Snap(1);
        Serve(StationsNative.Ok, false, false, false, Row(StationsNative.RespecBag, 3, 2));
        var price = h.Run(() => SkillRespec.Price(Player));
        foreach (object value in new object[] { price, price.Sources.Single(), default(SkillRespecSource) })
        {
            var name = value.GetType().GetProperty("DisplayName");
            Assert.NotNull(name);
            Assert.False(string.IsNullOrWhiteSpace(Assert.IsType<string>(name.GetValue(value))));
            var source = value.GetType().GetProperty("DisplayNameSource");
            Assert.NotNull(source);
            Assert.IsType<DisplayNameSource>(source.GetValue(value));
        }
    }

    [Fact]
    public void Source_names_are_captured_on_the_tick_and_survive_a_rename()
    {
        using var h = new KilnHarness();
        var chest = h.Entities.Create(new WorldPosition(1, 0, 1));
        h.Items.AddContainer(chest);
        SkillRespec.ContainerNameHook = h.Items.ContainerName;  // the kit models renames but has no v3 name reader
        var renamed = h.Run(() => Items.SetContainerName(chest, "Runes chest"));
        h.Step();
        Assert.True(renamed.Result);
        SkillRespec.SnapshotHook = _ => Snap(1);
        Serve(StationsNative.Ok, false, true, false, Row(StationsNative.RespecBaseChest, chest.Value, 2));
        var row = h.Run(() => SkillRespec.Price(Player)).Sources.Single();
        var name = typeof(SkillRespecSource).GetProperty("DisplayName");
        Assert.NotNull(name);
        Assert.Equal("Runes chest", name.GetValue(row));  // off-tick: no entity read here
        renamed = h.Run(() => Items.SetContainerName(chest, "Changed later"));
        h.Step();
        Assert.True(renamed.Result);
        Assert.Equal("Runes chest", name.GetValue(row));
        Assert.Equal(DisplayNameSource.Game, typeof(SkillRespecSource).GetProperty("DisplayNameSource")!.GetValue(row));
    }

    [Theory]
    [InlineData("Magic Chest", DisplayNameSource.Catalog)]
    [InlineData("", DisplayNameSource.Derived)]
    public void An_unrenamed_source_uses_the_existing_template_name_chain(string catalogName, DisplayNameSource expectedSource)
    {
        using var h = new KilnHarness();
        h.Boot();
        var template = h.Spawned.AddTemplate("Prop_Chest_Magic", TemplateKind.Prop, catalogName);
        var spawned = h.Run(() => Spawn.Entity(template, new WorldPosition(1, 0, 1)));
        h.Step();
        var chest = spawned.Result;
        SkillRespec.SnapshotHook = _ => Snap(1);
        Serve(StationsNative.Ok, false, false, true, Row(StationsNative.RespecLink, chest.Value, 2));
        var row = h.Run(() => SkillRespec.Price(Player)).Sources.Single();
        Assert.Equal(h.Run(() => Spawn.Inspect(chest))!.DisplayName, row.DisplayName);
        Assert.Equal(expectedSource, row.DisplayNameSource);
        Assert.False(string.IsNullOrWhiteSpace(row.DisplayName));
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
