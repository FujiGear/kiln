// SPDX-License-Identifier: MIT
// The names of the items, loot and stations registries' entries and of the itemInfo view's (since 0.2.0-dev.32, lane
// displayname-reg; docs/kiln/modding/display-names.md): a Kiln id is the item's debug name in lower case (game:item_<id>
// without one, game:<name>~<first 8 hex digits of the GUID> for a later item of a name already held), a station's the id of
// the item that builds it (game:station_<id> without one), and the name is ItemNames' chain (the game's text, Kiln's
// shipped name, the mod's name, one made from the debug name) of the item the game shows (since lane items-shownas: a building
// tool's shape is named as its tool, as ItemInfo.DisplayName and InventorySlot.DisplayName name it). Kiln.Items' start registers them (ItemsStartup); Kiln.Api asks
// Register() itself when a name is read before that start. Any thread; never waits: the index is made once per item list.
namespace Kiln;

internal static class ItemRegistryNames
{
    /// <summary>Puts the resolvers into Kiln.Api's table (Kiln.Items' start; Kiln.Api's DisplayNames.Entry before it).</summary>
    internal static void Register()
    {
        DisplayNames.RegisterEntries("items", Item);
        DisplayNames.RegisterEntries("loot", Item);
        DisplayNames.RegisterEntries("itemInfo", Item);
        DisplayNames.RegisterEntries("stations", Station);
    }

    /// <summary>Tests: the world's item list (null: Items.All).</summary>
    internal static Func<IReadOnlyList<ItemInfo>>? ListOverride;

    private static readonly object Gate = new();
    private static (IReadOnlyList<ItemInfo> List, Dictionary<string, uint> Ids, Dictionary<uint, ItemInfo> ById)? _world;
    private static Dictionary<string, uint>? _shipped;

    /// <summary>An item's (or its loot entry's) name by its Kiln id, or null when no item has the id.</summary>
    internal static (string Name, DisplayNameSource Source)? Item(string id)
    {
        if (IdOf(id) is not { } item) return null;
        ItemInfo? info = null;
        try
        {
            info = Items.Get(new ItemId(item));
        }
        catch (Exception e) when (e is InvalidOperationException or ArgumentException or NotSupportedException or KilnUnavailableException)
        {
            // the shipped catalog's debug name below
        }
        info ??= WorldInfo(item);
        // the item the game shows (a building tool's shape: its tool), by the flags of the list's entry when it has one
        return info is { } i ? ItemNames.Of(item, i.Flags, i.CatalogName, i.Name) : ItemNames.Of(item, null, ShippedDebug(item));
    }

    // the world's list's entry of an item (the list IdOf indexed)
    private static ItemInfo? WorldInfo(uint item)
    {
        lock (Gate)
            return _world is { } w && w.ById.TryGetValue(item, out var info) ? info : null;
    }

    /// <summary>A station's name: the name of the item that builds it, else (game:station_&lt;id&gt;) the game's text of its
    /// workshop's name or its workshop item's name; null when neither is known.</summary>
    internal static (string Name, DisplayNameSource Source)? Station(string id)
    {
        if (DisplayNames.HexId(id, "station_") is { } workshop)
        {
            if (GameNames.Workshop(workshop) is not { } w) return null;
            if (DisplayNames.GameText(w.NameTag) is { } text) return (text, DisplayNameSource.Game);
            return w.Item.IsNone ? null : ItemNames.Known(w.Item.Value, null);
        }
        return Item(id);
    }

    /// <summary>The item id of a Kiln id of the items registry: the world's item list first (the registry's own rule), then
    /// the catalog Kiln ships (a game client without a world's list); null when neither has it.</summary>
    internal static uint? IdOf(string id)
    {
        if (DisplayNames.HexId(id, "item_") is { } hex) return hex;
        IReadOnlyList<ItemInfo> list;
        try
        {
            list = ListOverride?.Invoke() ?? Items.All;
        }
        catch (Exception e) when (e is InvalidOperationException or ArgumentException or NotSupportedException or KilnUnavailableException)
        {
            list = [];
        }
        Dictionary<string, uint> world;
        lock (Gate)
        {
            if (_world is not { } w || !ReferenceEquals(w.List, list)) _world = w = (list, Index(list), ById(list));
            world = w.Ids;
        }
        if (world.TryGetValue(id, out var item)) return item;
        if (Volatile.Read(ref _shipped) is not { } shipped)
            Volatile.Write(ref _shipped, shipped = Index(ItemCatalog.ShippedDebugNames().Select(static s => (s.Id, s.Debug, Guid.Empty))));
        return shipped.TryGetValue(id, out item) ? item : null;
    }

    private static string? ShippedDebug(uint item)
    {
        foreach (var (id, debug) in ItemCatalog.ShippedDebugNames())
            if (id == item) return debug;
        return null;
    }

    private static Dictionary<uint, ItemInfo> ById(IReadOnlyList<ItemInfo> list)
    {
        var d = new Dictionary<uint, ItemInfo>(list.Count);
        foreach (var i in list) d.TryAdd(i.Id.Value, i);
        return d;
    }

    /// <summary>The items registry's ids of a list (pure; host-tested): the debug name in lower case, item_&lt;id&gt;
    /// without one; of items sharing a name the first keeps it, and each of them also has its GUID-suffixed id.</summary>
    internal static Dictionary<string, uint> Index(IReadOnlyList<ItemInfo> list) => Index(list.Select(static i => (i.Id.Value, i.Name, i.Guid)));

    private static Dictionary<string, uint> Index(IEnumerable<(uint Id, string Name, Guid Guid)> items)
    {
        var ids = new Dictionary<string, uint>(StringComparer.Ordinal);
        var shared = new HashSet<string>(StringComparer.Ordinal);
        var all = items.ToList();
        foreach (var (item, name, _) in all)
        {
            if (item == 0) continue;
            var key = name.Length > 0 ? "game:" + DisplayNames.StableName(name) : $"game:item_{item:x8}";
            if (!ids.TryAdd(key, item)) shared.Add(key);
        }
        foreach (var (item, name, guid) in all)
            if (item != 0 && name.Length > 0 && guid != Guid.Empty && shared.Contains("game:" + DisplayNames.StableName(name)))
                ids.TryAdd($"game:{DisplayNames.StableName(name)}~{guid.ToString("N")[..8]}", item);
        return ids;
    }

    /// <summary>Tests: forget the indexes.</summary>
    internal static void ResetForTests()
    {
        lock (Gate) _world = null;
        Volatile.Write(ref _shipped, null);
        ListOverride = null;
    }
}
