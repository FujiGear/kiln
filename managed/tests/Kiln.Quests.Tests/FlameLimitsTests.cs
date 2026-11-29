// SPDX-License-Identifier: MIT
// What the game derives from a flame level (WorldProgress.LimitsAt): the balance registry's per-level lists and fog rule as
// Kiln's one reader asks them (dev.32 G3), the game data's view of the balancing table before the registry's values are
// prepared. Numbers here are invented.
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.QuestTests;

[Collection("Flame service")]
public sealed class FlameLimitsTests
{
    // the balance registry's fields (and the game data's advanced view of the balancing table) as Kiln's one reader asks them
    private static RegistryReadsFake Registry(int max = 20, int fogBase = 100, int fogPer = 10, string view = FlameLimitsReader.Registry,
        string entry = FlameLimitsReader.Entry, RegistryReadsFake? into = null)
    {
        var f = into ?? new RegistryReadsFake();
        var stable = view == FlameLimitsReader.Registry;
        f.Value(view, entry, "flameLevelMax", max)
            .Value(view, entry, stable ? "fogResistance.base" : "playerBaseFogResistance", fogBase)
            .Value(view, entry, stable ? "fogResistance.perFlameLevel" : "playerFogResistancePerFlameLevel", fogPer)
            .Value(view, entry, "altarsPerFlameLevel", new JsonArray(Enumerable.Range(0, max + 1).Select(i => (JsonNode?)(i + 1)).ToArray()))
            .Value(view, entry, "waterSourcesPerFlameLevel", new JsonArray(Enumerable.Range(0, max + 1).Select(i => (JsonNode?)(i * 2)).ToArray()));
        return f;
    }

    private static void With(RegistryReadsFake? f, Action test)
    {
        RegistryReads.Override = f;
        FlameLimitsReader.Reset();
        try
        {
            test();
        }
        finally
        {
            RegistryReads.Override = null;
            FlameLimitsReader.Reset();
        }
    }

    [Fact]
    public void The_registry_gives_the_limits_of_each_level()
    {
        With(Registry(), () =>
        {
            var t = FlameLimitsReader.FromRegistry(out var preparing);
            Assert.False(preparing);
            Assert.NotNull(t);
            Assert.Equal(20, t!.Max);
            var l = FlameLimitsReader.Of(t, 7, 11)!;
            Assert.Equal(new FlameLimits(7, 8, 14, 170, 11, false), l);
            Assert.Equal(true, FlameLimitsReader.Of(t, 11, 11)!.FogRemoved);
            Assert.Equal(true, FlameLimitsReader.Of(t, 20, 11)!.FogRemoved);
            Assert.Null(FlameLimitsReader.Of(t, 21, 11));   // above the maximum
            Assert.Null(FlameLimitsReader.Of(t, -1, 11));
            var unknown = FlameLimitsReader.Of(t, 3, null)!;
            Assert.Null(unknown.FogRemovalLevel);
            Assert.Null(unknown.FogRemoved);
            Assert.Equal(new FlameLimits(4, 5, 8, 140, null, null), FlameLimitsReader.At(4));  // no kiln.settings here
        });
    }

    [Fact]
    public void A_registry_edit_is_what_LimitsAt_reads_and_a_new_generation_is_read_again()
    {
        var f = Registry();
        With(f, () =>
        {
            Assert.Equal(8, FlameLimitsReader.At(7)!.Altars);
            // a mod's balance edit (altarsPerFlameLevel[7] = 40): the registry's resolved value, at the next generation
            f.Value("balance", "game:balance", "altarsPerFlameLevel", new JsonArray(Enumerable.Range(0, 21).Select(i => (JsonNode?)(i == 7 ? 40 : i + 1)).ToArray()));
            Assert.Equal(8, FlameLimitsReader.At(7)!.Altars);   // the same generation: the table read before
            f.Generation = 2;
            Assert.Equal(40, FlameLimitsReader.At(7)!.Altars);
            Assert.Equal(9, FlameLimitsReader.At(8)!.Altars);
        });
    }

    [Fact]
    public void Before_the_registry_values_are_prepared_the_game_data_view_answers()
    {
        // the registry refuses (its values are not prepared, on the tick thread): the advanced view of the balancing table
        var f = new RegistryReadsFake().Refuse("balance", "game:balance", "flameLevelMax", RegistryReads.Unavailable, "preparing");
        Registry(max: 10, fogBase: 50, view: FlameLimitsReader.View, entry: "game:balancingtable_82706b40", into: f).Entries(FlameLimitsReader.View, "game:balancingtable_82706b40");
        With(f, () =>
        {
            Assert.Null(FlameLimitsReader.FromRegistry(out var preparing));
            Assert.True(preparing);
            Assert.Equal(new FlameLimits(3, 4, 6, 80, null, null), FlameLimitsReader.At(3));
            Assert.Null(FlameLimitsReader.At(11));
            // once prepared, the registry's values (the same generation is read again: the view's table was not final)
            Registry(max: 10, fogBase: 60, into: f);
            Assert.Equal(90, FlameLimitsReader.At(3)!.FogResistance);
        });
    }

