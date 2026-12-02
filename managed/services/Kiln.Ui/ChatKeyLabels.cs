// SPDX-License-Identifier: MIT
// Reader-local chat key labels. The same chord text as the Keys page, refreshed on service ticks (never in a rich-line
// render hook). A rebind, profile/layout/language change, controller chord, registration or unload changes the next map.
namespace Kiln;

internal static class ChatKeyLabels
{
    private static int _generation = -1;
    private static byte[]? _last;
    private static string? _profile;

    internal static void Start()
    {
        if (_generation == ServiceTick.Generation) return;
        _generation = ServiceTick.Generation;
        _last = null;
        ServiceTick.Add("kiln rich chat key labels", static (in TickInfo _) => Tick());
    }

    internal static void Tick()
    {
        KeyBindings.Load();
        var profile = KeyBindings.FilePath;
        if (profile != _profile)
        {
            UiEngine.ApplyMenuKey(KeyBindings.MenuKey);
            _profile = profile;
        }
        var rows = new List<(string Id, string Label)>();
        var seen = new HashSet<string>(StringComparer.Ordinal);
        void Add(string id, KeyChord chord)
        {
            if (rows.Count >= UiNativeChatLines.MaxKeyLabels || !seen.Add(id)) return;
            var label = chord.IsNone ? KilnText.T("keyspage.unbound") : chord.IsPad ? KeysModel.PadWords(chord) : KeyLayout.Show(chord);
            // Unsupported/oversized bindings use the readable fallback, never a stale label from an earlier map.
            if (UiNativeChatLines.ValidKeyText(id, UiNativeChatLines.MaxKeyIdBytes) &&
                UiNativeChatLines.ValidKeyText(label, UiNativeChatLines.MaxKeyLabelBytes)) rows.Add((id, label));
        }
        Add(KeyBindings.MenuId, KeyBindings.MenuKey);
        foreach (var b in KeyBindings.All) Add(b.Id, b.Key);
        var body = UiNativeChatLines.KeyLabelsBody(rows);
        if (body is null || _last is not null && body.AsSpan().SequenceEqual(_last)) return;
        if (UiNativeChatLines.PutKeyLabels(body) == UiNative.Ok) _last = body;
    }

    internal static void ResetForTests()
    {
        _last = null;
        _profile = null;
    }
}
