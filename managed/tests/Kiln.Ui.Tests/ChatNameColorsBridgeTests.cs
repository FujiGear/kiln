// SPDX-License-Identifier: MIT
// GitHub #44 phase 5 (lane chat-colors): Kiln.Ui's end of players' name colours (ChatNameColorsBridge, ChatLinesClient's
// name sink) against a fake chat_lines slot: a table reaches kiln.ui's op 8 unchanged, a refused one is reported, a clear
// is an empty table, the renderer's NAMECOLOR flag becomes the Caps feature, an older kiln.ui (no slot) draws none. No game.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln.FakeUi;
using Xunit;

namespace Kiln.ChatNameColorsBridgeTests;

[Collection(UiSerial.Name)]
public sealed unsafe class ChatNameColorsBridgeTests : IDisposable
{
    private readonly IKilnBackend _previous;
    private static readonly List<(uint Op, byte[] Body)> Calls = [];
    private static int _answer;
    private static uint _flags, _reason;

    public ChatNameColorsBridgeTests()
    {
        _previous = Backend.Current;
        FakeUiTable.Install();
        Backend.Current = new FakeUiTable.Backend();
        UiNative.ResetForTests();
        Calls.Clear();
        _answer = 0;
        _flags = _reason = 0;
        ChatNameColorsBridge.Instance.ResetForTests();
        ChatLinesClient.NameSink = null;
    }

    public void Dispose()
    {
        UiNativeChatLines.Override = null;
        ChatLinesClient.NameSink = null;
        ChatLinesClient.Sink = null;
        ChatNameColorsBridge.Instance.ResetForTests();
        Backend.Current = _previous;
        UiNative.ResetForTests();
        FakeUiTable.Free();
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Slot(UiNativeChatLines.ChatLines* io)
    {
        if (io->Size < (uint)sizeof(UiNativeChatLines.ChatLines)) return UiNativeChatLines.Refused;
        var body = io->Data == null ? [] : new ReadOnlySpan<byte>(io->Data, (int)io->DataLen).ToArray();
        Calls.Add((io->Operation, body));
        if (io->Operation == UiNativeChatLines.OpFeatures) io->Flags = _flags;
        if (io->Operation == ChatNameColorsBridge.OpNames)
        {
            io->Reason = _reason;
            return _answer;
        }
        return UiNative.Ok;
    }

    // the shared vector (Kiln.Api.Tests ChatNameColorsTests.Vector; native/services/ui/tests/chat_colors_test.cpp)
    private static readonly byte[] Table = Convert.FromHexString("02002a000000000000000c00000288776655443322110088ff01");

    [Fact]
    public void A_table_reaches_kiln_ui_unchanged()
    {
        UiNativeChatLines.Override = &Slot;
        ChatNameColorsBridge.Start();
        Assert.True(ChatLinesClient.NameColors(Table));
        var call = Calls.Single();
        Assert.Equal(8u, call.Op);
        Assert.Equal(Table, call.Body);
        Assert.Equal(8u, ChatNameColorsBridge.OpNames);
    }

    [Fact]
    public void A_refused_table_is_reported_and_a_clear_is_an_empty_table()
    {
        UiNativeChatLines.Override = &Slot;
        ChatLinesClient.NameSink = ChatNameColorsBridge.Instance;
        _answer = UiNativeChatLines.Refused;
        _reason = 4;
        Assert.False(ChatLinesClient.NameColors(Table));
        _answer = UiNativeChatLines.Unavailable;  // kept by kiln.ui, but name colours are off there
        Assert.False(ChatLinesClient.NameColors(Table));
        _answer = UiNative.Ok;
        ChatNameColorsBridge.Instance.Clear();
        Assert.Equal(8u, Calls[^1].Op);
        Assert.Empty(Calls[^1].Body);
    }

    [Fact]
    public void Without_the_slot_or_the_sink_no_names_are_coloured()
    {
        Assert.False(ChatLinesClient.NameColors(Table));  // no sink (a dedicated server, no kiln.ui)
        ChatLinesClient.NameSink = ChatNameColorsBridge.Instance;
        Assert.False(ChatLinesClient.NameColors(Table));  // a kiln-ui.dll without the chat_lines slot
        Assert.Empty(Calls);
    }

    [Fact]
    public void The_renderers_name_colour_flag_becomes_the_caps_feature()
    {
        UiNativeChatLines.Override = &Slot;
        ChatLinesClient.Sink = ChatLinesBridge.Instance;
        _flags = 1 | 16 | 64;  // rich, name colours, and a bit Kiln does not know
        Assert.Equal(ChatClientFeatures.Rich | ChatClientFeatures.NameColor, ChatLinesClient.Features(out _));
        _flags = 1;
        Assert.Equal(ChatClientFeatures.Rich, ChatLinesClient.Features(out _));
    }
}
