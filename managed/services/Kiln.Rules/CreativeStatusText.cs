// SPDX-License-Identifier: MIT
// The words of /creative status: who is in creative mode, and which of creative mode's hooks work in this game and which do
// not. Plain English whoever asks (a server always speaks English; docs/kiln/translating-game.md), no hook ids.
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

    /// <summary>The words of every hook this status knows (tests: none may go missing from the line).</summary>
    internal static IReadOnlyList<string> All => Hooks.Select(h => h.Words).ToArray();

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

    // "a, b and c"
    private static string Join(IReadOnlyList<string> words) =>
        words.Count == 1 ? words[0] : string.Join(", ", words.Take(words.Count - 1)) + " and " + words[^1];
}
