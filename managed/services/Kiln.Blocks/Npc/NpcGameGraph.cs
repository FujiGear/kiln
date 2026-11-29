// SPDX-License-Identifier: MIT
// A game creature's animation graph through the registry views (the Gate's one reader, dev.32 round 3 lane G3b): the state
// ids the graph compares against (its usedInputIds, a superset of its states), for NpcCompiler's checks of a creature that
// keeps a game body's animation. Kiln names only:
//   animationGraphResource20[<the graph's entry: "guid:<the creature catalog's graph GUID>">].usedInputIds.parameterIds
// (usedInputIds is a keen::anim_graph::runtime_graph::ParameterList {parameterIds: BlobArray<HashKey32>} in the game's
// reflection: a struct, which the views give as its members' fields, so the list is usedInputIds.parameterIds; review of G3b)
// (the catalog's graph is the template's AnimationGraphResourceComponent2.animationGraph, gen_catalog.py; the guid: selector
// is the views', review of J1d). Before G3b NpcCompiler read the ids at offset 0x28 of the graph resource's bytes (a
// BlobArray<u32>), its own parser of game bytes. Unknown (null, with the reason) when a step refuses: the views are not open
// here (before the registry stage), no graph entry has the GUID, the build has no such field. NpcCompiler then takes the
// game's ids as written, as it did when the resource was not readable. Any thread; the first call lists the graph view's
// entries (once per process: the view keeps the listing), each later one is a select and a read.
using System.Text.Json.Nodes;

namespace Kiln;

internal static class NpcGameGraph
{
    internal const string GraphView = "animationGraphResource20", InputsField = "usedInputIds.parameterIds";

    /// <summary>The ids the graph of <paramref name="t"/> compares its state input against, in the resource's order, or null
    /// and why not.</summary>
    internal static uint[]? InputIds(CreatureTemplate t, out string why)
    {
        if (GraphId(t.AnimationGraph, out why) is not { } graph) return null;
        if (RegistryReads.Advanced(GraphView, graph, InputsField, out var list, out var reason) != RegistryReads.Ok)
        {
            why = reason;
            return null;
        }
        if (list is not JsonArray a)
        {
            why = $"{GraphView}[{graph}].{InputsField} is not a list";
            return null;
        }
        var ids = new uint[a.Count];
        for (var i = 0; i < a.Count; i++)
        {
            if (RegistryReads.Number(a[i]) is not { } d || d < int.MinValue || d > uint.MaxValue || d != Math.Floor(d))
            {
                why = $"{GraphView}[{graph}].{InputsField}[{i}] is not a 32-bit id";
                return null;
            }
            ids[i] = d < 0 ? unchecked((uint)(int)d) : (uint)d;
        }
        why = "";
        return ids;
    }

    /// <summary>The graph view's id of a graph resource GUID (the views' guid: selector), or null and why not.</summary>
    internal static string? GraphId(Guid graph, out string why)
    {
        var ids = RegistryReads.Select(GraphView, "guid:" + graph.ToString("D"), out var reason);
        why = ids is null ? reason : ids.Count == 0 ? $"no {GraphView} entry has the graph {graph}" : "";
        return ids is { Count: > 0 } ? ids[0] : null;
    }
}
