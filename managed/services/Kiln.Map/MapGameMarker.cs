// SPDX-License-Identifier: MIT
// The game's own map marker under the cursor (0.2.0-dev.32.12, lane ge-map-bits; Greeneye's gap row 5): kiln.map copies
// the list entry the game's map hover card names in each UI frame (feature map.hover, sigdb per build; docs/re/map.md
// "The marker under the cursor"), and MapView.GameMarker turns it into a MapGameMarker: the entry's icon, its position
// with the height the game keeps for it, its marker id and its name. Kiln's own markers are rows in the same game list:
// an entry that is one of them (the same icon at the same point as a kiln.markers.map row) is not a game marker (a click
// on one is MapClick.Marker). Read only: nothing of the game's markers is shown, hidden or changed. The same knowledge
// as GreeneyeDS's The Worst Map Mod (MIT): its MapHoveredIcon export reads the game's hovered marker's position with
// height.
namespace Kiln;

/// <summary>One of the game's own markers on the world map: the one under the game's mouse cursor in a frame
/// (<see cref="MapView.GameMarker"/>). A value: it does not follow the marker after it was read. Since
/// 0.2.0-dev.32.12.</summary>
/// <remarks>The game's markers are its own pins, points of interest, quest and hint markers, fast-travel points and the
/// rest of its map list; Kiln's markers (Kiln.Markers) are not among them (a click on one of those is
/// <see cref="MapClick.Marker"/>).</remarks>
public sealed record MapGameMarker
{
    internal MapGameMarker(MarkerIcon icon, WorldPosition position, uint markerId, uint nameTag, string displayName,
        DisplayNameSource displayNameSource)
    {
        Icon = icon;
        Position = position;
        MarkerId = markerId;
        NameTag = nameTag;
        DisplayName = displayName;
        DisplayNameSource = displayNameSource;
    }

    /// <summary>Its marker type, the same ids as <see cref="Markers.Icons"/> (<see cref="MarkerIconInfo.Icon"/>).</summary>
    public MarkerIcon Icon { get; }

    /// <summary>Where the game keeps the marker, metres, with its height (<see cref="WorldPosition.Y"/>; 0 where the game
    /// keeps none: see <see cref="Height"/>).</summary>
    public WorldPosition Position { get; }

    /// <summary>The marker's height (<see cref="Position"/>'s y) when the game keeps one, else null (the game keeps 0 for
    /// a marker without a height).</summary>
    public double? Height => Position.Y > 0 ? Position.Y : null;

    /// <summary>The game's id of the marker (a hash the game keeps with it; 0 for some). Equal ids in two reads are the
    /// same marker; it means nothing else.</summary>
    public uint MarkerId { get; }

    /// <summary>The game's text tag of the marker's name, or 0 when the entry names none.</summary>
    public uint NameTag { get; }

    /// <summary>The marker's name for players, never null or empty: the game's own text of <see cref="NameTag"/> in the
    /// game's language (<see cref="DisplayNameSource.Game"/>); else made from its icon's name
    /// (<see cref="DisplayNameSource.Derived"/>, "Well Plant"); else "Map marker".</summary>
    public string DisplayName { get; }

    /// <summary>Where <see cref="DisplayName"/> came from.</summary>
    public DisplayNameSource DisplayNameSource { get; }
}

public static partial class Map
{
    /// <summary>This game build's map hover is read here: <see cref="MapView.GameMarker"/> names the game's marker under
    /// the cursor while the map shows. False on a dedicated server, on a game build kiln.map does not know for it (feature
    /// <c>map.hover</c>), with a kiln-core older than 0.2.0-dev.32.12, and until the map's hooks are in (the first UI
    /// frame after the first use of <see cref="Map"/>). <see cref="GameMarkersUnavailableReason"/> says why. Since
    /// 0.2.0-dev.32.12.</summary>
    [AnyThread]
    public static bool GameMarkersAvailable => MapHoverMarkers.Can(out _);

