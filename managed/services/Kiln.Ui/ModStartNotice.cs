// SPDX-License-Identifier: MIT
// Mods that did not start, said once per game start in the game itself (HadToRegister, 2026-12-01: two Greeneye mods
// needed an update for the game build and a Kiln mod threw in OnLoad, and only kiln.log said so). When the game first
// reaches its main menu, Kiln's mod list (ModCatalog: Kiln mods, native mods, plugins, chain lines and every engine's mods)
// is read once on a worker; when any need attention (the Mods page's "Needs attention": failed, or listed and missing),
// one toast says how many and where to look. The launcher's Play page names each one with its reason (launch_state.failed).
namespace Kiln;

internal static class ModStartNotice
{
    internal const double Seconds = 12;
    private static int _started;

    /// <summary>The toast for a count (pure: tests); null when nothing needs attention.</summary>
    internal static string? Text(int problems) => problems > 0 ? KilnText.Plural("modstart.toast", problems) : null;

    /// <summary>The game's screen changed (game UI thread): the first arrival at the main menu reads the mod list once.</summary>
    public static void ScreenChanged(GameScreen before, GameScreen now)
    {
        if (now.Kind != ScreenKind.MainMenu || before.Kind == ScreenKind.MainMenu) return;
        if (Interlocked.Exchange(ref _started, 1) != 0) return;
        var sources = ModCatalog.Sources;
        _ = Task.Run(() =>
        {
            try
            {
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
