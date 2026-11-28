// SPDX-License-Identifier: MIT
// (0.2.0-dev.31.31) What brings this server back, for admin tools (Kilnwarden's Server page): supervisor_get and
// supervisor_set over kiln/data/kiln-admin/supervisor.json (the settings: crash restarts with their limit and backoff,
// a SteamCMD update before every restart) and supervisor-state.json (what the supervisor sees and did; written by the
// Kiln Launcher, `kilnctl supervise` or `kilnctl run`). The supervisor is outside the server (kiln_manage::server::
// supervise); these files are how they talk. supervisor.json never names a program or a path: which SteamCMD runs is
// the supervisor's own setting, so nobody with access to an admin tool can make the host run another program.
using System.Text.Json.Nodes;

namespace Kiln.Admin;

internal static partial class Ops
{
    /// <summary>Kiln.Admin's data folder (supervisor.json, supervisor-state.json); set by RegisterSupervisor.</summary>
    internal static string? SupervisorDirectory { get; set; }

    internal static void RegisterSupervisor(Bridge bridge, Logger log, string dataDirectory)
    {
        SupervisorDirectory = dataDirectory;
        // -> {config, configError, state | null, fresh, restart: {supported, via, code}}
        bridge.Register("supervisor_get", _ => SupervisorFiles.Get(dataDirectory, Restart?.Support ?? RestartSupport.FromEnvironment(dataDirectory)));
        // {crashRestart?: {enabled?, limit?, windowMinutes?, backoffSeconds?}, updateOnRestart?, by?} -> {config}
        bridge.Register("supervisor_set", req =>
        {
            var by = By(req);
            var config = SupervisorFiles.Set(dataDirectory, req);
            log.Info($"supervisor.json changed by {by}: {config.ToJsonString()}");
            return new JsonObject { ["config"] = config };
        });
    }
}

/// <summary>The two files, checked the way kiln_manage::server::supervise::SupervisorConfig::check reads them.</summary>
internal static class SupervisorFiles
{
    public const string ConfigFile = "supervisor.json";
    public const int LimitMax = 10, WindowMax = 1440, BackoffMax = 3600, BackoffSteps = 8;

    public static JsonObject Defaults() => new()
    {
        ["format"] = 1,
        ["crashRestart"] = new JsonObject { ["enabled"] = true, ["limit"] = 3, ["windowMinutes"] = 10, ["backoffSeconds"] = new JsonArray(10, 30, 60) },
        ["updateOnRestart"] = false,
    };

    /// <summary>The settings in use (the defaults when the file is missing or can't be used, with why) and the state.</summary>
    public static JsonObject Get(string dir, RestartSupport support)
    {
        var (config, error) = ReadConfig(dir);
        JsonObject? state = null;
        var fresh = false;
        try
        {
            var p = Path.Combine(dir, RestartSupport.StateFile);
            if (File.Exists(p))
            {
                var text = File.ReadAllText(p);
                state = JsonNode.Parse(text) as JsonObject;
                if (state is not null && state["via"] is JsonValue v && v.TryGetValue<string>(out var via) && state["runId"] is JsonValue r && r.TryGetValue<string>(out var run))
                    fresh = RestartSupport.HeartbeatFresh(text, via, run, DateTimeOffset.UtcNow);
            }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or System.Text.Json.JsonException)
        {
            state = null;
        }
        return new JsonObject { ["config"] = config, ["configError"] = error, ["state"] = state, ["fresh"] = fresh, ["restart"] = support.ToJson() };
    }

    public static (JsonObject Config, string? Error) ReadConfig(string dir)
    {
        var p = Path.Combine(dir, ConfigFile);
        try
        {
            if (!File.Exists(p)) return (Defaults(), null);
            if (JsonNode.Parse(File.ReadAllText(p)) is not JsonObject o) return (Defaults(), $"{ConfigFile} is not a JSON object; using the defaults");
            var merged = Merge(Defaults(), o, strict: false);
            return Problems(merged) is { } why ? (Defaults(), $"{ConfigFile}: {why}; using the defaults") : (merged, null);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or System.Text.Json.JsonException or AdminError)
        {
            return (Defaults(), $"{ConfigFile}: {e.Message}; using the defaults");
        }
    }

