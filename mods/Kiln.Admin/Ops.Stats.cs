// SPDX-License-Identifier: MIT
// (0.2.0-dev.31.33, lane B6; AlphaNovaLight and Felup asked for the admin deck-out) server_stats: one answer for the
// overview cards of a web panel: how long the server has been up, which Kiln and mod API run, the game's build, players
// and slots, entities in the world, the world file and when it was last saved. Read-only. The frame and tick times, CPU,
// memory and GC are the metrics topic's (Metrics.cs), not repeated here.
using System.Diagnostics;
using System.Globalization;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace Kiln.Admin;

internal static partial class Ops
{
    /// <summary>The enshrouded dedicated server's Steam app id (its appmanifest holds the build id the server runs).</summary>
    internal const string ServerAppId = "2278520";

    /// <summary>What server_stats reads, each part optional: a part the server cannot read is null in the answer and the
    /// rest still comes (a test hands them in without a game).</summary>
    internal sealed record StatsSources(
        DateTimeOffset Now,
        DateTimeOffset? StartedAt,
        string KilnVersion,
        string ApiVersion,
        string? GameBuild,
        int? Slots,
        int Players,
        int? Entities,
        long? SaveBytes,
        string? WorldFile,
        DateTimeOffset? LastSaved,
        double? AutosaveSeconds,
        string? SaveState);

    /// <summary>The op's answer: <c>{startedAt (ISO 8601, UTC) | null, uptimeSeconds, kilnVersion, apiVersion, gameBuild |
    /// null, slots | null, players, entities | null, saveBytes | null, worldFile (the file's name) | null, lastSaved (ISO
    /// 8601) | null, autosaveSeconds | null, saveState | null}</c>.</summary>
    internal static JsonObject ServerStatsJson(StatsSources s)
    {
        var up = s.StartedAt is { } at ? Math.Max(0, (s.Now - at).TotalSeconds) : 0;
        return new JsonObject
        {
            ["startedAt"] = s.StartedAt?.ToUniversalTime().ToString("O", CultureInfo.InvariantCulture),
            ["uptimeSeconds"] = Math.Round(up, 1),
            ["kilnVersion"] = s.KilnVersion,
            ["apiVersion"] = s.ApiVersion,
            ["gameBuild"] = s.GameBuild,
            ["slots"] = s.Slots,
            ["players"] = s.Players,
            ["entities"] = s.Entities,
            ["saveBytes"] = s.SaveBytes,
            ["worldFile"] = s.WorldFile,
            ["lastSaved"] = s.LastSaved?.ToUniversalTime().ToString("O", CultureInfo.InvariantCulture),
            ["autosaveSeconds"] = s.AutosaveSeconds is { } a ? Math.Round(a, 1) : null,
            ["saveState"] = s.SaveState,
        };
    }

    /// <summary>Registers server_stats. A part whose service is not on this server stays null; a part that throws is
    /// logged once and stays null (an admin page never fails because the game would not tell its build).</summary>
    internal static void RegisterStatsSafe(Bridge bridge, Logger log)
    {
        var warned = new HashSet<string>();
        T? Try<T>(string what, Func<T?> read)
        {
            try
            {
                return read();
            }
            catch (Exception e)
            {
                if (warned.Add(what)) log.Warn($"server_stats: {what}: {e.Message} (left out of the answer)");
                return default;
            }
        }
        bridge.Register("server_stats", _ =>
        {
            var save = Try("save", () => Saves.Available ? Saves.Status : null);
            var worldFile = Try("world file", () => Saves.Available ? Saves.WorldFile : null);
            return ServerStatsJson(new StatsSources(
                Now: DateTimeOffset.UtcNow,
                StartedAt: Try<DateTimeOffset?>("start time", ProcessStart),
                KilnVersion: Game.KilnVersion,
                ApiVersion: Mods.RuntimeApiVersion,
                GameBuild: Try("game build", () => GameBuildOf(ServerRoot())),
                Slots: Try("slots", () => SlotsOf(ServerRoot())) ?? (Players.Available ? Try<int?>("slots", () => Players.Diagnostics.Status?.Slots) : null),
                Players: Players.Available ? Players.All.Count(p => p.InGame) : 0,
                Entities: World.Available ? Try<int?>("entities", () => World.EntityCount) : null,
                SaveBytes: Try("save size", () => worldFile is { Length: > 0 } f && File.Exists(f) ? new FileInfo(f).Length : (long?)null),
                WorldFile: worldFile is { Length: > 0 } wf ? Path.GetFileName(wf) : null,
                LastSaved: save?.LastSaved,
                AutosaveSeconds: save?.AutosaveInterval?.TotalSeconds,
                SaveState: save?.State));
        });
    }

    /// <summary>The server's folder: kiln/data/kiln-admin is three levels below it (as native_status reads kiln/state).</summary>
    private static string ServerRoot() => Path.GetFullPath(Path.Combine(DataDirectory, "..", "..", ".."));

    private static DateTimeOffset? ProcessStart()
    {
        using var p = Process.GetCurrentProcess();
        return new DateTimeOffset(p.StartTime.ToUniversalTime(), TimeSpan.Zero);
    }

    // ---------------------------------------------------------------------------------------------- game build, slots

    [GeneratedRegex("\"buildid\"\\s+\"(\\d{1,12})\"", RegexOptions.IgnoreCase)]
    private static partial Regex BuildIdRe();

    /// <summary>The Steam build id in an appmanifest's text, or null.</summary>
    internal static string? BuildIdIn(string manifestText) => BuildIdRe().Match(manifestText) is { Success: true } m ? m.Groups[1].Value : null;

    /// <summary>The Steam build id the server runs: its appmanifest sits in steamapps/ beside common/ (a Steam install) or
    /// inside the install folder (steamcmd's force_install_dir). Null when neither is there (a repack, a container).</summary>
    internal static string? GameBuildOf(string serverRoot)
    {
        string[] candidates =
        [
            Path.Combine(serverRoot, "..", "..", $"appmanifest_{ServerAppId}.acf"),
            Path.Combine(serverRoot, "steamapps", $"appmanifest_{ServerAppId}.acf"),
        ];
        foreach (var c in candidates)
        {
            var path = Path.GetFullPath(c);
            if (!File.Exists(path)) continue;
            if (new FileInfo(path).Length > 64 * 1024) continue;  // a manifest is a few hundred bytes
            if (BuildIdIn(File.ReadAllText(path)) is { } id) return id;
        }
        return null;
    }

    /// <summary>The server's configured player slots (enshrouded_server.json "slotCount"), or null.</summary>
    internal static int? SlotsOf(string serverRoot)
    {
        var cfg = Path.Combine(serverRoot, "enshrouded_server.json");
        if (!File.Exists(cfg) || new FileInfo(cfg).Length > 1 << 20) return null;
        return JsonNode.Parse(File.ReadAllText(cfg))?["slotCount"] is JsonValue v && v.TryGetValue<int>(out var n) && n is > 0 and <= 1024 ? n : null;
    }
}
