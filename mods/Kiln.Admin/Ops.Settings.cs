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
        // Lua contract: {values = {path = value}, write_supported}.
        bridge.Register("settings_get", req =>
        {
            var values = new JsonObject();
            var wanted = req["paths"] is JsonArray paths ? paths.Select(p => p!.GetValue<string>()).ToHashSet() : null;
            foreach (var (name, value) in Settings.Values)
                if (wanted is null || wanted.Contains(name)) values[name] = JsonValue(value);
            return new JsonObject { ["values"] = values, ["write_supported"] = Settings.Ready };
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
    /// for mods"), so this op checks it here. The refusal, or null: inside the range, not a number this can read (a duration
    /// as "45m": kiln.settings' own parsing then), or a setting without a range.</summary>
    internal static string? OperatorRefusal(SettingInfo info, JsonElement value)
    {
        if (info.Kind is not (SettingKind.Float or SettingKind.Int or SettingKind.Duration) || (info.Flags & SettingFlags.DocumentedRange) == 0)
            return null;
        double x;
        if (value.ValueKind == JsonValueKind.Number) x = value.GetDouble();
        else if (value.ValueKind != JsonValueKind.String ||
                 !double.TryParse(value.GetString(), System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out x))
            return null;
        if (!double.IsFinite(x) || (x >= info.Min - 1e-6 && x <= info.Max + 1e-6)) return null;
        string Show(double v) => info.Kind == SettingKind.Duration
            ? (v / 60e9).ToString("0.##", System.Globalization.CultureInfo.InvariantCulture) + " min"
            : v.ToString("0.######", System.Globalization.CultureInfo.InvariantCulture);
        return $"{info.Name}: allowed {Show(info.Min)} to {Show(info.Max)} (the game's own range; a mod's Settings.Set has no limit)";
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
