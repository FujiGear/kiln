// SPDX-License-Identifier: MIT
// ChatText.Parse / TryParse (the MiniMessage-like subset), ChatText.Legacy (& codes), ToMarkup and the JSON form round trips.
using Xunit;

namespace Kiln.Api.Tests;

public sealed class TextParseTests : KilnTest
{
    private static string Json(ChatText t) => ChatLinesCodec.ToJson(t);

    [Fact]
    public void Colours_styles_and_their_closing_tags()
    {
        var t = ChatText.Parse("<red>Red <b>bold red</b></red> plain <#ff8800>orange</color> <color:gold>gold</color>");
        Assert.Equal("Red bold red plain orange gold", t.Plain);
        Assert.Equal(
            """{"children":[{"color":"red","children":[{"text":"Red "},{"bold":true,"children":[{"text":"bold red"}]}]},{"text":" plain "},{"color":"#ff8800","children":[{"text":"orange"}]},{"text":" "},{"color":"gold","children":[{"text":"gold"}]}]}""",
            Json(t));
    }

    [Fact]
    public void Unclosed_tags_end_at_the_end_and_reset_ends_them_all()
    {
        var t = ChatText.Parse("<b><i>x<reset>y");
        Assert.Equal("""{"children":[{"bold":true,"children":[{"italic":true,"children":[{"text":"x"}]}]},{"text":"y"}]}""", Json(t));
        Assert.Equal("""{"text":"z"}""", Json(ChatText.Parse("z")));
        Assert.Equal("", ChatText.Parse("").Plain);
    }

    [Fact]
    public void Click_hover_and_inserts()
    {
        var t = ChatText.Parse("<click:run:'/tp 1 2 3'><hover:'<gold>Click</gold> to go'>[go]</hover></click> <click:url:'https://kiln.nexus/a:b'>docs</click> <key:kiln.commands><img:info_circle>");
        var go = t.Children[0];
        Assert.Equal((ClickKind.Run, "/tp 1 2 3"), (go.Click!.Kind, go.Click.Value));
        Assert.Equal("Click to go", go.Children[0].Hover!.Plain);
        Assert.Equal("https://kiln.nexus/a:b", t.Children[2].Click!.Value);
        Assert.Equal(TextKind.Key, t.Children[4].Kind);
        Assert.Equal(TextKind.Image, t.Children[5].Kind);
        Assert.Equal("[go] docs [kiln.commands]", t.Plain);
        // the long MiniMessage names too
        var mm = ChatText.Parse("<click:suggest_command:'/msg '><hover:show_text:'h'>m</hover></click>");
        Assert.Equal(ClickKind.Suggest, mm.Click!.Kind);
        Assert.Equal("h", mm.Children[0].Hover!.Plain);
    }

    [Fact]
    public void Escapes_and_a_lone_less_than_are_text()
    {
        Assert.Equal("a <b> c \\ d", ChatText.Parse("a \\<b> c \\\\ d").Plain);
        Assert.Equal("x <3 and 1 < 2", ChatText.Parse("x <3 and 1 < 2").Plain);
        Assert.Equal("a\\b", ChatText.Parse("a\\b").Plain);  // a backslash before anything else stays
    }

    [Theory]
    [InlineData("<blurple>x", "unknown tag <blurple> at 0")]
    [InlineData("ab</b>", "</b> at 2 closes no open tag")]
    [InlineData("x <b", "tag at 2 has no '>'")]
    [InlineData("<click:run:'help'>x</click>", "<click:run> at 0")]
    [InlineData("<click:jump:'/x'>x</click>", "the kinds are run, suggest, copy and url")]
    [InlineData("<click:url:'http://a.b'>x</click>", "https")]
    [InlineData("<hover:'<hover:\\'x\\'>y'>z</hover>", "no hover inside hover text")]
    [InlineData("<item:abc>", "item:<id>")]
    [InlineData("<img:Bad>", "img:<name>")]
    [InlineData("<color:#12>x", "not a colour")]
    [InlineData("<click:run:'/x>x", "no '>'")]
    public void Errors_name_what_and_where(string markup, string expected)
    {
        Assert.False(ChatText.TryParse(markup, out var t, out var error));
        Assert.Same(ChatText.Empty, t);
        Assert.Contains(expected, error);
        Assert.Contains(expected, Assert.Throws<FormatException>(() => ChatText.Parse(markup)).Message);
    }

