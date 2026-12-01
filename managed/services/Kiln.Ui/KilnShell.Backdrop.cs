// SPDX-License-Identifier: MIT
// The shell and lane backdrop's UiBackdrop (integration glue, 0.2.0-dev.32.2): UiEngine asks kiln.screen for the backdrop while the
// shell shows (AsksBackdrop, UiEngine.WantsBackdrop), and the shell draws its own flat dim only where kiln.screen does not draw it.
//  - On: kiln.screen blurs and dims the world; the shell draws no dim of its own.
//  - Dim only (or On where kiln.screen cannot draw): Kiln's own plain dim (UiBackdrop.FlatDim).
//  - Off: nothing behind the redesign's pages (their panels are solid); today's pages (ShellLegacyPage) have no panel behind their
//    text, so they keep the stand-alone menu's dim (UiBackdrop.MenuDim).
namespace Kiln;

internal static partial class KilnShell
{
    static partial void BackdropFlat(ref bool flat) => flat = DimsItself(PageFor(Nav.Section) is ShellLegacyPage);

    /// <summary>The shell draws its own dim this frame, for a page of the redesign or (<paramref name="legacyPage"/>) today's page.</summary>
    internal static bool DimsItself(bool legacyPage) => UiBackdrop.FlatDim || (legacyPage && UiBackdrop.MenuDim);

    /// <summary>The shell asks for kiln.screen's backdrop this frame (UiEngine.Frame, before anything is drawn): it shows for any
    /// way in (the game's main-menu page too: its panels are full-screen), and through its closing motion
    /// (<paramref name="visible"/>); never while the game's error popup is over its main-menu page: the shell draws nothing then,
    /// the player reads and answers the game's dialog, and the blur would cover it.</summary>
    internal static bool AsksBackdrop(MenuHost host, in MenuPageView page, bool visible) =>
        !(host == MenuHost.GamePage && page.ErrorPopup) && (host != MenuHost.None || visible);
}
