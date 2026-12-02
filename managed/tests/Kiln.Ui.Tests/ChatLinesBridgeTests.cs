// SPDX-License-Identifier: MIT
// GitHub #44 phase 2: Kiln.Ui's end of rich chat lines (ChatLinesBridge, ChatLinesClient's sink) against a fake
// chat_lines slot: the bodies reach kiln.ui unchanged, a new server link, a new world or a connect/disconnect forgets the
// old lines, the renderer's flags become Caps features, an older kiln.ui (no slot) means plain lines. No game.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln.FakeUi;
using Xunit;

namespace Kiln.ChatLinesBridgeTests;

[Collection(UiSerial.Name)]
public sealed unsafe class ChatLinesBridgeTests : IDisposable
{
    private readonly IKilnBackend _previous;
    private readonly Func<uint> _worldBefore = ChatLinesBridge.World;
    private static readonly List<(uint Op, uint Link, byte[] Body)> Calls = [];
    private static int _answer;
    private static uint _flags, _changes, _reason;
    private static uint _world;
    private static ManualResetEventSlim? _putEntered, _allowPut;

    public ChatLinesBridgeTests()
    {
        _previous = Backend.Current;
        FakeUiTable.Install();
        Backend.Current = new FakeUiTable.Backend();
        UiNative.ResetForTests();
        Calls.Clear();
        _answer = 0;
        _flags = _changes = _reason = 0;
        _world = 1;
        _putEntered = _allowPut = null;
        ChatLinesBridge.World = static () => _world;
        ChatLinesBridge.Instance.ResetForTests();
        ChatLinesClient.Sink = null;
    }

