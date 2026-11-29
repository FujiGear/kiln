// SPDX-License-Identifier: MIT
// This sample's revive cooldown (its PetRevivingEvent rule): an owner's revive of one of the sample's own pets within 30 s
// of their last revive of one is refused. Other mods' pets are theirs: every mod sees every PetRevivingEvent, and a rule of
// this mod never refuses or times another mod's pets. Kiln.Pets.Tests compiles this file (ReviveCooldownTests).
using Kiln;

namespace PetsSample;

/// <summary>A revive of an owner's pet of this mod within <paramref name="cooldown"/> of that owner's last revive of one is
/// refused; pets of other mods are never counted or refused.</summary>
internal sealed class ReviveCooldown(TimeSpan cooldown, Func<DateTime> now, string mod = "pets-sample")
{
    private readonly Dictionary<CharacterKey, DateTime> _last = [];
    private readonly string _prefix = mod + ":";

    /// <summary>The definition is this mod's (its id is "&lt;mod&gt;:&lt;name&gt;").</summary>
    public bool Mine(string definition) => definition.StartsWith(_prefix, StringComparison.Ordinal);

    /// <summary>True when the revive of <paramref name="definition"/>'s pet of <paramref name="owner"/> is refused now.</summary>
    public bool Refuses(CharacterKey owner, string definition) =>
        Mine(definition) && _last.TryGetValue(owner, out var last) && now() - last < cooldown;

    /// <summary>A pet of <paramref name="definition"/> of <paramref name="owner"/> was revived.</summary>
    public void Revived(CharacterKey owner, string definition)
    {
        if (Mine(definition)) _last[owner] = now();
    }
}
