// SPDX-License-Identifier: MIT
// The names of the registries keyed by templates (creatures, impacts, storage, spawns, movement; arsenals and drop tables, which are
// named after a template that uses them) and of the template view's entries (since 0.2.0-dev.32, lane displayname-reg;
// docs/kiln/modding/display-names.md): a Kiln id is the template's debug name in lower case (game:template_<first 8 hex
// digits of its GUID> without one, game:<name>~<GUID8> for a later template of a name already held), and the name is
// TemplateInfo.DisplayName (Kiln's catalog, else one made from the debug name). Kiln.Spawn's start registers them
// (SpawnStartup); Kiln.Api asks Register() itself when a name is read before that start. Any thread; never waits for the
// game: the index is made from Spawn.Templates once, and again at most once a minute when an id is not in it.
namespace Kiln;

internal static class TemplateRegistryNames
{
    /// <summary>The registries and views whose entries are templates, or named after one.</summary>
    internal static readonly string[] Registries = ["creatures", "impacts", "storage", "spawns", "movement", "arsenals", "drops", "template"];  // movement: 0.2.0-dev.32.1

    /// <summary>Puts the resolvers into Kiln.Api's table (Kiln.Spawn's start; Kiln.Api's DisplayNames.Entry before it).</summary>
    internal static void Register()
    {
        foreach (var r in Registries) DisplayNames.RegisterEntries(r, Template);
    }

    /// <summary>Tests: the templates (null: Spawn.Templates).</summary>
    internal static Func<IReadOnlyList<TemplateInfo>>? ListOverride;

    /// <summary>Tests: the clock (Environment.TickCount64).</summary>
    internal static Func<long> Clock = static () => Environment.TickCount64;

    internal const long RereadMs = 60_000;

    private static readonly object Gate = new();
    private static Dictionary<string, TemplateInfo>? _index;
    private static long _readAt;
    private static bool _read;

    /// <summary>A template's name by its Kiln id, or null when no template has the id.</summary>
    internal static (string Name, DisplayNameSource Source)? Template(string id)
    {
        lock (Gate)
        {
            if (_index is { } known && known.TryGetValue(id, out var t0)) return (t0.DisplayName, t0.DisplayNameSource);
            if (_read && Clock() - _readAt < RereadMs) return null;  // read a short while ago: not there
            _read = true;
            _readAt = Clock();
        }
        var list = ListOverride?.Invoke() ?? Spawn.Templates;
        if (list.Count == 0) return null;  // no catalog here (yet): asked again in a minute
        var index = Index(list);
        lock (Gate) _index = index;
        return index.TryGetValue(id, out var t) ? (t.DisplayName, t.DisplayNameSource) : null;
    }

    /// <summary>The templates' Kiln ids (pure; host-tested): the debug name in lower case, template_&lt;GUID8&gt; without
    /// one; of templates sharing a name the first keeps it, and each of them also has its GUID-suffixed id.</summary>
    internal static Dictionary<string, TemplateInfo> Index(IReadOnlyList<TemplateInfo> list)
    {
        var ids = new Dictionary<string, TemplateInfo>(list.Count, StringComparer.Ordinal);
        var shared = new HashSet<string>(StringComparer.Ordinal);
        foreach (var t in list)
            if (!ids.TryAdd(Plain(t), t)) shared.Add(Plain(t));
        foreach (var t in list)
            if (t.Name.Length > 0 && shared.Contains(Plain(t)))
                ids.TryAdd($"{Plain(t)}~{t.Id.ToString("N")[..8]}", t);
        return ids;
    }

    private static string Plain(TemplateInfo t) => t.Name.Length > 0 ? "game:" + DisplayNames.StableName(t.Name) : $"game:template_{t.Id.ToString("N")[..8]}";

    /// <summary>Tests: forget the index.</summary>
    internal static void ResetForTests()
    {
        lock (Gate)
        {
            _index = null;
            _readAt = 0;
            _read = false;
        }
        ListOverride = null;
        Clock = static () => Environment.TickCount64;
    }
}
