// SPDX-License-Identifier: MIT
// The map menu's registrations and the menu built for one click (MapMenu's internals). Pure apart from calling the mods'
// providers and callbacks (as their mod, guarded): Kiln.Map.Tests builds menus here without a game.
namespace Kiln;

/// <summary>One built menu row: a group heading or an entry (with its submenu). <paramref name="Offer"/>: the server's offer
/// the row shows (MapActions.Offer, 0.2.0-dev.32.17), its top-level row and every row of its submenu.</summary>
internal sealed record MapMenuItem(string Label, bool Enabled, string? Reason, MapMenuEntry? Entry, ModContext? Owner,
    string ModId, IReadOnlyList<MapMenuItem> Children, bool IsHeading = false, MapOfferKey? Offer = null);

internal static class MapMenuModel
{
    internal const int FaultLimit = 5, MaxLabel = 128, MaxDepth = 3;

    internal sealed class Registration
    {
        public required ModContext? Owner;
        public required string ModId;
        public required string ModName;
        public required MapScope Scope;
        public MapMenuEntry? Entry;
        public Func<MapClick, IEnumerable<MapMenuEntry>?>? Provider;
        /// <summary>A server's offer (0.2.0-dev.32.17): its row, built when it came (no mod code runs for it here), its
        /// heading and its order. Kiln's, not the mod's: none of MapMenu's per-mod counts apply to it.</summary>
        public MapMenuItem? Offered;
        public string? OfferGroup;
        public int OfferOrder;
        public long Seq;
        public int Faults;
        public volatile bool Live = true;
    }

    private static readonly object Lock = new();
    private static Registration[] _all = [];
    private static long _seq;
    private static readonly HashSet<ModContext> Watched = new(ReferenceEqualityComparer.Instance);

    /// <summary>Tests: the caller's mod when there is no ModContext (null = ModContext.CurrentMod).</summary>
    internal static (string Id, string Name)? TestCaller;

    internal static IReadOnlyList<Registration> All
    {
        get
        {
            lock (Lock) return _all;
        }
    }

    internal static (ModContext? Mod, string Id, string Name) Caller(string api, string type = "MapMenu")
    {
        if (TestCaller is { } t) return (null, t.Id, t.Name);
        var mod = ModContext.CurrentMod ?? throw new InvalidOperationException($"{type}.{api} must be called from a mod's code");
        if (!mod.Alive) throw new InvalidOperationException($"{type}.{api}: the mod {mod.Info.Id} is unloading");
        return (mod, mod.Info.Id, string.IsNullOrWhiteSpace(mod.Info.Name) ? mod.Info.Id : mod.Info.Name);
    }

    internal static void Validate(MapMenuEntry e, string param, int depth)
    {
        ArgumentNullException.ThrowIfNull(e.Label, param + ".Label");
        if (e.Label.Length is 0 or > MaxLabel && e.LabelKey is null)
            throw new ArgumentException($"a map menu label is 1 to {MaxLabel} characters ('{Clip(e.Label)}')", param);
        if (e.Argument is { } a && System.Text.Encoding.UTF8.GetByteCount(a) > MapActions.MaxArgumentBytes)
            throw new ArgumentException($"a map action's argument is at most {MapActions.MaxArgumentBytes} UTF-8 bytes", param);
        if (e.Action is { } id) MapActions.ValidateId(id, param + ".Action");
        if (e.Children is { Count: > 0 } kids)
        {
            if (depth >= MaxDepth) throw new ArgumentException($"map menu submenus are at most {MaxDepth} levels deep", param);
            foreach (var k in kids)
            {
                ArgumentNullException.ThrowIfNull(k, param + ".Children");
                Validate(k, param, depth + 1);
            }
        }
    }

    internal static MapMenuRegistration Add((ModContext? Mod, string Id, string Name) who, MapMenuEntry? entry,
        Func<MapClick, IEnumerable<MapMenuEntry>?>? provider, MapScope scope)
    {
        var r = new Registration
        {
            Owner = who.Mod, ModId = who.Id, ModName = who.Name, Scope = scope, Entry = entry, Provider = provider,
        };
        lock (Lock)
        {
            if (_all.Count(x => x.ModId == who.Id) >= MapMenu.MaxRegistrationsPerMod)
                return new MapMenuRegistration(false, $"Full: {who.Id} holds {MapMenu.MaxRegistrationsPerMod} map menu registrations");
            r.Seq = ++_seq;
            _all = [.. _all, r];
        }
        if (who.Mod is { } mod)
        {
            bool watch;
            lock (Lock) watch = Watched.Add(mod);
            if (watch) mod.Retiring += () => RemoveOwnedBy(mod);
            if (!mod.Alive) RemoveOwnedBy(mod);
        }
        MapRuntime.EnsureClient();
        return new MapMenuRegistration(true, null) { Entry = r };
    }

