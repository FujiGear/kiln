// SPDX-License-Identifier: MIT
using System.Globalization;
using System.Text.Json.Nodes;

namespace Kiln.Host;

/// <summary>
/// The difficulty bounds Kiln widens for the values mods set outside the game's own range (owner 2026-11-27: "no limits for
/// mods, allow them to break things"; docs/kiln/services/settings.md). kiln.settings (native/services/settings, bounds.h)
/// keeps them per mod in <c>kiln/state/settings-bounds.json</c> when a Kiln mod's <c>Settings.Set</c> goes outside the game's
/// range; at each start, before the registry's stage, Kiln.Host submits them as each installed mod's own layer in the
/// <c>difficulty</c> registry (stage final, source <c>kiln.settings</c>), so the game keeps the value when it reads a world's
/// Custom settings. A mod that is not installed at a start gets no layer: removing the mod removes it, as for any registry edit.
/// </summary>
internal static class SettingsBounds
{
    /// <summary>registry.json's writer source of these layers (kiln.settings leaves them out of the game's own range).</summary>
    internal const string Source = "kiln.settings";

    /// <summary>Whether <paramref name="text"/> is a format-1 store kiln.settings wrote (bounds.cpp read_store): false for text cut
    /// short, edited by hand or of a newer Kiln, which then widens no bound at that start (the start says so, SubmitSettingsBounds;
    /// kiln.settings keeps such a file aside before it writes a new one).</summary>
    internal static bool Readable(string? text) => Store(text) is not null;

    private static JsonObject? Store(string? text)
    {
        if (text is null) return null;
        JsonNode? doc;
        try { doc = JsonNode.Parse(text, documentOptions: new() { CommentHandling = System.Text.Json.JsonCommentHandling.Skip }); }
        catch (System.Text.Json.JsonException) { return null; }
        return doc is JsonObject root && root["format"]?.GetValueKind() == System.Text.Json.JsonValueKind.Number &&
               root["format"]!.GetValue<double>() == 1 && root["mods"] is JsonObject mods ? mods : null;
    }

    // "<setting>.min" / "<setting>.max", the setting a plain name (the enshrouded_server.json key)
    private static bool IsBound(string field)
    {
        var dot = field.LastIndexOf('.');
        if (dot <= 0 || field[(dot + 1)..] is not ("min" or "max") || !char.IsAsciiLetter(field[0])) return false;
        for (var i = 0; i < dot; i++)
            if (!char.IsAsciiLetterOrDigit(field[i])) return false;
        return true;
    }

    /// <summary>One IR batch (schema/registry-ir.schema.json) per mod of <paramref name="installed"/> that has widened bounds in
    /// the file's text, in the order of <paramref name="installed"/>; the mods the file names that are not installed, for the log.
    /// A raised max is <c>{"min": v, "raiseOnly": true}</c> (never below what the layers under it give), a lowered min
    /// <c>{"max": v, "lowerOnly": true}</c>. Text that is not a format-1 file, and rows that are not a bound and a number, give
    /// nothing.</summary>
    internal static (List<(string Mod, string Ir, string Fields)> Batches, List<string> NotInstalled) Read(string? text, IEnumerable<string> installed)
    {
        var batches = new List<(string, string, string)>();
        var absent = new List<string>();
        if (Store(text) is not { } mods) return (batches, absent);
        var order = installed.Select(m => m.ToLowerInvariant()).ToList();
        foreach (var (mod, _) in mods)
            if (!order.Contains(mod, StringComparer.Ordinal)) absent.Add(mod);
        foreach (var mod in order)
        {
            if (mods[mod] is not JsonObject fields) continue;
            var edits = new JsonArray();
            var named = new List<string>();
            foreach (var (field, value) in fields)
            {
                if (!IsBound(field) || value?.GetValueKind() != System.Text.Json.JsonValueKind.Number) continue;
                var v = value.GetValue<double>();
                if (!double.IsFinite(v)) continue;
                var raise = field.EndsWith(".max", StringComparison.Ordinal);
                edits.Add(new JsonObject
                {
                    ["registry"] = "difficulty", ["select"] = new JsonObject { ["id"] = "game:difficulty" }, ["field"] = field,
                    ["op"] = raise ? new JsonObject { ["min"] = v, ["raiseOnly"] = true } : new JsonObject { ["max"] = v, ["lowerOnly"] = true },
                });
                named.Add($"{field} {(raise ? ">=" : "<=")} {v.ToString(CultureInfo.InvariantCulture)}");
            }
            if (edits.Count == 0) continue;
            var ir = new JsonObject { ["ir"] = 1, ["mod"] = mod, ["stage"] = "final", ["source"] = Source, ["edits"] = edits };
            batches.Add((mod, ir.ToJsonString(), string.Join(", ", named)));
        }
        return (batches, absent);
    }
}
