// SPDX-License-Identifier: MIT
// GitHub #44 phase 3, slice S3.1 (lane chat-click-native): the overlay over clickable Kiln lines in the game's own chat
// (out/chat-design/DESIGN.md 4.2). kiln.ui (native, chat_click.cpp) publishes after each UI frame the Kiln lines a click
// may land on now, as the game laid them out, in the overlay's pixels: only for a chat that frees the mouse (the HUD chat
// while its field has typing focus, the Social tab's chat) and only while that chat's line rectangles pass kiln.ui's
// checks. Here, on the render thread: while the pointer is over such a line that has actions, a thin highlight in the
// player's look (a selectable row exactly over the line), the actions' hints as a tooltip, the mouse taken over that line
// only (kiln.ui's hover capture through UiNative.ChatHover, as Tab completion's list takes it), and a click handed to the
// line's actions. Nothing anywhere else takes the mouse: no window exists unless the pointer is over a published line.
//
// The actions (which run, the popup for several, the rules) are lane chat-click-server's ChatLineActions
// (WIRE-DECISIONS.md "Phase 3" 6), reached through IChatLineActions (Actions): UiEngine's start sets Actions to
// ChatLineActionsOverlay (before that, and in tests, NoChatLineActions: nothing reacts). The action popup is drawn just
// before this overlay; while the pointer is over it, the overlay leaves the mouse to the popup.
using System.Runtime.InteropServices;

namespace Kiln;

/// <summary>What the overlay needs of a Kiln line's actions: lane chat-click-server's <c>ChatLineActions.For</c> (the
/// hints) and <c>ChatLineActions.Click</c>. Render thread.</summary>
internal interface IChatLineActions
{
    /// <summary>The tooltip hints of the line <paramref name="tag2"/>'s actions ("Click to run /tp ..."), in their order;
    /// null or empty: not a Kiln line with actions (nothing happens over it).</summary>
    IReadOnlyList<string>? Hints(uint tag2);

    /// <summary>A click on the line at (<paramref name="x"/>, <paramref name="y"/>), overlay pixels: one action runs, several
    /// open the action popup there. <paramref name="field"/> is the chat field's snapshot (Focused 0 when no field has
    /// typing focus, as in the Social tab before the player clicks into its field), <paramref name="fieldText"/> its text.</summary>
    void Click(uint tag2, float x, float y, in UiNative.ChatCompletion field, string fieldText);
}

/// <summary>No line has actions (before lane chat-click-server's ChatLineActions is merged, and in tests).</summary>
internal sealed class NoChatLineActions : IChatLineActions
{
    internal static readonly NoChatLineActions Instance = new();
    public IReadOnlyList<string>? Hints(uint tag2) => null;
    public void Click(uint tag2, float x, float y, in UiNative.ChatCompletion field, string fieldText) { }
}

/// <summary>One clickable Kiln line as kiln.ui published it (kiln_ui.h KilnUiChatLineRect).</summary>
internal readonly record struct ChatLineRect(float X, float Y, float Width, float Height, uint Id, uint Surface)
{
    internal bool Contains(float x, float y) => x >= X && y >= Y && x < X + Width && y < Y + Height;
}

/// <summary>The overlay's rules, pure (Kiln.Ui.Tests).</summary>
internal static class ChatLineHoverRules
{
    internal const uint SurfaceHud = 1, SurfaceSocial = 2;
    internal const int MaxHints = 4;

    /// <summary>The index of the line under (<paramref name="x"/>, <paramref name="y"/>): a line of a chat that takes the
    /// mouse now (<paramref name="surfaces"/> bit 1 &lt;&lt; (surface - 1)), well formed, with actions; -1: none (the mouse
    /// stays the game's).</summary>
    internal static int Hit(IReadOnlyList<ChatLineRect> lines, uint surfaces, float x, float y, Func<uint, bool> hasActions)
    {
        if (!float.IsFinite(x) || !float.IsFinite(y)) return -1;
        for (var i = 0; i < lines.Count; i++)
        {
            var l = lines[i];
            if (l.Surface is not (SurfaceHud or SurfaceSocial) || (surfaces & (1u << (int)(l.Surface - 1))) == 0) continue;
            if (!float.IsFinite(l.X) || !float.IsFinite(l.Y) || !(l.Width > 0) || !(l.Height > 0)) continue;
            if ((l.Id & 0x80000000u) == 0 || !l.Contains(x, y)) continue;
            return hasActions(l.Id) ? i : -1;  // lines do not overlap (kiln.ui checked): the first one under the point
        }
        return -1;
    }

    /// <summary>The tooltip: the hints, one per line, at most <see cref="MaxHints"/> (then "..."); empty hints left out.</summary>
    internal static string Tooltip(IReadOnlyList<string> hints)
    {
        var shown = hints.Where(h => !string.IsNullOrWhiteSpace(h)).ToList();
        var text = string.Join("\n", shown.Take(MaxHints));
        return shown.Count > MaxHints ? text + "\n..." : text;
    }
}