    public void Dispose()
    {
        UiNativeChatLines.Override = null;
        ChatLinesClient.Sink = null;
        ChatLinesBridge.World = _worldBefore;
        ChatLinesBridge.Instance.ResetForTests();
        Backend.Current = _previous;
        UiNative.ResetForTests();
        FakeUiTable.Free();
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Slot(UiNativeChatLines.ChatLines* io)
    {
        if (io->Size < (uint)sizeof(UiNativeChatLines.ChatLines)) return UiNativeChatLines.Refused;
        var body = io->Data == null ? [] : new ReadOnlySpan<byte>(io->Data, (int)io->DataLen).ToArray();
        if (io->Operation == UiNativeChatLines.OpPut && _putEntered is { } entered)
        {
            entered.Set();
            _allowPut!.Wait(TimeSpan.FromSeconds(10));
        }
        Calls.Add((io->Operation, io->Link, body));
        if (io->Operation == UiNativeChatLines.OpFeatures)
        {
            io->Flags = _flags;
            io->Changes = _changes;
        }
        if (io->Operation == UiNativeChatLines.OpPut) io->Reason = _reason;
        return io->Operation == UiNativeChatLines.OpPut ? _answer : UiNative.Ok;
    }

    private static readonly byte[] Body = [0x01, 0x00, 0x00, 0x80, 0x02, 0x00];

    [Fact]
    public void The_slot_follows_claim_back()
    {
        Assert.Equal(40, sizeof(UiNativeChatLines.ChatLines));
        Assert.Equal(20, (int)Marshal.OffsetOf<UiNativeChatLines.ChatLines>(nameof(UiNativeChatLines.ChatLines.DataLen)));
        Assert.Equal(24, (int)Marshal.OffsetOf<UiNativeChatLines.ChatLines>(nameof(UiNativeChatLines.ChatLines.Data)));
        Assert.Equal(32, (int)Marshal.OffsetOf<UiNativeChatLines.ChatLines>(nameof(UiNativeChatLines.ChatLines.Reason)));
        Assert.Equal(1112, sizeof(UiNativeChatLines.TableChatLines));  // chat_lines at 1104, after claim_back
        Assert.Equal(1104, (int)Marshal.OffsetOf<UiNativeChatLines.TableChatLines>(nameof(UiNativeChatLines.TableChatLines.ChatLinesFn)));
    }

    [Fact]
    public void A_body_reaches_kiln_ui_unchanged_under_one_link_per_server()
    {
        UiNativeChatLines.Override = &Slot;
        ChatLinesBridge.Start();
        var server = new object();
        Assert.True(ChatLinesClient.Deliver(server, Body));
        Assert.True(ChatLinesClient.Deliver(server, Body));
        Assert.Equal(new[] { (2u, 1u), (1u, 1u), (1u, 1u) }, Calls.Select(c => (c.Op, c.Link)));  // reset once, then two puts
        Assert.Equal(Body, Calls[1].Body);
        Calls.Clear();
        Assert.True(ChatLinesClient.Deliver(ChatLinesClient.Hosted, Body));  // another link: the old lines go
        Assert.Equal(new[] { (2u, 2u), (1u, 2u) }, Calls.Select(c => (c.Op, c.Link)));
        Calls.Clear();
        _world = 2;  // another world on the same link (a hosted game after another)
        Assert.True(ChatLinesClient.Deliver(ChatLinesClient.Hosted, Body));
        Assert.Equal(new[] { (2u, 3u), (1u, 3u) }, Calls.Select(c => (c.Op, c.Link)));
        Calls.Clear();
        ChatLinesBridge.Instance.Forget();  // a connect or a disconnect
        Assert.Equal(new[] { (2u, 4u) }, Calls.Select(c => (c.Op, c.Link)));
        Assert.True(ChatLinesClient.Deliver(ChatLinesClient.Hosted, Body));
        Assert.Equal((2u, 5u), (Calls[1].Op, Calls[1].Link));  // the same link again is a new link after a forget
    }

    [Fact]
    public void A_reset_cannot_be_overtaken_by_an_in_flight_hosted_put()
    {
        UiNativeChatLines.Override = &Slot;
        ChatLinesBridge.Start();
        using var entered = _putEntered = new ManualResetEventSlim();
        using var release = _allowPut = new ManualResetEventSlim();
        using var forgetting = new ManualResetEventSlim();
        var put = Task.Run(() => ChatLinesClient.Deliver(ChatLinesClient.Hosted, Body));
        Task? reset = null;
        bool resetBeforePut;
        try
        {
            Assert.True(entered.Wait(TimeSpan.FromSeconds(10)));
            reset = Task.Run(() => { forgetting.Set(); ChatLinesBridge.Instance.Forget(); });
            Assert.True(forgetting.Wait(TimeSpan.FromSeconds(10)));
            resetBeforePut = reset.Wait(TimeSpan.FromSeconds(1));
        }
        finally
        {
            release.Set();
            Assert.True(put.Wait(TimeSpan.FromSeconds(10)));
            if (reset is not null) Assert.True(reset.Wait(TimeSpan.FromSeconds(10)));
            _putEntered = _allowPut = null;
        }
        Assert.False(resetBeforePut);
        Assert.Equal(new[] { (2u, 1u), (1u, 1u), (2u, 2u) }, Calls.Select(c => (c.Op, c.Link)));
    }

    [Fact]
    public void A_world_change_forgets_old_lines_even_without_another_delivery()
    {
        UiNativeChatLines.Override = &Slot;
        ChatLinesBridge.Start();
        Assert.True(ChatLinesClient.Deliver(ChatLinesClient.Hosted, Body));
        Calls.Clear();
        _world = 2;
        ChatLinesClient.Features(out _);  // polled every service tick, even when nobody sends a line
        Assert.Equal(new[] { (2u, 2u), (3u, 0u) }, Calls.Select(c => (c.Op, c.Link)));
        Calls.Clear();
        ChatLinesClient.Features(out _);
        Assert.Equal(new[] { (3u, 0u) }, Calls.Select(c => (c.Op, c.Link)));
        Assert.True(ChatLinesClient.Deliver(ChatLinesClient.Hosted, Body));
        Assert.Equal((1u, 2u), (Calls[^1].Op, Calls[^1].Link));
    }

    [Fact]
    public void A_refused_body_is_false_and_its_line_stays_plain()
    {
        UiNativeChatLines.Override = &Slot;
        ChatLinesBridge.Start();
        _answer = UiNativeChatLines.Refused;
        _reason = 4;
        Assert.False(ChatLinesClient.Deliver(new object(), Body));
        _answer = UiNativeChatLines.Unavailable;  // rich lines off (switch, build, crash guard)
        Assert.False(ChatLinesClient.Deliver(new object(), Body));
    }

    [Fact]
    public void The_renderer_flags_become_caps_features()
    {
        UiNativeChatLines.Override = &Slot;
        ChatLinesBridge.Start();
        _flags = 3;
        _changes = 7;
        Assert.Equal(ChatClientFeatures.Rich | ChatClientFeatures.LineColor, ChatLinesClient.Features(out var changes));
        Assert.Equal(7u, changes);
        _flags = 1 | (1u << 20);  // a bit this Kiln does not know is not announced
        Assert.Equal(ChatClientFeatures.Rich, ChatLinesClient.Features(out _));
        _flags = 0;
        _changes = 8;  // a fault turned them off: the change count moves, Caps goes again
        Assert.Equal(ChatClientFeatures.None, ChatLinesClient.Features(out changes));
        Assert.Equal(8u, changes);
    }

    [Fact]
    public void Without_kiln_ui_or_its_slot_lines_stay_plain()
    {
        Assert.Equal(ChatClientFeatures.None, ChatLinesClient.Features(out var none));  // no sink at all (a server)
        Assert.Equal(0u, none);
        Assert.False(ChatLinesClient.Deliver(new object(), Body));
        ChatLinesBridge.Start();  // the fake table is an older kiln.ui's: no chat_lines slot
        Assert.False(ChatLinesClient.Deliver(new object(), Body));
        Assert.Equal(ChatClientFeatures.None, ChatLinesClient.Features(out var changes));
        Assert.Equal(0u, changes);
        Assert.Equal(UiNativeChatLines.Unavailable, UiNativeChatLines.Put(1, Body, out _));
    }
}
