// SPDX-License-Identifier: MIT
// GitHub #44 phase 3: the client's click actions on rich chat lines (ChatLineActions, ChatActionPopup) against fakes for
// the network, the chat field, the clipboard, Client.OpenUrl and the Kiln menu: a delivered RichLine's actions are kept
// per server link; run and callback become a Click to the line's link (4 a second), suggest/copy/url/internal stay on
// the client under their rules; links off hides and refuses links; several actions open the popup; labels and hints.
using Kiln.FakeUi;
using Xunit;

namespace Kiln.ChatLineActionsTests;

[Collection(UiSerial.Name)]
public sealed class ChatLineActionsTests : IDisposable
{
    private readonly List<(object? Link, uint Id, byte Index)> _clicks = [];
    private readonly List<string> _suggested = [], _copied = [], _opened = [];
    private int _commands;
    private bool _links = true;
    private long _now = 50_000;
    private static readonly object Link = new();

    public ChatLineActionsTests()
    {
        ChatLineActions.ResetForTests();
        ChatLineActions.Now = () => _now;
        ChatLineActions.SendClick = (link, id, index) =>
        {
            _clicks.Add((link, id, index));
            return true;
        };
        ChatLineActions.SuggestText = t => { _suggested.Add(t); return true; };
        ChatLineActions.CopyText = t => { _copied.Add(t); return true; };
        ChatLineActions.OpenUrl = u => { _opened.Add(u); return true; };
        ChatLineActions.OpenCommands = () => { _commands++; return true; };
        ChatLineActions.LinksOn = () => _links;
        ChatActionPopup.ChatOpen = () => true;
    }

    public void Dispose()
    {
        ChatLineActions.ResetForTests();
        ChatActionPopup.ChatOpen = static () => UiNative.ChatInput() is not null;
        ChatLinksSetting.ResetForTests();
    }

    private static byte[] Body(uint id, ChatText text) =>
        ChatLinesCodec.Write(new ChatRichLine(id, ChatLineCategory.Mod, "m", text));

    private static void Deliver(uint id, ChatText text, uint generation = 1) => ChatLineActions.Remember(Link, generation, Body(id, text));

    [Fact]
    public void A_line_with_one_run_action_sends_a_click_to_its_link_on_a_click()
    {
        Deliver(0x80000001, ChatText.Of("[Teleport]").OnClick(ClickAction.Run("/tp home")));
        var a = Assert.Single(ChatLineActions.For(0x80000001)!);
        Assert.Equal(("[Teleport]", "Click to run /tp home"), (a.Label, a.Hint));
        Assert.Equal("Click to run /tp home", ChatLineActions.Hint(0x80000001));
        Assert.True(ChatLineActions.Click(0x80000001, 10, 10));
        Assert.Equal(new[] { (Link, 0x80000001u, (byte)0) }, _clicks.Select(c => (c.Link!, c.Id, c.Index)));
        Assert.Null(ChatActionPopup.Rows);
    }

    [Fact]
    public void Lines_without_actions_or_not_kiln_lines_offer_nothing()
    {
        Deliver(0x80000002, ChatText.Parse("<gold>no clicks</gold>"));
        Assert.Null(ChatLineActions.For(0x80000002));
        Assert.Null(ChatLineActions.For(0x00000002));
        Assert.False(ChatLineActions.Click(0x80000002, 0, 0));
        ChatLineActions.Remember(Link, 1, [1, 2, 3]);  // a body that does not decode: nothing kept, nothing thrown
        Assert.Empty(_clicks);
    }

    [Fact]
    public void Several_actions_open_the_popup_and_a_row_runs_its_own_action_on_the_client()
    {
        var text = ChatText.Of("Copy coordinates").OnClick(ClickAction.Copy("12 40 -3"))
            .Append(" ").Append(ChatText.Of("Edit").OnClick(ClickAction.Suggest("/waypoint add ")))
            .Append(" ").Append(ChatText.Image("info_circle").OnClick(ClickAction.Callback(_ => { })));
        Deliver(0x80000003, text);
        var actions = ChatLineActions.For(0x80000003)!;
        Assert.Equal(new[] { "Copy coordinates", "Edit", "Use" }, actions.Select(a => a.Label));  // an image's action: the kind's word
        Assert.Equal("Click for 3 choices", ChatLineActions.Hint(0x80000003));
        Assert.True(ChatLineActions.Click(0x80000003, 100, 200));
        Assert.Equal(new[] { "Copy coordinates", "Edit", "Use" }, ChatActionPopup.Rows);
        Assert.True(ChatActionPopup.Pick(0));
        Assert.Equal(new[] { "12 40 -3" }, _copied);
        Assert.Null(ChatActionPopup.Rows);  // a pick closes it
        ChatLineActions.Click(0x80000003, 100, 200);
        Assert.True(ChatActionPopup.Pick(1));
        Assert.Equal(new[] { "/waypoint add " }, _suggested);
        ChatLineActions.Click(0x80000003, 100, 200);
        Assert.True(ChatActionPopup.Pick(2));
        Assert.Equal((0x80000003u, (byte)2), (_clicks.Single().Id, _clicks.Single().Index));  // the callback: a Click
    }

    [Fact]
    public void The_popup_closes_when_the_chat_closes_or_after_15_seconds()
    {
        Deliver(0x80000004, ChatText.Of("a").OnClick(ClickAction.Copy("a")).Append(ChatText.Of("b").OnClick(ClickAction.Copy("b"))));
        ChatLineActions.Click(0x80000004, 0, 0);
        Assert.True(ChatActionPopup.Live());
        _now += ChatActionPopup.OpenMs;
        Assert.False(ChatActionPopup.Live());
        ChatLineActions.Click(0x80000004, 0, 0);
        ChatActionPopup.ChatOpen = () => false;
        Assert.False(ChatActionPopup.Live());
        Assert.False(ChatActionPopup.Pick(0));
        Assert.Empty(_copied);
    }

