// SPDX-License-Identifier: MIT
// The Kiln shell without a game (KilnShell.cs, ShellLegacyPages.cs): where its header, rail, work area and hint bar go at
// 1920x1080, 3440x1440 and 3840x2160 (DESIGN.md "Canvas and backdrop": 72-unit insets, a 254-unit rail, a 1992-unit bounded
// work area with the world showing at the sides of an ultrawide display); the scale giving way on a small canvas; the
// window thread's keys (Q / E, Escape as Back only with the native Back claim, letters for the pages, nothing while closed,
// typing or with a modifier); every section has a page today (today's pages until the page lanes land).
using Xunit;

#pragma warning disable KILNX033 // the redesign's experimental surface

namespace Kiln.KilnShellTests;

public sealed class LayoutTests
{
    private static readonly UiTokens T = UiGameLook.Tokens;  // Kiln's defaults (no kiln.ui.theme in tests)

    private static void Near(float expected, float actual) => Assert.Equal(expected, actual, 2);

    [Fact]
    public void At1080pTheShellIsThePlatesPixelForPixel()
    {
        var l = ShellLayout.Compute(1920, 1080, 1, T);
        Near(1, l.Scale);
        Near(72, l.Inset);
        Assert.Equal(new PageRect(0, 0, 1920, 112), l.Header);
        Assert.Equal(new PageRect(0, 996, 1920, 84), l.Footer);
        // plate 01: the rail from 72 to 326, 154 to 958; the work area from 356 to 1848
        Assert.Equal(new PageRect(72, 154, 254, 804), l.Rail);
        Assert.Equal(new PageRect(356, 154, 1492, 804), l.Content);
    }

    [Fact]
    public void AnUltrawideDisplayCentresTheBoundedWorkArea()
    {
        // 3440x1440 at 4/3 pixels per unit: a 2580-unit canvas, 294 units of world at each side (plate 07)
        var l = ShellLayout.Compute(3440, 1440, 4f / 3, T);
        Near(294 * 4f / 3, l.Inset);
        Near(294 * 4f / 3, l.Rail.X);
        Near(3440 - 294 * 4f / 3, l.Content.Right);
        Near(1992 * 4f / 3, l.Content.Right - l.Rail.X);
        Near(3440, l.Header.Width);  // the bars stay full width
        Near(84 * 4f / 3, l.Footer.Height);
    }

    [Fact]
    public void FourKIsTheSameLayoutAtTwiceThePixels()
    {
        var a = ShellLayout.Compute(1920, 1080, 1, T);
        var b = ShellLayout.Compute(3840, 2160, 2, T);
        Assert.Equal(new PageRect(a.Rail.X * 2, a.Rail.Y * 2, a.Rail.Width * 2, a.Rail.Height * 2), b.Rail);
        Assert.Equal(new PageRect(a.Content.X * 2, a.Content.Y * 2, a.Content.Width * 2, a.Content.Height * 2), b.Content);
    }

    [Theory]
    // a large Kiln size on a small display: the canvas keeps the shell's minimum
    [InlineData(1920, 1080, 1.5f, 1.5f)]
    [InlineData(1280, 720, 1.5f, 1f)]
    [InlineData(1920, 1200, 1f, 1f)]
    [InlineData(1920, 1080, 0f, 1f)]  // no scale known: the display rule
    public void TheScaleGivesWayToTheMinimumCanvas(float w, float h, float asked, float expected)
    {
        Near(expected, ShellLayout.Fit(w, h, asked));
        var l = ShellLayout.Compute(w, h, asked, T);
        Assert.True(w / l.Scale >= ShellLayout.MinCanvasWidth - 0.01f);
        Assert.True(h / l.Scale >= ShellLayout.MinCanvasHeight - 0.01f);
        Assert.True(l.Content.Width > 0);
    }
}

public sealed class KeyTests : IDisposable
{
    public void Dispose() => KilnShell.SetForTests(false, false);

    private const uint Q = 0x51, E = 0x45, S = 0x53, Esc = 0x1B;

    [Fact]
    public void QAndEStepTheSectionsAndAreTheShells()
    {
        KilnShell.SetForTests(open: true, nativeBack: false);
        Assert.True(KilnShell.Key(E, KeyMods.None, down: true, repeat: false, pad: false));
        Assert.True(KilnShell.Key(E, KeyMods.None, true, false, false));
        Assert.True(KilnShell.Key(Q, KeyMods.None, true, false, false));
        Assert.False(KilnShell.Key(E, KeyMods.None, down: false, repeat: false, pad: false));  // a release
        Assert.False(KilnShell.Key(E, KeyMods.None, true, repeat: true, pad: false));           // a held key's repeat
        Assert.False(KilnShell.Key(E, KeyMods.Ctrl, true, false, false));                       // Ctrl+E is not E
        var (steps, backs, letters) = KilnShell.TakeQueuedForTests();
        Assert.Equal(1, steps);
        Assert.Equal(0, backs);
        Assert.NotEqual(0, letters & (1 << ('E' - 'A')));
        Assert.NotEqual(0, letters & (1 << ('Q' - 'A')));
    }

