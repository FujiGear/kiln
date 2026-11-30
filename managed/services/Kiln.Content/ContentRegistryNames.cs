// SPDX-License-Identifier: MIT
// The names of the recipes, perks, buffs, materials and terrainMaterials registries' entries and of the perk view's (since
// 0.2.0-dev.32, lane displayname-reg; docs/kiln/modding/display-names.md), by their Kiln ids: a recipe's or a perk's debug
// name in lower case (recipe_<id> / perk_<GUID8> without one, ~<GUID8> for a later entry of a name already held), a buff's
// game:buff_<id>, a mod's perk or buff clone <mod id>:<its name without "<mod id>." in front>, a material's
// game:building_<cell id - 128> / game:terrain_<cell id>. The names are ContentDisplayNames' (ContentEntry.DisplayName and
// GameDataEntry.DisplayName), DisplayNames.Buff and VoxelMaterial.DisplayName.
// kiln.content's and kiln.gamedata's lists are the game thread's: they are read there once, when a name is first asked for
// (at once on the game's thread, else at the next service tick, by a handler that then removes itself: nothing runs per
// tick), and again at most every 30 s when an id is not in them. Until then a recipe or perk answers null (the name made from
// its id). Kiln.Content's start registers the resolvers; Kiln.Api asks Register() itself when a name is read before it.
namespace Kiln;

internal static class ContentRegistryNames
{
    /// <summary>Puts the resolvers into Kiln.Api's table (Kiln.Content's start; Kiln.Api's DisplayNames.Entry before it).</summary>
    internal static void Register()
    {
        DisplayNames.RegisterEntries("recipes", Recipe);
        DisplayNames.RegisterEntries("perks", Perk);
        DisplayNames.RegisterEntries("perk", Perk);
        DisplayNames.RegisterEntries("buffs", Buff);
        DisplayNames.RegisterEntries("materials", static id => Material(id, "building_", 128));
        DisplayNames.RegisterEntries("terrainMaterials", static id => Material(id, "terrain_", 0));
    }

    /// <summary>The lists by Kiln id: the recipes, the perks (the game's and the clones) and the buff clones.</summary>
    internal sealed record Lists(IReadOnlyDictionary<string, ContentEntry> Recipes, IReadOnlyDictionary<string, GameDataEntry> Perks,
        IReadOnlyDictionary<string, GameDataEntry> BuffClones);

    internal const long RereadMs = 30_000;

    /// <summary>Tests: what a read of the lists gives (null: kiln.content's and kiln.gamedata's).</summary>
    internal static Func<Lists?>? ReadOverride;

    /// <summary>Tests: whether this is the game's thread (null: Game.IsTickThread).</summary>
    internal static Func<bool>? TickOverride;

    /// <summary>Tests: the clock (Environment.TickCount64).</summary>
    internal static Func<long> Clock = static () => Environment.TickCount64;

    private static readonly object Gate = new();
    private static Lists? _lists;
    private static bool _read;
    private static long _readAt;
    private static IDisposable? _pending;

    internal static (string Name, DisplayNameSource Source)? Recipe(string id)
    {
        if (Find(id, static l => l.Recipes) is { } e) return ContentDisplayNames.Of(e);
        if (DisplayNames.HexId(id, "recipe_") is { } recipe && GameNames.Recipe(recipe) is { } r)
        {
            if (!r.FirstOutput.IsNone && ItemNames.Known(r.FirstOutput.Value, null) is { } output) return output;
            if (DisplayNames.GameText(r.NameTag) is { } text) return (text, DisplayNameSource.Game);
        }
        return null;
    }

    internal static (string Name, DisplayNameSource Source)? Perk(string id) =>
        Find(id, static l => l.Perks) is { } e ? ContentDisplayNames.Of(e) : null;

    internal static (string Name, DisplayNameSource Source)? Buff(string id)
    {
        if (DisplayNames.HexId(id, "buff_") is { } buff) return DisplayNames.Buff(buff);
        return id.StartsWith("game:", StringComparison.Ordinal) ? null : Find(id, static l => l.BuffClones) is { } e ? ContentDisplayNames.Of(e) : null;
    }

    internal static (string Name, DisplayNameSource Source)? Material(string id, string prefix, int offset)
    {
        if (DisplayNames.HexId(id, prefix) is not { } n || n > 255) return null;
        return Content.TryGetVoxelMaterials()?.Get((int)n + offset) is { } m ? (m.DisplayName, m.DisplayNameSource) : null;
    }

    // an entry by its Kiln id; a miss asks for a read of the lists (at most every RereadMs)
    private static T? Find<T>(string id, Func<Lists, IReadOnlyDictionary<string, T>> of) where T : class
    {
        var key = KeyOf(id);
        if (Volatile.Read(ref _lists) is { } lists && of(lists).TryGetValue(key, out var e)) return e;
        Ask();
        return Volatile.Read(ref _lists) is { } now && of(now).TryGetValue(key, out e) ? e : null;
    }

