// SPDX-License-Identifier: MIT
// The fight styles of villager combat (since 0.2.0-dev.31.33; docs/kiln/services/villager-bodies.md): the player's own melee
// moves a villager can fight with. A villager combat block names the ones his graph gets; a fight order picks one of them.
namespace Kiln;

/// <summary>How a villager fights: one of the player's own melee move sets, merged into his animation graph by his villager
/// combat block (<c>VillagerCombatBlock.Styles</c>). Ranged and magic styles come later.</summary>
public enum VillagerFightStyle
{
    /// <summary>Fists: the player's unarmed moves.</summary>
    Unarmed,
    /// <summary>One-handed sword with a shield: the player's sword-and-shield moves, block included. The default.</summary>
    SwordAndShield,
    /// <summary>Two-handed sword: the player's greatsword moves.</summary>
    Greatsword,
    /// <summary>Two-handed hammer: the player's hammer moves.</summary>
    Hammer,
    /// <summary>A dagger in each hand: the player's dual-dagger moves.</summary>
    DualDaggers,
}
