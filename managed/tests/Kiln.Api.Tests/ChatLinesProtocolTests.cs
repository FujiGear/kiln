// SPDX-License-Identifier: MIT
// kiln:chatlines v1 (DESIGN 7 + out/chat-design/WIRE-DECISIONS.md): the RichLine and Caps codec, its caps and its strictness,
// and the byte-level test vector both lanes (chat-rich-server's encoder, chat-rich-native's decoder) check against.
using Xunit;

namespace Kiln.Api.Tests;

public sealed class ChatLinesProtocolTests : KilnTest
{
    // One RichLine with every component kind the server makes (text, item, player, key, img), every style flag, a named and
    // an RGB colour, a hover, and every action kind (run, suggest, copy, url, callback with a ttl, internal). Encoded
    // independently in out/chat-rich-server/scripts/vector.py.
    internal const string VectorHex =
        "0100008002046b696c6e0001410f06000002016800050101490056341201000100030150000000000000020004016b0000000000000300050465646974000000000000040000015a00000000000005000600022f72000001017300000201630000030c68747470733a2f2f782e696f000004005802050662726f7773650000";

    internal static ChatText VectorText() =>
        ChatText.Of("A").Color(TextColor.Gold).Bold().Italic().Underline().Strikethrough().OnHover(ChatText.Of("h")).OnClick(ClickAction.Run("/r"))
            .Append(ChatText.Piece(TextKind.Item, "I").Color(TextColor.FromRgb(0x12, 0x34, 0x56)).OnClick(ClickAction.Suggest("s")))
            .Append(ChatText.Piece(TextKind.Player, "P").OnClick(ClickAction.Copy("c")))
            .Append(ChatText.Key("k").OnClick(ClickAction.OpenUrl("https://x.io")))
            .Append(ChatText.Image("edit").OnClick(new ClickAction(ClickAction.WireCallback, "", 600)))
            .Append(ChatText.Of("Z").OnClick(new ClickAction(ClickAction.WireInternal, "browse")));

    private static byte[] Encode(ChatText root, uint id = 0x80000001, string owner = "kiln") =>
        ChatLinesCodec.Write(new ChatRichLine(id, ChatLineCategory.CommandReply, owner, root));

    private static ChatRichLine Decode(byte[] body) => ChatLinesCodec.Read(body);

    [Fact]
    public void The_shared_test_vector()
    {
        var body = Encode(VectorText());
        Assert.Equal(VectorHex, Convert.ToHexString(body).ToLowerInvariant());
        var back = Decode(Convert.FromHexString(VectorHex));
        Assert.Equal((0x80000001u, ChatLineCategory.CommandReply, "kiln"), (back.Id, back.Category, back.Owner));
        Assert.Equal(ChatLinesCodec.ToJson(VectorText()), ChatLinesCodec.ToJson(back.Root));
        var callback = back.Root.Children[3].Click!;
        Assert.Equal((ClickAction.WireCallback, (ushort)600), (callback.WireKind, callback.TtlSeconds));
    }

    // Lane chat-rich-native's vector: native/services/ui/tests/chat_rich_fixture.h every_field(), whose bytes
    // chat_rich_wire_test.cpp pins and kiln.ui's decoder (chat_rich_wire.h) reads. Written by an independent encoder, so this
    // decoder must read it as the same line (merge-chat-rich cross-check; the other direction is chat_rich_wire_test.cpp's
    // "lane chat-rich-server's vector").
    internal const string NativeVectorHex =
        "0100008002096b696c6e2e63686174" +
        "000857656c636f6d6520010088ff010a526f6f7420686f7665720005" +
        "010a49726f6e2053776f72640606000002" + "07416e206974656dff00" +
        "050b696e666f5f636972636c65000000000000ff00" +
        "040d6b696c6e2e636f6d6d616e647308000000000001" + "00" +
        "0303416461000b000002084120706c617965720200" +
        "000a203c7761726e3e205c20000c00000200ff01" +
        "0204576f6c660000aa0001000300" +
        "06" + "00092f74702031203220330000" + "01062f686f6d65200000" + "020531203220330000" +
        "031868747470733a2f2f66726f73746465762e696f2f6b696c6e0000" + "040854656c65706f72745802" + "0508636f6d6d616e64730000";