    [Fact]
    public void A_limit_is_a_parse_error()
    {
        Assert.False(ChatText.TryParse(new string('x', 1025), out _, out var error));
        Assert.Contains("1024", error);
        Assert.False(ChatText.TryParse(string.Concat(Enumerable.Repeat("<b>", 9)) + "deep", out _, out error));
        Assert.Contains("deep", error);
    }

    [Fact]
    public void Model_limit_errors_also_name_the_source_position()
    {
        var markup = "ab" + string.Concat(Enumerable.Repeat("<b>", 9)) + "deep";
        Assert.False(ChatText.TryParse(markup, out var text, out var error));
        Assert.Same(ChatText.Empty, text);
        Assert.Matches(@"\bat \d+", error!);
        Assert.Contains(error!, Assert.Throws<FormatException>(() => ChatText.Parse(markup)).Message);
    }

    [Fact]
    public void Legacy_codes()
    {
        var t = ChatText.Legacy("&6Gold &lbold&r plain &cred &&1 &zno");
        Assert.Equal("Gold bold plain red &1 &zno", t.Plain);
        Assert.Equal(
            """{"children":[{"text":"Gold ","color":"gold"},{"text":"bold","color":"gold","bold":true},{"text":" plain "},{"text":"red &1 &zno","color":"red"}]}""",
            Json(t));
        // a colour code ends bold and the rest
        Assert.Equal("""{"children":[{"text":"a","bold":true,"italic":true,"underline":true,"strikethrough":true},{"text":"b","color":"blue"}]}""",
            Json(ChatText.Legacy("&l&o&n&ma&9b")));
        Assert.Equal("", ChatText.Legacy("").Plain);
        Assert.Equal("""{"text":"trailing &"}""", Json(ChatText.Legacy("trailing &")));
    }

    [Theory]
    [InlineData("<red>Red <b>bold red</b></red> plain")]
    [InlineData("<click:run:'/tp 1 2'><hover:'<gold>go</gold> there'>[go]</hover></click>")]
    [InlineData("a \\<b> \\\\ <#123abc><u><s>us</s></u></color> <key:k.b><img:edit>")]
    [InlineData("<click:copy:'it\\'s'>q</click><click:url:'https://a.b/c?d=e'>u</click>")]
    public void ToMarkup_reads_back_to_the_same_text(string markup)
    {
        var t = ChatText.Parse(markup);
        var again = ChatText.Parse(t.ToMarkup());
        Assert.Equal(Json(t), Json(again));
        Assert.Equal(t.Plain, again.Plain);
    }

    [Fact]
    public void The_json_form_reads_back_to_the_same_text()
    {
        var t = ChatText.Parse("<gold><b>[Loot]</b></gold> <click:run:'/loot claim'><hover:'Claim it'>claim</hover></click> <key:kiln.commands>")
            .Append(ChatText.Of("x").Color(TextColor.FromRgb(1, 2, 3)).Italic().Underline().Strikethrough());
        var json = Json(t);
        Assert.Equal(json, Json(ChatLinesCodec.FromJson(json)));
        Assert.Throws<FormatException>(() => ChatLinesCodec.FromJson("""{"kind":"entity9"}"""));
        Assert.Throws<ArgumentException>(() => ChatLinesCodec.FromJson("""{"click":{"kind":"run","value":"nope"}}"""));
    }
}
