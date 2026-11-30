// SPDX-License-Identifier: MIT
// The names of the mapMarkerLooks registry's entries (since 0.2.0-dev.32.2, client-looks; docs/kiln/modding/display-names.md), by their
// Kiln ids (game:marker_<the marker kind's 32-bit id in hex>): the game's text of the kind's name where it has one (its name tag in
// the client's marker registry, GameNameTags.MapMarkers; most kinds have none), else a name made from its icon's name in the game's
// data (the icon catalog's alias: "well_plant" is "Well Plant"), else null: Kiln.Api then makes one from the id ("Marker 1095684e").
// Never waits: a table or catalog not read yet answers null (the next step answers) and is asked again later. Kiln.Api starts this
// provider by reflection when an entry's name is first read (DisplayNames' provider table).
namespace Kiln;

internal static class MarkerRegistryNames
{
    /// <summary>Puts the resolver into Kiln.Api's table (Kiln.Api's DisplayNames.Entry, the first time a name is read).</summary>
    internal static void Register() => DisplayNames.RegisterEntries("mapMarkerLooks", Name);

    internal static (string Name, DisplayNameSource Source)? Name(string id)
    {
        if (DisplayNames.HexId(id, "marker_") is not { } kind) return null;
        if (DisplayNames.GameText(GameNameTags.MapMarkers.Tag(kind)) is { } text) return (text, DisplayNameSource.Game);
        var made = DisplayNames.FromDebugName(IconAlias(kind));
        return made.Length > 0 ? (made, DisplayNameSource.Derived) : null;
    }

    // the icon catalog's alias of the kind (its texture's name without "mapmarker_"), or null while it warms up or is off
    private static string? IconAlias(uint kind)
    {
        try
        {
            if (!Markers.Icons.IsReady) return null;
            foreach (var icon in Markers.Icons.All)
                if (icon.Icon.Id == kind) return icon.Alias;
        }
        catch (KilnUnavailableException)
        {
            // markers.catalog is off: no icon names
        }
        return null;
    }
}
