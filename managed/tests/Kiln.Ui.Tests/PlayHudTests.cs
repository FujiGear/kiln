// SPDX-License-Identifier: MIT
// EMBER #21 (0.2.0-dev.32.2): mod UI shown only on the play HUD. RenderFrameEvent.PlayHud draws pixels like Draw but nothing
// while a known game menu covers the world (the screens World leaves out); PlayHudShown says which; Draw still draws over
// everything. A HudLine with PlayHudOnly is left out on those screens. GameScreen.CoversWorld is the same test for any other
// mod UI. In the text chat, on a screen Kiln does not know and without a screen state everything draws as before.
using System.Numerics;
using Kiln;
using Kiln.FakeUi;
using WorldOverMenusTestSuite;
using Xunit;

namespace PlayHudTestSuite;

[Collection(UiSerial.Name)]
public sealed unsafe class PlayHudTests : IDisposable
{
    private readonly IKilnBackend _previous;

    public PlayHudTests()
    {
        _previous = Backend.Current;
        FakeUiTable.Install();
        CountingRender.Install();
        Backend.Current = new CountingRender.Backend();
        RenderNative.ResetForTests();
        UiNative.ResetForTests();
    }

    public void Dispose()
    {
        Backend.Current = _previous;
        RenderNative.ResetForTests();
        UiNative.ResetForTests();
        CountingRender.Free();
        FakeUiTable.Free();
    }

    private static GameScreen Screen(GameUiState state, HudScreen hud) =>
        new(state, hud, GameScreen.KindOf(state, hud, 0), 0, null, 0, 1);

    private static RenderFrameEvent Frame(GameScreen? screen) => new()
    {
        Width = 1920, Height = 1080, Scale = 1,
        Camera = new RenderCamera(new WorldPosition(0, 0, 0), Quaternion.Identity, MathF.PI / 3),
        ScreenSnapshot = screen,
    };

    private static (int Submitted, (float, float) Measured) DrawAll(RenderFrameEvent ev, RenderDraw d)
    {
        CountingRender.Clear();
        ev.Draw.Begin();
        try
        {
            d.Line(0, 0, 10, 10, Color.Red);
            d.Text(5, 5, "hp 100");
            d.FillRect(0, 0, 4, 4, Color.Red);
            d.Circle(8, 8, 3, Color.Red);
            return (CountingRender.All, d.MeasureText("hp 100"));
        }
        finally
        {
            ev.Draw.End();
        }
    }

    public static TheoryData<GameUiState, HudScreen> Menus => new()
    {
        { GameUiState.Play, HudScreen.Map },
        { GameUiState.Play, HudScreen.InGameMenu },
        { GameUiState.Play, HudScreen.Backpack },
        { GameUiState.Play, HudScreen.PlayerCrafting },
        { GameUiState.Play, HudScreen.StationBasedCrafting },
        { GameUiState.Play, HudScreen.NpcCrafting },
        { GameUiState.Play, HudScreen.FactoryCrafting },
        { GameUiState.Play, HudScreen.Character },
        { GameUiState.Play, HudScreen.CharacterCustomization },
        { GameUiState.Play, HudScreen.Journal },
        { GameUiState.Play, HudScreen.SkillTree },
        { GameUiState.Play, HudScreen.SkillTreeRespec },
        { GameUiState.Play, HudScreen.StorageChest },
        { GameUiState.Play, HudScreen.ReadOnlyLootChest },
        { GameUiState.Play, HudScreen.CommerceProductChest },
        { GameUiState.Play, HudScreen.NpcDialog },
        { GameUiState.Play, HudScreen.SystemMenu },
        { GameUiState.Play, HudScreen.SettingsMenu },
        { GameUiState.Preload, HudScreen.Invalid },
        { GameUiState.PreGame, HudScreen.Invalid },
        { GameUiState.Load, HudScreen.Invalid },
        { GameUiState.LoreIntro, HudScreen.Invalid },
        { GameUiState.LoreOutro, HudScreen.Invalid },
        { GameUiState.Credits, HudScreen.Invalid },
    };

