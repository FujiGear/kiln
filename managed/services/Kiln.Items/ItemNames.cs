// SPDX-License-Identifier: MIT
// An item's name for players, never null (since 0.2.0-dev.31.35): ItemInfo.DisplayName / DisplayNameSource (and Label),
// InventorySlot.DisplayName,
// and Kiln.Api's DisplayNames.Item (found by reflection: PlayerItem.DisplayName in Kiln.Players). The chain
// (docs/kiln/modding/display-names.md): the game's text of the item's name tag (the client's own table in the game's text
// language; English from a Kiln catalog on a server) -> the English name Kiln ships -> the name a mod's definition gives a
// new item -> a name made from the debug name.
namespace Kiln;

internal static class ItemNames
{
    /// <summary>The name of a known source, or null when only a derived name is left (the caller makes it from the debug
    /// name it has). Any thread; never waits. Kiln.Api's <c>DisplayNames.Item</c> calls this by reflection.</summary>
    internal static (string Name, DisplayNameSource Source)? Known(uint id, string? language) => Known(id, null, language);

    /// <summary>As <see cref="Known(uint, string?)"/>, with the catalog name the caller already has (an ItemInfo's
    /// CatalogName).</summary>
    internal static (string Name, DisplayNameSource Source)? Known(uint id, string? catalog, string? language)
    {
        if (id == 0) return null;
        string? game = null, mod = null;
        try
        {
            var item = new ItemId(id);
            if (GameItemTexts.Of(item) is { } tags) game = DisplayNames.GameText(tags.Name, language);
            catalog ??= ItemCatalog.ShippedName(id);
            // a game item never asks kiln.content (its listing is read again on a miss); a new item is no game item
            if (game is null && catalog is null && GameNames.ItemGuid(item) is null)
                mod = DefinedNames.Of(id, GameTextStore.Resolve(language));
        }
        catch (Exception e) when (e is InvalidOperationException or ArgumentException or NotSupportedException or KilnUnavailableException)
        {
            // what is known so far
        }
        var (name, source) = DisplayNames.Pick(game, catalog, mod, null, "");
        return source == DisplayNameSource.Derived ? null : (name, source);
    }

    /// <summary>The full chain for an item id, with the catalog's debug name of it when the catalog has the item.</summary>
    internal static (string Name, DisplayNameSource Source) Of(ItemId item, string? language = null)
    {
        ItemInfo? info = null;
        try
        {
            info = Items.Get(item);
        }
        catch (Exception e) when (e is InvalidOperationException or ArgumentException or NotSupportedException or KilnUnavailableException)
        {
            // named from its id below
        }
        return Of(item.Value, info?.CatalogName, info?.Name, language);
    }

    /// <summary>The full chain for an item with this debug name: never null or empty.</summary>
    internal static (string Name, DisplayNameSource Source) Of(uint id, string? catalog, string? debugName, string? language = null) =>
        Known(id, catalog, language) ?? (DisplayNames.Derived(debugName, id == 0 ? null : $"item_{id:x8}"), DisplayNameSource.Derived);
}
