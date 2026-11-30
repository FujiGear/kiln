// SPDX-License-Identifier: MIT
// Quest XP paid at a line of the game's NPC dialogue (Living Legends #42, since 0.2.0-dev.31.35). The HUD's window with the
// game's +XP line is not built while a menu is open, the NPC dialogue (HUD screen 26) included, so the game never draws the
// line of a gain made under it: the stamp of the gain runs out while the dialogue is open and the line's state block is
// made again from the current values when the HUD comes back (docs/re/game-ui.md "The HUD's experience line").
//
// The XP itself is paid at once, as before: deferring it to the dialogue's end would rest on knowing when the player's
// menu closes, which the server does not (a vanilla client says nothing, a dialogue can stay open for minutes, the player
// can leave the world), and would change what a quest's next condition sees. So nothing about the XP changes: the total
// is the grant's, granted once. What Kiln.Quests adds is the line: for the player at the dialogue, a notice in the game's
// +XP column (NoticePlace.GameLine, Kiln.Blocks' notices set QuestDialogueXp.Line), which a Kiln client keeps until its
// HUD draws again and then shows for 8 s (the game's xpBarDisplayTime) from that first draw. A Kiln 0.2.0-dev.31.34 client
// shows it at the top of the screen; a client without Kiln shows nothing new (no chat fallback).
//
// "At the dialogue": the work a DialogueLineEvent's handlers start for its player (a talk objective that completes a quest,
// an option's "do", an auto topic), followed into the tasks they start (the rewards run as a task) through an AsyncLocal.
// A farewell (line 0, the menu closes) and a Stop are not: the game's own line shows for what they pay.
namespace Kiln;

internal static class QuestDialogueXp
{
    private static readonly AsyncLocal<EntityId?> Current = new();
    private static readonly UiText LineText = UiText.Of(("en", "Quest\nXP +{0}"));

    /// <summary>The notice that shows the line (Kiln.Blocks sets it when its notices start); null: no line.</summary>
    internal static Action<EntityId, uint>? Line;

    /// <summary>The player whose dialogue line is being handled on this flow, else null.</summary>
    internal static EntityId? Player => Current.Value;

    /// <summary>A picked line of the game's menu, with the menu still open after it (not a farewell, not a stop).</summary>
    internal static bool UnderMenu(DialogueAction action, uint lineId) => action == DialogueAction.Start && lineId != 0;

    /// <summary>The work of a dialogue line's handler for <paramref name="player"/> (and the tasks it starts) is at the
    /// dialogue until the scope ends.</summary>
    internal static IDisposable Enter(EntityId player)
    {
        var was = Current.Value;
        Current.Value = player;
        return new Scope(was);
    }

    /// <summary>After a grant of <paramref name="xp"/> to <paramref name="player"/> went through: the line, when the grant
    /// was made at the player's own dialogue. True when a line went out.</summary>
    internal static bool Granted(EntityId player, uint xp)
    {
        if (xp == 0 || Current.Value is not { } p || p != player || Line is not { } line) return false;
        try
        {
            line(player, xp);
            return true;
        }
        catch (Exception e) when (e is InvalidOperationException or ArgumentException or KilnUnavailableException)
        {
            QuestsInternals.Info($"{player}: the +XP line for {xp} XP at the dialogue did not go out: {e.Message}");
            return false;
        }
    }

    /// <summary>The line's text, like the game's own (its label, then "XP +n").</summary>
    internal static string Text(uint xp, string language) =>
        string.Format(System.Globalization.CultureInfo.InvariantCulture, LineText.For(language), xp);

    private sealed class Scope(EntityId? was) : IDisposable
    {
        private int _done;

        public void Dispose()
        {
            if (Interlocked.Exchange(ref _done, 1) == 0) Current.Value = was;
        }
    }
}
