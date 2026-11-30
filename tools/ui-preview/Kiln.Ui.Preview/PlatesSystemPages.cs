// SPDX-License-Identifier: MIT
// The plates of lane C4's pages (03 Keys, 04 Server, 05 Conflicts, 06 Tools, 14 Server setup): the real Kiln shell with
// the real pages (Kiln.Ui's PageKeys, PageServer, PageConflicts, PageTools), fed the design's fixture: the plate's key
// bindings (one key a binding, as KeyBindings keeps them: "Open altar ledger" on F6, "Pin nearest altar" on the
// controller's X and listening for a keyboard key, "Open settlement ledger" sharing F6), Embervale hosted with three
// players and its "World setup" window, the Gate's two overlapping records, and the session log's five lines. Facts the
// preview has no network or registry for go in through the pages' test seams. Replaces the baseline scenes of
// PlatesScenes.cs when the preview starts (its own file, as lane C3's PlatesSettings.cs).
using System.Runtime.CompilerServices;

#pragma warning disable KILNX033
#pragma warning disable CA2255 // the preview's own start: its scene table gets lane C4's scenes

namespace Kiln.UiPreview;

internal static unsafe class PlatesSystemPages
{
    [ModuleInitializer]
    internal static void Register()
    {
        PlateScenes.Use("keys", "C4", Keys);
        PlateScenes.Use("server", "C4", Server);
        PlateScenes.Use("conflicts", "C4", Conflicts);
        PlateScenes.Use("tools", "C4", Tools);
        PlateScenes.Use("server-setup", "C4", ServerSetup);
    }

    /// <summary>The shell open on <paramref name="section"/> with the fixture, <paramref name="setup"/> run first.</summary>
    public static void Shell(PlateRun r, ShellSection section, Action<PlateRun>? setup = null)
    {
        Catalog(r);
        Fixture();
        setup?.Invoke(r);
        Plates.Mouse(-1000, -1000, 0);
        PlatesShell.Open(r, section);  // the shell as the plates show it (header meta, the frames its icons need)
    }

    // the design's 46-mod profile, as PlateScenes reads it for the shell plates
    private static void Catalog(PlateRun r)
    {
        var root = Path.Combine(r.Work, "session");
        var kilnMods = PlatesFixture.Write(root, r.MockDir);
        ModCatalog.Sources = () => new CatalogSources
        {
            KilnRoot = Path.Combine(root, "kiln"), KilnMods = () => kilnMods, Side = "client", ProcessStartUtc = DateTime.UtcNow.AddMinutes(-5),
        };
        ModCatalog.WaitForSnapshot();
    }

    // the plates' shared state: the Gate's two overlaps (the rail's "Conflicts 2"), Embervale in the header
    private static void Fixture()
    {
        if (KilnShell.Provided(ShellSection.Conflicts) is PageConflicts c)
            c.SetForTests(
            [
                new GateRecord("Building limits", "Altar build radius",
                    [new GateChange("Flame Altars", "flame-altars", "120 m", false), new GateChange("Hearth & Home", "hearth-home", "160 m", true)],
                    "160 m", "Hearth & Home applies last in the load order, so its value is used.", "world.altar.build_radius", false),
                new GateRecord("Compass markers", "Altar pin distance",
                    [new GateChange("Flame Altars", "flame-altars", "160 m", false), new GateChange("Cartographer’s Journal", "cartographers-journal", "200 m", true)],
                    "200 m", "Cartographer’s Journal applies last in the load order, so its value is used.", "compass.altar.pin_distance", false),
            ]);
        PageServer.FactsForTests = () => new ServerFacts
        {
            NetworkOn = true, ServerRole = true, ClientRole = true, ServerName = "Embervale", Content = ContentSyncState.Hosting,
            Peers =
            [
                new ServerPeerFact("Aster", NetPeerState.Ready, true, null, "0.2.0-dev.32.2", 12),
                new ServerPeerFact("Wren", NetPeerState.Ready, false, TimeSpan.FromMilliseconds(24), "0.2.0-dev.32.2", 12),
                new ServerPeerFact("Rowan", NetPeerState.Ready, false, TimeSpan.FromMilliseconds(31), "0.2.0-dev.32.2", 12),
            ],
        };
        _all = _here = true;
        ServerSection.State = () => new ServerWindowsState(_all, true, _here, null, [("setup", "World setup")], _picked);
        ServerSection.SetAll = on => _all = on;
        ServerSection.SetHere = on => _here = on;
        ServerSection.Pick = (_, key) => _picked = key;
        ServerSection.DrawPicked = ui =>
        {
            if (_picked is null) return false;
            // as Kiln.Blocks' ServerUiView draws a window's rows in the shell's dialog (its game look): the notice, a field
            // under its label; the window's two button rows (Cancel, Save greeting) go to the foot
            ui.TextWrapped("Choose the greeting shown when players join Embervale.");
            ui.Spacing();
            var c = ui.Cursor;  // the field's label as ServerUiView.Label draws it
            var (_, lh) = ui.MeasureStyledText("Welcome message", GameTextStyle.UiSecondary, 19);
            ui.StyledText(c.ScreenX, c.ScreenY, "Welcome message", GameTextStyle.UiSecondary, 19);
            ui.SetCursor(c.X, c.Y + lh + 6 * UiGameLook.Scale.Scale);
            ui.TextBox("###kiln.sui.r.greeting", ref _greeting, "", 80, new UiWidgetOptions { Width = -1 });
            return true;
        };
        // the fixture's window has two button rows, as plate 14: Cancel (first: the safe choice, focused) and Save greeting
        // (last: the main action); laid out as ServerUiView.DrawPickedFoot does
        ServerSection.DrawPickedFoot = (ui, right, cy, appearing) =>
        {
            if (_picked is null) return false;
            var s = UiGameLook.Scale.Scale;
            (string Label, string Shown, UiButtonKind Kind)[] b =
                [("Cancel###kiln.sui.r.cancel", "Cancel", UiButtonKind.Secondary), ("Save greeting###kiln.sui.r.save", "Save greeting", UiButtonKind.Primary)];
            var widths = b.Select(x => Math.Max(170 * s, ui.MeasureStyledText(x.Shown, GameTextStyle.UiButton, 21).Width + 38 * s)).ToArray();
            var x = right - widths.Sum() - 12 * s * (b.Length - 1);
            for (var i = 0; i < b.Length; i++)
            {
                ui.PlaceNextWidget(x, cy - 24.5f * s, x + widths[i], cy + 24.5f * s);
                ui.ActionButton(b[i].Label, b[i].Kind, new UiWidgetOptions { DefaultFocus = i == 0 });
                if (i == 0 && appearing) ui.FocusKeyboardHere(-1);
                x += widths[i] + 12 * s;
            }
            return true;
        };
    }

