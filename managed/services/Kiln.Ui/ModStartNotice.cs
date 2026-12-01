// SPDX-License-Identifier: MIT
// Mods that did not start, said once per game start in the game itself (HadToRegister, 2026-12-01: two Greeneye mods
// needed an update for the game build and a Kiln mod threw in OnLoad, and only kiln.log said so). When the game first
// reaches its main menu, Kiln's mod list (ModCatalog: Kiln mods, native mods, plugins, chain lines and every engine's mods)
// is read once on a worker; when any need attention (the Mods page's "Needs attention": failed, or listed and missing),
// one toast says how many and where to look. The launcher's Play page names each one with its reason (launch_state.failed).
//
// A client's mods load at the menu world's first step, and Kiln.Ui starts at the first service tick after that (or in a
// mod's OnLoad), so the game can be at its main menu already when Kiln.Ui starts, and the main menu can come before the
// last OnLoad: Start covers the first, and the read waits for Lifecycle.ModsLoaded. Kiln.Ui never starts on a dedicated
// server (no kiln.ui there: UiEngine.EnsureStarted), so neither does this.
namespace Kiln;

internal static class ModStartNotice
{
    internal const double Seconds = 12;
    /// <summary>How long the read waits for the start's mods to finish loading; after that it says nothing.</summary>
    private static readonly TimeSpan WaitForMods = TimeSpan.FromMinutes(3);
    private static int _armed;

    /// <summary>The toast for a count (pure: tests); null when nothing needs attention.</summary>
    internal static string? Text(int problems) => problems > 0 ? KilnText.Plural("modstart.toast", problems) : null;

    /// <summary>Kiln.Ui started at this screen (pure: tests): the main menu, or a game build whose screens Kiln does not read
    /// (a client's mods load in the menu, so that is where it is).</summary>
    internal static bool AtStart(bool screensKnown, ScreenKind now) => !screensKnown || now == ScreenKind.MainMenu;

    /// <summary>A screen change that arrives at the main menu (pure: tests).</summary>
    internal static bool Arrives(ScreenKind before, ScreenKind now) => now == ScreenKind.MainMenu && before != ScreenKind.MainMenu;

    /// <summary>Kiln.Ui started (UiEngine.EnsureStarted, right after Ui.Screens.Start): at the main menu already, the
    /// notice is armed now; otherwise the first arrival there arms it (ScreenChanged).</summary>
    public static void Start()
    {
        try
        {
            if (AtStart(Ui.Screens.Available, Ui.Screens.Current.Kind)) Arm();
        }
        catch (Exception e)
        {
            UiEngine.Log(LogLevel.Warn, "mod start notice: " + e.Message);
        }
    }

    /// <summary>The game's screen changed (game UI thread): the first arrival at the main menu arms the notice.</summary>
    public static void ScreenChanged(GameScreen before, GameScreen now)
    {
        if (Arrives(before.Kind, now.Kind)) Arm();
    }

    /// <summary>Once per process (one game start): waits on a worker until the start's mods are loaded, reads the mod list
    /// once and shows the toast when any need attention.</summary>
    private static void Arm()
    {
        if (Interlocked.Exchange(ref _armed, 1) != 0) return;
        var sources = ModCatalog.Sources;
        _ = Task.Run(async () =>
        {
            try
            {
                var until = DateTime.UtcNow + WaitForMods;
                while (!Lifecycle.ModsLoaded && DateTime.UtcNow < until) await Task.Delay(250).ConfigureAwait(false);
                if (!Lifecycle.ModsLoaded)
                {
                    UiEngine.Log(LogLevel.Info, "mod start notice: the mods did not finish loading in time; nothing shown");
                    return;
                }
                var snap = ModCatalog.Read(sources());
                if (Text(snap.Problems) is not { } text) return;
                UiEngine.AddToast(text, ToastKind.Warning, Seconds);
                UiEngine.Log(LogLevel.Info, $"mod start notice shown: {snap.Problems} mod(s) need attention");
            }
            catch (Exception e)
            {
                UiEngine.Log(LogLevel.Warn, "mod start notice: the mod list could not be read: " + e.Message);
            }
        });
    }
}