    [Fact]
    public void While_the_registry_values_are_prepared_the_view_is_read_once_per_generation()
    {
        // a mod's loop over the levels (More Flame Altars asks LimitsAt for every level) while the registry's values are being
        // prepared: the view's table of this generation is read once, not at every call (each read is a select and five members)
        var f = new RegistryReadsFake().Refuse("balance", "game:balance", "flameLevelMax", RegistryReads.Unavailable, "preparing");
        Registry(max: 10, view: FlameLimitsReader.View, entry: "game:balancingtable_82706b40", into: f).Entries(FlameLimitsReader.View, "game:balancingtable_82706b40");
        With(f, () =>
        {
            for (var level = 0; level <= 10; level++) Assert.Equal(level + 1, FlameLimitsReader.At(level)!.Altars);
            Assert.Equal(1, f.Selects);
            f.Generation = 2;  // another generation: read again
            Assert.Equal(4, FlameLimitsReader.At(3)!.Altars);
            Assert.Equal(2, f.Selects);
            // the registry's values once prepared, as before
            Registry(max: 10, fogBase: 60, into: f);
            Assert.Equal(90, FlameLimitsReader.At(3)!.FogResistance);
        });
    }

    [Fact]
    public void Values_that_do_not_look_like_the_games_read_as_null()
    {
        static JsonArray L(int n) => new(Enumerable.Range(0, n).Select(i => (JsonNode?)i).ToArray());
        Assert.NotNull(FlameLimitsReader.Of(20, 100, 10, L(21), L(21)));
        Assert.Null(FlameLimitsReader.Of(20, 100, 10, L(5), L(21)));        // a list shorter than the levels
        Assert.Null(FlameLimitsReader.Of(20, 100, 10, L(21), L(40)));
        Assert.Null(FlameLimitsReader.Of(0, 100, 10, L(1), L(1)));          // no maximum
        Assert.Null(FlameLimitsReader.Of(300, 100, 10, L(301), L(301)));
        Assert.Null(FlameLimitsReader.Of(20, 100, 10, new JsonArray(Enumerable.Range(0, 21).Select(i => (JsonNode?)(i * 20)).ToArray()), L(21)));  // above 255
        Assert.Null(FlameLimitsReader.Of(null, 100, 10, L(21), L(21)));
        Assert.Null(FlameLimitsReader.Of(20, "x", 10, L(21), L(21)));
        // neither the registry nor the view: null, never a guess
        With(new RegistryReadsFake(), () => Assert.Null(FlameLimitsReader.At(3)));
        With(null, () => Assert.Null(FlameLimitsReader.At(3)));
    }

    [Fact]
    public void The_flame_records_print_what_they_know()
    {
        var f = new FlameStatus(3, 1, 3, 0, new EntityId(7)) { Stored = 3, Max = 20, SystemLevel = 3 };
        Assert.Equal("flame level 3, 1 altar(s) (highest level 3), 0 water source(s)", f.ToString());
        Assert.Equal(20, f.Max);
        var limits = new FlameLimits(4, 8, 5, 480, 11, false);
        Assert.Equal("flame level 4: 8 altar(s), 5 water source(s), fog resistance 480, fog removal from level 11 (no)", limits.ToString());
        var ok = new FlameChange(9, true, "ok", 4, 3, 4, 20, false, true, true, 1, "");
        Assert.Equal("flame level 3 -> 4, mirrored after 1 step(s)", ok.ToString());
        Assert.Contains("refused: kiln.knowledge is not loaded", FlameChange.Failed(4, "unavailable", "kiln.knowledge is not loaded").ToString());
        var clamped = new FlameChange(9, true, "ok", 30, 3, 20, 20, true, true, true, 1, "the game's formula limited 30 to 20 (maximum 20)");
        Assert.True(clamped.Clamped);
    }

    [Fact]
    public async Task SetFlameLevel_checks_its_arguments_and_reports_a_server_without_the_service()
    {
        Assert.Throws<ArgumentOutOfRangeException>(() => { _ = WorldProgress.SetFlameLevel(0); });
        Assert.Throws<ArgumentOutOfRangeException>(() => { _ = WorldProgress.SetFlameLevel(256); });
        var r = await WorldProgress.SetFlameLevel(5);   // no game here: kiln.knowledge is not loaded, so no change is made
        Assert.False(r.Ok);
        Assert.Equal("unavailable", r.Status);
        Assert.Equal(5, r.Requested);
        Assert.NotEmpty(r.Reason);
    }
}