    /// <summary>The server's offers (MapOfferClient): <paramref name="replace"/> go, <paramref name="add"/> come, in one
    /// swap (a menu built meanwhile sees the old set or the new one). Kiln's own registrations: no per-mod count.</summary>
    internal static void SwapOffered(IReadOnlyList<Registration> replace, IReadOnlyList<Registration> add)
    {
        lock (Lock)
        {
            foreach (var r in replace) r.Live = false;
            foreach (var r in add) r.Seq = ++_seq;
            _all = [.. _all.Where(x => !replace.Any(o => ReferenceEquals(o, x))), .. add];
        }
    }

    internal static void Remove(Registration r)
    {
        r.Live = false;
        lock (Lock) _all = _all.Where(x => !ReferenceEquals(x, r)).ToArray();
    }

    internal static void RemoveOwnedBy(ModContext mod)
    {
        lock (Lock)
        {
            foreach (var r in _all.Where(x => ReferenceEquals(x.Owner, mod))) r.Live = false;
            _all = _all.Where(x => !ReferenceEquals(x.Owner, mod)).ToArray();
            Watched.Remove(mod);
        }
    }

    /// <summary>Whether Kiln's menu would have something for a click there: a live registration whose scope matches. The
    /// window thread asks this at the press (no mod code runs).</summary>
    internal static bool Applies(MapMarkerRef? marker)
    {
        foreach (var r in All)
            if (r.Live && r.Scope.Matches(marker, r.ModId)) return true;
        return false;
    }

    /// <summary>The menu for <paramref name="click"/>: each matching registration's entries (static, or its provider's),
    /// each entry's own scope and state, grouped (by <see cref="MapMenuEntry.Group"/>, else the mod's name) in a stable
    /// order: groups by their first registration, entries by <see cref="MapMenuEntry.Order"/> then registration order.
    /// Main thread. Everything of one registration is read inside one guard as its mod (the provider, its entries, their
    /// submenu lists, states): what throws there leaves out that registration only and counts as one of its faults.</summary>
    internal static IReadOnlyList<MapMenuItem> Build(MapClick click)
    {
        var rows = new List<(string Group, long GroupSeq, int Order, long Seq, MapMenuItem Item)>();
        var perMod = new Dictionary<string, int>(StringComparer.Ordinal);
        var modRows = 0;  // the client mods' rows (MapMenu's limits count these; a server's offers are not counted)
        foreach (var r in All)
        {
            if (!r.Live || !r.Scope.Matches(click.Marker, r.ModId)) continue;
            if (r.Offered is { } offered)
            {
                rows.Add((r.OfferGroup ?? r.ModName, r.Seq, r.OfferOrder, r.Seq, offered));
                continue;
            }
            perMod.TryGetValue(r.ModId, out var n);
            var room = Math.Min(MapMenu.MaxEntriesPerMod - n, MapMenu.MaxEntries - modRows);
            if (room <= 0) continue;
            var pass = new Pass(r, click, room);
            var ok = MapCalls.Invoke(r.Owner, pass.Collect, r.Entry is null ? "a map menu provider" : "a map menu entry", r.ModId);
            if (!ok || pass.Faulted)
            {
                Fault(r, r.Entry is null ? "a map menu provider" : "a map menu entry's State");
                if (!ok) continue;
            }
            else r.Faults = 0;
            perMod[r.ModId] = n + pass.Items.Count;
            modRows += pass.Items.Count;
            foreach (var (group, order, item) in pass.Items) rows.Add((group, r.Seq, order, r.Seq, item));
        }
        var groupSeq = new Dictionary<string, long>(StringComparer.Ordinal);
        foreach (var row in rows)
            if (!groupSeq.TryGetValue(row.Group, out var s) || row.GroupSeq < s) groupSeq[row.Group] = row.GroupSeq;
        var result = new List<MapMenuItem>();
        foreach (var g in rows.GroupBy(x => x.Group).OrderBy(g => groupSeq[g.Key]).ThenBy(g => g.Key, StringComparer.Ordinal))
        {
            result.Add(new MapMenuItem(g.Key, false, null, null, null, "", [], IsHeading: true));
            result.AddRange(g.OrderBy(x => x.Order).ThenBy(x => x.Seq).Select(x => x.Item));
        }
        return result;
    }

