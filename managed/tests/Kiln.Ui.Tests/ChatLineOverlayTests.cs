// SPDX-License-Identifier: MIT
// GitHub #44 phase 3 S3.1: the overlay over clickable Kiln lines (ChatLineOverlay) against a fake chat_lines slot: the
// layout of kiln_ui.h KilnUiChatLineRects, which line the pointer is over, and that the mouse is taken only over a Kiln
// line with actions of a chat that frees the mouse now (never over the game's world, another chat, a line without
// actions, or before lane chat-click-server's actions are wired). No game.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln.FakeUi;
using Xunit;

namespace Kiln.ChatLineOverlayTests;

[Collection(UiSerial.Name)]
public sealed unsafe class ChatLineOverlayTests : IDisposable
{
    private readonly IKilnBackend _previous;
    private static UiNativeChatLineRects.LineRect[] _lines = [];
    private static uint _surfaces, _count;
    private static int _answer;
    private static uint _lastOp;

    public ChatLineOverlayTests()
    {
        _previous = Backend.Current;
        FakeUiTable.Install();
        Backend.Current = new FakeUiTable.Backend();
        UiNative.ResetForTests();
        _lines = [];
        _surfaces = 0;
        _count = uint.MaxValue;
        _answer = UiNative.Ok;
        _lastOp = 0;
        ChatLineOverlay.Actions = NoChatLineActions.Instance;
    }