    // a mod's clone "<mod>:<name>" is kiln.gamedata's "<mod>.<name>"; a game id is as it is
    private static string KeyOf(string id)
    {
        var colon = id.IndexOf(':');
        if (colon < 0 || id.StartsWith("game:", StringComparison.Ordinal)) return id;
        return string.Concat(id.AsSpan(0, colon), ".", id.AsSpan(colon + 1)).ToLowerInvariant();
    }

    private static void Ask()
    {
        bool now;
        lock (Gate)
        {
            now = TickOverride?.Invoke() ?? Game.IsTickThread;
            if (now)
            {
                // the game's thread reads at once, also while a read waits for a service tick (none runs without a loaded mod)
                if (_pending is null && _read && Clock() - _readAt < RereadMs) return;
                _pending?.Dispose();
                _pending = null;
            }
            else
            {
                if (_pending is not null || _read && Clock() - _readAt < RereadMs) return;
                _pending = ServiceTick.Add("kiln.content registry names", static (in TickInfo _) =>
                {
                    ReadNow();
                    lock (Gate)
                    {
                        _pending?.Dispose();
                        _pending = null;
                    }
                });
            }
            _read = true;
            _readAt = Clock();
        }
        if (now) ReadNow();
    }

    /// <summary>Reads the lists (the game's thread; tests: <see cref="ReadOverride"/>).</summary>
    internal static void ReadNow()
    {
        Lists? lists = null;
        try
        {
            lists = ReadOverride is { } o ? o() : Read();
        }
        catch (Exception e) when (e is InvalidOperationException or ArgumentException or KilnUnavailableException or NotSupportedException)
        {
            Backend.Current.Log(0, LogLevel.Debug, $"kiln.content: the registry names' lists were not read: {e.Message}");
        }
        if (lists is not null) Volatile.Write(ref _lists, lists);
    }

    private static Lists? Read()
    {
        if (!Content.Ready) return null;
        var recipes = new List<(string Name, uint Id, Guid Guid, ContentEntry Entry)>();
        for (int i = 0, n = Content.Recipes.Count; i < n; i++)
        {
            var e = Content.Recipes[i];
            recipes.Add((e.Name, e.Id, e.Guid, e));
        }
        var perks = new List<(string Name, uint Id, Guid Guid, GameDataEntry Entry)>();
        var clones = new Dictionary<string, GameDataEntry>(StringComparer.Ordinal);
        if (Content.GameDataAvailable)
        {
            for (int i = 0, n = Content.Perks.Count; i < n; i++)
            {
                var e = Content.Perks[i];
                if (e.IsClone) clones.TryAdd(e.Name.ToLowerInvariant(), e);
                else perks.Add((e.Name, e.Id, e.Guid, e));
            }
            var buffs = new Dictionary<string, GameDataEntry>(StringComparer.Ordinal);
            for (int i = 0, n = Content.Buffs.Count; i < n; i++)
                if (Content.Buffs[i] is { IsClone: true } b) buffs.TryAdd(b.Name.ToLowerInvariant(), b);
            var perkIds = Index(perks, static (_, g) => $"perk_{g.ToString("N")[..8]}");
            foreach (var (k, v) in clones) perkIds.TryAdd(k, v);
            return new Lists(Index(recipes, static (id, _) => $"recipe_{id:x8}"), perkIds, buffs);
        }
        return new Lists(Index(recipes, static (id, _) => $"recipe_{id:x8}"), new Dictionary<string, GameDataEntry>(), new Dictionary<string, GameDataEntry>());
    }

    /// <summary>A registry's ids of a list (pure; host-tested): the debug name in lower case, <paramref name="unnamed"/>
    /// without one; of entries sharing a name the first keeps it, and each of them also has its GUID-suffixed id.</summary>
    internal static Dictionary<string, T> Index<T>(IReadOnlyList<(string Name, uint Id, Guid Guid, T Entry)> list, Func<uint, Guid, string> unnamed)
    {
        var ids = new Dictionary<string, T>(list.Count, StringComparer.Ordinal);
        var shared = new HashSet<string>(StringComparer.Ordinal);
        string Plain((string Name, uint Id, Guid Guid, T Entry) x) => "game:" + (x.Name.Length > 0 ? DisplayNames.StableName(x.Name) : unnamed(x.Id, x.Guid));
        foreach (var x in list)
            if (!ids.TryAdd(Plain(x), x.Entry)) shared.Add(Plain(x));
        foreach (var x in list)
            if (x.Name.Length > 0 && x.Guid != Guid.Empty && shared.Contains(Plain(x)))
                ids.TryAdd($"{Plain(x)}~{x.Guid.ToString("N")[..8]}", x.Entry);
        return ids;
    }

    /// <summary>Tests: forget the lists.</summary>
    internal static void ResetForTests()
    {
        lock (Gate)
        {
            _lists = null;
            _read = false;
            _readAt = 0;
            _pending?.Dispose();
            _pending = null;
        }
        ReadOverride = null;
        TickOverride = null;
        Clock = static () => Environment.TickCount64;
    }
}