/// <summary>kiln.ui's chat_lines op 5 (kiln_ui.h KilnUiChatLineRects).</summary>
internal static unsafe class UiNativeChatLineRects
{
    internal const uint OpRects = 5;
    internal const int Max = 32;

    [StructLayout(LayoutKind.Sequential)]
    internal struct LineRect
    {
        public float X, Y, Width, Height;
        public uint Id, Surface;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct Rects
    {
        public uint Size, Count, Surfaces, Reserved;
        public ulong Frame;
        public fixed byte Lines[Max * 24];
    }

    /// <summary>The clickable lines of the last UI frame into <paramref name="into"/> (cleared first); false: none (no
    /// slot, clickable lines off, or a malformed answer).</summary>
    internal static bool Read(List<ChatLineRect> into, out uint surfaces, out ulong frame)
    {
        into.Clear();
        surfaces = 0;
        frame = 0;
        var f = UiNativeChatLines.Slot;
        if (f == null) return false;
        var rects = new Rects { Size = (uint)sizeof(Rects) };
        var io = new UiNativeChatLines.ChatLines
        {
            Size = (uint)sizeof(UiNativeChatLines.ChatLines), Operation = OpRects, DataLen = (uint)sizeof(Rects), Data = (byte*)&rects,
        };
        if (f(&io) != UiNative.Ok || rects.Count > Max) return false;
        var lines = (LineRect*)rects.Lines;
        for (var i = 0; i < (int)rects.Count; i++)
        {
            var l = lines[i];
            into.Add(new ChatLineRect(l.X, l.Y, l.Width, l.Height, l.Id, l.Surface));
        }
        surfaces = rects.Surfaces;
        frame = rects.Frame;
        return true;
    }
}

/// <summary>The overlay itself (UiEngine's frame, after Tab completion's list and Ctrl+R's panel).</summary>
internal static class ChatLineOverlay
{
    /// <summary>The lines' actions: ChatLineActionsOverlay from UiEngine's start (see the file's header).</summary>
    internal static IChatLineActions Actions = NoChatLineActions.Instance;

    private static readonly List<ChatLineRect> Lines = [];

    private const uint WindowFlags = ImGuiFlags.NoTitleBar | ImGuiFlags.NoResize | ImGuiFlags.NoMove | ImGuiFlags.NoScrollbar |
                                     ImGuiFlags.NoScrollWithMouse | ImGuiFlags.NoBackground | ImGuiFlags.NoSavedSettings |
                                     ImGuiFlags.NoFocusOnAppearing | ImGuiFlags.NoNav;

    /// <summary>The line under the pointer now, or null (render thread; tests read it through <see cref="Pick"/>).</summary>
    internal static ChatLineRect? Pick(IReadOnlyList<ChatLineRect> lines, uint surfaces, float x, float y)
    {
        var actions = Actions;
        var i = ChatLineHoverRules.Hit(lines, surfaces, x, y, id => actions.Hints(id) is { Count: > 0 });
        return i < 0 ? null : lines[i];
    }

    internal static void Draw(UiDraw ui)
    {
        if (!UiNativeChatLineRects.Read(Lines, out var surfaces, out _) || Lines.Count == 0) return;
        if (ui.Pointer is not { } p || ChatActionPopup.Covers(p.X, p.Y) || Pick(Lines, surfaces, p.X, p.Y) is not { } line) return;
        var hints = Actions.Hints(line.Id);
        if (hints is not { Count: > 0 }) return;
        var hovered = false;
        var clicked = false;
        ui.PushStyleRaw(UiStyle.Player);  // the player's look: its hover colour is the highlight, its tooltip the game look's
        try
        {
            using (ui.PushVar(UiStyleVar.WindowPadding, 0, 0))
            {
                ui.NextWindowPos(line.X, line.Y, 1);
                ui.NextWindowSize(line.Width, line.Height, 1);
                if (ui.BeginWindowNoClose("###kiln.chat.line", WindowFlags))
                {
                    clicked = ui.Selectable("##kiln.chat.line", false, line.Width, line.Height);
                    hovered = ui.ItemHovered;
                    if (hovered) ui.Tooltip(ChatLineHoverRules.Tooltip(hints));
                }
                ui.EndWindow();
            }
        }
        finally
        {
            if (hovered) UiNative.ChatHover(true);  // this frame's part; UiEngine hands it to kiln.ui after the chat panels
            ui.PopStyleRaw();
        }
        if (!clicked) return;
        var field = UiNative.ChatInput() ?? default;
        Actions.Click(line.Id, p.X, p.Y, field, field.Focused != 0 ? UiNative.ChatText(field) : "");
    }
}