    [Fact]
    public void The_native_renderers_vector_reads_as_the_same_line()
    {
        var body = Convert.FromHexString(NativeVectorHex);
        foreach (var pad in new[] { 0, 1, 2, 3 })  // the game transport's frame padding
        {
            var line = Decode([.. body, .. new byte[pad]]);
            Assert.Equal((0x80000001u, ChatLineCategory.CommandReply, "kiln.chat"), (line.Id, line.Category, line.Owner));
            var root = line.Root;
            Node(root, TextKind.Text, "Welcome ", 0x01, 0x01FF8800u, "Root hover", (0, "/tp 1 2 3", 0), children: 5);
            Node(root.Children[0], TextKind.Item, "Iron Sword", 0x02 | 0x04, 0x02000006u, "An item", null, children: 0);
            Node(root.Children[1], TextKind.Image, "info_circle", 0, 0, null, null, children: 0);
            Node(root.Children[2], TextKind.Key, "kiln.commands", 0x08, 0, null, (1, "/home ", 0), children: 0);
            Node(root.Children[3], TextKind.Player, "Ada", 0, 0x0200000Bu, "A player", (2, "1 2 3", 0), children: 0);
            Node(root.Children[4], TextKind.Text, " <warn> \\ ", 0, 0x0200000Cu, null, null, children: 1);
            // kind 2 (entity): this Kiln has no entity piece and reads it as a name piece, its text the name (ChatLinesCodec.Build)
            Node(root.Children[4].Children[0], TextKind.Player, "Wolf", 0, 0x0100AA00u, null, (3, "https://frostdev.io/kiln", 0), children: 0);
            // actions 4 (callback "Teleport", ttl 600) and 5 (internal) are on the wire but no component refers to them: the
            // tree has nowhere to hold them; reading them is what lets the line end exactly at the padding
        }
        Assert.Throws<NetFormatException>(() => Decode([.. body, .. new byte[4]]));
        Assert.Throws<NetFormatException>(() => Decode([.. body, 1]));
        Assert.Throws<NetFormatException>(() => Decode([.. body, 0, 7]));
        Assert.Throws<NetFormatException>(() => Decode(body[..^1]));
    }

    private static void Node(ChatText t, TextKind kind, string content, byte flags, uint colour, string? hover,
        (byte Kind, string Value, ushort Ttl)? click, int children)
    {
        Assert.Equal((kind, content, flags, colour), (t.Kind, t.Content, t.Style.Flags, t.Style.Color.Value));
        Assert.Equal(hover, t.Hover?.Content);
        (byte, string, ushort)? got = t.Click is { } c ? (c.WireKind, c.Value, c.TtlSeconds) : null;
        Assert.Equal(click, got);
        Assert.Equal(children, t.Children.Count);
    }

    [Fact]
    public void A_line_round_trips_with_shared_actions_written_once()
    {
        var run = ClickAction.Run("/help");
        var t = ChatText.Parse("<gold>[Loot]</gold> ").Append(ChatText.Of("a").OnClick(run)).Append(ChatText.Of("b").OnClick(run));
        var body = Encode(t);
        var back = Decode(body);
        Assert.Equal(ChatLinesCodec.ToJson(t), ChatLinesCodec.ToJson(back.Root));
        Assert.Equal(1, body[^10]);  // one action: count, kind 0, "/help", ttl
        Assert.NotNull(back.Root.Children[2].Click);
        Assert.Same(back.Root.Children[2].Click, back.Root.Children[3].Click);
    }

    [Fact]
    public void Up_to_three_zero_bytes_of_frame_padding_are_taken_anything_else_is_refused()
    {
        var body = Encode(ChatText.Of("x"));
        foreach (var pad in new[] { 1, 2, 3 }) Decode([.. body, .. new byte[pad]]);
        Assert.Throws<NetFormatException>(() => Decode([.. body, .. new byte[4]]));
        Assert.Throws<NetFormatException>(() => Decode([.. body, 1]));
        Assert.Throws<NetFormatException>(() => Decode(body[..^1]));  // truncated
    }

