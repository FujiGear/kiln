// SPDX-License-Identifier: MIT
// The mod UI kit (UiKit.cs, 0.2.0-dev.32.9): its layout is Kiln's pages' (the split, the book's parts), the shell's
// navigation rule (NavCue), the focus fill's inks, the sounds of hand-drawn areas (once per arrival, none for Kiln's own pages,
// which play theirs), the boxed tile's grounds, the empty state's place, and the images Kiln shares with mods (a mod's icon,
// the game's art): Kiln's own, so a mod's Dispose frees nothing. Over fake kiln.ui and kiln.ui.theme tables; no game, no ImGui.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln.FakeUi;
using Xunit;

#pragma warning disable KILNX033

namespace Kiln.UiKitTests;

public sealed class UiKitLayoutTests
{
    [Fact]
    public void TheSplitIsKilnsSystemPagesSplit()
    {
        // the shell's work area at 1920x1080 (plates 03-06): the book 356..1277, the inspector 1299..1848
        var k = new UiKit();
        var (book, info) = k.Split(new UiRect(356, 154, 1492, 804));
        Assert.Equal(new UiRect(356, 154, 921, 804), book);
        Assert.Equal(new UiRect(1299, 154, 549, 804), info);
        foreach (var s in new[] { 1f, 1.5f, 2f })
        {
            k.Scale = s;
            var area = new PageRect(100 * s, 50 * s, 1492 * s, 804 * s);
            var sys = SystemSplit.Of(area, s);
            var (b, i) = k.Split(new UiRect(area.X, area.Y, area.Width, area.Height));
            Assert.Equal(new UiRect(sys.Book.X, sys.Book.Y, sys.Book.Width, sys.Book.Height), b);
            Assert.Equal(new UiRect(sys.Info.X, sys.Info.Y, sys.Info.Width, sys.Info.Height), i);
        }
    }

    [Fact]
    public void TheBooksPartsAreTheCommandsPages()
    {
        // style.css .searchline (108 down, 30 in, 47 tall), .listwindow (168 down, 24 / 21 in, over the 60-unit foot)
        var k = new UiKit();
        var (search, list, foot) = k.BookLayout(new UiRect(356, 154, 921, 804));
        Assert.Equal(new UiRect(386, 262, 861, 47), search);
        Assert.Equal(new UiRect(380, 322, 876, 576), list);
        Assert.Equal(new UiRect(386, 898, 861, 60), foot);
        k.Scale = 2;
        var (s2, l2, f2) = k.BookLayout(new UiRect(0, 0, 1842, 1608));
        Assert.Equal(new UiRect(60, 216, 1722, 94), s2);
        Assert.Equal(new UiRect(48, 336, 1752, 1152), l2);
        Assert.Equal(new UiRect(60, 1488, 1722, 120), f2);
        // a book too small for its parts: no negative sizes
        var (_, tiny, _) = k.BookLayout(new UiRect(0, 0, 10, 10));
        Assert.Equal(0, tiny.Width);
        Assert.Equal(0, tiny.Height);
    }

    [Fact]
    public void SystemDrawIsTheKit()
    {
        // Kiln's system pages draw through the public kit: the same scale, the same tokens, the same text rhythm; the shell
        // plays its pages' sounds itself
        var d = new SystemDraw { S = 1.5f };
        Assert.Equal(1.5f, d.Kit.Scale);
        Assert.Same(d.T, d.Kit.Tokens);
        Assert.False(d.Kit.PlaysSounds);
        Assert.True(new UiKit().PlaysSounds);
        Assert.Equal(d.LinesIn(200, GameTextStyle.UiBody, 24, 1.36f), d.Kit.LinesIn(200, GameTextStyle.UiBody, 24, 1.36f));
        Assert.Equal(d.Line(GameTextStyle.UiCaption, 16), d.Kit.LineHeight(GameTextStyle.UiCaption, 16));
        Assert.Equal(16 * 1.2f * 1.5f, d.Kit.LineHeight(GameTextStyle.UiCaption, 16), 3);
        Assert.Equal(SystemDraw.InfoFoot, UiKit.InspectorFootUnits);
        Assert.Equal(SystemDraw.InfoSectionGap, UiKit.SectionGapUnits);
        Assert.True(UiKit.InspectorFootUnits > UiGameLook.Tokens.Metric(UiMetric.PanelPadding));
    }

