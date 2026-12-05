// SPDX-License-Identifier: MIT
// The size of the Server page's dialog (a server window, PageServer.cs; kiln#185, since 0.2.0-dev.32.20): the player
// resizes it by its right edge, its bottom edge or its bottom right corner. First use: plate 14's width and as tall as the
// window's rows; after a drag: the player's size, remembered per window in ui-placement.json as Kiln's other windows
// remember theirs (UiPlacements, Kiln's own entries); every frame: inside the screen less the dialog's margins, so a
// smaller screen (or a bigger UI scale) clamps it back in. The dialog stays centred, so a drag changes its size by twice
// the pointer's movement and the grip stays under the pointer. Sizes the player gave are kept in units (pixels at UI scale
// 1), so they follow the UI scale; Fit and Drag answer what is drawn. A size the player gives is never shorter than the
// dialog's own parts (its head, title, foot and the rows' least height: else the rows run under the foot), and a press that
// does not move keeps the size it had (a click on a grip is no resize).
namespace Kiln;

internal static class ServerDialogSize
{
    /// <summary>The smallest size a drag gives, and the margins kept free around the dialog (across, down), in units.</summary>
    internal const float MinW = 420, MinH = 240, MarginW = 80, MarginH = 160;

    /// <summary>A grip's width in units: outside the panel's edge, and half of it inside (the panel's padding).</summary>
    internal const float Grip = 14;

    /// <summary>How far in pixels the pointer goes from where it pressed a grip before the dialog's size follows it.</summary>
    internal const float DragStart = 3;

    /// <summary>The pointer went (<paramref name="dx"/>, <paramref name="dy"/>) pixels from where it pressed a grip: far enough
    /// that the press is a resize, not a click (which keeps the dialog's size, and its height following its rows).</summary>
    internal static bool Moved(float dx, float dy) => MathF.Abs(dx) >= DragStart || MathF.Abs(dy) >= DragStart;

    /// <summary>Which grip: the right edge (width), the bottom edge (height), the corner (both).</summary>
    [Flags]
    internal enum Edge { None = 0, Right = 1, Bottom = 2, Corner = Right | Bottom }

    /// <summary>The grips the dialog has.</summary>
    internal static readonly Edge[] Grips = [Edge.Right, Edge.Bottom, Edge.Corner];

    /// <summary>The grip at (<paramref name="x"/>, <paramref name="y"/>) of a dialog over (x0, y0)-(x1, y1), grips
    /// <paramref name="g"/> pixels wide (screen pixels): the corner first, then an edge; None elsewhere.</summary>
    internal static Edge EdgeAt(float x, float y, float x0, float y0, float x1, float y1, float g)
    {
        bool right = x >= x1 - g / 2 && x <= x1 + g, bottom = y >= y1 - g / 2 && y <= y1 + g;
        if (x >= x1 - g && x <= x1 + g && y >= y1 - g && y <= y1 + g) return Edge.Corner;
        if (right && y >= y0 && y <= y1) return Edge.Right;
        if (bottom && x >= x0 && x <= x1) return Edge.Bottom;
        return Edge.None;
    }

    /// <summary>The dialog's size in pixels this frame: the player's (units) when there is one, else the default
    /// (<paramref name="autoW"/> x <paramref name="autoH"/> pixels); at least the minimum (the player's size: and at least
    /// <paramref name="leastH"/> pixels tall, the dialog's own parts), at most the screen less the margins (the screen wins
    /// over the minimum), never under 1 pixel. <paramref name="unit"/>: pixels per unit.</summary>
    internal static (float W, float H) Fit((float W, float H)? player, float autoW, float autoH, float viewW, float viewH, float unit,
        float leastH = 0)
    {
        var u = unit > 0 && float.IsFinite(unit) ? unit : 1;
        if (player is { } p) return Bound(p.W * u, p.H * u, viewW, viewH, u, leastH);
        return Bound(autoW, autoH, viewW, viewH, u, 0);
    }

    /// <summary>The size in units after grip <paramref name="edge"/> moved (<paramref name="dx"/>, <paramref name="dy"/>)
    /// pixels from where it was pressed on a dialog of <paramref name="w"/> x <paramref name="h"/> pixels: the centred
    /// dialog grows by twice the movement on each axis the grip moves, clamped as <see cref="Fit"/> clamps a player's size.</summary>
    internal static (float W, float H) Drag(float w, float h, Edge edge, float dx, float dy, float viewW, float viewH, float unit,
        float leastH = 0)
    {
        var u = unit > 0 && float.IsFinite(unit) ? unit : 1;
        if ((edge & Edge.Right) != 0) w += 2 * dx;
        if ((edge & Edge.Bottom) != 0) h += 2 * dy;
        var (fw, fh) = Bound(w, h, viewW, viewH, u, leastH);
        return (fw / u, fh / u);
    }

    /// <summary>The id prefix of the dialog's sizes among Kiln's own entries in ui-placement.json (mod "kiln", windows).</summary>
    internal const string PlacementPrefix = "kiln.server-window.";

    /// <summary>The size in units the player gave server window <paramref name="window"/> (its key), or null.</summary>
    internal static (float W, float H)? Remembered(string window) =>
        UiPlacements.Get("kiln", true, PlacementPrefix + window) is { Width: > 0, Height: > 0 } e && float.IsFinite(e.Width + e.Height)
            ? (e.Width, e.Height) : null;

    /// <summary>Remembers the size in units the player gave server window <paramref name="window"/> (written a moment later
    /// on a worker, as Kiln's other windows' placements are).</summary>
    internal static void Remember(string window, (float W, float H) size) =>
        UiPlacements.Put("kiln", true, PlacementPrefix + window, new UiPlacements.Entry(0.5f, 0.5f, size.W, size.H));

    private static (float W, float H) Bound(float w, float h, float viewW, float viewH, float u, float leastH) =>
        (Clamp(w, MinW * u, viewW - MarginW * u), Clamp(h, float.IsFinite(leastH) ? MathF.Max(MinH * u, leastH) : MinH * u, viewH - MarginH * u));

    // v within [min, max] (max wins), never under 1 pixel; a value that is not a number (a bad screen size) gives the bound
    private static float Clamp(float v, float min, float max)
    {
        if (!float.IsFinite(v)) v = min;
        v = MathF.Max(v, min);
        if (float.IsFinite(max)) v = MathF.Min(v, max);
        return float.IsFinite(v) ? MathF.Max(1, v) : 1;
    }
}
