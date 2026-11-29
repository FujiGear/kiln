// SPDX-License-Identifier: MIT
// The Kiln menu's Server section (ModManager.cs, docs/kiln/ui.md "The Kiln menu"): Kiln.Blocks' server windows
// (ServerUiView) draw into it. Kiln.Ui cannot reference Kiln.Blocks, so Kiln.Blocks sets these at its start on a client.
namespace Kiln;

internal static class ServerSection
{
    /// <summary>Draws the section (render thread); null: nothing offers server windows in this game.</summary>
    internal static Action<UiDraw>? Draw;

    /// <summary>A field of the section has the keyboard in this frame (Tab and the shoulder buttons must not switch
    /// sections then).</summary>
    internal static Func<ulong, bool>? Typing;

    internal static void Empty(UiDraw ui) => ui.TextWrapped(KilnText.T("server_windows.none_server"));
}