    [Fact]
    public void The_decoder_refuses_every_cap_and_malformed_field()
    {
        var good = Encode(ChatText.Of("ab"));
        // layout: id(4) cat(1) owner(1+4) | kind(1) text(1+2) flags(1) colour(4) hover(1) action(1) children(1) | count(1)
        const int kind = 10, text = 12, flags = 14, colour = 15, action = 20;
        byte[] With(int at, params byte[] v)
        {
            var b = (byte[])good.Clone();
            v.CopyTo(b, at);
            return b;
        }
        Decode(good);
        Assert.Throws<NetFormatException>(() => Decode(With(kind, 6)));                 // unknown component kind
        Assert.Throws<NetFormatException>(() => Decode(With(text, 0xC3, 0x28)));        // malformed UTF-8
        Assert.Throws<NetFormatException>(() => Decode(With(text, 0x07, 0x62)));        // a control character
        Assert.Throws<NetFormatException>(() => Decode(With(flags, 0x20)));             // unknown flag
        Assert.Throws<NetFormatException>(() => Decode(With(colour, 0, 0, 0, 3)));      // bad colour tag
        Assert.Throws<NetFormatException>(() => Decode(With(colour, 0x10, 0, 0, 2)));   // palette index 16
        Assert.Throws<NetFormatException>(() => Decode(With(action, 0)));               // action index past the list
        Assert.Throws<NetFormatException>(() => Decode(new byte[16 * 1024 + 1]));       // over 16 KiB
        // WIRE-DECISIONS 3 (categories 0-4) and DESIGN 4.1 (a Kiln line id has bit 31): kiln.ui's decoder refuses both
        // (chat_rich_wire.h bad_category, bad_id), so this one does too (merge-chat-rich)
        Assert.Throws<NetFormatException>(() => Decode(With(4, 5)));                    // unknown category
        Assert.Throws<NetFormatException>(() => Decode(With(0, 1, 0, 0, 0)));           // id without the Kiln bit
        Decode(With(4, 4));                                                              // whisper, the last category

        // nesting 9 deep, 257 components, over 4 KiB of text, 17 actions: hand-built, the model refuses to make them
        Assert.Throws<NetFormatException>(() => Decode(Raw(Nest(9), 0)));
        Assert.Throws<NetFormatException>(() => Decode(Raw(Wide(257, ""), 0)));
        Assert.Throws<NetFormatException>(() => Decode(Raw(Wide(6, new string('x', 1000)), 0)));
        Assert.Throws<NetFormatException>(() => Decode(Raw(Comp(0, "x", 0, []), 17)));
        Decode(Raw(Nest(8), 0));
        Decode(Raw(Wide(255, ""), 0));
    }

    [Fact]
    public void Overlong_lengths_and_strings_over_their_caps_are_refused()
    {
        // owner of 65 bytes; a text piece of 1025; a hover of 513
        Assert.Throws<NetFormatException>(() => Decode(Raw(Comp(0, "x", 0, []), 0, owner: new string('o', 65))));
        Assert.Throws<NetFormatException>(() => Decode(Raw(Comp(0, new string('x', 1025), 0, []), 0)));
        Assert.Throws<NetFormatException>(() => Decode(Raw(Comp(0, "x", 0, [], hover: new string('h', 513)), 0)));
        // the length 1 written as two bytes (0x81 0x00)
        var w = new NetWriter();
        w.UInt32(0x80000001).Byte(0).Byte(0x81).Byte(0x00).Byte((byte)'k');
        Assert.Throws<NetFormatException>(() => Decode(w.ToArray()));
    }

    [Fact]
    public void Overlong_and_overflowing_child_counts_do_not_become_empty_trees()
    {
        var body = Encode(ChatText.Of("x"));
        // final bytes: children 0, actions 0
        Assert.Throws<NetFormatException>(() => Decode([.. body[..^2], 0x80, 0x00, 0x00]));
        Assert.Throws<NetFormatException>(() => Decode([.. body[..^2], .. Enumerable.Repeat((byte)0x80, 9), 0x02, 0x00]));
        // the native decoder tests this same overlong owner length in a complete, otherwise valid line
        Assert.Throws<NetFormatException>(() => Decode([.. body[..5], 0x84, 0x00, .. body[6..]]));
    }

    [Fact]
    public void A_hover_given_as_a_component_index_reads_as_that_components_text()
    {
        // WIRE-DECISIONS 1: flag 0x10 = the hover is a u16 index into the pre-order component list
        var child = Comp(0, "tip", 0, []);
        var w = new NetWriter();
        w.Byte(0); Str(w, "see"); w.Byte(0x10).UInt32(0).UInt16(1).Byte(0xFF).VarUInt(1).Raw(child);
        var line = Decode(Raw(w.ToArray(), 0));
        Assert.Equal("tip", line.Root.Hover!.Plain);
        var bad = new NetWriter();
        bad.Byte(0); Str(bad, "see"); bad.Byte(0x10).UInt32(0).UInt16(2).Byte(0xFF).VarUInt(0);
        Assert.Throws<NetFormatException>(() => Decode(Raw(bad.ToArray(), 0)));
    }