    [Theory]
    [MemberData(nameof(Menus))]
    public void PlayHud_draws_nothing_over_a_game_menu_and_Draw_still_does(GameUiState state, HudScreen hud)
    {
        var playing = Frame(Screen(GameUiState.Play, HudScreen.InGame));
        Assert.True(playing.PlayHudShown);
        var (shown, measured) = DrawAll(playing, playing.PlayHud);
        Assert.Equal(4, shown);

        var ev = Frame(Screen(state, hud));
        Assert.False(ev.PlayHudShown);
        Assert.True(ev.Screen.CoversWorld);
        var (hidden, measuredHidden) = DrawAll(ev, ev.PlayHud);
        Assert.Equal(0, hidden);
        Assert.Equal(measured, measuredHidden);  // a layout computed from it does not change
        Assert.Equal(4, DrawAll(ev, ev.Draw).Submitted);
        var always = new HudLine("fps", HudAnchor.TopLeft, null);
        var hudOnly = new HudLine("hp", HudAnchor.TopLeft, null) { PlayHudOnly = true };
        Assert.Equal([always], UiEngine.HudShown([always, hudOnly], ev.Screen));
    }

    public static TheoryData<GameUiState, HudScreen> Drawn => new()
    {
        { GameUiState.Play, HudScreen.InGame },
        { GameUiState.Play, HudScreen.NoUi },
        { GameUiState.Play, HudScreen.TextChat },
        { GameUiState.None, HudScreen.Invalid },
        { GameUiState.Play, (HudScreen)250 },  // a screen Kiln does not know
    };

    [Theory]
    [MemberData(nameof(Drawn))]
    public void PlayHud_draws_on_the_hud_in_the_chat_and_on_unknown_screens(GameUiState state, HudScreen hud)
    {
        var ev = Frame(Screen(state, hud));
        Assert.True(ev.PlayHudShown);
        Assert.False(ev.Screen.CoversWorld);
        Assert.Equal(4, DrawAll(ev, ev.PlayHud).Submitted);
    }

    [Fact]
    public void Without_a_screen_state_PlayHud_draws_as_Draw()
    {
        var ev = Frame(null);
        Assert.True(ev.PlayHudShown);
        Assert.Equal(4, DrawAll(ev, ev.PlayHud).Submitted);
    }

    [Fact]
    public void PlayHud_draws_nothing_outside_the_handler()
    {
        var ev = Frame(Screen(GameUiState.Play, HudScreen.InGame));
        CountingRender.Clear();
        ev.PlayHud.Text(1, 1, "late");
        Assert.Equal(0, CountingRender.All);
    }

    [Fact]
    public void Play_hud_only_lines_are_left_out_over_a_game_menu()
    {
        var always = new HudLine("fps", HudAnchor.TopLeft, null);
        var hudOnly = new HudLine("hp", HudAnchor.TopLeft, null) { PlayHudOnly = true };
        Assert.False(always.PlayHudOnly);
        HudLine[] lines = [always, hudOnly];
        Assert.Equal(lines, UiEngine.HudShown(lines, Screen(GameUiState.Play, HudScreen.InGame)));
        Assert.Equal(lines, UiEngine.HudShown(lines, Screen(GameUiState.Play, HudScreen.TextChat)));
        Assert.Equal(lines, UiEngine.HudShown(lines, null));
        Assert.Equal([always], UiEngine.HudShown(lines, Screen(GameUiState.Play, HudScreen.Map)));
        Assert.Equal([always], UiEngine.HudShown(lines, Screen(GameUiState.Play, HudScreen.InGameMenu)));
        Assert.Equal([always], UiEngine.HudShown(lines, Screen(GameUiState.PreGame, HudScreen.Invalid)));
    }
}