    [Fact]
    public void NothingIsTakenWhileClosedOrWhileThePageHoldsTheKeys()
    {
        KilnShell.SetForTests(open: false, nativeBack: true);
        Assert.False(KilnShell.Key(E, KeyMods.None, true, false, false));
        Assert.False(KilnShell.Key(Esc, KeyMods.None, true, false, false));
        KilnShell.SetForTests(open: true, nativeBack: false, holdKeys: true);
        Assert.False(KilnShell.Key(Q, KeyMods.None, true, false, false));
        Assert.Equal((0, 0, 0), KilnShell.TakeQueuedForTests());
    }

    [Fact]
    public void EscapeIsBackOnlyWhenTheHostClaimedIt()
    {
        KilnShell.SetForTests(open: true, nativeBack: false);
        Assert.False(KilnShell.Key(Esc, KeyMods.None, true, false, false));  // kiln.ui closes the menu itself then
        KilnShell.SetForTests(open: true, nativeBack: true);
        Assert.True(KilnShell.Key(Esc, KeyMods.None, true, false, false));
        Assert.False(KilnShell.Key(Esc, KeyMods.None, true, repeat: true, pad: false));
        Assert.Equal(1, KilnShell.TakeQueuedForTests().Backs);
    }

    [Fact]
    public void OtherLettersReachThePagesWithoutBeingTaken()
    {
        KilnShell.SetForTests(open: true, nativeBack: false);
        Assert.False(KilnShell.Key(S, KeyMods.None, true, false, false));
        Assert.False(KilnShell.Key(0x70 /* F1 */, KeyMods.None, true, false, false));
        var letters = KilnShell.TakeQueuedForTests().Letters;
        Assert.Equal(1 << ('S' - 'A'), letters);
        var ctx = new ShellPageContext(new ShellNav());
        ctx.SetLetters(letters);
        Assert.True(ctx.Letter('s'));
        Assert.False(ctx.Letter('Q'));
        Assert.False(ctx.Letter('1'));
    }

    [Fact]
    public void APadButtonIsNeverAShellKey()
    {
        KilnShell.SetForTests(open: true, nativeBack: true);
        Assert.False(KilnShell.Key(Esc, KeyMods.None, true, false, pad: true));
        Assert.Equal((0, 0, 0), KilnShell.TakeQueuedForTests());
    }
}

public sealed class PageTests
{
    [Fact]
    public void EverySectionHasAPageTodayAndItIsThatSections()
    {
        for (var i = 0; i < ShellNav.Count; i++)
        {
            var s = (ShellSection)i;
            var page = KilnShell.PageFor(s);
            Assert.Equal(s, page.Section);
            // no page lane has landed on this branch: today's page hosts the section
            Assert.Null(KilnShell.Provided(s));
            Assert.IsType<ShellLegacyPage>(page);
        }
    }

    [Fact]
    public void TodaysPagesLeaveBackToTheShellAndKnowNoTargets()
    {
        var ctx = new ShellPageContext(new ShellNav());
        var page = KilnShell.PageFor(ShellSection.Settings);
        Assert.False(page.Back(ctx));
        Assert.False(page.Open("owner:kiln", ctx));
        Assert.Equal(0, page.Badge);
    }

    [Fact]
    public void ThePageContextsRequestsLastOneFrame()
    {
        var nav = new ShellNav();
        nav.Open();
        var ctx = new ShellPageContext(nav);
        ctx.BeginFrame(nav.TakeEntry());
        Assert.Equal(ShellEntry.Opened, ctx.Entry);
        ctx.HoldKeys();
        ctx.Go(ShellSection.Settings, "owner:flame-altars");
        ctx.Close();
        Assert.True(ctx.HoldsKeys);
        Assert.Equal((ShellSection.Settings, "owner:flame-altars"), ctx.Requested);
        Assert.True(ctx.CloseRequested);
        ctx.BeginFrame(nav.TakeEntry());
        Assert.Equal(ShellEntry.None, ctx.Entry);
        Assert.False(ctx.HoldsKeys);
        Assert.Null(ctx.Requested);
        Assert.False(ctx.CloseRequested);
    }

    [Fact]
    public void ThePageContextRoutesPushAndFocusThroughTheModel()
    {
        var nav = new ShellNav();
        nav.Open(ShellSection.Settings);
        var ctx = new ShellPageContext(nav);
        ctx.Focused("owner:kiln");
        ctx.Push("owner/kiln");
        Assert.Equal("owner/kiln", ctx.Route);
        Assert.True(ctx.WantsDefaultFocus());
        Assert.Equal(ShellBackStep.Popped, nav.Back(false, false, true));
        Assert.True(ctx.WantsFocus("owner:kiln"));
        Assert.Equal(12.5f, new ShellPageContext(nav) { Scale = 1.25f }.U(10), 3);
    }

    [Theory]
    [InlineData(1 /* Modal */, true)]
    [InlineData(2 /* Page */, true)]
    [InlineData(3 /* Popped */, true)]
    [InlineData(4 /* ToRail */, true)]
    [InlineData(5 /* Close */, false)]
    [InlineData(0 /* None */, false)]
    public void OnlyAnUnwindingStepKeepsTheShellOpen(int step, bool unwound) => Assert.Equal(unwound, ShellNav.Unwound((ShellBackStep)step));
}