    [Theory]
    [InlineData(false, false, false, false, false)]
    [InlineData(true, false, false, false, true)]   // nothing this frame: kept
    [InlineData(false, true, false, false, true)]   // a controller button shows it
    [InlineData(false, false, true, false, true)]   // a navigation key shows it
    [InlineData(true, false, false, true, false)]   // the mouse hides it
    [InlineData(false, true, false, true, true)]    // a button and the mouse in one frame: shown
    [InlineData(false, false, true, true, true)]
    public void NavigationShowsAsInKilnsMenu(bool was, bool pad, bool keys, bool mouse, bool next) =>
        Assert.Equal(next, NavCue.Next(was, pad, keys, mouse));

    [Fact]
    public void AControllerShowsNavigationByTheShellsFacts()
    {
        // the facts KilnShell reads (its B press too): a held button, or the right stick past half way (a list scrolled by it)
        static UiWidgetInput Live(PadButtons held, System.Numerics.Vector2 stick) =>
            new(UiInputDevice.Gamepad, UiGlyphFamily.Xbox, UiGlyphFamily.Auto, true, true, false, false, 0, 0, stick, held, 7, 3);
        Assert.Equal(0u, NavCue.PadHeld(Live(PadButtons.None, default)));
        Assert.Equal((uint)PadButtons.A, NavCue.PadHeld(Live(PadButtons.A, default)));
        Assert.Equal(1u << 31, NavCue.PadHeld(Live(PadButtons.None, new(0, 0.8f))));
        Assert.Equal(0u, NavCue.PadHeld(Live(PadButtons.None, new(0.3f, 0))));
        // the device changing to the controller this frame is no press of its own (the shell does not count it either)
        Assert.Equal(0u, NavCue.PadHeld(Live(PadButtons.None, default) with { DeviceFrame = 7 }));
    }

    [Fact]
    public void TextOverARowTakesTheFocusInksOnlyWhileTheFillShows()
    {
        var k = new UiKit();
        var focused = new UiWidgetState(UiWidgetResult.Focused, 0, 0, 10, 10, 1);
        var plain = new UiWidgetState(UiWidgetResult.Hovered, 0, 0, 10, 10, 1);
        k.NavVisible = false;
        Assert.False(k.FillShown(focused));
        Assert.Equal(UiToken.Ink, k.RowInk(focused));
        Assert.Equal(UiToken.Muted, k.RowInk(focused, UiToken.Muted));
        k.NavVisible = true;
        Assert.True(k.FillShown(focused));
        Assert.False(k.FillShown(plain));
        Assert.Equal(UiToken.FocusInk, k.RowInk(focused));
        Assert.Equal(UiToken.FocusSub, k.RowInk(focused, UiToken.Sub));
        Assert.Equal(UiToken.FocusSub, k.RowInk(focused, UiToken.CaptionGold));
        Assert.Equal(UiToken.Sub, k.RowInk(plain, UiToken.Sub));
    }

    [Fact]
    public void TheKitNeedsItsFrame()
    {
        var k = new UiKit();
        Assert.Throws<InvalidOperationException>(() => k.Draw);
        Assert.Throws<ArgumentNullException>(() => k.Begin(null!));
        Assert.Equal(1, k.TextGrow);
        var c = k.TokenColor(UiToken.Ink, 0.5f);
        Assert.Equal((byte)MathF.Round(k.Tokens[UiToken.Ink].A * 0.5f), c.A);
    }
}

[Collection(UiSerial.Name)]
public sealed unsafe class UiKitDrawTests : IDisposable
{
    private readonly IKilnBackend _previous;
    private ThemeNative.Table* _theme;
    private static UiNative.Item _item;
    private static readonly List<uint> Sounds = [];
    private static readonly List<(float X0, float Y0, float X1, float Y1, uint Color)> Rects = [];
    private static readonly List<(string Text, float X, float Y)> Texts = [];
    private static readonly List<ulong> Freed = [];
    private static ulong _nextImage = 500;

    public UiKitDrawTests()
    {
        _previous = Backend.Current;
        FakeUiTable.Install();
        ref var t = ref FakeUiTable.Table->Base.Base.Base;
        t.ImageLoad = &ImageLoad;
        t.ImageSize = &ImageSize;
        t.ImageFree = &ImageFree;
        ref var t3 = ref FakeUiTable.Table->Base;
        t3.GetItem = &GetItem;
        t3.SelectableEx = &Selectable;
        t3.DrawRectIn = &DrawRect;
        _theme = (ThemeNative.Table*)NativeMemory.AllocZeroed((nuint)sizeof(ThemeNative.Table));
        _theme->Header = new ServiceHeader { Size = (uint)sizeof(ThemeNative.Table), Version = 1 };
        _theme->GetTokens = &NoTokens;
        _theme->PushTokens = &PushTokens;
        _theme->Pop = &Pop;
        _theme->GetScale = &NoScale;
        _theme->Text = &Text;
        _theme->TextSize = &TextSize;
        _theme->GetArt = &NoArt;
        _theme->GetArtPath = &ArtPath;
        _theme->DrawNineSlice = &NineSlice;
        _theme->PlaySound = &Sound;
        FakeUiTable.Other[ThemeNative.Service] = (nint)_theme;
        Backend.Current = new FakeUiTable.Backend();
        UiNative.ResetForTests();
        ThemeNative.ResetForTests();
        WidgetsNative.ResetForTests();
        _item = default;
        Sounds.Clear();
        Rects.Clear();
        Texts.Clear();
        Freed.Clear();
    }