    public void Dispose()
    {
        UiNativeChatLines.Override = null;
        ChatLineOverlay.Actions = NoChatLineActions.Instance;
        Backend.Current = _previous;
        UiNative.ResetForTests();
        FakeUiTable.Free();
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Slot(UiNativeChatLines.ChatLines* io)
    {
        _lastOp = io->Operation;
        if (io->Operation != UiNativeChatLineRects.OpRects) return UiNativeChatLines.Refused;
        if (io->DataLen < (uint)sizeof(UiNativeChatLineRects.Rects)) return UiNativeChatLines.Refused;
        var r = (UiNativeChatLineRects.Rects*)io->Data;
        if (r->Size < (uint)sizeof(UiNativeChatLineRects.Rects)) return UiNativeChatLines.Refused;
        if (_answer != UiNative.Ok) return _answer;
        r->Count = _count == uint.MaxValue ? (uint)_lines.Length : _count;
        r->Surfaces = _surfaces;
        r->Frame = 77;
        var dst = (UiNativeChatLineRects.LineRect*)r->Lines;
        for (var i = 0; i < _lines.Length && i < UiNativeChatLineRects.Max; i++) dst[i] = _lines[i];
        return UiNative.Ok;
    }

    private sealed class Actions(params uint[] withActions) : IChatLineActions
    {
        public readonly List<(uint Id, float X, float Y, uint Focused)> Clicks = [];
        public IReadOnlyList<string>? Hints(uint tag2) => withActions.Contains(tag2) ? ["Click to run /tp home", "Copy"] : null;
        public void Click(uint tag2, float x, float y, in UiNative.ChatCompletion field, string fieldText) =>
            Clicks.Add((tag2, x, y, field.Focused));
    }

    private static UiNativeChatLineRects.LineRect Line(float y, uint id, uint surface = 1) =>
        new() { X = 40, Y = y, Width = 500, Height = 24, Id = id, Surface = surface };

    [Fact]
    public void The_rects_struct_is_kiln_uis()
    {
        Assert.Equal(24, sizeof(UiNativeChatLineRects.LineRect));
        Assert.Equal(792, sizeof(UiNativeChatLineRects.Rects));
        Assert.Equal(16, (int)Marshal.OffsetOf<UiNativeChatLineRects.Rects>(nameof(UiNativeChatLineRects.Rects.Frame)));
        Assert.Equal(24, (int)Marshal.OffsetOf<UiNativeChatLineRects.Rects>(nameof(UiNativeChatLineRects.Rects.Lines)));
        Assert.Equal(32, UiNativeChatLineRects.Max);
    }

    [Fact]
    public void The_lines_come_from_op_5()
    {
        UiNativeChatLines.Override = &Slot;
        _lines = [Line(800, 0x80000001u), Line(824, 0x80000002u, 2)];
        _surfaces = 3;
        var into = new List<ChatLineRect>();
        Assert.True(UiNativeChatLineRects.Read(into, out var surfaces, out var frame));
        Assert.Equal(5u, _lastOp);
        Assert.Equal(3u, surfaces);
        Assert.Equal(77ul, frame);
        Assert.Equal(new ChatLineRect(40, 800, 500, 24, 0x80000001u, 1), into[0]);
        Assert.Equal(2u, into[1].Surface);
        // clickable lines off (or kiln.ui says so): nothing
        _answer = UiNativeChatLines.Unavailable;
        Assert.False(UiNativeChatLineRects.Read(into, out _, out _));
        Assert.Empty(into);
        // a malformed count: nothing
        _answer = UiNative.Ok;
        _count = 33;
        Assert.False(UiNativeChatLineRects.Read(into, out _, out _));
        // no slot (an older kiln-ui.dll): nothing
        UiNativeChatLines.Override = null;
        Assert.False(UiNativeChatLineRects.Read(into, out _, out _));
    }

    [Fact]
    public void Only_a_kiln_line_with_actions_in_a_chat_that_frees_the_mouse_reacts()
    {
        var lines = new List<ChatLineRect>
        {
            new(40, 800, 500, 24, 0x80000001u, 1),
            new(40, 824, 500, 48, 0x80000002u, 1),  // a wrapped line: two text lines
            new(40, 872, 500, 24, 0x80000003u, 1),  // no actions
            new(600, 200, 400, 24, 0x80000004u, 2), // the Social tab
        };
        static bool Has(uint id) => id is 0x80000001u or 0x80000002u or 0x80000004u;
        Assert.Equal(0, ChatLineHoverRules.Hit(lines, 1, 41, 801, Has));
        Assert.Equal(1, ChatLineHoverRules.Hit(lines, 1, 300, 870, Has));     // the second text line of the wrapped one
        Assert.Equal(-1, ChatLineHoverRules.Hit(lines, 1, 300, 880, Has));    // no actions: the mouse stays the game's
        Assert.Equal(-1, ChatLineHoverRules.Hit(lines, 1, 39, 801, Has));     // left of it
        Assert.Equal(-1, ChatLineHoverRules.Hit(lines, 1, 300, 896, Has));    // below the last line
        Assert.Equal(-1, ChatLineHoverRules.Hit(lines, 1, 960, 540, Has));    // the world
        Assert.Equal(-1, ChatLineHoverRules.Hit(lines, 0, 41, 801, Has));     // the HUD chat closed (no field focus)
        Assert.Equal(-1, ChatLineHoverRules.Hit(lines, 1, 700, 210, Has));    // the Social tab not shown
        Assert.Equal(3, ChatLineHoverRules.Hit(lines, 2, 700, 210, Has));
        Assert.Equal(-1, ChatLineHoverRules.Hit(lines, 1, float.NaN, 801, Has));
        // malformed lines never react: no Kiln bit, an unknown chat, no size, not a number
        var bad = new List<ChatLineRect>
        {
            new(40, 800, 500, 24, 0x00000001u, 1), new(40, 800, 500, 24, 0x80000001u, 3),
            new(40, 800, 0, 24, 0x80000001u, 1), new(float.NaN, 800, 500, 24, 0x80000001u, 1),
        };
        Assert.Equal(-1, ChatLineHoverRules.Hit(bad, 3, 41, 801, static _ => true));
    }

    [Fact]
    public void Without_lane_bs_actions_nothing_reacts()
    {
        Assert.IsType<NoChatLineActions>(ChatLineOverlay.Actions);
        var lines = new List<ChatLineRect> { new(40, 800, 500, 24, 0x80000001u, 1) };
        Assert.Null(ChatLineOverlay.Pick(lines, 1, 41, 801));
        ChatLineOverlay.Actions = new Actions(0x80000001u);
        Assert.Equal(lines[0], ChatLineOverlay.Pick(lines, 1, 41, 801));
        Assert.Null(ChatLineOverlay.Pick(lines, 0, 41, 801));
    }

    [Fact]
    public void The_tooltip_lists_what_a_click_does()
    {
        Assert.Equal("Click to run /tp home\nCopy", ChatLineHoverRules.Tooltip(["Click to run /tp home", "", "Copy"]));
        Assert.Equal("a\nb\nc\nd\n...", ChatLineHoverRules.Tooltip(["a", "b", "c", "d", "e"]));
    }

    [Fact]
    public void Drawing_without_lines_takes_nothing()
    {
        // no slot, clickable lines off, or no line under the pointer: no window, no hover capture
        var actions = new Actions(0x80000001u);
        ChatLineOverlay.Actions = actions;
        UiNativeChatLines.Override = &Slot;
        _lines = [];
        _surfaces = 1;
        ChatLineOverlay.Draw(new UiDraw());
        Assert.Equal(5u, _lastOp);
        Assert.Empty(actions.Clicks);
        _answer = UiNativeChatLines.Unavailable;
        _lines = [Line(800, 0x80000001u)];
        ChatLineOverlay.Draw(new UiDraw());
        Assert.Empty(actions.Clicks);
    }
}
