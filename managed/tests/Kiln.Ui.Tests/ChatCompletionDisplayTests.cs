// SPDX-License-Identifier: MIT
// Phase 1b: avoid a self-completion popup for full commands and recalled history.
using Xunit;

namespace Kiln.UiTests;

public sealed class ChatCompletionDisplayTests
{
    [Fact]
    public void PartialCommandStillOffersCompletions()
    {
        Assert.False(ChatCompletionDisplayRules.AlreadyComplete("/he", "/", ["help"]));
    }

    [Fact]
    public void CompleteCommandDoesNotSuggestItself()
    {
        Assert.True(ChatCompletionDisplayRules.AlreadyComplete("/help", "/", ["help"]));
        Assert.True(ChatCompletionDisplayRules.AlreadyComplete("/HELP", "/", ["HELP"]));
    }

    [Fact]
    public void ExactCompletionTakesPrecedenceOverOtherCandidates()
    {
        Assert.True(ChatCompletionDisplayRules.AlreadyComplete("/help", "/", ["helper", "help"]));
        Assert.False(ChatCompletionDisplayRules.AlreadyComplete("/hel", "/", ["help", "helper"]));
    }

    [Fact]
    public void FullArgumentsAreNotMistakenForExactSuggestions()
    {
        Assert.False(ChatCompletionDisplayRules.AlreadyComplete("/time set n", "/time set ", ["night"]));
        Assert.True(ChatCompletionDisplayRules.AlreadyComplete("/time set night", "/time set ", ["night"]));
    }

    [Fact]
    public void TabAndArrowsCycleMultipleCandidatesWithoutForgettingOriginalPrefix()
    {
        var candidates = new[] { "help", "heal", "hello" };
        const string prefix = "/";
        Assert.False(ChatCompletionDisplayRules.AlreadyComplete("/he", prefix, candidates));
        var first = ChatCompletionDisplayRules.Next(candidates.Length, 0, false, false);
        Assert.Equal("/help", prefix + candidates[first]);
        var second = ChatCompletionDisplayRules.Next(candidates.Length, first, true, false);
        Assert.Equal("/heal", prefix + candidates[second]);
        var third = ChatCompletionDisplayRules.Next(candidates.Length, second, true, false);
        Assert.Equal("/hello", prefix + candidates[third]);
        Assert.Equal(first, ChatCompletionDisplayRules.Next(candidates.Length, third, true, false));
        Assert.Equal(third, ChatCompletionDisplayRules.Next(candidates.Length, first, true, true));
        // A history-recalled /help, in contrast, is a fresh reply and must
        // never open its own popup even when other candidates are present.
        Assert.True(ChatCompletionDisplayRules.AlreadyComplete("/help", prefix, candidates));
        Assert.True(ChatCompletionDisplayRules.AlreadyComplete("/HELP", prefix, candidates));
    }

    [Fact]
    public void SingleOrEmptyCandidateDoesNotCycle()
    {
        Assert.Equal(0, ChatCompletionDisplayRules.Next(1, 0, false, false));
        Assert.Equal(0, ChatCompletionDisplayRules.Next(1, 0, true, false));
        Assert.Equal(-1, ChatCompletionDisplayRules.Next(0, 0, false, false));
    }

    // Owner bug (32.12): "/hel" showed a one-row list whose only match was cut in half, with a scrollbar. The rows
    // child ignored its own padding and the gaps between rows; the window ignored the look's padding.
    public static TheoryData<float, float, int> Looks() => new()
    {
        // scale, text scale (game-style themes enlarge text), visible rows
        { 1f, 1f, 1 }, { 1.32f, 1f, 1 }, { 1.32f, 1.25f, 1 }, { 2f, 1f, 1 },
        { 1f, 1f, 2 }, { 1.5f, 1.1f, 5 }, { 1.32f, 1f, 10 }, { 2.25f, 1.3f, 10 },
        { 1f, 1f, 11 }, { 1.32f, 1f, 37 }, { 0.75f, 0.9f, 3 },
    };

