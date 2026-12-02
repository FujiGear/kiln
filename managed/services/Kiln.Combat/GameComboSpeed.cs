// SPDX-License-Identifier: MIT
// The game's own combo speed of a weapon for a player (since 0.2.0-dev.32.9, kiln#172): what the game's speed skills
// (Heavy Hitter, Swift Blades) do to a light-attack combo, read from the weapon's own data by kiln.combat.speed
// (combo_speed). docs/kiln/services/combat.md, "The game's own speed skills".
namespace Kiln;

/// <summary>How much skill nodes speed up a weapon's light-attack combo in the game's own data
/// (<see cref="ActionSpeed.GameComboSpeedOf"/>, <see cref="ActionSpeed.GameComboSpeedWith"/>). The game's speed skills
/// (Heavy Hitter, Swift Blades) are not multipliers: the weapon's sequences give the node an earlier hand-over to the next
/// swing. This is that, as one number: the combo's time per attack without any node over its time with the nodes.</summary>
/// <remarks>Since Kiln 0.2.0-dev.32.9. A greatsword with Heavy Hitter: <see cref="Factor"/> 1.1098 (3.032 s against 2.732 s
/// a three-swing combo); a one-handed sword with Swift Blades: 1.1446. The swing itself and its hit keep the game's time, so
/// an <see cref="ActionSpeed"/> multiplier equal to <see cref="Factor"/> gives about, not exactly, the same combo time
/// (each hand-over lands on a whole server step). A sealed result with get-only properties, no public constructor and no
/// positional deconstruction: future versions can add details without changing how mods obtain or read it.</remarks>
public sealed class GameComboSpeed
{
    internal GameComboSpeed(double factor, int links, int defaultLinks, TimeSpan defaultCombo, TimeSpan combo,
                            IReadOnlyList<uint> skillNodes)
    {
        Factor = factor;
        Links = links;
        DefaultLinks = defaultLinks;
        DefaultCombo = defaultCombo;
        Combo = combo;
        SkillNodes = skillNodes;
    }

    /// <summary>The default time per attack over the time per attack with the nodes: 1 when none of them shortens the
    /// combo.</summary>
    public double Factor { get; }

    /// <summary>The combo's swings with the nodes (until a swing repeats).</summary>
    public int Links { get; }

    /// <summary>The combo's swings without any node.</summary>
    public int DefaultLinks { get; }

    /// <summary>The default combo's hand-over times added up (the game's sequence time).</summary>
    public TimeSpan DefaultCombo { get; }

    /// <summary>The same with the nodes.</summary>
    public TimeSpan Combo { get; }

    /// <summary>The nodes whose earlier hand-over the combo took, each once (skill node ids). At most 8 nodes are
    /// listed.</summary>
    public IReadOnlyList<uint> SkillNodes { get; }

    /// <summary>A readable label for this result, never null.</summary>
    public string DisplayName => "Game combo speed";

    /// <summary>The names players see for <see cref="SkillNodes"/>, in the same order (never null).</summary>
    public IReadOnlyList<string> SkillNames => SkillNodes.Select(n => DisplayNames.SkillNode(n).Name).ToArray();
}
