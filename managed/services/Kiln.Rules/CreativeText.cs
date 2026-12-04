// SPDX-License-Identifier: MIT
// The creative menu's words for its powers (game client): a plain name and one line of help for each, the heading it sits
// under, why one cannot be switched on, and what its value is now, all from the state the server sent. Pure and unit-tested;
// the drawing is CreativeMenu's. The texts are Kiln's own in-game texts (runtime/locales, docs/kiln/translating-game.md):
// what the server sends (an effect's display text, a reason) is English and is only read here, never shown as it is.
using System.Globalization;
using System.Text.RegularExpressions;

namespace Kiln;

/// <summary>The headings the creative menu's powers sit under.</summary>
internal enum CreativeGroup { Building, Crafting, Player, Movement }

/// <summary>One power of the menu's Powers page, as it is shown.</summary>
/// <param name="Name">The effect's stable name (what a switch asks the server for).</param>
/// <param name="Group">The heading it sits under.</param>
/// <param name="Label">Its plain name.</param>
/// <param name="Help">One line saying what it does.</param>
/// <param name="On">Shown as on (what the player just asked for counts until the server answers).</param>
/// <param name="CanToggle">The switch works: creative mode is on, and it is on already (it can be withdrawn) or can be put on.</param>
/// <param name="Value">What it does now, with its unit ("cost: free", "always full"), or what it would do when switched on; null when
/// there is nothing to say beyond on and off.</param>
/// <param name="Why">Why it cannot be switched on, or why it does nothing while it is on (the game build, a service, the server's
/// limits); null when nothing stands in its way, or creative mode is off.</param>
/// <param name="Shared">Another mod or rule also grants it.</param>
internal sealed record CreativePower(string Name, CreativeGroup Group, string Label, string Help, bool On, bool CanToggle,
    string? Value, string? Why, bool Shared);

/// <summary>How the server's reasons for a locked power begin (CreativeEffect builds them from these, so the menu can tell them
/// apart without guessing).</summary>
internal static class CreativeWhy
{
    public const string Preset = "Excluded by the Creative preset";
    public const string Support = "Required execution support is unavailable for";
    public const string Policy = "Server policy denies";
    public const string Limits = "Server limits or another rule deny";
    public const string Numeric = "Server numeric limits remove this entire Creative effect";
}

internal static partial class CreativeText
{
    /// <summary>The headings, in the order the page shows them.</summary>
    public static readonly CreativeGroup[] GroupOrder = [CreativeGroup.Building, CreativeGroup.Crafting, CreativeGroup.Player, CreativeGroup.Movement];

    /// <summary>How long a switch just clicked shows what was asked for before the server's answer has to agree.</summary>
    public const long PendingMs = 1500;

    private static readonly Dictionary<string, CreativeGroup> Groups = new(StringComparer.Ordinal)
    {
        ["building-flight"] = CreativeGroup.Building, ["build-outside"] = CreativeGroup.Building,
        ["no-build-zones"] = CreativeGroup.Building, ["near-enemies"] = CreativeGroup.Building,
        ["build-in-shroud"] = CreativeGroup.Building, ["base-permissions"] = CreativeGroup.Building,
        ["building-costs"] = CreativeGroup.Building, ["mining"] = CreativeGroup.Building,
        ["free-crafting"] = CreativeGroup.Crafting, ["no-consume"] = CreativeGroup.Crafting,
        ["invulnerability"] = CreativeGroup.Player, ["no-fall"] = CreativeGroup.Player, ["stamina"] = CreativeGroup.Player,
        ["mana"] = CreativeGroup.Player, ["shroud-timer"] = CreativeGroup.Player, ["water"] = CreativeGroup.Player,
        ["character-flight"] = CreativeGroup.Movement, ["no-clip"] = CreativeGroup.Movement,
        ["unlimited-gliding"] = CreativeGroup.Movement, ["glider-sink"] = CreativeGroup.Movement,
        ["glider-boost"] = CreativeGroup.Movement, ["glider-steering"] = CreativeGroup.Movement,
    };

    /// <summary>The effects that have a heading (tests: every effect there is).</summary>
    internal static IReadOnlyCollection<string> Grouped => Groups.Keys;

