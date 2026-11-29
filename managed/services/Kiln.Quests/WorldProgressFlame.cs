// SPDX-License-Identifier: MIT
// What the game derives from a flame level, read through the registries (the Gate's one reader, dev.32 round 3 G3): the
// balance registry's flameLevelMax, altarsPerFlameLevel, waterSourcesPerFlameLevel and fogResistance (base, perFlameLevel),
// its resolved values: every mod's balance edits, boot documents and data packs over the game's balancing table. Read
// again at each registry generation. Before the registry's values are prepared (the first seconds of a data-only start,
// on the tick thread) the same members are read through the game data's advanced view (balancingTable, Kiln names from the
// game's reflection: the values the game holds now). Kiln keeps no parser of the table's bytes of its own: a field the
// registry and the view both refuse reads as null, never as a guess (docs/re/world-status.md section 11 for the members).
using System.Text.Json.Nodes;

namespace Kiln;

internal static class FlameLimitsReader
{
    internal sealed record Table(int Max, int FogBase, int FogPerLevel, byte[] Altars, byte[] Water);

    /// <summary>The registry and view names the table is read under.</summary>
    internal const string Registry = "balance", Entry = "game:balance", View = "balancingTable";

    private static readonly object Lock = new();
    private static Table? _table;
    private static ulong _generation;
    private static bool _final;
    private static Table? _viewTable;      // the game data view's table of _viewGeneration (while the registry prepares)
    private static ulong _viewGeneration;

    public static FlameLimits? At(int level)
    {
        var t = Load();
        if (t is null) return null;
        int? removal = null;
        if (Settings.Available && Settings.Ready && Settings.Values.TryGetValue("flameLevelFogRemoval", out var v))
            removal = v switch { long l => (int)l, double d => (int)d, int i => i, _ => null };
        return Of(t, level, removal);
    }

    /// <summary>Forgets the table read (tests).</summary>
    internal static void Reset()
    {
        lock (Lock)
        {
            _table = null;
            _generation = 0;
            _final = false;
            _viewTable = null;
            _viewGeneration = 0;
        }
    }

    private static Table? Load()
    {
        var generation = RegistryReads.Generation;
        lock (Lock)
        {
            if (generation == 0) return null;  // before the registry stage ended (or without a registry): nothing to read yet
            if (_final && _generation == generation) return _table;
            var t = FromRegistry(out var preparing);
            if (t is null)
            {
                // the view's table is read once per generation (the values the game read at its start), not at every call of a
                // mod's loop over the levels while the registry's values are being prepared
                if (_viewTable is null || _viewGeneration != generation)
                {
                    _viewTable = FromView();
                    _viewGeneration = generation;
                }
                t = _viewTable;
            }
            // a table from the view while the registry's values are being prepared is used, and the registry asked again at the
            // next call
            _final = !preparing;
            _generation = generation;
            return _table = t;
        }
    }

    /// <summary>The table of the balance registry's resolved values; null when a field does not read (preparing: the
    /// registry's values are being prepared on a worker, the tick thread does not wait for them).</summary>
    internal static Table? FromRegistry(out bool preparing)
    {
        preparing = false;
        JsonNode? Field(string field, ref bool prep)
        {
            var rc = RegistryReads.Stable(Registry, Entry, field, out var v, out var why);
            if (rc == RegistryReads.Ok) return v;
            if (why == "preparing") prep = true;
            return null;
        }
        var p = false;
        var max = Field("flameLevelMax", ref p);
        var fogBase = max is null ? null : Field("fogResistance.base", ref p);
        var fogPer = fogBase is null ? null : Field("fogResistance.perFlameLevel", ref p);
        var altars = fogPer is null ? null : Field("altarsPerFlameLevel", ref p);
        var water = altars is null ? null : Field("waterSourcesPerFlameLevel", ref p);
        preparing = p;
        return Of(max, fogBase, fogPer, altars, water);
    }

    /// <summary>The table of the game data's advanced view of the balancing table (its one entry), or null.</summary>
    internal static Table? FromView()
    {
        if (RegistryReads.Select(View, "*", out _) is not [var id, ..]) return null;
        JsonNode? Field(string field) => RegistryReads.Advanced(View, id, field, out var v, out _) == RegistryReads.Ok ? v : null;
        return Of(Field("flameLevelMax"), Field("playerBaseFogResistance"), Field("playerFogResistancePerFlameLevel"),
            Field("altarsPerFlameLevel"), Field("waterSourcesPerFlameLevel"));
    }

    /// <summary>The table of these values; null when they do not look like the game's (a maximum of 1 to 255, one entry per
    /// level 0 to the maximum in each list, every entry 0 to 255).</summary>
    internal static Table? Of(JsonNode? max, JsonNode? fogBase, JsonNode? fogPer, JsonNode? altars, JsonNode? water)
    {
        if (RegistryReads.Number(max) is not { } m || RegistryReads.Number(fogBase) is not { } fb || RegistryReads.Number(fogPer) is not { } fp ||
            RegistryReads.Numbers(altars) is not { } a || RegistryReads.Numbers(water) is not { } w) return null;
        if (m is < 1 or > 255 || m != Math.Floor(m) || a.Length != (int)m + 1 || w.Length != (int)m + 1) return null;
        static byte[]? Bytes(double[] x) => x.All(v => v is >= 0 and <= 255 && v == Math.Floor(v)) ? x.Select(v => (byte)v).ToArray() : null;
        if (Bytes(a) is not { } ab || Bytes(w) is not { } wb) return null;
        return new Table((int)m, (int)fb, (int)fp, ab, wb);
    }

    /// <summary>The limits of a table (the setting is passed in, so this runs without a game).</summary>
    internal static FlameLimits? Of(Table t, int level, int? removal) =>
        level < 0 || level > t.Max ? null
            : new FlameLimits(level, t.Altars[level], t.Water[level], t.FogBase + t.FogPerLevel * level, removal, removal is { } r ? level >= r : null);
}
