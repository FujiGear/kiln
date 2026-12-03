// SPDX-License-Identifier: MIT
// The small popup of a chat line with several click actions (GitHub #44 phase 3, DESIGN 4.2): one row per action
// ("Teleport", "Copy coordinates"), at the click, in the player's look. A row runs that action (ChatLineActions.Activate);
// Escape, a closed chat field, a new link or 15 seconds close it. It takes the mouse while hovered, as the completion list
// does; the game's chat field keeps the keyboard.
namespace Kiln;

internal static class ChatActionPopup
{
    internal const long OpenMs = 15_000;

    private sealed record State(uint Tag2, IReadOnlyList<ChatLineAction> Actions, float X, float Y, long Since);

    private static State? _state;

    // where the open popup was drawn last (overlay pixels), for the chat line overlay drawn after it
    private sealed record Drawn(State Of, float X0, float Y0, float X1, float Y1);

    private static Drawn? _drawn;

    /// <summary>The rows' labels while open (tests).</summary>
    internal static IReadOnlyList<string>? Rows => Volatile.Read(ref _state)?.Actions.Select(a => a.Label).ToList();

    /// <summary>A chat that frees the mouse is open (tests replace it).</summary>
    internal static Func<bool> ChatOpen = NativeChatOpen;

    private static readonly List<ChatLineRect> OpenLines = [];

    // Social frees the mouse without typing focus. Use the same native surface checks as the line overlay, not the
    // focused-field-only completion snapshot (which would dismiss a Social popup on its first drawn frame).
    internal static bool NativeChatOpen() =>
        UiNativeChatLineRects.Read(OpenLines, out var surfaces, out _) && surfaces != 0;

    internal static void Open(uint tag2, IReadOnlyList<ChatLineAction> actions, float x, float y) =>
        Volatile.Write(ref _state, new State(tag2, actions.ToArray(), x, y, ChatLineActions.Now()));

    internal static void Close()
    {
        Volatile.Write(ref _state, null);
        Volatile.Write(ref _drawn, null);
    }

    /// <summary>The open popup, as drawn this frame, covers (<paramref name="x"/>, <paramref name="y"/>): the chat line overlay
    /// (drawn after it) leaves the mouse to the popup there, so a click on a row never lands on a line under it.</summary>
    internal static bool Covers(float x, float y) =>
        Volatile.Read(ref _drawn) is { } d && ReferenceEquals(d.Of, Volatile.Read(ref _state)) &&
        x >= d.X0 && y >= d.Y0 && x < d.X1 && y < d.Y1;

    /// <summary>Tests: the popup as drawn at (<paramref name="x"/>, <paramref name="y"/>), <paramref name="width"/> x
    /// <paramref name="height"/>.</summary>
    internal static void DrawnAt(float x, float y, float width, float height)
    {
        if (Volatile.Read(ref _state) is { } s) Volatile.Write(ref _drawn, new Drawn(s, x, y, x + width, y + height));
    }

    /// <summary>Picks row <paramref name="row"/> (what a click on it does): runs its action and closes.</summary>
    internal static bool Pick(int row)
    {
        var s = Volatile.Read(ref _state);
        Close();
        return s is not null && row >= 0 && row < s.Actions.Count && ChatLineActions.Activate(s.Tag2, s.Actions[row].Index);
    }

    /// <summary>Still to be drawn: open, not timed out, the chat still open.</summary>
    internal static bool Live()
    {
        var s = Volatile.Read(ref _state);
        if (s is null) return false;
        if (ChatLineActions.Now() - s.Since >= OpenMs || !ChatOpen())
        {
            Close();
            return false;
        }
        return true;
    }

    /// <summary>UiEngine's frame, after the completion list and before the chat line overlay (it says ChatHover(true) while
    /// hovered; UiEngine's frame decides the chat panels' capture once, after the overlay).</summary>
    internal static void Draw(UiDraw ui)
    {
        if (!Live() || Volatile.Read(ref _state) is not { } s) return;
        const uint flags = ImGuiFlags.NoTitleBar | ImGuiFlags.NoResize | ImGuiFlags.NoMove | ImGuiFlags.NoScrollbar |
                           ImGuiFlags.NoSavedSettings | ImGuiFlags.NoFocusOnAppearing | ImGuiFlags.NoNav;
        var hovered = false;
        ui.PushStyleRaw(UiStyle.Player);
        try
        {
            var rowHeight = 34f * ui.Scale;
            var width = 280f * ui.Scale;
            var height = (s.Actions.Count * rowHeight) + 16f * ui.Scale;
            var x = Math.Clamp(s.X, 4, Math.Max(4, ui.Width - width - 4));
            var y = Math.Clamp(s.Y - height, 4, Math.Max(4, ui.Height - height - 4));  // above the pointer, over the log
            ui.NextWindowPos(x, y, 1);
            ui.NextWindowSize(width, height, 1);
            DrawnAt(x, y, width, height);
            if (ui.BeginWindowNoClose("###kiln.chat.actions", flags))
            {
                using (ui.FontSize(22))
                {
                    for (var i = 0; i < s.Actions.Count; i++)
                    {
                        if (ui.Selectable(s.Actions[i].Label + "##chat-action-" + i, false, 0, rowHeight))
                        {
                            Pick(i);
                            break;
                        }
                        if (ui.ItemHovered) hovered = true;
                    }
                }
                if (ui.KeyPressed(UiKey.Escape, claim: true)) Close();
            }
            ui.EndWindow();
        }
        finally
        {
            if (hovered) UiNative.ChatHover(true);
            ui.PopStyleRaw();
        }
    }
}