    [Fact]
    public void Many_components_can_share_one_wire_action()
    {
        var children = Enumerable.Range(0, 17).Select(_ => Comp(0, "x", 0, [], action: 0)).ToArray();
        var line = Decode(Raw(Comp(0, "", 0, children), 1));
        Assert.Equal(17, line.Root.Children.Count);
        Assert.All(line.Root.Children, c => Assert.Same(line.Root.Children[0].Click, c.Click));
        Assert.Equal(1, line.Root.Actions);
        _ = Encode(line.Root);
    }

    [Theory]
    [InlineData(0)]
    [InlineData(1)]
    [InlineData(2)]
    [InlineData(3)]
    [InlineData(4)]
    [InlineData(5)]
    public void Wire_action_values_have_a_byte_cap_not_a_minimum_length(byte kind)
    {
        var w = new NetWriter();
        w.UInt32(0x80000001).Byte(0); Str(w, "kiln");
        w.Raw(Comp(0, "x", 0, [], action: 0)).Byte(1).Byte(kind); Str(w, ""); w.UInt16(0);
        var line = Decode(w.ToArray());
        Assert.Equal("", line.Root.Click!.Value);
        Assert.Equal(kind, line.Root.Click.WireKind);
    }

    [Fact]
    public void An_index_hover_also_obeys_the_512_byte_plain_text_cap()
    {
        var w = new NetWriter();
        w.Byte(0); Str(w, new string('x', 513)); w.Byte(0x10).UInt32(0).UInt16(0).Byte(0xFF).VarUInt(0);
        Assert.Throws<NetFormatException>(() => Decode(Raw(w.ToArray(), 0)));
    }

    [Fact]
    public void The_encoder_refuses_a_line_over_16_KiB_so_it_goes_plain()
    {
        var t = ChatText.Empty;
        for (var i = 0; i < 6; i++) t = t.Append(ChatText.Of("x").OnClick(ClickAction.Copy(new string((char)('a' + i), 4000))));
        Assert.Throws<NetFormatException>(() => Encode(t));
    }

    [Fact]
    public void Caps()
    {
        var w = new NetWriter();
        ChatLinesCaps.Encode(new ChatLinesCaps(1, ChatClientFeatures.Rich | ChatClientFeatures.LineColor), w);
        Assert.Equal("0103000000", Convert.ToHexString(w.ToArray()));
        Assert.Equal(new ChatLinesCaps(1, ChatClientFeatures.Rich | ChatClientFeatures.LineColor), ReadCaps("0103000000"));
        Assert.Equal(ChatClientFeatures.Rich, ReadCaps("01010000000000").Features);         // frame padding
        Assert.Throws<NetFormatException>(() => ReadCaps("010100000001"));                  // trailing bytes
        Assert.Throws<NetFormatException>(() => ReadCaps("0001000000"));                    // version 0
        Assert.Equal(ChatClientFeatures.Rich, ReadCaps("02010000F0AABB").Features);         // a later version: its flags, the rest ignored
        Assert.Equal(ChatClientFeatures.Rich, ReadCaps("0101FF0000").Features);             // unknown flags dropped
    }

    private static ChatLinesCaps ReadCaps(string hex)
    {
        var r = new NetReader(Convert.FromHexString(hex));
        return ChatLinesCaps.Decode(ref r);
    }

    // ---- hand-built bodies ----

    private static void Str(NetWriter w, string s)
    {
        var b = System.Text.Encoding.UTF8.GetBytes(s);
        w.VarUInt((ulong)b.Length).Raw(b);
    }

    private static byte[] Comp(byte kind, string text, byte flags, byte[][] children, string hover = "", byte action = 0xFF)
    {
        var w = new NetWriter();
        w.Byte(kind);
        Str(w, text);
        w.Byte(flags).UInt32(0);
        Str(w, hover);
        w.Byte(action).VarUInt((ulong)children.Length);
        foreach (var c in children) w.Raw(c);
        return w.ToArray();
    }

    private static byte[] Nest(int depth) => depth == 1 ? Comp(0, "x", 0, []) : Comp(0, "", 0, [Nest(depth - 1)]);

    private static byte[] Wide(int nodes, string text) => Comp(0, "", 0, Enumerable.Range(0, nodes - 1).Select(_ => Comp(0, text, 0, [])).ToArray());

    private static byte[] Raw(byte[] root, int actions, string owner = "kiln")
    {
        var w = new NetWriter();
        w.UInt32(0x80000002).Byte(0);
        Str(w, owner);
        w.Raw(root).Byte((byte)actions);
        for (var i = 0; i < actions; i++)
        {
            w.Byte(2);
            Str(w, "c");
            w.UInt16(0);
        }
        return w.ToArray();
    }
}