    [Theory]
    [MemberData(nameof(Looks))]
    public void RowsChildHoldsEveryVisibleRowWithItsPaddingAndGaps(float scale, float textScale, int matches)
    {
        var row = ChatCompletionDisplayRules.RowHeight(scale, 26f * scale * textScale);
        var shown = Math.Min(matches, ChatCompletionDisplayRules.MaxVisible);
        var child = ChatCompletionDisplayRules.RowsHeight(scale, row, matches);
        var content = shown * row + (shown - 1) * ChatCompletionDisplayRules.Gap * scale;
        // no scrollbar and no clipped glyphs for 1..10 rows: content plus the child's own top and bottom padding fits
        Assert.True(child >= content + 2 * ChatCompletionDisplayRules.RowsPadY * scale,
            $"child {child} < content {content} + padding at scale {scale}");
        // More matches must not grow the child beyond ten rows' worth of space. ImGui's clip rectangle extends
        // through padding, so this formula alone cannot promise that no pixel of the eleventh row is visible.
        if (matches > ChatCompletionDisplayRules.MaxVisible)
            Assert.Equal(ChatCompletionDisplayRules.RowsHeight(scale, row, ChatCompletionDisplayRules.MaxVisible), child);
        // a small slack only (rounding), not a gap under the list
        Assert.True(child - content - 2 * ChatCompletionDisplayRules.RowsPadY * scale <= 2f);
    }

    [Theory]
    [MemberData(nameof(Looks))]
    public void WindowHoldsHeaderAndRowsInsideItsPadding(float scale, float textScale, int matches)
    {
        var hint = 20f * scale * textScale;
        var row = ChatCompletionDisplayRules.RowHeight(scale, 26f * scale * textScale);
        var child = ChatCompletionDisplayRules.RowsHeight(scale, row, matches);
        foreach (var lines in new[] { 1, 2 }) // completion: the hint; history search: the hint and the query
        {
            var header = ChatCompletionDisplayRules.HeaderHeight(scale, hint, lines);
            Assert.True(header >= lines * hint + (lines - 1) * ChatCompletionDisplayRules.Gap * scale);
            var window = ChatCompletionDisplayRules.PopupHeight(scale, header, child);
            var needed = 2 * ChatCompletionDisplayRules.PadY * scale + header + ChatCompletionDisplayRules.Gap * scale + child;
            Assert.True(window >= needed, $"window {window} < {needed} at scale {scale}, {lines} header lines");
            Assert.True(window - needed <= 2f);
        }
    }

    [Theory]
    [InlineData(1f, 26f)]
    [InlineData(1.32f, 34.32f)]
    [InlineData(1f, 48f)]   // a theme with much larger text: the row grows rather than clipping it
    public void RowsAreAtLeastFortyPixelsAndTallerThanTheirText(float scale, float text)
    {
        var row = ChatCompletionDisplayRules.RowHeight(scale, text);
        Assert.True(row >= 40f * scale);
        Assert.True(row >= text);
    }

    [Fact]
    public void OversizedPopupUsesTheLargerSideWithoutCoveringTheEditor()
    {
        var above = ChatCompletionDisplayRules.PopupRect(1280, 720, 2.25f, 40, 650, 600, 40, 1100);
        Assert.Equal(4f, above.Y);
        Assert.Equal(641f, above.Height);
        Assert.Equal(650 - 5, above.Y + above.Height);
        var below = ChatCompletionDisplayRules.PopupRect(1280, 720, 2.25f, 40, 40, 600, 40, 1100);
        Assert.Equal(85f, below.Y);
        Assert.Equal(631f, below.Height);
        Assert.Equal(720 - 4, below.Y + below.Height);
    }

    [Fact]
    public void PopupSitsAboveTheChatFieldWhenThereIsRoomElseBelowAndStaysOnScreen()
    {
        // above: bottom edge 5 px over the field
        var above = ChatCompletionDisplayRules.PopupRect(1920, 1080, 1f, 40, 900, 600, 40, 200);
        Assert.Equal(900 - 200 - 5, above.Y);
        Assert.Equal(200, above.Height);
        // no room above: below the field
        var below = ChatCompletionDisplayRules.PopupRect(1920, 1080, 1f, 40, 100, 600, 40, 200);
        Assert.Equal(100 + 40 + 5, below.Y);
        // clamped to the screen edges
        var edge = ChatCompletionDisplayRules.PopupRect(800, 600, 1f, 700, 100, 300, 40, 520);
        Assert.True(edge.X + edge.Width <= 800 - 4 && edge.X >= 4);
        Assert.True(edge.Y >= 4 && edge.Y + edge.Height <= 600 - 4);
        // width: at least 320 (scaled), at most 620 (scaled) and the screen
        Assert.Equal(320 * 1.5f, ChatCompletionDisplayRules.PopupRect(1920, 1080, 1.5f, 0, 900, 100, 40, 100).Width);
        Assert.Equal(620f, ChatCompletionDisplayRules.PopupRect(1920, 1080, 1f, 0, 900, 1400, 40, 100).Width);
    }
}
