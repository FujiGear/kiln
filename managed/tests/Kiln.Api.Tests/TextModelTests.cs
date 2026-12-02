// SPDX-License-Identifier: MIT
// Rich chat text (GitHub issue 44 phase 2): the immutable ChatText model, its plain form, colours, click actions and limits.
using Xunit;

namespace Kiln.Api.Tests;

public sealed class TextModelTests : KilnTest
{
    [Fact]
    public void Builders_return_new_texts_and_leave_the_original_as_it_was()
    {
        var a = ChatText.Of("hello");
        var b = a.Color(TextColor.Red).Bold();
        var c = b.Append(" world").Italic();
        Assert.Equal(default, a.Style);
        Assert.Empty(a.Children);
        Assert.Equal(new ChatTextStyle(TextColor.Red, true, false, false, false), b.Style);
        Assert.Empty(b.Children);
        Assert.True(c.Style.Italic);
        Assert.Equal("hello world", c.Plain);
        Assert.Equal("hello", a.Plain);
        Assert.Same(ChatText.Empty, ChatText.Empty);
        Assert.Equal("", ChatText.Empty.Plain);
    }

    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public void Children_cannot_be_changed_through_a_mutable_collection_view(bool parsed)
    {
        var text = parsed ? ChatText.Parse("a<b>b</b>") : ChatText.Of("a").Append("b");
        var nodes = text.Nodes;
        if (text.Children is IList<ChatText> children)
            Assert.Throws<NotSupportedException>(() => children[0] = text);
        Assert.Equal("ab", text.Plain);
        Assert.Equal(nodes, text.Nodes);
    }

    [Fact]
    public void Plain_is_the_pieces_in_order_with_keys_in_brackets_and_no_images()
    {
        var t = ChatText.Of("Press ").Append(ChatText.Key("kiln.commands")).Append(" ").Append(ChatText.Image("info_circle"))
            .Append(ChatText.Of("now").Bold());
        Assert.Equal("Press [Commands] now", t.Plain);
        Assert.Equal(t.Plain, t.ToString());
    }

    [Theory]
    [InlineData("kiln.commands", "[Commands]")]
    [InlineData("mod.open_menu", "[Open Menu]")]
    [InlineData("mod.OPEN-MENU", "[Open Menu]")]
    [InlineData("single", "[Single]")]
    [InlineData("mod.", "[Key]")]
    public void Plain_key_text_is_a_readable_last_segment_not_a_dotted_id(string id, string expected)
    {
        Assert.Equal(expected, ChatText.Key(id).Plain);
    }

    [Fact]
    public void Control_characters_become_spaces_one_text_is_one_line()
    {
        Assert.Equal("a b c", ChatText.Of("a\nb\tc").Plain);
        Assert.Equal("x ", ChatText.Of("x\r").Content);
    }

    [Fact]
    public void Limits_throw_with_the_limit_named()
    {
        Assert.Contains("1024", Assert.Throws<ArgumentException>(() => ChatText.Of(new string('x', 1025))).Message);
        _ = ChatText.Of(new string('x', 1024));  // exactly the cap
        Assert.Contains("4096", Assert.Throws<ArgumentException>(() =>
        {
            var t = ChatText.Empty;
            for (var i = 0; i < 5; i++) t = t.Append(new string('y', 1000));
        }).Message);
        Assert.Contains("deep", Assert.Throws<ArgumentException>(() =>
        {
            var t = ChatText.Of("leaf");
            for (var i = 0; i < 8; i++) t = ChatText.Empty.Append(t);
        }).Message);
        var eight = ChatText.Of("leaf");
        for (var i = 0; i < 7; i++) eight = ChatText.Empty.Append(eight);  // depth 8 is fine
        Assert.Equal(8, eight.Depth);
        Assert.Contains("pieces", Assert.Throws<ArgumentException>(() =>
        {
            var t = ChatText.Empty;
            for (var i = 0; i < 256; i++) t = t.Append("p");
        }).Message);
        Assert.Contains("click actions", Assert.Throws<ArgumentException>(() =>
        {
            var t = ChatText.Empty;
            for (var i = 0; i < 17; i++) t = t.Append(ChatText.Of("c").OnClick(ClickAction.Copy("v" + i)));
        }).Message);
        Assert.Contains("512", Assert.Throws<ArgumentException>(() => ChatText.Of("h").OnHover(ChatText.Of(new string('z', 513)))).Message);
        Assert.Throws<ArgumentException>(() => ChatText.Of("\ud800"));  // an unpaired surrogate is not text
    }

