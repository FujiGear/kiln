// SPDX-License-Identifier: MIT
using System.Text.Json;
using System.Text.Json.Nodes;

namespace Kiln.Admin;

internal static partial class Ops
{
    static partial void RegisterSettings(Bridge bridge, Logger log)
    {
        if (!Settings.Available)
        {
            bridge.Register("settings_get", _ => throw new AdminError("kiln.settings is unavailable on this server build"));
            bridge.Register("settings_set", _ => throw new AdminError("kiln.settings is unavailable on this server build"));
            return;
        }
        // Lua contract: {values = {path = value}, write_supported}; since 0.2.0-dev.32 also ranges = {path = {min, max}}, the game's
        // own range of each numeric setting (the launcher's sliders follow it: settings_set keeps an operator inside it).
        bridge.Register("settings_get", req =>
        {
            var values = new JsonObject();
            var wanted = req["paths"] is JsonArray paths ? paths.Select(p => p!.GetValue<string>()).ToHashSet() : null;
            foreach (var (name, value) in Settings.Values)
                if (wanted is null || wanted.Contains(name)) values[name] = JsonValue(value);
            var ranges = Settings.Ready ? OperatorRanges(Settings.All.Where(i => wanted is null || wanted.Contains(i.Name))) : new JsonObject();
            return new JsonObject { ["values"] = values, ["write_supported"] = Settings.Ready, ["ranges"] = ranges };
        });
        // Lua contract: {path, value} -> {path, before, after}.
        bridge.Register("settings_set", req =>
        {
            var path = req["path"]?.GetValue<string>() ?? throw new AdminError("path required");
            if (req["value"] is not JsonNode raw) throw new AdminError("value required");
            var value = JsonSerializer.Deserialize<JsonElement>(raw.ToJsonString());
            if (OperatorRefusal(Settings.Info(path), value) is { } refused) throw new AdminError(refused);
            if (!Settings.TrySet(path, value, out var change, out var error)) throw new AdminError(error);
            return new JsonObject { ["path"] = path, ["before"] = JsonValue(change!.Before), ["after"] = JsonValue(change.After) };
        });
        bridge.Register("settings_save", _ =>
        {
            Settings.Save();
            return new JsonObject { ["saved"] = true };
        });
    }

    /// <summary>An operator's change (the launcher's live world settings) keeps the game's own range, as the game's admin menu
    /// and the launcher's server settings do: since 0.2.0-dev.32 kiln.settings limits no mod's value (owner 2026-11-27, "no limits
    /// for mods"), and Kiln.Admin is a mod, so this op checks it here. A value as text is read as kiln.settings reads it (a
    /// duration's "45m", "1.5h", "90s"), and text it cannot read is refused here, never let past the check (review of OWNER-CALLS:
    /// "90m" went to kiln.settings unchecked and was kept past a restart through Kiln.Admin's widened bound). The refusal, or
    /// null: inside the range, not a number or text (kiln.settings refuses it for its kind), or a setting without a range.</summary>
    internal static string? OperatorRefusal(SettingInfo info, JsonElement value)
    {
        if (info.Kind is not (SettingKind.Float or SettingKind.Int or SettingKind.Duration) || (info.Flags & SettingFlags.DocumentedRange) == 0)
            return null;
        double x;
        if (value.ValueKind == JsonValueKind.Number) x = value.GetDouble();
        else if (value.ValueKind == JsonValueKind.String)
        {
            var text = value.GetString()!;
            if (OperatorNumber(info.Kind, text) is not { } read)
                return $"{info.Name}: '{text}' is not a value the operator range check can read (a number" +
                       (info.Kind == SettingKind.Duration ? " of nanoseconds, or a duration such as 45m, 90s or 1.5h)" : ")");
            x = read;
        }
        else return null;
        if (!double.IsFinite(x) || (x >= info.Min - 1e-6 && x <= info.Max + 1e-6)) return null;
        string Show(double v) => info.Kind == SettingKind.Duration
            ? (v / 60e9).ToString("0.##", System.Globalization.CultureInfo.InvariantCulture) + " min"
            : v.ToString("0.######", System.Globalization.CultureInfo.InvariantCulture);
        return $"{info.Name}: allowed {Show(info.Min)} to {Show(info.Max)} (the game's own range; a mod's Settings.Set has no limit)";
    }

    /// <summary>The number kiln.settings reads from text for a setting of <paramref name="kind"/> (Kiln.Settings' Settings.Parse,
    /// kept the same): a duration's "45m" / "45 min" / "90s" / "1.5h" / "500ns" in nanoseconds or a nanosecond count, any other
    /// kind's number as it is; null when it reads none.</summary>
    internal static double? OperatorNumber(SettingKind kind, string text)
    {
        var inv = System.Globalization.CultureInfo.InvariantCulture;
        var s = text.Trim();
        if (kind != SettingKind.Duration)
            return double.TryParse(s, System.Globalization.NumberStyles.Float, inv, out var d) ? d : null;
        var t = s.ToLowerInvariant().Replace(" ", "");
        foreach (var (suffix, ns) in new (string, double)[] { ("min", 60e9), ("m", 60e9), ("h", 3600e9), ("s", 1e9), ("ns", 1) })
            if (t.EndsWith(suffix, StringComparison.Ordinal) && double.TryParse(t[..^suffix.Length], System.Globalization.NumberStyles.Float, inv, out var x))
                return Math.Round(x * ns);
        return long.TryParse(t, System.Globalization.NumberStyles.Integer, inv, out var raw) ? raw : null;
    }

    /// <summary>settings_get's <c>ranges</c> (since 0.2.0-dev.32, owner 2026-11-27): the game's own range (Min/Max) of each
    /// numeric setting, durations in nanoseconds as their values, so an operator's slider never offers a value settings_set
    /// refuses. Switches, options and settings Kiln does not know have none.</summary>
    internal static JsonObject OperatorRanges(IEnumerable<SettingInfo> all)
    {
        var ranges = new JsonObject();
        foreach (var info in all)
            if (info.Kind is (SettingKind.Float or SettingKind.Int or SettingKind.Duration) && (info.Flags & SettingFlags.DocumentedRange) != 0 &&
                (info.Flags & SettingFlags.Unknown) == 0 && double.IsFinite(info.Min) && double.IsFinite(info.Max))
                ranges[info.Name] = new JsonObject { ["min"] = info.Min, ["max"] = info.Max };
        return ranges;
    }

    private static JsonNode? JsonValue(object? v) => v switch
    {
        null => null,
        bool b => b,
        double d => d,
        float f => f,
        long l => l,
        int i => i,
        string s => s,
        TimeSpan t => t.TotalSeconds,
        _ => v.ToString(),
    };
}