    /// <summary>Why <see cref="GameMarkersAvailable"/> is false ("" when it is true). Since 0.2.0-dev.32.12.</summary>
    [AnyThread]
    public static string GameMarkersUnavailableReason => MapHoverMarkers.Can(out var why) ? "" : why;
}

/// <summary>MapView.GameMarker's steps: Kiln's own rows apart, the name.</summary>
internal static class MapHoverMarkers
{
    /// <summary>A Kiln row is the hovered entry when it has the same icon within this many metres (x and z): a Kiln marker
    /// that follows an entity can move a little between the row and the frame.</summary>
    internal const double SameRowMetres = 0.5;

    internal const string Unnamed = "Map marker";

    /// <summary>Tests: the game's text of a tag (null: DisplayNames.GameText).</summary>
    internal static Func<uint, string?>? TextOverride;

    /// <summary>Tests: the icon catalog's alias of a marker type (null: Markers.Icons).</summary>
    internal static Func<MarkerIcon, string?>? AliasOverride;

    /// <summary>The game marker of a hover, or null when the entry is one of Kiln's own rows.</summary>
    internal static MapGameMarker? From(MapHoverData h)
    {
        // encode_entry clears Kiln's marker id and loca tag. A game marker with either identity is never our row,
        // even when a mod deliberately places the same icon at the same point.
        if (h.Marker == 0 && h.NameTag == 0)
        {
            IReadOnlyList<MapMarkerRow> rows;
            try { rows = MapNative.ReadMarkers(); }
            catch (Exception) { rows = []; }
            foreach (var r in rows)
            {
                if (r.Icon != h.Type) continue;
                var dx = r.Position.X - h.X;
                var dz = r.Position.Z - h.Z;
                if (dx * dx + dz * dz <= SameRowMetres * SameRowMetres) return null;
            }
        }
        var icon = new MarkerIcon(h.Type);
        var (name, source) = NameOf(h.NameTag, icon);
        return new MapGameMarker(icon, new WorldPosition(h.X, h.Y, h.Z), h.Marker, h.NameTag, name, source);
    }

    internal static (string, DisplayNameSource) NameOf(uint tag, MarkerIcon icon)
    {
        string? text = null;
        try { text = TextOverride is { } t ? t(tag) : DisplayNames.GameText(tag); }
        catch (Exception) { }
        if (!string.IsNullOrWhiteSpace(text)) return (text.Trim(), DisplayNameSource.Game);
        var derived = DisplayNames.FromDebugName(Alias(icon));
        return (derived.Length > 0 ? derived : Unnamed, DisplayNameSource.Derived);
    }

    private static string? Alias(MarkerIcon icon)
    {
        if (AliasOverride is { } o) return o(icon);
        try
        {
            if (!Capabilities.Is("markers.catalog")) return null;
            foreach (var i in Markers.Icons.All)
                if (i.Icon == icon) return i.Alias;
        }
        catch (Exception) { }
        return null;
    }

    internal static bool Can(out string why)
    {
        if (!(MapRuntime.IsClientOverride?.Invoke() ?? (Client.Available && Client.IsClient)))
        {
            why = "the world map is a game client's";
            return false;
        }
        MapRuntime.EnsureClient();
        var s = MapNative.ReadState(out var reason);
        if (s is null)
        {
            why = reason.Length > 0 ? reason : "kiln.map is not available";
            return false;
        }
        if (s.Hover)
        {
            why = "";
            return true;
        }
        // the state's reason lists every missing part ("; " between them): map.hover's
        foreach (var part in s.Reason.Split("; ", StringSplitOptions.RemoveEmptyEntries))
            if (part.Contains("map.hover", StringComparison.Ordinal))
            {
                why = part;
                return false;
            }
        why = "the game's map markers are not read here (a kiln-core older than 0.2.0-dev.32.12, or the map's hooks are not in yet)";
        return false;
    }
}
