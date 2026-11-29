// SPDX-License-Identifier: MIT
// The words of /creative status (and the menu's server note): who is in creative mode and which of its hooks work.
namespace Kiln;

internal static class CreativeStatusText
{
    /// <summary>One line: who is in creative mode, then the hooks of this build.</summary>
    public static string Line(IReadOnlyList<string> names, RulesStatus? s)
    {
        var hooks = s is null
            ? "kiln.rules is not loaded"
            : $"hooks: flight {On(s.Flight)}, building zone {On(s.BuildingZone)}, placement {On(s.Placement)}, costs {On(s.Costs)}, " +
              $"mining {On(s.Mining)}, Shroud timer {On(s.ShroudTimer)}, gliding {On(s.Gliding)}, glider steering {On(s.GlideSteer)}, " +
              $"character flight {On(s.CharacterFlight)}";
        return (names.Count == 0 ? "Nobody is in creative mode" : "Creative mode: " + string.Join(", ", names)) + "; " + hooks + ".";
        static string On(bool b) => b ? "on" : "off";
    }
}