    [Fact]
    public void Colours_named_rgb_and_inherit()
    {
        Assert.True(TextColor.Inherit.IsInherit);
        Assert.Equal(-1, TextColor.Inherit.Rgb);
        Assert.Equal(0x02000006u, TextColor.Gold.Value);
        Assert.Equal(0xFFAA00, TextColor.Gold.Rgb);
        Assert.Equal("gold", TextColor.Gold.ToString());
        var c = TextColor.FromRgb(0xFF, 0x88, 0x00);
        Assert.Equal(0x01FF8800u, c.Value);
        Assert.Equal("#ff8800", c.ToString());
        Assert.Equal(c, new TextColor(0x01FF8800));
        Assert.Throws<ArgumentOutOfRangeException>(() => TextColor.FromRgb(256, 0, 0));
        Assert.Throws<ArgumentOutOfRangeException>(() => new TextColor(0x03000000));
        Assert.Throws<ArgumentOutOfRangeException>(() => new TextColor(0x02000010));
        Assert.True(TextColor.TryParse("grey", out var g) && g == TextColor.Gray);
        Assert.True(TextColor.TryParse("#f80", out var short3) && short3.Value == 0x01FF8800);
        Assert.False(TextColor.TryParse("blurple", out _));
    }

    [Fact]
    public void Click_actions_check_their_values()
    {
        Assert.Equal((ClickKind.Run, "/help 2"), (ClickAction.Run("/help 2").Kind, ClickAction.Run("/help 2").Value));
        Assert.Throws<ArgumentException>(() => ClickAction.Run("help"));          // not a command line
        Assert.Throws<ArgumentException>(() => ClickAction.Run("/"));
        Assert.Throws<ArgumentException>(() => ClickAction.Run("/a\n/b"));       // one line
        Assert.Throws<ArgumentException>(() => ClickAction.Run("/" + new string('a', 256)));  // 257 bytes
        Assert.Throws<ArgumentException>(() => ClickAction.Suggest(""));
        Assert.Throws<ArgumentException>(() => ClickAction.Copy(new string('c', 4097)));
        Assert.Equal(ClickKind.OpenUrl, ClickAction.OpenUrl("https://kiln.nexus/docs").Kind);
        Assert.Throws<ArgumentException>(() => ClickAction.OpenUrl("http://kiln.nexus"));
        Assert.Throws<ArgumentException>(() => ClickAction.OpenUrl("javascript:alert(1)"));
        Assert.Throws<ArgumentException>(() => ClickAction.OpenUrl("/relative"));
    }

    [Fact]
    public void Kinds_keys_and_images_take_only_names()
    {
        Assert.Equal(TextKind.Key, ChatText.Key("kiln.commands").Kind);
        Assert.Throws<ArgumentException>(() => ChatText.Key("has space"));
        Assert.Equal(TextKind.Image, ChatText.Image("warning_triangle").Kind);
        Assert.Throws<ArgumentException>(() => ChatText.Image("Bad<tag>"));
        Assert.Throws<ArgumentException>(() => ChatText.Image("Upper"));
    }

    [Fact]
    public void An_item_and_a_player_are_named_never_empty()
    {
        DisplayNames.ItemOverride = (id, _) => id == 0x1234 ? ("Copper Ore", DisplayNameSource.Catalog) : null;
        try
        {
            var item = ChatText.Item(new ItemId(0x1234));
            Assert.Equal((TextKind.Item, "Copper Ore"), (item.Kind, item.Content));
            Assert.False(string.IsNullOrEmpty(ChatText.Item(new ItemId(0x9999)).Content));  // made from its id
        }
        finally
        {
            DisplayNames.ItemOverride = null;
        }
        var nobody = ChatText.Player(PlayerRef.None);
        Assert.Equal((TextKind.Player, "Player"), (nobody.Kind, nobody.Content));
    }
}