    /// <summary>Applies a change (only the known keys; anything else, a path or a program above all, is refused) to the
    /// settings in use and writes the file; the settings now.</summary>
    public static JsonObject Set(string dir, JsonObject req)
    {
        var change = new JsonObject();
        foreach (var (k, v) in req)
        {
            if (k is "by" or "op" or "id" or "source" or "level") continue;  // the request's own fields
            change[k] = v?.DeepClone();
        }
        var (current, _) = ReadConfig(dir);
        var next = Merge(current, change, strict: true);
        if (Problems(next) is { } why) throw new AdminError(why);
        Directory.CreateDirectory(dir);
        Bridge.WriteAtomic(Path.Combine(dir, ConfigFile), next.ToJsonString(new System.Text.Json.JsonSerializerOptions { WriteIndented = true }));
        return next;
    }

    private static JsonObject Merge(JsonObject into, JsonObject change, bool strict)
    {
        var o = (JsonObject)into.DeepClone();
        foreach (var (k, v) in change)
        {
            switch (k)
            {
                case "format":
                    if (strict) throw new AdminError("format is not a setting");
                    o["format"] = v?.DeepClone();
                    break;
                case "updateOnRestart":
                    o[k] = Bool(v, k);
                    break;
                case "crashRestart":
                {
                    if (v is not JsonObject c) throw new AdminError("crashRestart must be an object");
                    var cr = (JsonObject)o["crashRestart"]!;
                    foreach (var (ck, cv) in c)
                    {
                        switch (ck)
                        {
                            case "enabled": cr[ck] = Bool(cv, $"crashRestart.{ck}"); break;
                            case "limit": cr[ck] = Int(cv, $"crashRestart.{ck}"); break;
                            case "windowMinutes": cr[ck] = Int(cv, $"crashRestart.{ck}"); break;
                            case "backoffSeconds":
                                if (cv is not JsonArray a) throw new AdminError("crashRestart.backoffSeconds must be a list of seconds");
                                cr[ck] = new JsonArray([.. a.Select((x, i) => (JsonNode)Int(x, $"crashRestart.backoffSeconds[{i}]"))]);
                                break;
                            default:
                                if (strict) throw new AdminError($"crashRestart.{ck} is not a setting");
                                break;
                        }
                    }
                    break;
                }
                default:
                    if (strict)
                        throw new AdminError($"{k} is not a setting of supervisor.json (it never names a program or a path: set SteamCMD in the launcher or kilnctl's instance file)");
                    break;
            }
        }
        return o;
    }

    private static string? Problems(JsonObject o)
    {
        var bad = new List<string>();
        if (o["format"] is not JsonValue f || !f.TryGetValue<int>(out var fv) || fv != 1) bad.Add("format must be 1");
        var c = (JsonObject)o["crashRestart"]!;
        var limit = c["limit"]!.GetValue<int>();
        var window = c["windowMinutes"]!.GetValue<int>();
        var backoff = ((JsonArray)c["backoffSeconds"]!).Select(x => x!.GetValue<int>()).ToList();
        if (limit is < 1 or > LimitMax) bad.Add($"crashRestart.limit: 1 to {LimitMax}");
        if (window is < 1 or > WindowMax) bad.Add($"crashRestart.windowMinutes: 1 to {WindowMax}");
        if (backoff.Count is < 1 or > BackoffSteps || backoff.Any(b => b is < 0 or > BackoffMax))
            bad.Add($"crashRestart.backoffSeconds: 1 to {BackoffSteps} waits of 0 to {BackoffMax} s");
        return bad.Count == 0 ? null : string.Join("; ", bad);
    }

    private static bool Bool(JsonNode? v, string key) =>
        v is JsonValue j && j.TryGetValue<bool>(out var b) ? b : throw new AdminError($"{key} must be true or false");

    private static int Int(JsonNode? v, string key)
    {
        if (v is JsonValue j)
        {
            if (j.TryGetValue<int>(out var i)) return i;
            if (j.TryGetValue<double>(out var d) && d == Math.Floor(d) && d is >= int.MinValue and <= int.MaxValue) return (int)d;
        }
        throw new AdminError($"{key} must be a whole number");
    }
}
