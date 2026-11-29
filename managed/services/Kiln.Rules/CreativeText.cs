// SPDX-License-Identifier: MIT
// The creative menu's words for its powers (game client). STUB for the red run: nothing is said yet.
namespace Kiln;

/// <summary>The headings the creative menu's powers sit under.</summary>
internal enum CreativeGroup { Building, Crafting, Player, Movement }

/// <summary>One power of the menu's Powers page, as it is shown.</summary>
internal sealed record CreativePower(string Name, CreativeGroup Group, string Label, string Help, bool On, bool CanToggle,
    string? Value, string? Why, bool Shared);

/// <summary>Why the server says a power cannot be switched on: the start of each of its reasons (CreativeEffect.Denial).</summary>
internal static class CreativeWhy
{
    public const string Preset = "Excluded by the Creative preset";
    public const string Support = "Required execution support is unavailable for";
    public const string Policy = "Server policy denies";
    public const string Limits = "Server limits or another rule deny";
    public const string Numeric = "Server numeric limits remove this entire Creative effect";
}

internal static class CreativeText
{
    public static readonly CreativeGroup[] GroupOrder = [CreativeGroup.Building, CreativeGroup.Crafting, CreativeGroup.Player, CreativeGroup.Movement];
    public const long PendingMs = 1500;
    public static CreativeGroup GroupOf(string effect) => CreativeGroup.Player;
    public static string GroupName(CreativeGroup group) => "";
    public static string Label(string effect) => "";
    public static string Help(string effect) => "";
    public static string? Why(string? locked, bool active) => null;
    public static string? Value(string effect, string display) => null;
    public static bool Shown(bool requested, (bool Want, long At)? pending, long now) => requested;
    public static IReadOnlyList<CreativePower> Powers(IReadOnlyList<CreativeEffectState> effects, bool active,
        IReadOnlyDictionary<string, (bool Want, long At)>? pending = null, long now = 0) => [];
}