    public void Dispose()
    {
        FakeUiTable.Other.Remove(ThemeNative.Service);
        Backend.Current = _previous;
        UiNative.ResetForTests();
        ThemeNative.ResetForTests();
        WidgetsNative.ResetForTests();
        FakeUiTable.Free();
        NativeMemory.Free(_theme);
        _theme = null;
    }

    [Fact]
    public void AHandDrawnAreaSoundsOncePerArrival()
    {
        var k = new UiKit();
        var ui = new UiDraw();
        _item = new UiNative.Item { Hovered = 1, Visible = 1 };
        k.Begin(ui).Hit("##a", 0, 0, 100, 40);
        Assert.Equal([(uint)UiSound.Hover], Sounds);
        k.Begin(ui).Hit("##a", 0, 0, 100, 40);  // still on it: silent
        Assert.Single(Sounds);
        k.Begin(ui).Hit("##b", 0, 40, 100, 80);  // the next row
        Assert.Equal(2, Sounds.Count);
        // keyboard or controller focus lands on a row: its focus sound, only while navigation shows
        _item = new UiNative.Item { Focused = 1, Visible = 1 };
        k.NavVisible = false;
        k.Begin(ui).Hit("##c", 0, 80, 100, 120);
        Assert.Equal(2, Sounds.Count);
        FakeUiTable.Pressed.Add(UiKey.Down);  // a navigation key: navigation shows (the shell's rule)
        k.Begin(ui).Hit("##d", 0, 120, 100, 160);
        FakeUiTable.Pressed.Clear();
        Assert.True(k.NavVisible);
        Assert.Equal((uint)UiSound.Focus, Sounds[^1]);
        // Kiln's own pages (SystemDraw) play their own sounds: the kit stays silent for them
        var d = new SystemDraw { Ctx = new ShellPageContext(new ShellNav()) };
        d.Kit.BeginFor(ui, 1, true);
        _item = new UiNative.Item { Hovered = 1, Focused = 1, Visible = 1 };
        var count = Sounds.Count;
        d.Hit("##e", 0, 0, 10, 10);
        Assert.Equal(count, Sounds.Count);
    }

    [Fact]
    public void TwoBeginsInOneFrameDoNotReplayTheHoverSound()
    {
        // a page that begins its kit for each of two panels in one frame: the area hovered last frame is still known
        var k = new UiKit();
        var ui = new UiDraw();
        _item = new UiNative.Item { Hovered = 1, Visible = 1 };
        for (ulong frame = 10; frame < 14; frame++)
        {
            ui.Frame.Number = frame;
            k.Begin(ui).Hit("##a", 0, 0, 100, 40);
            k.Begin(ui);  // the second panel
        }
        Assert.Single(Sounds);
    }

    [Fact]
    public unsafe void AnInkKeepsTheTypeOfTheTokensItIsDrawnUnder()
    {
        // a window's own override (UiDraw.TokenOverride) leaves the revision as it is: its UiBody at 40 units must not reach
        // Kiln's pages through the shared ink cache, nor theirs reach it
        var t = UiGameLook.Defaults();
        var big = t;
        ((ThemeNative.TypeToken*)big.Type)[(int)GameTextStyle.UiBody - UiGameLook.FirstTypeStyle].Size = 40;
        UiTokens plain = new(t), window = new(big);
        Assert.Equal(plain.Revision, window.Revision);
        var a = UiKit.InkOf(plain, GameTextStyle.UiBody, UiToken.Sub);
        var b = UiKit.InkOf(window, GameTextStyle.UiBody, UiToken.Sub);
        Assert.NotSame(a, b);
        Assert.Same(a, UiKit.InkOf(new UiTokens(t), GameTextStyle.UiBody, UiToken.Sub));  // the same type: made once
        Assert.Same(a, SystemDraw.InkOf(plain, GameTextStyle.UiBody, UiToken.Sub));
    }

