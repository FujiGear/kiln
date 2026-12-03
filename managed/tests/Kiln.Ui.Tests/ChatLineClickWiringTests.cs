// SPDX-License-Identifier: MIT
// GitHub #44 phase 3, merge-chat-click: the two lanes wired together. A line rectangle kiln.ui published (chat_lines op 5,
// lane chat-click-native's overlay) over a RichLine whose actions lane chat-click-server's ChatLineActions kept: the
// overlay shows the line's choices themselves (0.2.0-dev.32.13: no "Click for N choices" tooltip, no opaque fill over the
// line's text), a click on the line reaches ChatLineActions.Click (one action: a Click to the line's server; several: the
// list stays open), and while the pointer is over the list the overlay leaves the mouse to it. Fakes for kiln.ui's table,
// its pointer and the network; no game.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln.FakeUi;
using Xunit;

namespace Kiln.ChatLineClickWiringTests;

[Collection(UiSerial.Name)]
public sealed unsafe class ChatLineClickWiringTests : IDisposable
{
    private const uint One = 0x80000011u, Several = 0x80000012u, Other = 0x80000013u;
    private static readonly object Link = new();

    private static UiNativeChatLineRects.LineRect[] _lines = [];
    private static uint? _surfaces;
    private static UiNative.TableDrag* _drag;
    private static float _px, _py;
    private static bool _press;
    private static readonly List<string> Selectables = [];
    private static readonly List<(uint Slot, uint Rgba)> Colors = [];                 // the pushed colour stack
    private static readonly List<(string Label, uint? HeaderHovered)> SelectableLooks = [];  // null: the look's own
    private static readonly List<(float X0, float Y0, float X1, float Y1, uint Rgba, float Thickness)> Rects = [];
    private static readonly List<uint> Hovers = [];  // what kiln.ui's set_hover_capture was given, in order
    private static readonly List<(uint Slot, float X)> Vars = [];                       // the pushed style variable stack
    private static readonly List<(string Title, float? Border)> Windows = [];           // each Begin and its WindowBorderSize

    private readonly IKilnBackend _previous;
    private readonly List<(object? Link, uint Id, byte Index)> _clicks = [];

    public ChatLineClickWiringTests()
    {
        _previous = Backend.Current;
        FakeUiTable.Install();
        Backend.Current = new FakeUiTable.Backend();
        UiNative.ResetForTests();
        ref var t = ref FakeUiTable.Table->Base.Base.Base;
        t.Begin = &Begin;
        t.IsItemHovered = &Hovered;
        FakeUiTable.Table->Base.SelectableEx = &SelectableEx;
        FakeUiTable.Table->Base.PushColor = &PushColor;
        FakeUiTable.Table->Base.PopColor = &PopColor;
        FakeUiTable.Table->Base.DrawRectIn = &DrawRectIn;
        FakeUiTable.Table->Base.PushVar = &PushVar;
        FakeUiTable.Table->Base.PopVar = &PopVar;
        Vars.Clear();
        Windows.Clear();
        Colors.Clear();
        SelectableLooks.Clear();
        Rects.Clear();
        t.SetHoverCapture = &SetHover;
        _drag = (UiNative.TableDrag*)NativeMemory.AllocZeroed((nuint)sizeof(UiNative.TableDrag));
        _drag->PointerFn = &Pointer;
        UiNative.DragOverride = _drag;
        UiNativeChatLines.Override = &Slot;
        _lines = [];
        _surfaces = null;
        _press = false;
        Selectables.Clear();
        lock (Hovers) Hovers.Clear();

        ChatLineActions.ResetForTests();
        ChatLineActions.Now = () => 90_000;
        ChatLineActions.SendClick = (link, id, index) =>
        {
            _clicks.Add((link, id, index));
            return true;
        };
        ChatLineActions.CopyText = _ => true;
        ChatLineActions.LinksOn = () => true;
        ChatActionPopup.ChatOpen = () => true;
        ChatLineOverlay.Actions = ChatLineActionsOverlay.Instance;  // what UiEngine's start sets
    }

