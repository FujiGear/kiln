// SPDX-License-Identifier: MIT
// Kiln's HUD lines (Hud.Show) in the game look (0.2.0-dev.32.2, the approved design's plate 10), drawn by kiln.ui.chrome
// (kiln_ui_chrome.h hud): one box per anchor with the anchor's lines, on the surface of Kiln's notices with a gold-grey
// edge, at places that clear the game's own HUD (the status bars at the top left, the compass, the quest list and minimap
// at the right, the hotbar). A line's own colour stays; the default (white) is the look's ink. In another look the lines
// stay as they were (UiEngine.DrawHud).
namespace Kiln;

internal static unsafe class UiHudLook
{
    [ThreadStatic] private static byte[]? _text;

    /// <summary>The HUD lines take the game look (the toasts' rule).</summary>
    internal static bool Active => UiToastsLook.Active;

    /// <summary>A line's colour for kiln.ui.chrome: 0 (the look's ink) for the default white, else its own.</summary>
    internal static uint ColorOf(Color c) => c == Color.White ? 0u : c.Rgba;

    /// <summary>A HUD line's text as the box's lines: a text with line breaks is several lines of its colour (it was in the
    /// look before: ImGui's text), at most 32 in all.</summary>
    internal static IReadOnlyList<(string Text, Color Color)> Split(IReadOnlyList<(string Text, Color Color)> lines)
    {
        var breaks = false;
        foreach (var (text, _) in lines) breaks |= text.AsSpan().IndexOfAny('\n', '\r') >= 0;
        if (!breaks) return lines;  // every frame: no copy
        var all = new List<(string, Color)>(lines.Count + 2);
        foreach (var (text, color) in lines)
        {
            if (text.IndexOf('\n') < 0 && text.IndexOf('\r') < 0) all.Add((text, color));
            else foreach (var part in text.Replace("\r\n", "\n").Split('\n', '\r')) all.Add((part, color));
            if (all.Count >= 32) break;
        }
        return all.Count > 32 ? all.GetRange(0, 32) : all;
    }

    /// <summary>One anchor's box with its lines (render thread).</summary>
    internal static void Draw(HudAnchor anchor, IReadOnlyList<(string Text, Color Color)> given)
    {
        var t = ChromeNative.T;
        if (t == null || given.Count == 0) return;
        var lines = Split(given);
        var n = Math.Min(lines.Count, 32);
        var bytes = 0;
        for (var i = 0; i < n; i++) bytes += System.Text.Encoding.UTF8.GetByteCount(lines[i].Text);
        if (_text == null || _text.Length < bytes) _text = GC.AllocateArray<byte>(Math.Max(512, bytes * 2), pinned: true);
        var native = stackalloc ChromeNative.Line[n];
        fixed (byte* buf = _text)
        {
            var at = 0;
            for (var i = 0; i < n; i++)
            {
                var len = System.Text.Encoding.UTF8.GetBytes(lines[i].Text, 0, lines[i].Text.Length, _text, at);
                native[i] = new ChromeNative.Line { Text = new NativeStr { Ptr = buf + at, Len = (nuint)len }, Color = ColorOf(lines[i].Color) };
                at += len;
            }
            t->Hud((uint)anchor, native, (uint)n);
        }
    }
}
