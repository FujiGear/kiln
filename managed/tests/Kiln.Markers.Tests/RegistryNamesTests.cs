// SPDX-License-Identifier: MIT
// 0.2.0-dev.32.2 (client-looks): the names of the mapMarkerLooks registry's entries (Kiln.MarkerRegistryNames, started by Kiln.Api's
// provider table): the game's text of the marker kind's name, else a name made from its icon's name in the game's data (the icon
// catalog's alias), else one made from the id; never empty. On a fake catalog and fake name tags (no game data).
using Kiln;
using Xunit;

namespace MarkersTests;

public sealed class RegistryNamesTests : MarkersFixture, IDisposable
{
    private static readonly FakeCatalog.Row Altar = new(0x1095684e, "mapmarker_Flame_Altar", "flame_altar", true);
    private static readonly FakeCatalog.Row Well = new(0xffe5e444, "mapmarker_Well_Plant", "well_plant", false);

    public RegistryNamesTests()
    {
        FakeCatalog.Install();
        Markers.Icons.Forget();
        DisplayNames.ResetForTests();
        DisplayNames.EnglishOverride = tag => tag == 0x4a11u ? "Flame Shrine" : null;
        GameNameTags.MapMarkers.UseForTests(new Dictionary<uint, uint> { [0x1095684eu] = 0x4a11u });
    }

    void IDisposable.Dispose()
    {
        DisplayNames.ResetForTests();
        GameNameTags.MapMarkers.ResetForTests();
        Dispose();
    }

    [Fact]
    public void The_game_s_text_else_the_icon_s_name_else_one_made_from_the_id()
    {
        FakeCatalog.Ready(Altar, Well);
        Assert.Equal(("Flame Shrine", DisplayNameSource.Game), DisplayNames.Entry("mapMarkerLooks", "game:marker_1095684e"));
        Assert.Equal(("Well Plant", DisplayNameSource.Derived), DisplayNames.Entry("mapMarkerLooks", "game:marker_ffe5e444"));
        Assert.Equal(("Marker 0000002a", DisplayNameSource.Derived), DisplayNames.Entry("mapMarkerLooks", "game:marker_0000002a"));
    }

    [Fact]
    public void Without_the_catalog_a_kind_without_text_is_named_from_its_id()
    {
        // warming up (no catalog yet): the icon's name is not known, the id's is; nothing waits, nothing is empty
        Assert.Equal(("Marker ffe5e444", DisplayNameSource.Derived), DisplayNames.Entry("mapMarkerLooks", "game:marker_ffe5e444"));
        Assert.Equal(("Flame Shrine", DisplayNameSource.Game), DisplayNames.Entry("mapMarkerLooks", "game:marker_1095684e"));
        Assert.Equal(("Unnamed", DisplayNameSource.Derived), DisplayNames.Entry("mapMarkerLooks", ""));
    }
}
