// SPDX-License-Identifier: MIT
// A game weapon class (the game's term: weapon category) for Kiln.ActionSpeed's class layers (since 0.2.0-dev.32.9,
// kiln#172). The categories are the game's own (keen::WeaponCategoryType, one WeaponCategory per type in the item
// registry, each item's ItemInfo.weaponCategoryReference), read by kiln.combat.speed from the game's data at run time:
// Kiln has no list of them. Named WeaponCategory because Kiln.Blocks' WeaponClass (a weapon block's premade) has the other
// name. docs/kiln/services/combat.md, "Weapon classes"; evidence docs/re/action-speed.md, "Weapon classes".
namespace Kiln;

/// <summary>One of the game's weapon classes, which the game calls weapon categories: one-handed swords, greatswords,
/// daggers, bows and the others the game's data has (<see cref="ActionSpeed.WeaponCategories"/> lists them). A category is
/// named by the game: <see cref="Name"/> is the game's own name of it (<c>"OneHandSword"</c>, <c>"GreatSword"</c>,
/// <c>"Dagger"</c>).</summary>
/// <remarks>Since Kiln 0.2.0-dev.32.9. A value can be made from a name before the game's data was read (a mod's
/// <c>OnLoad</c>): <c>new WeaponCategory("GreatSword")</c>. Its layer applies once the game's classes are known, and a name the
/// game does not have changes nothing (Kiln's log says so once). Names compare without regard to case.</remarks>
public readonly record struct WeaponCategory
{
    private readonly string? _name;

    /// <summary>A class by the game's name of it (<c>"GreatSword"</c>).</summary>
    /// <param name="name">The game's name (<c>keen::WeaponCategoryType</c>); null is <c>""</c>, a class no game has.</param>
    public WeaponCategory(string name) => _name = name ?? "";

    /// <summary>The game's name of the class, never null (<c>default(WeaponCategory)</c> has <c>""</c>).</summary>
    public string Name
    {
        get => _name ?? "";
        init => _name = value ?? "";
    }

    /// <summary>A readable name for players and logs (<c>"Great Sword"</c> for <c>"GreatSword"</c>), never null.</summary>
    public string DisplayName => Name.Length == 0 ? DisplayNames.Unnamed : DisplayNames.FromDebugName(Name) is { Length: > 0 } d ? d : Name;

    /// <summary>The game's id of the class's weapon category (<c>keen::WeaponCategoryId</c>: FNV-1a of the category's GUID,
    /// the weapon category a hit carries), or 0 when the game's classes are not known here yet or the name is not the
    /// game's.</summary>
    public uint Id => ActionSpeedClasses.Find(Name) is { } c ? c.Category : 0;

    /// <summary>Whether the game's data has this class (known once the item catalog was read, or on a joined client once the
    /// server's list arrived).</summary>
    public bool IsKnown => ActionSpeedClasses.Find(Name) is not null;

    // Equality members carry no XML docs on purpose: the docs gate (tools/docs-site/undocumented.py) treats a record
    // struct's Equals/GetHashCode/==/!= as the compiler's only when none of them is documented. Names compare without
    // regard to case (the type's remarks say so).
    public bool Equals(WeaponCategory other) => string.Equals(Name, other.Name, StringComparison.OrdinalIgnoreCase);

    public override int GetHashCode() => StringComparer.OrdinalIgnoreCase.GetHashCode(Name);

    /// <summary>The game's name.</summary>
    public override string ToString() => Name;
}
