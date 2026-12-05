// SPDX-License-Identifier: MIT
// kiln#185: every line a server window shows wraps at the width of its rows (Kiln.Blocks ServerUi/ServerUiView.cs). Before
// 0.2.0-dev.32.20 only a Normal text row wrapped: Muted, Success, Warning and Error rows, checklist lines, field hints, the
// link row and the page's status lines were one ImGui line each and ran past the window's right edge. No game: the view's
// inks, and its source (it draws text through Say, which wraps, and nothing else).
using System.Runtime.CompilerServices;
using System.Text.RegularExpressions;
using Xunit;

namespace Kiln.BlockTests;

public sealed class ServerUiViewWrapTests
{
    private static string ViewSource([CallerFilePath] string self = "") =>
        File.ReadAllText(Path.GetFullPath(Path.Combine(Path.GetDirectoryName(self)!, "../../services/Kiln.Blocks/ServerUi/ServerUiView.cs")));

    // the source without its comments (a comment may name the calls the view no longer makes)
    private static string Code() => Regex.Replace(ViewSource(), @"//[^\n]*", "");

    [Theory]
    [InlineData(ServerTextStyle.Normal, "Plain")]
    [InlineData(ServerTextStyle.Muted, "Muted")]
    [InlineData(ServerTextStyle.Success, "Green")]
    [InlineData(ServerTextStyle.Warning, "Orange")]
    [InlineData(ServerTextStyle.Error, "Red")]
    public void Every_text_style_has_its_ink_on_the_wrapping_path(ServerTextStyle style, string ink) =>
        Assert.Equal(ink, ServerUiView.InkOf(style)?.ToString());  // (the ink by name: the enum is internal)

    [Fact]
    public void A_heading_is_a_separator_line_not_an_ink() => Assert.Null(ServerUiView.InkOf(ServerTextStyle.Heading));

    [Fact]
    public void A_heading_is_a_separator_line_only_while_its_text_and_padding_fit()
    {
        // (review) ImGui's separator line pads its text 20 units on each side and ends a text that does not fit in "…" (and
        // widens the rows): such a heading is wrapped text over a plain separator instead
        Assert.True(ServerUiView.HeadingFits(300, 300 + 2 * ServerUiView.HeadingPad, 1));
        Assert.False(ServerUiView.HeadingFits(300, 300 + 2 * ServerUiView.HeadingPad - 1, 1));
        Assert.False(ServerUiView.HeadingFits(300, 300, 1));  // as wide as the rows: it would not fit beside its padding
        Assert.False(ServerUiView.HeadingFits(300, 300 + 2 * ServerUiView.HeadingPad, 2));  // the padding at UI scale 2
        Assert.True(ServerUiView.HeadingFits(300, 300 + 2 * ServerUiView.HeadingPad, float.NaN));  // no scale: 1
    }

    [Fact]
    public void Coloured_inks_keep_their_colours()
    {
        Assert.Null(ServerUiView.ColorOf(ServerUiView.TextInk.Plain));  // the look's own text colour
        Assert.Equal(Color.Green, ServerUiView.ColorOf(ServerUiView.TextInk.Green));
        Assert.Equal(Color.Orange, ServerUiView.ColorOf(ServerUiView.TextInk.Orange));
        Assert.Equal(Color.Red, ServerUiView.ColorOf(ServerUiView.TextInk.Red));
        Assert.Equal(Color.Yellow, ServerUiView.ColorOf(ServerUiView.TextInk.Yellow));
        Assert.Equal(Color.Gray, ServerUiView.ColorOf(ServerUiView.TextInk.Gray));
        Assert.NotNull(ServerUiView.ColorOf(ServerUiView.TextInk.Muted));  // the token look's disabled text colour
    }

    [Fact]
    public void The_view_draws_no_text_that_does_not_wrap()
    {
        // ui.Text and ui.TextDisabled are single ImGui lines: every row, the title, the status lines, the hints and the
        // link's line go through Say (ui.TextWrapped in the line's ink) instead
        var code = Code();
        Assert.Empty(Regex.Matches(code, @"\bui\.Text\(").Select(m => m.Value));
        Assert.Empty(Regex.Matches(code, @"\bui\.TextDisabled\(").Select(m => m.Value));
        // a table's cells: ui.Row draws each as one line (clipped at its column); the view wraps each cell to its column
        Assert.Empty(Regex.Matches(code, @"\bui\.Row\(").Select(m => m.Value));
        Assert.Matches(@"private static void Say\(UiDraw ui, TextInk ink, string text\)[\s\S]*?ui\.TextWrapped\(text\)", code);
    }

    [Fact]
    public void The_link_row_wraps_its_line_and_puts_its_buttons_under_it()
    {
        // a wrapped line ends anywhere on its last line: a button SameLine after it could still run off the edge, so the
        // row's Show / Open / Copy start a line of their own
        var link = Regex.Match(Code(), @"private static void Link\([\s\S]*?\n    }\n").Value;
        Assert.NotEmpty(link);
        Assert.Contains("Say(ui, TextInk.Plain, LinkLine(", link);
        Assert.DoesNotMatch(@"Say\(ui, TextInk\.Plain, LinkLine\([^;]*;\s*ui\.SameLine\(\)", link);
        Assert.Equal("Panel: https://example.com/a", ServerUiView.LinkLine("Panel", "https://example.com/a"));
    }
}