    /// <summary>One registration's part of a menu, read as its mod (inside <see cref="MapCalls.Invoke"/>).</summary>
    private sealed class Pass(Registration r, MapClick click, int room)
    {
        public readonly List<(string Group, int Order, MapMenuItem Item)> Items = new();
        public bool Faulted;  // a State callback threw (the entry is left out)

        public void Collect()
        {
            IEnumerable<MapMenuEntry>? entries = r.Entry is { } e ? [e] : r.Provider!(click);
            if (entries is null) return;
            var i = 0;
            foreach (var entry in entries)
            {
                if (++i > MapMenu.MaxEntriesPerMod || Items.Count >= room) break;
                if (entry is null) continue;
                if (r.Entry is null)
                {
                    try { Validate(entry, "entry", 1); }
                    catch (ArgumentException ex)
                    {
                        Log(r, LogLevel.Warn, $"a map menu provider returned a bad entry: {ex.Message}");
                        continue;
                    }
                    if (!entry.Scope.Matches(click.Marker, r.ModId)) continue;
                }
                if (Item(entry, 1) is { } item) Items.Add((entry.Group ?? r.ModName, entry.Order, item));
            }
        }

        private MapMenuItem? Item(MapMenuEntry e, int depth)
        {
            var state = MapEntryState.Shown;
            if (e.State is { } f && !MapCalls.Invoke(r.Owner, () => state = f(click), "a map menu entry's State", r.ModId))
            {
                Faulted = true;
                return null;
            }
            if (!state.Visible) return null;
            var label = e.Label;
            if (e.LabelKey is { } key && r.Owner is { } mod)
            {
                try { label = mod.Locale.Get(key); }
                catch (Exception ex) { Log(r, LogLevel.Warn, $"the map menu label {key} could not be read: {ex.Message}"); }
            }
            label = Clip(label);
            var kids = new List<MapMenuItem>();
            var children = e.Children;
            var hasKids = children is { Count: > 0 };
            if (hasKids && depth < MaxDepth)
                foreach (var c in children!)
                    if (c is not null && Item(c, depth + 1) is { } k) kids.Add(k);  // a null the mod's list got later: skipped
            if (hasKids && kids.Count == 0) return null;  // a submenu with nothing left in it
            return new MapMenuItem(label, state.Enabled, state.Enabled ? null : Clip(state.Reason ?? "not available"), e, r.Owner,
                r.ModId, kids);
        }
    }

    internal static string Clip(string? s) => s is null ? "" : s.Length <= MaxLabel ? s : s[..MaxLabel];

    /// <summary>One fault of a registration's code; five in a row remove it.</summary>
    private static void Fault(Registration r, string what)
    {
        if (++r.Faults < FaultLimit) return;
        Log(r, LogLevel.Error, $"{what} failed {FaultLimit} times in a row: its map menu registration was removed");
        Remove(r);
    }

    private static void Log(Registration r, LogLevel level, string text)
    {
        if (r.Owner is { } mod) mod.Log.Write(level, text);
        else MapCalls.Log(level, $"{r.ModId}: {text}");
    }

    internal static void ResetForTests()
    {
        lock (Lock)
        {
            _all = [];
            _seq = 0;
            Watched.Clear();
        }
        TestCaller = null;
    }
}

/// <summary>Running a mod's code as that mod (the Kiln.Network pattern): its synchronization context and CurrentMod, a
/// throw logged under it and reported as false.</summary>
internal static class MapCalls
{
    internal static Action<LogLevel, string>? TestLog;

    public static bool Invoke(ModContext? mod, Action action, string what, string? modId = null)
    {
        if (mod is not null && !mod.Alive) return false;
        var previousContext = SynchronizationContext.Current;
        var previousMod = ModContext.CurrentMod;
        if (mod is not null)
        {
            SynchronizationContext.SetSynchronizationContext(mod.Scheduler.SynchronizationContext);
            ModContext.CurrentMod = mod;
        }
        try
        {
            action();
            return true;
        }
        catch (Exception e)
        {
            if (mod is not null) mod.Log.Error(e, $"{what} threw");
            else Log(LogLevel.Error, $"{(modId is null ? "" : modId + ": ")}{what} threw: {e}");
            return false;
        }
        finally
        {
            if (mod is not null)
            {
                ModContext.CurrentMod = previousMod;
                SynchronizationContext.SetSynchronizationContext(previousContext);
            }
        }
    }

    public static void Log(LogLevel level, string text)
    {
        if (TestLog is { } t)
        {
            t(level, text);
            return;
        }
        try { Backend.Current.Log(0, level, "kiln.map: " + text); }
        catch { /* no host (tests without a log) */ }
    }
}