    private static bool _all = true, _here = true;
    private static string? _picked;
    private static string _greeting = "Welcome to Embervale, Flameborn.";
    private static bool _bound;

    // ---- 03 Keys ----

    public static void Keys(PlateRun r) => Shell(r, ShellSection.Keys, _ =>
    {
        if (!_bound)
        {
            _bound = true;
            // the plate shows only its own owners: the preview's sample bindings (Program.cs Samples) go for this process
            foreach (var id in (string[])["frost-edge.wheel", "better-waypoints.place", "quick-stack.all", "glider-tweaks.boost"])
                KeyBindings.Find(id)?.Dispose();
            KeyBindings.Register("flame-altars.ledger", "F6", null, "Open altar ledger", "Flame Altars");
            KeyBindings.Register("flame-altars.pin", "Pad:X", null, "Pin nearest altar", "Flame Altars");
            KeyBindings.Register("hearth-home.ledger", "F6", null, "Open settlement ledger", "Hearth & Home");
            // KILN_C4_LONG=1 (a check render, not the plate): a long owner, a long action and a three-key chord
            if (Environment.GetEnvironmentVariable("KILN_C4_LONG") == "1")
            {
                // its owner's name sorts first, so its rows show without scrolling
                KeyBindings.Register("long.planner", "Ctrl+Shift+Alt+F12", null,
                    "Open the expedition planner's waypoint and supply overview for this world", "A Long Expedition Planner And Waystone Companion Of The Springlands");
                KeyBindings.Register("long.pad", "Pad:LB+RB+Y", null, "Mark every chest", "A Long Expedition Planner And Waystone Companion Of The Springlands");
            }
        }
        if (KilnShell.Provided(ShellSection.Keys) is PageKeys k)
        {
            k.RefreshForTests();
            if (k.Action("flame-altars.pin") is { } pin) k.StartCapture(pin, KeyDevice.Keyboard);
        }
    });

    // ---- 04 Server, 14 Server setup ----

    public static void Server(PlateRun r) => Shell(r, ShellSection.Server, _ => _picked = null);

    public static void ServerSetup(PlateRun r) => Shell(r, ShellSection.Server, _ =>
    {
        _picked = null;
        if (KilnShell.Provided(ShellSection.Server) is PageServer s) s.ShowDialog("setup");
    });

    // ---- 05 Conflicts ----

    public static void Conflicts(PlateRun r) => Shell(r, ShellSection.Conflicts);

    // ---- 06 Tools ----

    public static void Tools(PlateRun r) => Shell(r, ShellSection.Tools, _ =>
    {
        if (KilnShell.Provided(ShellSection.Tools) is PageTools t)
            t.SetLogForTests(
            [
                new LogRow("18:42:17", LogRowLevel.Info, "Embervale", "World session opened"),
                new LogRow("18:42:18", LogRowLevel.Info, "Kiln", "Mod catalog refreshed"),
                new LogRow("18:42:18", LogRowLevel.Warning, "The Gate", "Two changes overlap"),
                new LogRow("18:42:19", LogRowLevel.Error, "Workshop Orders", "Workshop Library is missing"),
                new LogRow("18:42:20", LogRowLevel.Info, "Flame Altars", "Altar ledger loaded"),
            ]);
    });
}
