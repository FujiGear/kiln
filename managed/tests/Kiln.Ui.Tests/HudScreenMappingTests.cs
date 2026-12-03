// SPDX-License-Identifier: MIT
using Kiln;
using Kiln.FakeUi;
using Xunit;

namespace UiInventoryTestSuite;

[Collection(UiSerial.Name)]
public sealed unsafe class HudScreenMappingTests : IDisposable
{
    private sealed class Offline : IKilnBackend
    {
        public string Version => "test";
        public bool IsTickThread => true;
        public bool HasFeature(string name) => false;
        public void Log(ulong owner, LogLevel level, string text) { }
        public nint Service(string name, uint minVersion) => 0;
    }

    private readonly IKilnBackend _previous = Backend.Current;
    private readonly Func<uint>? _previousTarget = UiNative.ScreenTargetOverride;
    private readonly delegate* unmanaged[Cdecl]<UiNative.Popups*, int> _previousPopups = UiNative.PopupsOverride;

    public HudScreenMappingTests()
    {
        // Other UI fixtures own and free their native tables. This fixture serves only its enum table.
        UiNative.ResetForTests();
        UiNative.ScreenTargetOverride = null;
        UiNative.PopupsOverride = null;
        Backend.Current = new Offline();
    }

    public void Dispose()
    {
        UiNative.ResetForTests();
        UiNative.ScreenTargetOverride = _previousTarget;
        UiNative.PopupsOverride = _previousPopups;
        Backend.Current = _previous;
    }

    [Fact]
    public void One_unknown_screen_does_not_hold_other_named_screens()
    {
        var previous = Backend.Current;
        try
        {
            Backend.Current = new HudReflectionBackend(previous, new FakeHudTypes(("FutureScreen", 5), ("Backpack", 200)));
            Assert.False(HudScreenNames.TryFrom(5, out _, out _));
            Assert.True(HudScreenNames.TryFrom(200, out var hud, out _));
            Assert.Equal(HudScreen.Backpack, hud);
        }
        finally { Backend.Current = previous; }
    }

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
    [InlineData(HudScreen.RedeemCommerceProducts)]
    [InlineData(HudScreen.CommerceProductChest)]
    [InlineData(HudScreen.ItemTinting)]
    [InlineData(HudScreen.TextChat)]
    [InlineData(HudScreen.Social)]
    [InlineData(HudScreen.ShroudForge)]
    [InlineData(HudScreen.CharacterCustomization)]
    [InlineData(HudScreen.Rename)]
    [InlineData(HudScreen.TakeScreenshot)]
    [InlineData(HudScreen.InfoPopup)]
    [InlineData(HudScreen.NewCommerceUnlock)]
    [InlineData(HudScreen.NoUi)]
    [InlineData(HudScreen.TechGallery)]
    [InlineData(HudScreen.YcPlayground)]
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

    [Theory]
    [InlineData("FutureScreen", 5u)]
    [InlineData("FutureScreen", 45u)]
    [InlineData("5", 5u)]
    [InlineData("45", 45u)]
    public void A_future_name_does_not_reuse_an_old_screens_number(string name, uint raw)
    {
        var previous = Backend.Current;
        try
        {
            Backend.Current = new HudReflectionBackend(previous, new FakeHudTypes((name, raw)));
            Assert.False(HudScreenNames.TryFrom(raw, out _, out var why));
            Assert.Contains("keen::HudScreenType", why);
        }
        finally { Backend.Current = previous; }
    }

    [Theory]
    [InlineData(256u)]
    [InlineData(uint.MaxValue)]
    public void A_wide_native_value_is_not_truncated_to_a_screen_id(uint raw)
    {
        var previous = Backend.Current;
        try
        {
            Backend.Current = new HudReflectionBackend(previous, new FakeHudTypes(("Map", raw)));
            Assert.False(HudScreenNames.TryFrom(raw, out _, out _));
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
    public void The_mapping_is_read_again_for_another_types_table()
    {
        // The map is kept per kiln.types type (screens are mapped every UI frame): a new table must not reuse the old one.
        var previous = Backend.Current;
        try
        {
            Backend.Current = new HudReflectionBackend(previous, new FakeHudTypes(("Map", 200)));
            Assert.True(HudScreenNames.TryFrom(200, out var first, out _));
            Assert.True(HudScreenNames.TryFrom(200, out var again, out _));
            Assert.Equal(HudScreen.Map, first);
            Assert.Equal(HudScreen.Map, again);
            Backend.Current = new HudReflectionBackend(previous, new FakeHudTypes(("Backpack", 200)));
            Assert.True(HudScreenNames.TryFrom(200, out var next, out _));
            Assert.Equal(HudScreen.Backpack, next);
            Backend.Current = new HudReflectionBackend(previous, null);
            Assert.False(HudScreenNames.TryFrom(200, out _, out var why));
            Assert.Contains("keen::HudScreenType", why);
        }
        finally { Backend.Current = previous; }
    }

    [Fact]
    public void Inventory_marks_follow_the_screen_name_not_its_old_number()
    {
        var previous = Backend.Current;
        try
        {
            // InGame renumbered to 200, and 1 (InGame's old number) is now a screen without marks.
            Backend.Current = new HudReflectionBackend(previous, new FakeHudTypes(("InGame", 200), ("SystemMenu", 1), ("FactoryCrafting", 3)));
            Assert.True(UiInventoryBridge.MarkScreen(new UiNative.Screen { Size = 1, UiState = 7, HudScreen = 200 }));
            Assert.True(UiInventoryBridge.MarkScreen(new UiNative.Screen { Size = 1, UiState = 7, HudScreen = 3 }));
            Assert.False(UiInventoryBridge.MarkScreen(new UiNative.Screen { Size = 1, UiState = 7, HudScreen = 1 }));
            Assert.False(UiInventoryBridge.MarkScreen(new UiNative.Screen { Size = 1, UiState = 7, HudScreen = 4 }));  // not named here
            Assert.False(UiInventoryBridge.MarkScreen(new UiNative.Screen { Size = 1, UiState = 2, HudScreen = 200 }));  // outside play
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
