// SPDX-License-Identifier: MIT
// The Kiln shell: the full-screen Kiln menu of the redesign (0.2.0-dev.32.2; DESIGN.md "Reading the screen", plates 01,
// 07, 08, 12). The page table: each section's page comes from a partial method a page lane implements in its own file
// (IKilnPage.cs says how); without one the section shows today's page.
namespace Kiln;

/// <summary>The full-screen Kiln menu: header, section rail, hint bar, motion, sounds, backdrop, navigation.</summary>
internal static partial class KilnShell
{
    // ---- the pages (lanes C2-C5 implement these in their own files) ----
    static partial void ModsPage(ref IKilnPage? page);
    static partial void SettingsPage(ref IKilnPage? page);
    static partial void KeysPage(ref IKilnPage? page);
    static partial void ServerPage(ref IKilnPage? page);
    static partial void ConflictsPage(ref IKilnPage? page);
    static partial void ToolsPage(ref IKilnPage? page);
    // lane C5: the confirmation drawn inside the shell (PLAN.md 5.2)
    static partial void ShellModal(ref IShellModal? modal);

    /// <summary>The navigation model (sections, routes, focus memory, back order).</summary>
    internal static readonly ShellNav Nav = new();

    private static IKilnPage?[]? _pages;
    private static IShellModal? _modal;
    private static bool _modalAsked;

    /// <summary>The page lanes' pages, made once; null for a section none implements yet.</summary>
    internal static IKilnPage? Provided(ShellSection s)
    {
        if (_pages is null)
        {
            IKilnPage? mods = null, settings = null, keys = null, server = null, conflicts = null, tools = null;
            ModsPage(ref mods);
            SettingsPage(ref settings);
            KeysPage(ref keys);
            ServerPage(ref server);
            ConflictsPage(ref conflicts);
            ToolsPage(ref tools);
            _pages = [mods, settings, keys, server, conflicts, tools];
        }
        return _pages[(int)s];
    }

    /// <summary>The shell's modal layer (lane C5), or null.</summary>
    internal static IShellModal? Modal
    {
        get
        {
            if (!_modalAsked)
            {
                ShellModal(ref _modal);
                _modalAsked = true;
            }
            return _modal;
        }
    }
}
