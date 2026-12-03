// SPDX-License-Identifier: MIT
// MapView.GameMarker and Map.GameMarkersAvailable (0.2.0-dev.32.12, lane ge-map-bits): the game's own map entry under the
// cursor (kiln.map's hover copy, faked as MapViewData.Hover) as a MapGameMarker: position with height, icon, marker id,
// the name (the game's text, else the icon's alias, else "Map marker"; never null); Kiln's own rows (kiln.markers.map) are
// not game markers; availability and its reason from kiln.map v2's state (KILN_MAP_STATE_HOVER).
using Kiln;
using Xunit;

namespace MapTests;

public sealed class MapGameMarkerTests : MapTestBase, IDisposable
{
    private MapStateData? _state;

    public MapGameMarkerTests()
    {
        MapHoverMarkers.TextOverride = tag => tag == 0x7155 ? "  Ancient Spire  " : null;
        MapHoverMarkers.AliasOverride = icon => icon.Id == 0x5a1c0de1 ? "well_plant" : null;
        MapNative.StateOverride = () => _state;
    }

    void IDisposable.Dispose()
    {
        MapHoverMarkers.TextOverride = null;
        MapHoverMarkers.AliasOverride = null;
        MapNative.StateOverride = null;
        base.Dispose();
    }

    private static MapViewData Hovered(double x = 3215.5, double y = 87.25, double z = 2051.75, uint type = 0x5a1c0de1,
        uint marker = 0xfeedbeef, uint tag = 0x7155) =>
        Data(MapNative.FlagOpen | MapNative.FlagClip | MapNative.FlagPixels | MapNative.FlagCursor | MapNative.FlagHover) with
        {
            Hover = new MapHoverData(x, y, z, type, marker, tag),
        };

    [Fact]
    public void TheGameMarkerUnderTheCursor()
    {
        var m = ViewOf(Hovered()).GameMarker;
        Assert.NotNull(m);
        Assert.Equal(new WorldPosition(3215.5, 87.25, 2051.75), m.Position);
        Assert.Equal(87.25, m.Height);
        Assert.Equal(new MarkerIcon(0x5a1c0de1), m.Icon);
        Assert.Equal(0xfeedbeefu, m.MarkerId);
        Assert.Equal(0x7155u, m.NameTag);
        Assert.Equal("Ancient Spire", m.DisplayName);
        Assert.Equal(DisplayNameSource.Game, m.DisplayNameSource);
        Assert.Equal(m, ViewOf(Hovered()).GameMarker);  // a value
    }

    [Fact]
    public void NoHoverNoGameMarker()
    {
        Assert.Null(ViewOf(Data()).GameMarker);
        Assert.Null(ViewOf(Data() with { Hover = null }).GameMarker);
    }

    [Fact]
    public void WithoutAHeightTheHeightIsNull()
    {
        var m = ViewOf(Hovered(y: 0)).GameMarker!;
        Assert.Null(m.Height);
        Assert.Equal(0, m.Position.Y);
    }

    [Fact]
    public void TheNameFallsBackToTheIconThenToMapMarker()
    {
        var m = ViewOf(Hovered(tag: 0)).GameMarker!;
        Assert.Equal("Well Plant", m.DisplayName);
        Assert.Equal(DisplayNameSource.Derived, m.DisplayNameSource);
        m = ViewOf(Hovered(tag: 0x1234, type: 99)).GameMarker!;
        Assert.Equal("Map marker", m.DisplayName);
        Assert.Equal(DisplayNameSource.Derived, m.DisplayNameSource);
        MapHoverMarkers.TextOverride = _ => throw new InvalidOperationException("no table");
        Assert.Equal("Well Plant", ViewOf(Hovered()).GameMarker!.DisplayName);
    }

    [Fact]
    public void AKilnMarkerIsNotAGameMarker()
    {
        // kiln.markers.map's row of the same icon at the same point: the game's entry is Kiln's own row
        Markers.Add(new MapMarkerRow(MarkerSource.Local, 0x5a1c0de1, new WorldPosition(3215.6, 87, 2051.5), "modA", "spire"));
        Assert.Null(ViewOf(Hovered(marker: 0, tag: 0)).GameMarker);
        // another icon, or another point: the game's
        Markers[0] = Markers[0] with { Icon = 7 };
        Assert.NotNull(ViewOf(Hovered(marker: 0, tag: 0)).GameMarker);
        Markers[0] = new MapMarkerRow(MarkerSource.Local, 0x5a1c0de1, new WorldPosition(3220, 87, 2051.75), "modA", "spire");
        Assert.NotNull(ViewOf(Hovered(marker: 0, tag: 0)).GameMarker);
    }

    [Theory]
    [InlineData(0xfeedbeefu, 0u)]
    [InlineData(0u, 0x7155u)]
    public void AGameMarkerIdentityIsNotKilnsAnonymousRowEvenAtTheSamePoint(uint marker, uint tag)
    {
        Markers.Add(new MapMarkerRow(MarkerSource.Local, 0x5a1c0de1, new WorldPosition(3215.5, 87.25, 2051.75), "modA", "spire"));
        Assert.NotNull(ViewOf(Hovered(marker: marker, tag: tag)).GameMarker);
    }

    [Fact]
    public void TheHalfMetreDedupeIsARadiusNotASquare()
    {
        Markers.Add(new MapMarkerRow(MarkerSource.Local, 0x5a1c0de1, new WorldPosition(3215.9, 87.25, 2052.15), "modA", "spire"));
        Assert.NotNull(ViewOf(Hovered(marker: 0, tag: 0)).GameMarker);
    }

    [Fact]
    public void ARightClickCarriesTheViewWithTheGameMarker()
    {
        ViewData = Hovered();
        Assert.NotNull(Map.View?.GameMarker);
        Assert.Equal("Ancient Spire", Map.View!.GameMarker!.DisplayName);
    }

    [Fact]
    public void AvailabilityAndItsReason()
    {
        MapRuntime.IsClientOverride = () => false;
        Assert.False(Map.GameMarkersAvailable);
        Assert.Equal("the world map is a game client's", Map.GameMarkersUnavailableReason);

        MapRuntime.IsClientOverride = () => true;
        _state = null;
        Assert.False(Map.GameMarkersAvailable);
        Assert.NotEqual("", Map.GameMarkersUnavailableReason);

        _state = new MapStateData(MapNative.StateOpen | MapNative.StateHover, 41, 3, 12, 1, 1, 0x1e, 0, "");
        Assert.True(Map.GameMarkersAvailable);
        Assert.Equal("", Map.GameMarkersUnavailableReason);

        _state = new MapStateData(MapNative.StateOpen, 41, 3, 12, 1, 1, 0x1e, 0,
            "map.zoom is off; map.hover is measured on game builds 26430625, 27054636, 27063612 only");
        Assert.False(Map.GameMarkersAvailable);
        Assert.Equal("map.hover is measured on game builds 26430625, 27054636, 27063612 only", Map.GameMarkersUnavailableReason);

        // a kiln-core of 0.2.0-dev.32.11: no hover flag and no word of it
        _state = new MapStateData(MapNative.StateOpen, 41, 3, 12, 1, 1, 0x1e, 0, "");
        Assert.False(Map.GameMarkersAvailable);
        Assert.Contains("older than 0.2.0-dev.32.12", Map.GameMarkersUnavailableReason);
    }
}
