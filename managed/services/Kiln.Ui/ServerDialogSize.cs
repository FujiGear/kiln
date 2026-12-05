// SPDX-License-Identifier: MIT
// The size of the Server page's dialog (a server window, PageServer.cs; kiln#185, since 0.2.0-dev.32.20): the player
// resizes it by its right edge, its bottom edge or its bottom right corner. First use: plate 14's width and as tall as the
// window's rows; after a drag: the player's size, remembered per window in ui-placement.json as Kiln's other windows
// remember theirs (UiPlacements, Kiln's own entries); every frame: inside the screen less the dialog's margins, so a
// smaller screen (or a bigger UI scale) clamps it back in. The dialog stays centred, so a drag changes its size by twice
// the pointer's movement and the grip stays under the pointer. Sizes the player gave are kept in units (pixels at UI scale
// 1), so they follow the UI scale; Fit and Drag answer what is drawn.
namespace Kiln;

internal static class ServerDialogSize
{
    /// <summary>The smallest size a drag gives, and the margins kept free around the dialog (across, down), in units.</summary>
    internal const float MinW = 420, MinH = 240, MarginW = 80, MarginH = 160;

    /// <summary>A grip's width in units: outside the panel's edge, and half of it inside (the panel's padding).</summary>
    internal const float Grip = 14;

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
    /// (<paramref name="autoW"/> x <paramref name="autoH"/> pixels); at least the minimum, at most the screen less the
    /// margins (the screen wins over the minimum), never under 1 pixel. <paramref name="unit"/>: pixels per unit.</summary>
    internal static (float W, float H) Fit((float W, float H)? player, float autoW, float autoH, float viewW, float viewH, float unit)
    {
        var u = unit > 0 && float.IsFinite(unit) ? unit : 1;
        var w = player is { } p ? p.W * u : autoW;
        var h = player is { } q ? q.H * u : autoH;
        return (Clamp(w, MinW * u, viewW - MarginW * u), Clamp(h, MinH * u, viewH - MarginH * u));
    }

    /// <summary>The size in units after grip <paramref name="edge"/> moved (<paramref name="dx"/>, <paramref name="dy"/>)
    /// pixels from where it was pressed on a dialog of <paramref name="w"/> x <paramref name="h"/> pixels: the centred
    /// dialog grows by twice the movement on each axis the grip moves, clamped as <see cref="Fit"/> clamps.</summary>
    internal static (float W, float H) Drag(float w, float h, Edge edge, float dx, float dy, float viewW, float viewH, float unit)
    {
        var u = unit > 0 && float.IsFinite(unit) ? unit : 1;
        if ((edge & Edge.Right) != 0) w += 2 * dx;
        if ((edge & Edge.Bottom) != 0) h += 2 * dy;
        var (fw, fh) = Fit(null, w, h, viewW, viewH, u);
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

    private static float Clamp(float v, float min, float max)
    {
        if (!float.IsFinite(v)) v = min;
        return MathF.Max(1, MathF.Min(MathF.Max(v, min), max));
    }
}
