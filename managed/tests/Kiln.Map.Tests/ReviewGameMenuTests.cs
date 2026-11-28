// SPDX-License-Identifier: MIT
// The review of lane MAP (dev.32, issue 154): the game's own map menu stays the game's unless a mod opts in (owner 11-27).
using System.Collections;
using System.Numerics;
using Kiln;
using Xunit;

namespace MapTests;

/// <summary>Owner 11-27: a plain right-click on empty map opens the game's own waypoint menu, so Kiln's popup must not take
/// it unless a mod opted in (cancelled or rebound the game's menu), even where an entry's scope matches.</summary>
public sealed class GameMenuStaysTheGamesTests : MapTestBase
{
    [Fact]
    public void WithEntriesButNoOptInEveryRightClickStaysTheGames()
    {
        var v = ViewOf(Data());
        Markers = [new MapMarkerRow(MarkerSource.Local, 7, new WorldPosition(5000, 0, 5000), "modA", "base:1")];
        MapMenu.Add(new MapMenuEntry("Remove base") { Scope = MapScope.OwnMarkers("base:") });
        MapMenu.Add(new MapMenuEntry("Teleport here") { Scope = MapScope.Ground });
        var clicks = new List<MapClick>();
        Action<MapClick> h = clicks.Add;
        Map.Clicked += h;
        Assert.False(MapRuntime.Press(MapButton.Right, KeyMods.None, v.WorldToScreen(new WorldPosition(3000, 0, 2000))));
        Assert.False(MapRuntime.Press(MapButton.Right, KeyMods.None, v.WorldToScreen(new WorldPosition(5000, 0, 5000))));
        T.RunAll();
        Assert.False(MapPopup.IsOpen);
        Assert.Equal(2, clicks.Count);
        Assert.All(clicks, c => Assert.False(c.OpenedMenu));
        Map.Clicked -= h;
    }
}

/// <summary>Owner 11-27: the game's map menu as a cancellable event and a trigger a mod can move it to (later wins, logged);
/// Kiln's popup on a plain right-click only where the game does not get it.</summary>
public sealed class GameMenuOptInTests : MapTestBase
{
    private Vector2 At(double x, double z) => ViewOf(Data()).WorldToScreen(new WorldPosition(x, 0, z));

    [Fact]
    public void OpeningCarriesThePressAndCancellingKeepsItFromTheGame()
    {
        Markers = [new MapMarkerRow(MarkerSource.Local, 7, new WorldPosition(5000, 0, 5000), "modA", "base:1")];
        MapMenu.Add(new MapMenuEntry("Remove base") { Scope = MapScope.OwnMarkers("base:") });
        var seen = new List<MapGameMenuOpening>();
        Action<MapGameMenuOpening> h = e =>
        {
            seen.Add(e);
            if (e.Click.Marker is not null) e.Cancel();
        };
        MapGameMenu.Opening += h;
        Assert.False(MapRuntime.Press(MapButton.Right, KeyMods.Alt, At(3000, 2000)));  // ground: not cancelled, the game's
        Assert.True(MapRuntime.Press(MapButton.Right, KeyMods.None, At(5000, 5000)));  // the marker: cancelled
        Assert.False(MapRuntime.Press(MapButton.Left, KeyMods.None, At(5000, 5000)));  // never for another button
        Assert.Equal(2, seen.Count);
        Assert.Equal(KeyMods.Alt, seen[0].Click.Mods);
        Assert.Equal(MapButton.Right, seen[0].Click.Button);
        Assert.Equal(3000, seen[0].Click.Position.X, 1);
        Assert.Null(seen[0].Click.Marker);
        Assert.False(seen[0].Cancelled);
        Assert.Equal("base:1", seen[1].Click.Marker!.Id);
        Assert.True(seen[1].Cancelled);
        Assert.Equal("modA", seen[1].CancelledBy);
        T.RunAll();
        Assert.True(MapPopup.IsOpen);  // the cancelled plain right-click on an entry's marker: Kiln's menu
        Assert.Equal("base:1", MapPopup.OpenClick!.Marker!.Id);
        MapGameMenu.Opening -= h;
        MapMenu.Close();
    }

