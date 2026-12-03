// SPDX-License-Identifier: MIT
// Ui.GameHints and Ui.GameCompass (0.2.0-dev.32.13) without the game: kiln.ui.gamehud's struct layouts, what an entry hands
// kiln-core (its label cut at a character, the modifiers of each half), and where a bearing sits on the game's compass.
// kiln-core's half (the binding record, the bar) is native/core/tests/ui_gamehud_test.cpp.
#pragma warning disable KILNX033 // UiScaleInfo: Kiln's own experimental surface
using Xunit;

namespace Kiln.GameHudTests;

public sealed unsafe class GameHudTests
{
    [Fact]
    public void NativeLayoutsMatchTheHeader()
    {
        Assert.Equal(152, sizeof(GameHudNative.Hint));  // kiln_ui_gamehud.h's static_asserts
        Assert.Equal(40, sizeof(GameHudNative.State));
        Assert.Equal(24, sizeof(GameHudNative.Table));
    }

    [Fact]
    public void AnEntryHandsEachHalfItsOwnModifiers()
    {
        var h = new GameHint("Deposit") { Key = new KeyChord('G', KeyMods.Ctrl), Pad = new KeyChord(0x20C, KeyMods.PadLB) };
        var n = GameHintsRuntime.ToNative(h, h.Key, h.Pad, "en-us");
        Assert.Equal((uint)'G', n.Key);
        Assert.Equal((uint)KeyMods.Ctrl, n.KeyMods);
        Assert.Equal(0x20Cu, n.Pad);
        Assert.Equal((uint)KeyMods.PadLB, n.PadMods);
        Assert.Equal(7u, n.LabelLen);
        Assert.Equal((byte)'D', n.Label[0]);
    }

    [Fact]
    public void ALongLabelIsCutAtAWholeCharacter()
    {
        var text = new string('a', 127) + "é";  // 129 bytes: the 2-byte é would be split at 128
        var n = GameHintsRuntime.ToNative(new GameHint(text), new KeyChord('G', KeyMods.None), KeyChord.None, "en-us");
        Assert.Equal(127u, n.LabelLen);
        Assert.Equal("the label is over 128 UTF-8 bytes (*)", GameHintsRuntime.LabelProblem(new UiText(text)));
        Assert.Equal("the label is empty (*)", GameHintsRuntime.LabelProblem(new UiText("")));
        Assert.Null(GameHintsRuntime.LabelProblem(UiText.Of(("en-us", "Sort"), ("de-de", "Sortieren"))));
    }

    [Fact]
    public void TheWheelHasNoKeyCap()
    {
        var (key, pad) = GameHintsRuntime.Halves(new GameHint("Zoom") { Key = new KeyChord(0x100, KeyMods.None), Pad = new KeyChord(0x20F, KeyMods.None) });
        Assert.Equal(KeyChord.None, key);
        Assert.Equal(0x20Fu, pad.VirtualKey);
    }

    [Fact]
    public void BearingsAreRelativeToTheHeadingRightPositive()
    {
        var at = new WorldPosition(0, 0, 0);
        // looking north (+z): east (+x) is a quarter turn to the right, west to the left, south at the back
        Assert.Equal(Math.PI / 2, GameCompassRuntime.RelativeBearing(at, new WorldPosition(10, 0, 0), 0), 6);
        Assert.Equal(-Math.PI / 2, GameCompassRuntime.RelativeBearing(at, new WorldPosition(-10, 0, 0), 0), 6);
        Assert.Equal(Math.PI, Math.Abs(GameCompassRuntime.RelativeBearing(at, new WorldPosition(0, 0, -10), 0)), 6);
        // looking east: north is a quarter turn to the left; across 0/360
        Assert.Equal(-Math.PI / 2, GameCompassRuntime.RelativeBearing(at, new WorldPosition(0, 0, 10), 90), 6);
        Assert.Equal(Math.PI / 18, GameCompassRuntime.RelativeBearing(at, new WorldPosition(0, 0, 10), 350), 6);
    }

    [Fact]
    public void APlaceIsOnTheCompassWithinItsEnds()
    {
        var layout = (Y: 44f, UnitsPerRadian: 314f / (MathF.PI / 2), HalfSpan: 1.36f);
        // an eighth of a turn right: 157 UI units right of the centre (a quarter turn is past the ends, 1.36 rad)
        Assert.True(GameCompassRuntime.Place(2560, 1440, 1440 / 1080f, layout, Math.PI / 4, out var p));
        Assert.Equal(1280 + 157 * (1440 / 1080f), p.Center.X, 1);
        Assert.Equal(44 * (1440 / 1080f), p.Center.Y, 2);
        Assert.False(GameCompassRuntime.Place(2560, 1440, 1, layout, 1.4, out _));  // past the compass's end
        Assert.Equal(1440 / 1080f, GameCompassRuntime.PixelsPerUnit(2560, 1440, new UiScaleInfo(1, 1, 1, 1, 1, 1920, 1080, false)));
        Assert.Equal(1.5f, GameCompassRuntime.PixelsPerUnit(2560, 1440, new UiScaleInfo(1, 1.5f, 1, 1, 1, 1920, 1080, true)));
    }

    [Fact]
    public void DisplayNamesAreNeverNull()
    {
        Assert.Equal("Compass mark", new GameCompassMark(new WorldPosition(1, 2, 3)).DisplayName);
        Assert.Equal("Home", new GameCompassMark(new WorldPosition(1, 2, 3)) { Label = "Home" }.DisplayName);
        Assert.Equal("Sort", new GameHint("Sort").DisplayName);
    }
}
