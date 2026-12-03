// SPDX-License-Identifier: MIT
using Kiln;

namespace AltarRows;

/// <summary>
/// Ui.GameScreenRows (docs/kiln/services/game-screen-rows.md): three rows of this mod's own on the game's Flame Altar
/// screen, drawn by the game's own widgets beside its own rows:
///  - "Visits": a value row before the game's blocks, how often the altar screen was opened this session;
///  - "Visit goal": a value row after them with a next value (the game's upgrade arrow): the goal now, then the next;
///  - "Reset visits": an action row after the game's entries; pressing it resets the count.
/// The screen is the capability's to say (ui.screen_rows.FlameAltar): ask first, read a refusal and pass it on.
/// Unloading the mod takes its rows away.
/// </summary>
public sealed class AltarRowsMod : Mod
{
    private const int GoalStep = 5;
    private int _visits;

    private static readonly UiText VisitsLabel = UiText.Of(("en", "Visits"), ("de", "Besuche"));
    private static readonly UiText GoalLabel = UiText.Of(("en", "Visit goal"), ("de", "Besuchsziel"));
    private static readonly UiText ResetLabel = UiText.Of(("en", "Reset visits"), ("de", "Besuche zurücksetzen"));

    public override void OnLoad()
    {
        var support = Ui.GameScreenRows.Support(HudScreen.FlameAltar);
        if (!support.Available)
        {
            Log.Info($"altarrows: no rows on the Flame Altar here: {support.UnavailableReason}");
            return;
        }

        // count the altar screen's openings (UI thread)
        Ui.Screens.Changed += (before, now) =>
        {
            if (now.Hud == HudScreen.FlameAltar && before.Hud != HudScreen.FlameAltar) _visits++;
        };

        Keep("visits", new GameScreenRow(HudScreen.FlameAltar, VisitsLabel)
        {
            Value = _ => _visits.ToString(),
            Place = GameScreenRowPlace.Before,
        });
        if (support.NextValues)
        {
            Keep("goal", new GameScreenRow(HudScreen.FlameAltar, GoalLabel)
            {
                Value = _ => Goal(_visits).ToString(),
                Next = _ => (Goal(_visits) + GoalStep).ToString(),  // drawn after the game's upgrade arrow
                Order = 1,
            });
        }
        if (support.ActionRows)
        {
            Keep("reset", new GameScreenRow(HudScreen.FlameAltar, ResetLabel)
            {
                OnPress = _ =>
                {
                    _visits = 0;
                    Log.Info("altarrows: visits reset");
                },
            });
        }
    }

    private static int Goal(int visits) => (visits / GoalStep + 1) * GoalStep;

    private void Keep(string id, GameScreenRow row)
    {
        var r = Ui.GameScreenRows.Set(id, row);
        Log.Info(r.Ok ? $"altarrows: row '{id}' on the Flame Altar" : $"altarrows: row '{id}' refused: {r.Reason}");
    }
}
