// SPDX-License-Identifier: MIT
using Kiln;
using Kiln.FakeUi;
using Xunit;

namespace UiInventoryTestSuite;

[Collection(UiSerial.Name)]
public sealed class HudScreenMappingTests
{
    [Theory]
    [InlineData(HudScreen.Invalid)]
    [InlineData(HudScreen.InGame)]
    [InlineData(HudScreen.SystemMenu)]
    [InlineData(HudScreen.SettingsMenu)]
    [InlineData(HudScreen.InGameMenu)]
    [InlineData(HudScreen.Map)]
    [InlineData(HudScreen.Journal)]
    [InlineData(HudScreen.Character)]
    [InlineData(HudScreen.PlayerCrafting)]
    [InlineData(HudScreen.Backpack)]
    [InlineData(HudScreen.SkillTree)]
    [InlineData(HudScreen.SkillTreeRespec)]
    [InlineData(HudScreen.FlameAltar)]
    [InlineData(HudScreen.AltarUpgrade)]
    [InlineData(HudScreen.FlameUpgrade)]
    [InlineData(HudScreen.AltarDeactivate)]
    [InlineData(HudScreen.AltarReskill)]
    [InlineData(HudScreen.AltarItemPickup)]
    [InlineData(HudScreen.LoreReading)]
    [InlineData(HudScreen.Signpost)]
    [InlineData(HudScreen.LogicEditor)]
    [InlineData(HudScreen.ReadOnlyLootChest)]
    [InlineData(HudScreen.StorageChest)]
    [InlineData(HudScreen.Collection)]
    [InlineData(HudScreen.FeedingStation)]
    [InlineData(HudScreen.StationBasedCrafting)]
    [InlineData(HudScreen.NpcDialog)]
    [InlineData(HudScreen.NpcCrafting)]
    [InlineData(HudScreen.FactoryCrafting)]
    [InlineData(HudScreen.BlueprintMultiTool)]
    [InlineData(HudScreen.BlueprintMultiToolMaterialCatalog)]
    [InlineData(HudScreen.OvergrowthMultiTool)]
    [InlineData(HudScreen.DecayMultiTool)]
    [InlineData(HudScreen.ScrewdriverMultiToolBuildingMode)]
    [InlineData(HudScreen.ScrewdriverMultiToolGraphManager)]
    [InlineData(HudScreen.ScrewdriverMultiToolEntityConfig)]
    [InlineData(HudScreen.TerraformingSideMenu)]
    [InlineData(HudScreen.NpcSummonerMenu)]
    [InlineData(HudScreen.UserFeedback)]
    [InlineData(HudScreen.TwitchDrops)]
    public void A_screen_is_read_by_name_when_the_game_renumbers_it(HudScreen hud)
    {
        var previous = Backend.Current;
        try
        {
            Backend.Current = new HudReflectionBackend(previous, new FakeHudTypes((hud.ToString(), 200)));
            var s = new UiNative.Screen { UiState = 7, HudScreen = 200, Frame = 1 };
            var screen = GameScreen.From(s);
            Assert.Equal(hud, screen.Hud);
            Assert.Equal(GameUiState.Play, screen.State);
            Assert.Equal(GameScreen.KindOf(GameUiState.Play, hud, 0), screen.Kind);
        }
        finally { Backend.Current = previous; }
    }

    [Fact]
    public void Ambiguous_numbers_are_not_a_screen()
    {
        var previous = Backend.Current;
        try
        {
            Backend.Current = new HudReflectionBackend(previous, new FakeHudTypes(("Map", 5), ("Backpack", 5)));
            Assert.False(HudScreenNames.TryFrom(5, out _, out var why));
            Assert.Contains("ambiguous", why);
        }
        finally { Backend.Current = previous; }
    }

    [Fact]
    public void A_future_name_does_not_reuse_an_old_screens_number()
    {
        var previous = Backend.Current;
        try
        {
            Backend.Current = new HudReflectionBackend(previous, new FakeHudTypes(("FutureScreen", 5)));
            Assert.False(HudScreenNames.TryFrom(5, out _, out var why));
            Assert.Contains("keen::HudScreenType", why);
        }
        finally { Backend.Current = previous; }
    }

    [Fact]
    public void A_menu_outside_play_does_not_need_the_in_game_screen_enum()
    {
        var previous = Backend.Current;
        try
        {
            Backend.Current = new HudReflectionBackend(previous, null);
            var s = new UiNative.Screen { UiState = (byte)GameUiState.PreGame, HudScreen = 255, Frame = 1 };
            Assert.Equal(ScreenKind.MainMenu, GameScreen.From(s).Kind);
            Assert.Equal(HudScreen.Invalid, GameScreen.From(s).Hud);
        }
        finally { Backend.Current = previous; }
    }

    [Fact]
    public void A_play_screen_without_reflection_is_not_guessed_from_the_old_number()
    {
        var previous = Backend.Current;
        try
        {
            Backend.Current = new HudReflectionBackend(previous, null);
            var s = new UiNative.Screen { UiState = 7, HudScreen = 5, Frame = 1 };
            Assert.Equal(GameScreen.None, GameScreen.From(s));
        }
        finally { Backend.Current = previous; }
    }
}
