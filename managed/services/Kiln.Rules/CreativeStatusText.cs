// SPDX-License-Identifier: MIT
// The words of /creative status: who is in creative mode, and which of creative mode's hooks work in this game and which do
// not. Plain English whoever asks (a server always speaks English; docs/kiln/translating-game.md), no hook ids.
using System.Globalization;

namespace Kiln;

internal static class CreativeStatusText
{
    private readonly record struct Hook(string Words, Func<RulesStatus, bool> Works, bool ClientOnly);

    // In the order players meet them in the menu. ClientOnly: a hook of the game client (the crafting menu's buttons, the
    // map's fog): a dedicated server never has it, so its absence there is not "not available".
    private static readonly Hook[] Hooks =
    [
        new("flying while building", s => s.Flight, false),
        new("building outside bases", s => s.BuildingZone, false),
        new("placing blocks anywhere", s => s.Placement, false),
        new("free building", s => s.Costs, false),
        new("instant mining", s => s.Mining, false),
        new("Shroud timer freeze", s => s.ShroudTimer, false),
        new("unlimited gliding and glider boost", s => s.Gliding, false),
        new("glider steering", s => s.GlideSteer, false),
        new("character flight", s => s.CharacterFlight, false),
        new("no clip", s => s.NoClip, false),
        new("free crafting", s => s.FreeCrafting, false),
        new("craft buttons", s => s.CraftButtons, true),
        new("kept ammunition and thrown items", s => s.KeptConsumables, false),
        new("kept food and potions", s => s.KeptFoodAndPotions, false),
        new("map reveal", s => s.MapReveal, true),
    ];

    /// <summary>One line: who is in creative mode, what works here and what does not.</summary>
    public static string Line(IReadOnlyList<string> names, RulesStatus? s)
    {
        var who = names.Count == 0 ? "Nobody is in creative mode" : "Creative mode: " + string.Join(", ", names);
        if (s is null) return who + ". Kiln's rules service is not loaded here, so none of creative mode's powers work.";
        var works = Hooks.Where(h => h.Works(s)).Select(h => h.Words).ToList();
        var missing = Hooks.Where(h => !h.ClientOnly && !h.Works(s)).Select(h => h.Words).ToList();
        var line = $"{who}. Working here: {(works.Count == 0 ? "nothing" : Join(works))}.";
        return missing.Count == 0 ? line : $"{line} Not available here: {Join(missing)}.";
    }

    /// <summary>The map reveal part: what each player's game said it keeps (per world and character) and uses.</summary>
    public static string MapLine(IReadOnlyList<(string Name, int Kept, int Applied)> rows)
    {
        if (rows.Count == 0) return "Map reveal: none reported (older clients do not report).";
        var parts = rows.Select(r => r.Applied != 0
            ? $"{r.Name} {MapName(r.Applied)}"
            : $"{r.Name} {MapName(r.Kept)} (kept, not in use)").ToList();
        return $"Map reveal (reported by each player's game): {Join(parts)}.";
    }

    /// <summary>The glider boost strength part: each player's strength over x1 (and a pick the creative preset's cap holds);
    /// empty when every boost is at x1.</summary>
    public static string BoostLine(IReadOnlyList<(string Name, double Picked, double Applied)> rows)
    {
        if (rows.Count == 0) return "";
        static string X(double v) => v.ToString("0", CultureInfo.InvariantCulture);
        var parts = rows.Select(r => r.Applied < r.Picked
            ? $"{r.Name} x{X(r.Applied)} (picked x{X(r.Picked)}; the creative preset's maxStrength holds it)"
            : $"{r.Name} x{X(r.Applied)}").ToList();
        return $"Glider boost strength: {Join(parts)}.";
    }

    private static string MapName(int choice) => choice switch
    {
        1 => "200 m",
        2 => "400 m",
        3 => "whole map",
        _ => "the game's",
    };

    // "a, b and c"
    private static string Join(IReadOnlyList<string> words) =>
        words.Count == 1 ? words[0] : string.Join(", ", words.Take(words.Count - 1)) + " and " + words[^1];
}