    [Fact]
    public void Links_ask_through_OpenUrl_and_the_players_switch_hides_and_refuses_them()
    {
        Deliver(0x80000005, ChatText.Of("Wiki").OnClick(ClickAction.OpenUrl("https://example.com/wiki?a=1")));
        var a = Assert.Single(ChatLineActions.For(0x80000005)!);
        Assert.Equal("Click to open a link to example.com", a.Hint);
        Assert.True(ChatLineActions.Click(0x80000005, 0, 0));
        Assert.Equal(new[] { "https://example.com/wiki?a=1" }, _opened);
        _links = false;
        Assert.Null(ChatLineActions.For(0x80000005));
        Assert.False(ChatLineActions.Activate(0x80000005, 0));
        Assert.Single(_opened);
    }

    [Fact]
    public void Only_actions_this_client_can_do_are_offered()
    {
        // a server could put anything on the wire: an http link, an unknown internal value, a suggestion the field can't hold
        var body = new NetWriter();
        body.UInt32(0x80000006).Byte(1);
        Str(body, "m");
        // root: text "x", no flags, inherit, no hover, action 0, 3 children each with actions 1..3
        body.Byte(0); Str(body, "x"); body.Byte(0).UInt32(0); Str(body, ""); body.Byte(0).VarUInt(3);
        for (byte i = 1; i <= 3; i++) { body.Byte(0); Str(body, "y" + i); body.Byte(0).UInt32(0); Str(body, ""); body.Byte(i).VarUInt(0); }
        body.Byte(4);
        Action(body, 3, "http://example.com/");  // http: not a link Client.OpenUrl opens
        Action(body, 5, "something-else");       // an internal value this client does not know
        Action(body, 1, "/" + new string('s', 300));  // longer than the chat field's replace op takes
        Action(body, 5, "commands");
        ChatLineActions.Remember(Link, 1, body.ToArray());
        var a = Assert.Single(ChatLineActions.For(0x80000006)!);
        Assert.Equal((3, (byte)5, "y3"), (a.Index, a.Kind, a.Label));
        Assert.Equal("Click to open the command list", a.Hint);
        Assert.False(ChatLineActions.Activate(0x80000006, 0));
        Assert.True(ChatLineActions.Click(0x80000006, 0, 0));
        Assert.Equal(1, _commands);
    }

    private static void Str(NetWriter w, string s)
    {
        var b = System.Text.Encoding.UTF8.GetBytes(s);
        w.VarUInt((ulong)b.Length).Raw(b);
    }

    private static void Action(NetWriter w, byte kind, string value)
    {
        w.Byte(kind);
        Str(w, value);
        w.UInt16(0);
    }

    [Fact]
    public void Server_clicks_are_held_to_4_a_second_here_too()
    {
        Deliver(0x80000007, ChatText.Of("go").OnClick(ClickAction.Run("/go")));
        for (var i = 0; i < 4; i++) Assert.True(ChatLineActions.Click(0x80000007, 0, 0));
        Assert.False(ChatLineActions.Click(0x80000007, 0, 0));
        _now += 1000;
        Assert.True(ChatLineActions.Click(0x80000007, 0, 0));
        Assert.Equal(5, _clicks.Count);
    }

    [Fact]
    public void A_new_link_forgets_the_old_lines_and_lines_go_after_10_minutes_or_past_512()
    {
        Deliver(0x80000008, ChatText.Of("go").OnClick(ClickAction.Run("/go")));
        Deliver(0x80000009, ChatText.Of("go").OnClick(ClickAction.Run("/go")), generation: 2);
        Assert.Null(ChatLineActions.For(0x80000008));
        Assert.NotNull(ChatLineActions.For(0x80000009));
        ChatLineActions.Retire(3);
        Assert.Null(ChatLineActions.For(0x80000009));

        Deliver(0x8000000a, ChatText.Of("go").OnClick(ClickAction.Run("/go")), generation: 3);
        _now += ChatLineActions.KeepMs;
        Assert.Null(ChatLineActions.For(0x8000000a));

        for (uint i = 1; i <= 520; i++) Deliver(0x80001000 + i, ChatText.Of("go").OnClick(ClickAction.Run("/go")), generation: 3);
        Assert.Null(ChatLineActions.For(0x80001001));
        Assert.NotNull(ChatLineActions.For(0x80001000 + 520));
    }

    [Theory]
    [InlineData("{}", true)]
    [InlineData("{\"ui\": {\"chatLinks\": true}}", true)]
    [InlineData("{\"ui\": {\"chatLinks\": false}}", false)]
    [InlineData("{\"ui\": {\"chatLinks\": \"off\"}}", true)]
    [InlineData("not json", true)]
    public void The_links_switch_is_off_only_for_chatLinks_false(string json, bool on) => Assert.Equal(on, ChatLinksSetting.Parse(json));

    [Fact]
    public void The_links_switch_follows_kiln_json()
    {
        var path = Path.Combine(Path.GetTempPath(), "kiln-chatlinks-" + Guid.NewGuid().ToString("N") + ".json");
        try
        {
            ChatLinksSetting.ResetForTests();
            ChatLinksSetting.PathOverride = path;
            Assert.True(ChatLinksSetting.On());  // no file: on
            File.WriteAllText(path, "{\"ui\": {\"chatLinks\": false}}");
            ChatLinksSetting.ResetForTests();
            ChatLinksSetting.PathOverride = path;
            Assert.False(ChatLinksSetting.On());
        }
        finally { File.Delete(path); }
    }
}