    public void Dispose()
    {
        ChatLineOverlay.Actions = NoChatLineActions.Instance;
        ChatLineActions.ResetForTests();
        ChatActionPopup.ChatOpen = ChatActionPopup.NativeChatOpen;
        UiNativeChatLines.Override = null;
        UiNative.DragOverride = null;
        NativeMemory.Free(_drag);
        _drag = null;
        Backend.Current = _previous;
        UiNative.ResetForTests();
        FakeUiTable.Free();
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static byte Begin(NativeStr title, byte* open, uint flags)
    {
        var border = Vars.LastOrDefault(v => v.Slot == (uint)UiStyleVar.WindowBorderSize);
        Windows.Add((title.ToString(), Vars.Any(v => v.Slot == (uint)UiStyleVar.WindowBorderSize) ? border.X : null));
        return 1;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void PushVar(uint slot, float x, float y) => Vars.Add((slot, x));

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void PopVar(uint n)
    {
        for (var i = 0; i < n && Vars.Count > 0; i++) Vars.RemoveAt(Vars.Count - 1);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static byte Hovered() => 1;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void SetHover(uint n)
    {
        lock (Hovers) Hovers.Add(n);
    }  // the pointer is over the widget drawn last (the overlay's row)

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void PushColor(uint slot, uint rgba) => Colors.Add((slot, rgba));

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void PopColor(uint n)
    {
        for (var i = 0; i < n && Colors.Count > 0; i++) Colors.RemoveAt(Colors.Count - 1);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void DrawRectIn(uint layer, float x0, float y0, float x1, float y1, uint c, float r, float t) =>
        Rects.Add((x0, y0, x1, y1, c, t));

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static byte SelectableEx(NativeStr label, byte selected, uint flags, float w, float h)
    {
        var l = label.ToString();
        Selectables.Add(l);
        var hh = Colors.LastOrDefault(c => c.Slot == (uint)UiColorSlot.HeaderHovered);
        SelectableLooks.Add((l, Colors.Any(c => c.Slot == (uint)UiColorSlot.HeaderHovered) ? (uint?)hh.Rgba : null));
        if (!_press || l != "##kiln.chat.line") return 0;
        _press = false;
        return 1;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static byte Pointer(UiNative.Pointer* p)
    {
        if (p->Size < (uint)sizeof(UiNative.Pointer)) return 0;
        var size = p->Size;
        *p = new UiNative.Pointer { Size = size, Flags = UiNative.PointerValid, X = _px, Y = _py };
        return 1;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Slot(UiNativeChatLines.ChatLines* io)
    {
        if (io->Operation != UiNativeChatLineRects.OpRects || io->DataLen < (uint)sizeof(UiNativeChatLineRects.Rects))
            return UiNativeChatLines.Refused;
        var r = (UiNativeChatLineRects.Rects*)io->Data;
        r->Count = (uint)_lines.Length;
        r->Surfaces = _surfaces ?? _lines.Aggregate(0u, (mask, line) => mask | (1u << ((int)line.Surface - 1)));
        r->Frame = 5;
        var dst = (UiNativeChatLineRects.LineRect*)r->Lines;
        for (var i = 0; i < _lines.Length; i++) dst[i] = _lines[i];
        return UiNative.Ok;
    }

    private static void Deliver(uint id, ChatText text) =>
        ChatLineActions.Remember(Link, 1, ChatLinesCodec.Write(new ChatRichLine(id, ChatLineCategory.Mod, "m", text)));

    private static UiNativeChatLineRects.LineRect Line(float y, uint id) =>
        new() { X = 40, Y = y, Width = 500, Height = 24, Id = id, Surface = 1 };

    private static void Frame(float x, float y, bool press = false)
    {
        _px = x;
        _py = y;
        _press = press;
        Selectables.Clear();
        SelectableLooks.Clear();
        Rects.Clear();
        lock (FakeUiTable.Texts) FakeUiTable.Texts.Clear();
        var ui = new UiDraw();
        ChatActionPopup.Draw(ui);  // UiEngine's order: the popup, then the overlay
        ChatLineOverlay.Draw(ui);
    }

    [Fact]
    public void UiEngines_start_wires_the_overlay_to_ChatLineActions()
    {
        var engine = File.ReadAllText(Path.Combine(RepoRoot(), "managed", "services", "Kiln.Ui", "UiEngine.cs"));
        Assert.Contains("ChatLineOverlay.Actions = ChatLineActionsOverlay.Instance;", engine);
        var popup = engine.IndexOf("ChatActionPopup.Draw(ui);", StringComparison.Ordinal);
        var overlay = engine.IndexOf("ChatLineOverlay.Draw(ui);", StringComparison.Ordinal);
        Assert.True(popup > 0 && overlay > popup, "the popup is drawn before the overlay");
    }

    [Fact]
    public void A_published_line_with_one_action_shows_its_hint_and_a_click_runs_it()
    {
        Deliver(One, ChatText.Of("[Teleport]").OnClick(ClickAction.Run("/tp home")));
        _lines = [Line(800, One)];

        Frame(100, 810);
        Frame(100, 810);  // the line's choice, drawn from the frame after the pointer reached the line
        Assert.Contains("##kiln.chat.line", Selectables);
        lock (FakeUiTable.Texts) Assert.Contains("[Teleport]", FakeUiTable.Texts);               // the choice's row ...
        lock (FakeUiTable.Texts) Assert.Contains("Click to run /tp home", FakeUiTable.Texts);    // ... and what it does
        // a single choice is only shown: no row to point into, the line above stays reachable
        Assert.DoesNotContain("##kiln.chat.choice.0", Selectables);
        ChatActionPopup.DrawnAt(40, 776, 300, 24);
        Assert.False(ChatActionPopup.Covers(100, 780));
        Assert.Empty(_clicks);

        Frame(100, 810, press: true);
        Assert.Equal(new[] { (Link, One, (byte)0) }, _clicks.Select(c => (c.Link!, c.Id, c.Index)));
        Assert.Null(ChatActionPopup.Rows);  // one action: no popup

        // off the line: nothing drawn, nothing taken
        Frame(100, 700, press: true);
        Assert.DoesNotContain("##kiln.chat.line", Selectables);
        Assert.Single(_clicks);
    }

    [Fact]
    public void A_social_chat_popup_stays_open_without_typing_focus_and_closes_with_the_chat()
    {
        ChatActionPopup.ChatOpen = ChatActionPopup.NativeChatOpen;
        Assert.Null(UiNative.ChatInput());  // Social frees the mouse before its field has typing focus
        Deliver(Several, ChatText.Of("Copy").OnClick(ClickAction.Copy("x"))
            .Append(ChatText.Of("Run").OnClick(ClickAction.Run("/home"))));
        _lines = [new UiNativeChatLineRects.LineRect { X = 40, Y = 800, Width = 500, Height = 24, Id = Several, Surface = 2 }];

        Assert.True(ChatLineActions.Click(Several, 100, 810));
        Assert.True(ChatActionPopup.Live());
        Assert.NotNull(ChatActionPopup.Rows);

        _lines = [];
        Assert.False(ChatActionPopup.Live());
        Assert.Null(ChatActionPopup.Rows);
    }

    [Fact]
    public void A_line_with_several_actions_opens_the_popup_and_the_overlay_leaves_the_popup_the_mouse()
    {
        Deliver(Several, ChatText.Of("Copy coordinates").OnClick(ClickAction.Copy("12 40 -3"))
            .Append(" ").Append(ChatText.Of("Teleport").OnClick(ClickAction.Run("/tp 12 40 -3"))));
        Deliver(One, ChatText.Of("[Home]").OnClick(ClickAction.Run("/tp home")));
        _lines = [Line(776, One), Line(800, Several)];

        Frame(100, 810);
        Frame(100, 810);
        // the choices themselves, no "Click for 2 choices"
        Assert.Equal(new[] { "Copy coordinates", "Teleport" }, ChatActionPopup.Rows);
        Assert.False(ChatActionPopup.IsOpen);
        lock (FakeUiTable.Texts)
        {
            Assert.Contains("Copy coordinates", FakeUiTable.Texts);
            Assert.Contains("Teleport", FakeUiTable.Texts);
            Assert.DoesNotContain(FakeUiTable.Texts, t => t.Contains("choices", StringComparison.OrdinalIgnoreCase));
        }
        Assert.Contains("##kiln.chat.choice.1", Selectables);

        Frame(100, 810, press: true);
        Assert.Equal(new[] { "Copy coordinates", "Teleport" }, ChatActionPopup.Rows);
        Assert.True(ChatActionPopup.IsOpen);  // clicked: the list stays open with the keyboard
        Assert.Empty(_clicks);  // nothing ran yet: the player picks a row

        // the popup drawn over the line above: the pointer there is the popup's, not that line's
        ChatActionPopup.DrawnAt(60, 700, 280, 100);
        Assert.True(ChatActionPopup.Covers(100, 780));
        _px = 100;
        _py = 780;
        _press = true;
        Selectables.Clear();
        ChatLineOverlay.Draw(new UiDraw());
        Assert.DoesNotContain("##kiln.chat.line", Selectables);
        Assert.Empty(_clicks);

        // a row of the popup runs its own action
        Assert.True(ChatActionPopup.Pick(1));
        Assert.Equal(new[] { (Link, Several, (byte)1) }, _clicks.Select(c => (c.Link!, c.Id, c.Index)));
        Assert.Null(ChatActionPopup.Rows);
        Assert.False(ChatActionPopup.Covers(100, 780));  // closed: the line above is clickable again
    }

    [Fact]
    public void The_hovered_line_keeps_its_text_readable_no_opaque_box_over_it()
    {
        // 32.12 owner screenshot: the row over the hovered line was an ImGui Selectable in the player's look, whose hover
        // colour (token hover #393e50, opaque) covered /help's last line: an "empty" dark-blue box under the log.
        Deliver(Several, ChatText.Of("[< prev]").OnClick(ClickAction.Run("/help 1"))
            .Append(" ").Append(ChatText.Of("[next >]").OnClick(ClickAction.Run("/help 3")))
            .Append(" ").Append(ChatText.Of("[browse]").OnClick(ClickAction.Internal("commands"))));
        _lines = [new UiNativeChatLineRects.LineRect { X = 37, Y = 489, Width = 433, Height = 54, Id = Several, Surface = 1 }];
        Frame(300, 520);
        var look = Assert.Single(SelectableLooks, l => l.Label == "##kiln.chat.line");
        Assert.NotNull(look.HeaderHovered);
        Assert.Equal(0u, look.HeaderHovered!.Value & 0xFF);  // the selectable draws nothing itself
        foreach (var r in Rects.Where(r => r.X0 < 470 && r.X1 > 37 && r.Y0 < 543 && r.Y1 > 489 && r.Thickness == 0))
            Assert.True((r.Rgba & 0xFF) < 128 || r.Y1 - r.Y0 <= 3, $"a fill over the line's text: {r}");  // a wash or the underline
    }

    [Fact]
    public void The_list_and_the_line_draw_their_own_edges_with_no_window_border_clipping_them()
    {
        // review-chat-choices: the look's WindowBorderSize (its hairline) insets an ImGui window's clip rectangle; the list
        // and the hovered line have no ImGui background or border of their own (NoBackground), so that inset cut the
        // list's hairline edge away on every side and a pixel off the line's gold underline.
        Deliver(Several, ChatText.Of("Copy").OnClick(ClickAction.Copy("x")).Append(ChatText.Of("Run").OnClick(ClickAction.Run("/home"))));
        _lines = [Line(800, Several)];
        Frame(100, 810);
        Frame(100, 810);
        Assert.Contains(Windows, w => w.Title.EndsWith("###kiln.chat.actions", StringComparison.Ordinal) && w.Border == 0);
        Assert.Contains(Windows, w => w.Title.EndsWith("###kiln.chat.line", StringComparison.Ordinal) && w.Border == 0);
        Assert.DoesNotContain(Windows, w => w.Title.Contains("###kiln.chat.", StringComparison.Ordinal) && w.Border != 0);
    }

    [Fact]
    public void Clicking_another_line_while_a_list_is_open_puts_its_list_on_that_line_in_the_text_column()
    {
        // review-chat-choices: while one line's list is open, hovering another line does not take it over (by design), so a
        // click on that other line opened its list without knowing the line: at the pointer, as wide as the widest list,
        // which near the column's right end reached over the chat's scroll bar.
        Deliver(Several, ChatText.Of("Copy").OnClick(ClickAction.Copy("x")).Append(ChatText.Of("Run").OnClick(ClickAction.Run("/home"))));
        Deliver(Other, ChatText.Of("[< prev]").OnClick(ClickAction.Run("/help 1"))
            .Append(" ").Append(ChatText.Of("[next >]").OnClick(ClickAction.Run("/help 3"))));
        _lines = [Line(776, Other), Line(800, Several)];
        Frame(100, 810);
        Frame(100, 810, press: true);
        Assert.True(ChatActionPopup.IsOpen);
        Assert.Equal(new[] { "Copy", "Run" }, ChatActionPopup.Rows);

        Frame(520, 786);  // the other line, near the text column's right end: the open list stays
        Assert.Equal(new[] { "Copy", "Run" }, ChatActionPopup.Rows);
        Frame(520, 786, press: true);
        Assert.Equal(new[] { "[< prev]", "[next >]" }, ChatActionPopup.Rows);
        Assert.True(ChatActionPopup.IsOpen);
        Assert.Equal(new ChatLineRect(40, 776, 500, 24, Other, 1), ChatActionPopup.ShownLine);  // its own line: its column
        Assert.Empty(_clicks);
    }

    [Fact]
    public void An_open_list_follows_its_line_as_the_log_scrolls_and_closes_when_the_line_is_gone()
    {
        // review-chat-choices: an open list kept the place and the keys of a line that new lines had pushed up the log, or
        // out of it (until 15 seconds unused).
        Deliver(Several, ChatText.Of("Copy").OnClick(ClickAction.Copy("x")).Append(ChatText.Of("Run").OnClick(ClickAction.Run("/home"))));
        _lines = [Line(800, Several)];
        Frame(100, 810);
        Frame(100, 810, press: true);
        Assert.True(ChatActionPopup.IsOpen);
        Frame(100, 300);  // the pointer went elsewhere: an open list stays
        Assert.True(ChatActionPopup.IsOpen);

        _lines = [Line(752, Several), Line(776, One), Line(800, Other)];  // new lines pushed it up
        Frame(100, 300);
        Assert.True(ChatActionPopup.IsOpen);
        Assert.Equal(752f, ChatActionPopup.ShownLine!.Value.Y);

        _lines = [];
        _surfaces = 1;  // a frame kiln.ui refused (nothing published, the chat still open): kept, as Live keeps it
        Frame(100, 300);
        Assert.True(ChatActionPopup.IsOpen);
        _surfaces = null;

        _lines = [Line(776, One), Line(800, Other)];  // scrolled out of the chat: the list goes with it
        Frame(100, 300);
        Assert.False(ChatActionPopup.IsOpen);
        Assert.Null(ChatActionPopup.Rows);
        Assert.Empty(_clicks);
    }

    // UiEngine's chat panels in its order, then the frame's hover decision
    private static void EngineFrame(float x, float y)
    {
        _px = x;
        _py = y;
        _press = false;
        Selectables.Clear();
        var ui = new UiDraw();
        try
        {
            ChatCompletionPanel.Draw(ui);
            ChatSearchPanel.Draw(ui);
            ChatActionPopup.Draw(ui);
            ChatLineOverlay.Draw(ui);
        }
        finally
        {
            UiNative.ChatHoverFrameEnd();
        }
    }

    [Fact]
    public void Over_a_line_the_mouse_stays_Kilns_for_the_whole_frame_and_the_panels_part_is_kept()
    {
        // 32.11: Tab completion cleared kiln.ui's hover capture at the start of each frame and the overlay set it again
        // later in that frame; a press the game window's thread took in between went to the game, which closed the chat.
        Deliver(One, ChatText.Of("[Teleport]").OnClick(ClickAction.Run("/tp home")));
        _lines = [Line(800, One)];
        for (var i = 0; i < 3; i++) EngineFrame(100, 810);
        lock (Hovers) Assert.Equal(new uint[] { 1, 1, 1 }, Hovers);  // one decision per frame, never 0 between

        // the crafting and inventory panels' part (UiEngine.Recount) is not dropped by the chat's
        lock (Hovers) Hovers.Clear();
        UiNative.PanelHover(2);
        EngineFrame(100, 810);
        EngineFrame(100, 700);  // the pointer left the line
        lock (Hovers) Assert.Equal(new uint[] { 3, 3, 2 }, Hovers);
    }

    [Fact]
    public void Leaving_the_line_for_the_field_or_scrollbar_and_closing_chat_releases_the_mouse()
    {
        Deliver(One, ChatText.Of("[Teleport]").OnClick(ClickAction.Run("/tp home")));
        _lines = [Line(800, One)];
        EngineFrame(100, 810);
        EngineFrame(100, 1005);  // native chat edit field, below the published log
        EngineFrame(650, 810);  // game's scrollbar, outside the published text width
        _lines = [];
        EngineFrame(100, 810);  // chat closed/world left: no stale overlay at the old position
        lock (Hovers) Assert.Equal(new uint[] { 1, 0, 0, 0 }, Hovers);
        Assert.Empty(_clicks);

        // Screen changes may update the crafting/inventory part between render frames, without losing chat's part.
        _lines = [Line(800, One)];
        EngineFrame(100, 810);
        lock (Hovers) Hovers.Clear();
        UiNative.PanelHover(2);
        UiNative.PanelHover(0);
        EngineFrame(100, 810);
        _lines = [];
        EngineFrame(100, 810);
        lock (Hovers) Assert.Equal(new uint[] { 3, 1, 1, 0 }, Hovers);
    }

    [Fact]
    public void A_skipped_native_frame_keeps_the_action_popup_but_a_closed_surface_dismisses_it()
    {
        ChatActionPopup.ChatOpen = ChatActionPopup.NativeChatOpen;
        Deliver(Several, ChatText.Of("Copy").OnClick(ClickAction.Copy("x"))
            .Append(ChatText.Of("Run").OnClick(ClickAction.Run("/home"))));
        _lines = [Line(800, Several)];
        Assert.True(ChatLineActions.Click(Several, 100, 810));
        _lines = [];
        _surfaces = 1;  // native frame_end refused geometry, but HUD is still open
        Assert.True(ChatActionPopup.Live());
        Assert.NotNull(ChatActionPopup.Rows);
        _surfaces = 0;
        Assert.False(ChatActionPopup.Live());
        Assert.Null(ChatActionPopup.Rows);
    }

    [Fact]
    public void UiEngine_decides_the_chat_panels_hover_once_after_the_overlay()
    {
        var engine = File.ReadAllText(Path.Combine(RepoRoot(), "managed", "services", "Kiln.Ui", "UiEngine.cs"));
        var overlay = engine.IndexOf("ChatLineOverlay.Draw(ui);", StringComparison.Ordinal);
        var end = engine.IndexOf("UiNative.ChatHoverFrameEnd();", StringComparison.Ordinal);
        Assert.True(overlay > 0 && end > overlay, "the frame's chat hover is decided after the overlay");
        Assert.Contains("finally", engine[overlay..end]);
        Assert.DoesNotContain("SetHoverCapture", engine);  // the panels' part goes through UiNative.PanelHover
        foreach (var file in new[] { "ChatCompletionPanel.cs", "ChatSearchPanel.cs", "ChatActionPopup.cs", "ChatLineOverlay.cs" })
        {
            var text = File.ReadAllText(Path.Combine(RepoRoot(), "managed", "services", "Kiln.Ui", file));
            Assert.DoesNotContain("SetHoverCapture", text);
        }
    }

    private static string RepoRoot([CallerFilePath] string source = "")
    {
        var d = Path.GetDirectoryName(source);
        while (d is not null && !File.Exists(Path.Combine(d, "VERSION"))) d = Path.GetDirectoryName(d);
        return d ?? throw new InvalidOperationException("no repository above " + source);
    }
}
