// SPDX-License-Identifier: MIT
// Weapon speeds: one-handed swords swing 15% faster for every player; greatswords, daggers and every other weapon class
// keep the game's timing. /weapons lists the game's weapon categories with the multiplier each runs at.
//   ActionSpeed.SetCategoryDefault  a multiplier for one of the game's weapon categories (since Kiln 0.2.0-dev.32.9)
//   ActionSpeed.WeaponCategories    the categories the game's data has, read by Kiln with the item catalog
// What to take from it: a category is named by the game's own name of it, so the mod sets it in OnLoad, before any world
// (and so before the game's categories) exists; Kiln applies it once they are known, and says in kiln.log when the game
// has no category of that name. The mod asks first whether action speed works here and passes the reason on if not.
using Kiln;

namespace WeaponSpeeds;

public sealed class WeaponSpeedsMod : Mod
{
    private static readonly WeaponCategory OneHandSword = new("OneHandSword");
    private const double OneHandedMultiplier = 1.15;

    public override void OnLoad()
    {
        if (!ActionSpeed.Available)
        {
            Log.Info($"weapon-speeds: action speed does not work in this game: {ActionSpeed.Status.Reason}");
            return;
        }
        if (Client.IsRemote) return;  // the host or the server decides; Kiln sends the values to joined clients itself
        ActionSpeed.SetCategoryDefault(OneHandSword, OneHandedMultiplier);
        Log.Info($"weapon-speeds: {OneHandSword.DisplayName} at {OneHandedMultiplier}x for every player");
    }

    [Command("weapons", Description = "the game's weapon categories and the multiplier a light attack with each runs at")]
    private void Weapons(CommandContext ctx)
    {
        var categories = ActionSpeed.WeaponCategories;
        if (categories.Count == 0)
        {
            ctx.Reply($"the game's weapon categories are not known yet: {ActionSpeed.Status.Reason ?? "no world has loaded"}");
            return;
        }
        var player = ctx.Source.Player;  // None from the server console: then the names only
        foreach (var c in categories)
            ctx.Reply(player.IsPlayer
                ? $"{c.DisplayName} ({c.Name}): your light attacks at {ActionSpeed.GetEffective(player, ActionKind.Melee, c):0.##}x"
                : $"{c.DisplayName} ({c.Name})");
    }
}
