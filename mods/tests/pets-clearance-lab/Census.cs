// SPDX-License-Identifier: MIT
// The census: every creature a pet may be (an enemy, wildlife or a farm animal, no boss: Kiln.Pets' PetCreatures.ProblemOf),
// with the numbers its clearance depends on: its path walker (usePathFinding, horizontalRadius, height), its movement
// collider (width, height), its template scale and model bounds, and whether it flies. One "census" line per creature, by
// its Kiln id (the creatures registry's id rules) and its kind ("creatureKind": enemy, wildlife, animal).
using System.Text.Json.Nodes;
using Kiln;

namespace PetsClearanceLab;

public sealed partial class PetsClearanceLabMod
{
    internal static JsonObject BodyNumbers(GameDataEntry? t)
    {
        var o = new JsonObject
        {
            ["usePathFinding"] = Out.R(Number(t, "PathWalker.usePathFinding") ?? double.NaN),
            ["walkerRadius"] = Out.R(Number(t, "PathWalker.horizontalRadius") ?? double.NaN),
            ["walkerHeight"] = Out.R(Number(t, "PathWalker.height") ?? double.NaN),
            ["colliderWidth"] = Out.R(Number(t, "MovementColliderConfig.width") ?? double.NaN),
            ["colliderHeight"] = Out.R(Number(t, "MovementColliderConfig.height") ?? double.NaN),
            ["templateScale"] = Out.R(Number(t, "ScaleComponent.uniformScale") ?? double.NaN),
            ["flying"] = Present(t, "Flying"),
            ["flyingEnemy"] = Present(t, "FlyingEnemy"),
        };
        var min = new JsonArray();
        var max = new JsonArray();
        foreach (var a in new[] { "x", "y", "z" })
        {
            min.Add(Out.R(Number(t, $"Enemy01BehaviorState.defaultLocalBoundingBoxMin.{a}") ?? double.NaN));
            max.Add(Out.R(Number(t, $"Enemy01BehaviorState.defaultLocalBoundingBoxMax.{a}") ?? double.NaN));
        }
        o["boundsMin"] = min;
        o["boundsMax"] = max;
        return o;
    }

    private async Task Census()
    {
        var all = Creatures.Templates;
        var names = all.GroupBy(t => t.Name.ToLowerInvariant()).ToDictionary(g => g.Key, g => g.Count());
        var n = 0;
        var kinds = new Dictionary<CreatureKind, int>();
        foreach (var t in all)
        {
            if (t.Kind is not (CreatureKind.Enemy or CreatureKind.Wildlife or CreatureKind.Animal) || t.IsBoss) continue;
            var lower = t.Name.ToLowerInvariant();
            var id = string.IsNullOrEmpty(t.Name) ? $"game:template_{t.Id.ToString("N")[..8]}"
                : names[lower] > 1 ? $"game:{lower}~{t.Id.ToString("N")[..8]}" : $"game:{lower}";
            GameDataEntry? entry = null;
            try { entry = Content.Templates.Get(t.Id.ToString("D")); }
            catch (Exception e) when (e is InvalidOperationException or NotSupportedException) { }
            var o = BodyNumbers(entry);
            o["id"] = id;
            o["creatureKind"] = t.Kind.ToString().ToLowerInvariant();
            o["template"] = t.Name;
            o["display"] = t.DisplayName;
            o["scale"] = Out.R(t.Scale);
            o["levelMax"] = t.LevelMax;
            o["loaded"] = t.IsLoaded;
            Evidence.Write("census", o);
            kinds[t.Kind] = kinds.GetValueOrDefault(t.Kind) + 1;
            if (++n % 40 == 0) await Steps(1);
        }
        Info($"census: {n} creatures a pet may be (no bosses): {string.Join(", ", kinds.OrderBy(k => k.Key).Select(k => $"{k.Value} {k.Key.ToString().ToLowerInvariant()}"))}");
    }
}
