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

    /// <summary>The rows' labels while open (tests).</summary>
    internal static IReadOnlyList<string>? Rows => Volatile.Read(ref _state)?.Actions.Select(a => a.Label).ToList();

    /// <summary>The chat field has focus (tests replace it).</summary>
    internal static Func<bool> ChatOpen = static () => UiNative.ChatInput() is not null;

    internal static void Open(uint tag2, IReadOnlyList<ChatLineAction> actions, float x, float y) =>
        Volatile.Write(ref _state, new State(tag2, actions.ToArray(), x, y, ChatLineActions.Now()));

    internal static void Close() => Volatile.Write(ref _state, null);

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

    /// <summary>UiEngine's frame, after the completion list.</summary>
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
