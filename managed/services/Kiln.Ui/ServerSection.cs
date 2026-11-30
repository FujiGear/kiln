// SPDX-License-Identifier: MIT
// The Kiln menu's Server section (ModManager.cs, docs/kiln/ui.md "The Kiln menu"): Kiln.Blocks' server windows
// (ServerUiView) draw into it. Kiln.Ui cannot reference Kiln.Blocks, so Kiln.Blocks sets these at its start on a client.
// The Kiln shell's Server page (PageServer.cs, 0.2.0-dev.32.2) draws the switches itself and opens a server's window in a
// dialog: it reads the state and acts through the members below the old ones (Kiln.Blocks sets them too).
namespace Kiln;

/// <summary>The server windows as the Server page shows them (ServerSection.State).</summary>
/// <param name="AllOn">The player's switch for every server ("Server windows").</param>
/// <param name="HereKnown">The game is on a server the switch for this server applies to.</param>
/// <param name="HereOn">This server's switch ("On this server").</param>
/// <param name="Blocked">Why no window can be opened now (a Kiln text key: off for all, off here, no server, no masked
/// fields, none offered), or null.</param>
/// <param name="Windows">The windows the server offers (key, title).</param>
/// <param name="Picked">The window open now, or null.</param>
internal readonly record struct ServerWindowsState(bool AllOn, bool HereKnown, bool HereOn, string? Blocked,
    IReadOnlyList<(string Key, string Title)> Windows, string? Picked);

internal static class ServerSection
{
    /// <summary>Draws the section (render thread); null: nothing offers server windows in this game.</summary>
    internal static Action<UiDraw>? Draw;

    /// <summary>A field of the section has the keyboard in this frame (Tab and the shoulder buttons must not switch
    /// sections then).</summary>
    internal static Func<ulong, bool>? Typing;

    internal static void Empty(UiDraw ui) => ui.TextWrapped(KilnText.T("server_windows.none_server"));

    // ---- the Kiln shell's Server page (render thread) ----

    /// <summary>The switches, what the server offers and the window open now.</summary>
    internal static Func<ServerWindowsState>? State;

    /// <summary>Sets the switch for every server.</summary>
    internal static Action<bool>? SetAll;

    /// <summary>Sets the switch for the server the game is on.</summary>
    internal static Action<bool>? SetHere;

    /// <summary>Opens a window of the server by its key (it is asked for now), or closes the one open (null). The frame
    /// number is the page's.</summary>
    internal static Action<UiDraw, string?>? Pick;

    /// <summary>Draws the open window's page (its notice, rows, buttons and links; Kiln.Blocks' own drawing) at the cursor.
    /// Call it every frame the window shows: a frame without it closes the window, as a frame without the old section
    /// did. False: no window is open any more (closed, or the switches turned it off).</summary>
    internal static Func<UiDraw, bool>? DrawPicked;

    /// <summary>Draws the open window's buttons in the dialog's foot (Kiln.Blocks: the server's button rows of this frame's
    /// page, right-aligned from x = arg 2 on the line centred at y = arg 3, screen pixels; the last one the main action),
    /// after <see cref="DrawPicked"/>; arg 4: the dialog appeared this frame (the first button takes the focus). False: the
    /// page has no buttons.</summary>
    internal static Func<UiDraw, float, float, bool, bool>? DrawPickedFoot;
}
