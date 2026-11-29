// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.Blocks.Tests;

/// <summary>Notices (Kiln.Blocks, since mod API 0.2.30) without a game: where a player's notice goes (the host's own screen,
/// a Kiln client, chat, nowhere), the per-player limit, the text, and the client's own limit on what a server sends.</summary>
public sealed class NoticesTests
{
    private sealed class World
    {
        public long Now = 50_000;
        public EntityId Host = new(1), Joined = new(2), Vanilla = new(3), Gone = new(9);
        public bool HostDraws = true, SendWorks = true, ChatWorks = true;
        public readonly List<string> Toasts = [], Sent = [], Chat = [];

        public NoticeEngine Engine() => new()
        {
            Clock = () => Now,
            IsLocalDrawable = p => HostDraws && p == Host,
            HasChannel = p => p == Joined,
            InGame = p => p == Host || p == Joined || p == Vanilla,
            ToastHere = (t, _, _) => Toasts.Add(t),
            Send = (p, t, _, _) =>
            {
                if (SendWorks) Sent.Add($"{p.Value}:{t}");
                return SendWorks;
            },
            Tell = (p, t) =>
            {
                if (ChatWorks) Chat.Add($"{p.Value}:{t}");
                return ChatWorks;
            },
        };
    }

    [Fact]
    public void TheHostsOwnPlayerSeesItAtOnceAJoinedKilnPlayerGetsItAndAVanillaPlayerGetsChat()
    {
        var w = new World();
        var n = w.Engine();
        var host = n.Show(w.Host, "Cade is waiting at the saw", ToastKind.Info, 5, chatFallback: true);
        Assert.Equal((true, NoticeDelivery.Shown), (host.Ok, host.Delivery));
        Assert.Equal(["Cade is waiting at the saw"], w.Toasts);
        var joined = n.Show(w.Joined, "hello", ToastKind.Success, 5, true);
        Assert.Equal(NoticeDelivery.Sent, joined.Delivery);
        Assert.Equal(["2:hello"], w.Sent);
        var vanilla = n.Show(w.Vanilla, "two\nlines", ToastKind.Warning, 5, true);
        Assert.Equal(NoticeDelivery.Chat, vanilla.Delivery);
        Assert.Equal(["3:two lines"], w.Chat);  // chat takes one line
        Assert.Null(vanilla.Reason);
    }

    [Fact]
    public void WithoutChatAPlayerWhoseGameDrawsNoNoticesGetsNothingAndTheResultSaysWhy()
    {
        var w = new World();
        var n = w.Engine();
        var r = n.Show(w.Vanilla, "x", ToastKind.Info, 5, chatFallback: false);
        Assert.False(r.Ok);
        Assert.Equal(NoticeDelivery.None, r.Delivery);
        Assert.StartsWith("NoNoticeClient:", r.Reason);
        Assert.Empty(w.Chat);
        // the host without Kiln's overlay (an unsupported renderer) is such a player too
        w.HostDraws = false;
        Assert.Equal(NoticeDelivery.Chat, n.Show(w.Host, "y", ToastKind.Info, 5, true).Delivery);
        Assert.Empty(w.Toasts);
        // a send that did not go out falls back like a vanilla player
        w.SendWorks = false;
        Assert.Equal(NoticeDelivery.Chat, n.Show(w.Joined, "z", ToastKind.Info, 5, true).Delivery);
        w.ChatWorks = false;
        var none = n.Show(w.Joined, "z", ToastKind.Info, 5, true);
        Assert.StartsWith("NotDelivered:", none.Reason);
    }

    [Fact]
    public void APlayerNotInTheWorldIsARefusalNotAnException()
    {
        var w = new World();
        var n = w.Engine();
        var r = n.Show(w.Gone, "x", ToastKind.Info, 5, true);
        Assert.False(r.Ok);
        Assert.StartsWith("NotInGame:", r.Reason);
        Assert.StartsWith("NotInGame:", n.Show(EntityId.None, "x", ToastKind.Info, 5, true).Reason);
        IKilnResult result = r;
        Assert.False(result.Ok);
    }

    [Fact]
    public void EachPlayerGetsAtMostABurstInTheWindow()
    {
        var w = new World();
        var n = w.Engine();
        for (var i = 0; i < Notices.PerPlayerBurst; i++) Assert.True(n.Show(w.Host, $"n{i}", ToastKind.Info, 5, true).Ok);
        var over = n.Show(w.Host, "too many", ToastKind.Info, 5, true);
        Assert.StartsWith("Throttled:", over.Reason);
        Assert.True(n.Show(w.Joined, "another player", ToastKind.Info, 5, true).Ok);  // per player
        w.Now += (long)Notices.PerPlayerWindow.TotalMilliseconds;
        Assert.True(n.Show(w.Host, "later", ToastKind.Info, 5, true).Ok);
        // a refused notice does not count: a player whose game draws none is not throttled by the tries
        var k = w.Engine();
        for (var i = 0; i < 10; i++) k.Show(w.Vanilla, "x", ToastKind.Info, 5, chatFallback: false);
        Assert.True(k.Show(w.Vanilla, "x", ToastKind.Info, 5, chatFallback: true).Ok);
    }

    [Fact]
    public void RoutingNamesWhatShowWouldDo()
    {
        var w = new World();
        var n = w.Engine();
        Assert.Equal(NoticeDelivery.Shown, n.Route(w.Host));
        Assert.Equal(NoticeDelivery.Sent, n.Route(w.Joined));
        Assert.Equal(NoticeDelivery.Chat, n.Route(w.Vanilla));
        Assert.Equal(NoticeDelivery.None, n.Route(EntityId.None));
    }

    [Theory]
    [InlineData("  hello  ", "hello")]
    [InlineData("a\tb\u0007c", "abc")]
    [InlineData("1\n2\n3\n4\n5\n6", "1\n2\n3\n456")]
    [InlineData("line\r\nnext", "line\nnext")]
    public void TheTextIsCleanedAsItGoesOut(string text, string clean) => Assert.Equal(clean, NoticeText.Clean(text));

    [Fact]
    public void AnEmptyOrTooLongTextIsABadArgument()
    {
        Assert.Throws<ArgumentException>(() => NoticeText.Clean(""));
        Assert.Throws<ArgumentException>(() => NoticeText.Clean(" \n\t "));
        Assert.Throws<ArgumentException>(() => NoticeText.Clean(new string('x', Notices.MaxTextBytes + 1)));
        Assert.Equal(Notices.MaxTextBytes, NoticeText.Clean(new string('x', Notices.MaxTextBytes)).Length);
        Assert.Throws<ArgumentException>(() => NoticeText.Clean(new string('é', Notices.MaxTextBytes / 2 + 1)));  // bytes, not characters
    }

    [Fact]
    public void AClientDrawsAtMostItsBurstOfAServersNotices()
    {
        var l = new NoticeLimiter(NoticeChannel.ClientBurst, NoticeChannel.ClientWindowMs);
        for (var i = 0; i < NoticeChannel.ClientBurst; i++) Assert.True(l.Admit(1000));
        Assert.False(l.Admit(1001));
        Assert.Equal(1, l.Dropped);
        Assert.True(l.Admit(1000 + NoticeChannel.ClientWindowMs));
    }

    [Fact]
    public void TheResultSaysHowItWent()
    {
        Assert.Equal("notice to 7: Sent", new NoticeResult(new EntityId(7), NoticeDelivery.Sent, "ignored").ToString());
        var no = new NoticeResult(new EntityId(7), NoticeDelivery.None, null);
        Assert.Equal("not delivered", no.Reason);
    }
}