    public static CreativeGroup GroupOf(string effect) => Groups.GetValueOrDefault(effect, CreativeGroup.Player);

    public static string GroupName(CreativeGroup group) => KilnText.T("creative.group." + group.ToString().ToLowerInvariant());

    private static string Key(string effect) => "creative.power." + effect.Replace('-', '_');

    /// <summary>The effect's plain name ("Free crafting").</summary>
    public static string Label(string effect) => KilnText.T(Key(effect) + ".label");

    /// <summary>One line on what the effect does.</summary>
    public static string Help(string effect) => KilnText.T(Key(effect) + ".help");

    /// <summary>Why the server says a power cannot be switched on, in plain words; null when it did not say or creative mode is
    /// off (the page then says to turn it on). A reason this Kiln does not know (a newer server's) is "not available here".</summary>
    public static string? Why(string? locked, bool active)
    {
        if (!active || locked is null) return null;
        var kind = locked.StartsWith(CreativeWhy.Preset, StringComparison.Ordinal) ? "preset"
            : locked.StartsWith(CreativeWhy.Support, StringComparison.Ordinal) ? "build"
            : locked.StartsWith(CreativeWhy.Policy, StringComparison.Ordinal) ? "policy"
            : locked.StartsWith(CreativeWhy.Limits, StringComparison.Ordinal) ? "limits"
            : locked.StartsWith(CreativeWhy.Numeric, StringComparison.Ordinal) ? "numeric"
            : "unknown";
        return KilnText.T("creative.why." + kind);
    }

    // ---------------------------------------------------------------------------------------------------- values --

    // "flyAnywhere=on, buildCost=0.5; text": the simple values of the server's display text (a rule object has none: it is
    // JSON, and a power with one shows on or off only)
    [GeneratedRegex(@"\b([a-z][A-Za-z]*)=(-?\d+(?:\.\d+)?|on|off|game|Off|Unlimited|BuildingArea)(?![A-Za-z0-9])")]
    private static partial Regex Field();

    private static Dictionary<string, string> Fields(string display)
    {
        var fields = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (Match m in Field().Matches(display)) fields[m.Groups[1].Value] = m.Groups[2].Value;
        return fields;
    }

