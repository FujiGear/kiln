// SPDX-License-Identifier: MIT
// An item's name for players, never null (since 0.2.0-dev.31.35): ItemInfo.DisplayName / DisplayNameSource (and Label),
// InventorySlot.DisplayName,
// and Kiln.Api's DisplayNames.Item (found by reflection: PlayerItem.DisplayName in Kiln.Players). The chain
// (docs/kiln/modding/display-names.md): the game's text of the item's name tag (the client's own table in the game's text
// language; English from a Kiln catalog on a server) -> the English name Kiln ships -> the name a mod's definition gives a
// new item -> a name made from the debug name. Since 0.2.0-dev.32 the chain names the item the game shows (ShownItems): a
// building tool's shape or brush is named as its tool, here and in every caller, so they all agree.
namespace Kiln;

internal static class ItemNames
{
    /// <summary>The name of a known source, or null when only a derived name is left (the caller makes it from the debug
    /// name it has). Any thread; never waits. Kiln.Api's <c>DisplayNames.Item</c> calls this by reflection. Names the item
    /// shown (<see cref="ShownItems"/>).</summary>
    internal static (string Name, DisplayNameSource Source)? Known(uint id, string? language) => Own(ShownItems.Of(id), null, language);

    /// <summary>As <see cref="Known(uint, string?)"/>, with the catalog name the caller already has (an ItemInfo's
    /// CatalogName), for the item shown.</summary>
    internal static (string Name, DisplayNameSource Source)? Known(uint id, string? catalog, string? language)
    {
        var shown = ShownItems.Of(id);
        return Own(shown, shown == id ? catalog : null, language);
    }

    // the chain for exactly this item (no swap)
    private static (string Name, DisplayNameSource Source)? Own(uint id, string? catalog, string? language)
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

    /// <summary>The full chain for an item id (the item shown), with the catalog's debug name of it when the catalog has
    /// the item.</summary>
    internal static (string Name, DisplayNameSource Source) Of(ItemId item, string? language = null) =>
        OfOwn(ShownItems.Of(item.Value), language);

    private static (string Name, DisplayNameSource Source) OfOwn(uint id, string? language)
    {
        ItemInfo? info = null;
        try
        {
            info = Items.Get(new ItemId(id));
        }
        catch (Exception e) when (e is InvalidOperationException or ArgumentException or NotSupportedException or KilnUnavailableException)
        {
            // named from its id below
        }
        return Derive(id, info?.CatalogName, info?.Name, language);
    }

    /// <summary>The full chain for an item with this debug name: never null or empty. The item shown for it is named;
    /// <paramref name="catalog"/> and <paramref name="debugName"/> are this item's, used when it is shown as itself.</summary>
    internal static (string Name, DisplayNameSource Source) Of(uint id, string? catalog, string? debugName, string? language = null)
    {
        var shown = ShownItems.Of(id);
        return shown == id ? Derive(id, catalog, debugName, language) : OfOwn(shown, language);
    }

    /// <summary>As <see cref="Of(uint, string?, string?, string?)"/> for an item whose flags the caller has (an
    /// ItemInfo's).</summary>
    internal static (string Name, DisplayNameSource Source) Of(uint id, uint flags, string? catalog, string? debugName, string? language = null)
    {
        var shown = ShownItems.ShownOf(id, flags);
        return shown == id ? Derive(id, catalog, debugName, language) : OfOwn(shown, language);
    }

    private static (string Name, DisplayNameSource Source) Derive(uint id, string? catalog, string? debugName, string? language) =>
        Own(id, catalog, language) ?? (DisplayNames.Derived(debugName, id == 0 ? null : $"item_{id:x8}"), DisplayNameSource.Derived);
}
