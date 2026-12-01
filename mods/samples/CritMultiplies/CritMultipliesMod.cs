// SPDX-License-Identifier: MIT
// Crit multiplies every bonus: the game adds a critical hit's bonus on the base damage only (weapon or spell power times
// the main stat and weapon-category attribute), so additive bonuses (elemental damage and category buffs) are not critted and builds with many of
// them crit for less. This mod makes crit = hit x crit damage for every hit a player lands (kiln#174).
//   Combat.OnDamageCalculated   the end of the game's damage computation: the hit's parts, and the amount it applies
// What to take from it: Kiln gives the parts and takes the amount back; the formula is the mod's. Read the game's values
// (Hit, CritFactor, TargetFactor) instead of guessing them, keep the target's own factors (susceptibility, armour), and
// leave every hit you do not mean to change as the game made it.
using Kiln;

namespace CritMultiplies;

public sealed class CritMultipliesMod : Mod
{
    private IDisposable? _handler;

    public override void OnLoad()
    {
        // Ask before relying on it: the game build's damage code must match (the row says why when it does not).
        if (!Capabilities.Is("combat.damage_calc"))
        {
            Log.Warn($"crit-multiplies: off: {Capabilities.Why("combat.damage_calc")}");
            return;
        }
        _handler = Combat.OnDamageCalculated(Crit);
        Log.Info("crit-multiplies: a player's critical hit multiplies the whole hit");
    }

    public override void OnUnload() => _handler?.Dispose();

    // Runs inside the game's step, on the thread of its hit conclusion, once per hit that lands: quick arithmetic only.
    private static void Crit(ref DamageCalculation hit)
    {
        if (!hit.GameCrit || hit.IsHealing || !hit.IsPlayerAttacker || hit.IsBlocked || hit.TargetImmune || hit.IsVisceral) return;
        var total = 0f;
        foreach (var type in DamageTypes.All)
            total += (hit.Hit[type] * hit.CritFactor + hit.Base[type] * hit.BackstabBonus(type)) * hit.TargetFactor(type);
        // Keep backstab additive, and do not replace block or the game's visceral-kill override. TargetFactor keeps this
        // hit's observed mitigation ratio; it is not a re-run of flat armour for a larger hypothetical hit.
        hit.Amount = (int)MathF.Round(total, MidpointRounding.AwayFromZero);
    }
}