    private static double? Num(Dictionary<string, string> fields, string name) =>
        fields.TryGetValue(name, out var v) && double.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out var d) && double.IsFinite(d) ? d : null;

    private static string Pct(double fraction) =>
        KilnText.T("creative.value.percent", ("percent", Math.Round(fraction * 100).ToString("0", CultureInfo.InvariantCulture)));

    // a floor on a vital: 1 is always full
    private static string? Floor(double? v, string full, string least) =>
        v is not { } f || f <= 0 ? null : f >= 1 ? KilnText.T(full) : KilnText.T(least, ("percent", Math.Round(f * 100).ToString("0", CultureInfo.InvariantCulture)));

    /// <summary>What an effect's display text says, in plain words with units, only where it differs from the game's own rule
    /// ("cost: free, refunds: none", "always full"); null when it says nothing more than on or off.</summary>
    public static string? Value(string effect, string display)
    {
        if (display.Length == 0) return null;
        var f = Fields(display);
        switch (effect)
        {
            case "building-costs":
                var parts = new List<string>();
                if (Num(f, "buildCost") is { } cost && cost != 1)
                    parts.Add(KilnText.T("creative.value.cost", ("value", cost == 0 ? KilnText.T("creative.value.free") : Pct(cost))));
                if (Num(f, "buildRefund") is { } refund && refund != 1)
                    parts.Add(KilnText.T("creative.value.refund", ("value", refund == 0 ? KilnText.T("creative.value.none") : Pct(refund))));
                return parts.Count == 0 ? null : string.Join(", ", parts);
            case "mining":
                return Num(f, "digDamage") is { } dig && dig != 1
                    ? dig >= 1000 ? KilnText.T("creative.value.instant")
                        : KilnText.T("creative.value.times", ("value", dig.ToString("0.##", CultureInfo.InvariantCulture)))
                    : null;
            case "invulnerability":
                return Floor(Num(f, "minHealth"), "creative.value.health_full", "creative.value.health_least");
            case "stamina":
                return Floor(Num(f, "minStamina"), "creative.value.full", "creative.value.least");
            case "mana":
                return Floor(Num(f, "minMana"), "creative.value.full", "creative.value.least");
            case "shroud-timer":
                return Floor(Num(f, "minShroudTime"), "creative.value.full", "creative.value.least");
            case "glider-sink":
                return Num(f, "glideSink") is { } sink && sink != 1
                    ? sink == 0 ? KilnText.T("creative.value.holds") : KilnText.T("creative.value.sinks", ("percent", Math.Round(sink * 100).ToString("0", CultureInfo.InvariantCulture)))
                    : null;
            case "glider-boost":
                // the strength (since 0.2.0-dev.32.16), while the boost is on
                return f.GetValueOrDefault("glideBoost") != "game" && Num(f, "strength") is { } strength && strength > 1
                    ? KilnText.T("creative.value.strength", ("value", strength.ToString("0", CultureInfo.InvariantCulture)))
                    : null;
            case "character-flight":
                return f.GetValueOrDefault("characterFlight") switch
                {
                    "Unlimited" => KilnText.T("creative.value.anywhere"),
                    "BuildingArea" => KilnText.T("creative.value.building_areas"),
                    _ => null,
                };
            default:
                return null;
        }
    }

    /// <summary>The glider boost's strength and cap from its display text ("; strength=10, maxStrength=50", a server since
    /// 0.2.0-dev.32.16); null when it has none (an older server: no slider) or they are not whole numbers 1..50.</summary>
    public static (double Strength, double Cap)? Boost(string display)
    {
        var f = Fields(display);
        if (Num(f, "strength") is not { } s || Num(f, "maxStrength") is not { } cap) return null;
        bool Whole(double v) => v >= 1 && v <= GlideBoostRule.StrengthLimit && GlideBoostRule.CleanStrength(v) == v;
        return Whole(s) && Whole(cap) && s <= cap ? (s, cap) : null;
    }

    // ----------------------------------------------------------------------------------------------------- rows --

    /// <summary>Whether a switch shows on: what the player just asked for until the server answers, but only for
    /// <see cref="PendingMs"/> (an answer that never agrees must not leave it wrong).</summary>
    public static bool Shown(bool requested, (bool Want, long At)? pending, long now) =>
        pending is { } p && now >= p.At && now - p.At < PendingMs ? p.Want : requested;

    /// <summary>The rows of the Powers page, in the server's order: <paramref name="active"/> is whether creative mode is on for
    /// the player; <paramref name="pending"/> the switches just clicked, by effect name.</summary>
    public static IReadOnlyList<CreativePower> Powers(IReadOnlyList<CreativeEffectState> effects, bool active,
        IReadOnlyDictionary<string, (bool Want, long At)>? pending = null, long now = 0)
    {
        var rows = new List<CreativePower>(effects.Count);
        foreach (var e in effects)
        {
            var can = active && (e.Requested || e.Locked is null);
            (bool, long)? asked = pending is not null && pending.TryGetValue(e.Name, out var p) ? p : null;
            string? value = null;
            if (active)
            {
                value = Value(e.Name, e.Effective);
                if (value is null && !e.Requested && can && Value(e.Name, e.Restore) is { } restored)
                    value = KilnText.T("creative.powers.turns_on_as", ("value", restored));
            }
            // The server's lock reason says the effect cannot take effect: before it is switched on, or while it is on (it can
            // still be withdrawn, but a ticked box alone would say it works). Character flight is the one power the built-in
            // preset leaves out on purpose: its mode picker (under the row) switches it on, so that is no reason to show.
            var why = active && e.Locked is { } locked && !PickedByMode(e, locked) ? Why(locked, true) : null;
            rows.Add(new CreativePower(e.Name, GroupOf(e.Name), Label(e.Name), Help(e.Name), active && Shown(e.Requested, asked, now), can, value,
                why, active && e.OtherOwners));
        }
        return rows;
    }

    private static bool PickedByMode(CreativeEffectState e, string locked) =>
        e.Name == "character-flight" && !e.Requested && locked.StartsWith(CreativeWhy.Preset, StringComparison.Ordinal);
}