    [Fact]
    public void ReboundToShiftThePlainRightClickIsKilnsAndShiftRightClickTheGames()
    {
        MapMenu.Add(new MapMenuEntry("Teleport here") { Scope = MapScope.Ground });
        var opening = new List<KeyMods>();
        Action<MapGameMenuOpening> h = e => opening.Add(e.Click.Mods);
        MapGameMenu.Opening += h;
        var b = MapGameMenu.Rebind(MapTrigger.RightClickWith(KeyMods.Shift));
        Assert.True(b.Ok);
        Assert.Equal(MapTrigger.RightClickWith(KeyMods.Shift), MapGameMenu.Trigger);
        Assert.Equal("modA", MapGameMenu.SetBy);
        Assert.True(MapRuntime.Press(MapButton.Right, KeyMods.None, At(3000, 2000)));    // Kiln's
        Assert.False(MapRuntime.Press(MapButton.Right, KeyMods.Shift, At(3000, 2000)));  // the game's trigger
        Assert.True(MapRuntime.Press(MapButton.Right, KeyMods.Ctrl, At(3000, 2000)));    // neither: kept from the game
        Assert.False(MapRuntime.Press(MapButton.Right, KeyMods.None, new Vector2(5, 5))); // off the map: the game's
        Assert.Equal(new[] { KeyMods.Shift }, opening);                                   // only at the game's trigger
        b.Dispose();
        Assert.Null(MapGameMenu.Trigger);
        Assert.Null(MapGameMenu.SetBy);
        Assert.False(MapRuntime.Press(MapButton.Right, KeyMods.Ctrl, At(3000, 2000)));   // the game's again
        MapGameMenu.Opening -= h;
        T.RunAll();
        MapMenu.Close();
    }

    [Fact]
    public void LaterWinsIsLoggedAndTakingItBackFallsToTheOneBefore()
    {
        MapMenuModel.TestCaller = ("modA", "Mod A");
        var a = MapGameMenu.Rebind(MapTrigger.RightClickWith(KeyMods.Ctrl));
        MapMenuModel.TestCaller = ("modB", "Mod B");
        var b = MapGameMenu.Rebind(MapTrigger.Never);
        Assert.True(MapGameMenu.Trigger!.IsNever);
        Assert.Equal("modB", MapGameMenu.SetBy);
        Assert.Contains(Logs, l => l.Contains("opens on never now (modB; it overrides modA's Ctrl+right-click"));
        Assert.True(MapRuntime.Press(MapButton.Right, KeyMods.Ctrl, At(3000, 2000)));  // never: every right-click kept
        b.Dispose();
        Assert.Equal("modA", MapGameMenu.SetBy);
        Assert.False(MapRuntime.Press(MapButton.Right, KeyMods.Ctrl, At(3000, 2000)));
        Assert.Contains(Logs, l => l.Contains("opens on Ctrl+right-click now (modA)"));
        a.Dispose();
        Assert.Contains(Logs, l => l.Contains("the game's again"));
        T.RunAll();
    }

    [Fact]
    public void AThrowingOpeningHandlerCancelsNothingAndGoesAfterFiveFaults()
    {
        var calls = 0;
        Action<MapGameMenuOpening> bad = _ =>
        {
            calls++;
            throw new InvalidOperationException("opening boom");
        };
        MapGameMenu.Opening += bad;
        for (var i = 0; i < 7; i++) Assert.False(MapRuntime.Press(MapButton.Right, KeyMods.None, At(3000, 2000)));
        Assert.Equal(MapGameMenu.FaultLimit, calls);
        Assert.Contains(Logs, l => l.Contains("opening boom"));
        Assert.Contains(Logs, l => l.Contains("Opening handler failed 5 times in a row: it was removed"));
        T.RunAll();
    }

    [Fact]
    public void TriggersAreTheRightButtonWithCtrlShiftOrAlt()
    {
        Assert.Same(MapTrigger.RightClick, MapTrigger.RightClickWith(KeyMods.None));
        Assert.True(MapTrigger.RightClickWith(KeyMods.Shift).Matches(MapButton.Right, KeyMods.Shift));
        Assert.False(MapTrigger.RightClickWith(KeyMods.Shift).Matches(MapButton.Right, KeyMods.Shift | KeyMods.Ctrl));
        Assert.False(MapTrigger.RightClickWith(KeyMods.Shift).Matches(MapButton.Middle, KeyMods.Shift));
        Assert.False(MapTrigger.Never.Matches(MapButton.Right, KeyMods.None));
        Assert.Equal("Ctrl+Shift+right-click", MapTrigger.RightClickWith(KeyMods.Ctrl | KeyMods.Shift).ToString());
        Assert.Throws<ArgumentException>(() => MapTrigger.RightClickWith(KeyMods.PadLB));
        Assert.Throws<ArgumentNullException>(() => MapGameMenu.Rebind(null!));
    }
}