    [Fact]
    public void TheTileShowsTheCreamFillOnlyWithNavigation()
    {
        var k = new UiKit();
        var ui = new UiDraw();
        var t = k.Begin(ui).Tokens;
        var focused = new UiItem(0, 0, 100, 40, false, false, true, false, true, false, false, false);
        k.NavVisible = false;
        Assert.False(k.Tile(0, 0, 100, 40, false, focused));
        Assert.Equal(t[UiToken.Panel].Rgba, Rects[0].Color);
        Rects.Clear();
        k.NavVisible = true;
        Assert.True(k.Tile(0, 0, 100, 40, true, focused));
        Assert.Equal(t[UiToken.FocusFill].Rgba, Rects[0].Color);
        Assert.Equal(t[UiToken.Edge].Rgba, Rects[1].Color);
        Assert.Contains(Rects, r => r.Color == t[UiToken.SelectedBar].Rgba && r.X1 - r.X0 == 3);  // the selected row's bar
        Rects.Clear();
        var hovered = new UiItem(0, 0, 100, 40, true, false, false, false, true, false, false, false);
        k.Tile(0, 0, 100, 40, false, hovered);
        Assert.Equal(t[UiToken.Hover].Rgba, Rects[0].Color);
    }

    [Fact]
    public void TheEmptyStateSitsAtTheListsPadding()
    {
        var k = new UiKit();
        var ui = new UiDraw();
        k.Begin(ui);
        Assert.False(k.EmptyState(new UiRect(100, 200, 600, 400), "No item matches", "Try another word."));  // no button asked
        Assert.Equal(("No item matches", 139f, 236f), Texts[0]);  // 5 + 34 in, 2 + 34 down (the Mods and Commands pages)
        Assert.Equal("Try another word.", Texts[1].Text);
        Assert.True(Texts[1].Y > Texts[0].Y);
    }

    [Fact]
    public void AModsIconIsKilnsImage()
    {
        var img = ModIcons.Image(ModIcons.Default("kiln"));
        Assert.NotNull(img);
        Assert.True(img.KilnOwned);
        var handle = img.Handle;
        img.Dispose();  // a mod's Dispose of the shared picture frees nothing
        Assert.Equal(handle, img.Handle);
        Assert.DoesNotContain(handle, Freed);
        Assert.Same(img, ModIcons.Image(ModIcons.Default("kiln")));
        Assert.Throws<ArgumentNullException>(() => ModIcons.Image(null!));
    }

    [Fact]
    public void TheGamesArtIsAnImageOnceItIsReady()
    {
        var ready = UiGameLook.ArtAt("kit.test.ready");
        Assert.NotNull(ready);
        var img = ready.Image;
        Assert.NotNull(img);
        Assert.Equal(64, img.Width);
        Assert.Same(img, UiGameLook.ArtAt("kit.test.ready")!.Image);  // one image per picture
        img.Dispose();
        Assert.Equal(99ul, img.Handle);  // Kiln's: never freed by a mod
        Assert.Empty(Freed);
        Assert.Null(UiGameLook.ArtAt("kit.test.loading")!.Image);
    }

    // ---- the fakes ----

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static ulong ImageLoad(ulong owner, void* data, nuint len) => ++_nextImage;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static byte ImageSize(ulong h, uint* w, uint* hh)
    {
        *w = 256;
        *hh = 256;
        return 1;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void ImageFree(ulong h) => Freed.Add(h);

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void GetItem(UiNative.Item* it)
    {
        var size = it->Size;
        *it = _item;
        it->Size = size;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static byte Selectable(NativeStr label, byte selected, uint flags, float w, float h) => 0;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void DrawRect(uint layer, float x0, float y0, float x1, float y1, uint c, float r, float t) => Rects.Add((x0, y0, x1, y1, c));

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int NoTokens(ThemeNative.Tokens* t) => 1;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int PushTokens(ThemeNative.Override* o) => 0;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void Pop() { }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int NoScale(ThemeNative.Scale* s) => 1;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Text(uint style, float x, float y, NativeStr text, float size, uint flags, uint layer)
    {
        Texts.Add((text.ToString(), x, y));
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void TextSize(uint style, NativeStr text, float size, float* w, float* h)
    {
        var px = size > 0 ? size : 20;
        *w = (int)text.Len * px * 0.5f;
        *h = px * 1.2f;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int NoArt(uint art, ThemeNative.Art* a) => 1;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ArtPath(NativeStr path, ThemeNative.Art* a)
    {
        var p = path.ToString();
        var size = a->Size;
        *a = default;
        a->Size = size;
        if (p == "kit.test.ready")
        {
            a->State = 2;
            a->Image = 99;
            a->Width = a->Height = 64;
        }
        else a->State = 1;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int NineSlice(ulong image, ThemeNative.NineSlice* d) => 0;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Sound(uint s)
    {
        Sounds.Add(s);
        return 0;
    }
}
