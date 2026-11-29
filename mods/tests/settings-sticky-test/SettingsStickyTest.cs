// SPDX-License-Identifier: MIT
// kiln.settings lab test (dev.32, owner 2026-11-27: "no limits for mods, allow them to break things"). Two server starts:
//  1. sets enemyDamageFactor 8 (the game's own range ends at 2.5) and saves: no refusal, Min/Max still the game's range, the value
//     flagged OutsideGameRange, Kiln's widened bound for this mod in kiln/state/settings-bounds.json; arms the restart check.
//  2. after the restart: the game kept 8 (Kiln.Host submitted this mod's layer, difficulty.enemyDamageFactor.max >= 8, at the
//     stage), registry.json names it; the control enemyHealthFactor (8 written into enshrouded_server.json by the lab script,
//     no mod set it) was taken back to the game's bound; then everything is restored and the widening drops with the value.
// Prints "PASS <name>: ..." / "FAIL <name>: ..." and a SUMMARY line.
using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Nodes;
using Kiln;

namespace SettingsStickyTest;

public sealed class SettingsStickyTestMod : Mod
{
    private const string Id = "settings-sticky-test";
    private int _pass, _fail;
    private readonly CancellationTokenSource _stop = new();

    public override void OnLoad() => _ = RunAsync();
    public override void OnUnload() => _stop.Cancel();

    private void Check(bool ok, string name, string detail)
    {
        if (ok) { _pass++; Log.Info($"PASS {name}: {detail}"); }
        else { _fail++; Log.Error($"FAIL {name}: {detail}"); }
    }

    private string Kiln => Path.GetFullPath(Path.Combine(Context.DataDirectory, "..", ".."));
    private string Store => Path.Combine(Kiln, "state", "settings-bounds.json");
    private string Report => Path.Combine(Kiln, "state", "registry.json");
    private string Marker => Path.Combine(Context.DataDirectory, "restart-check.json");

    private async Task RunAsync()
    {
        try
        {
            var wait = Stopwatch.StartNew();
            while (!Settings.Ready && wait.Elapsed < TimeSpan.FromSeconds(60) && !_stop.IsCancellationRequested) await Context.Scheduler.NextTick();
            Check(Settings.Ready, "ready", $"live settings after {wait.ElapsedMilliseconds} ms");
            if (!Settings.Ready) return;
            for (var i = 0; i < 3; i++) await Context.Scheduler.NextTick();
            if (File.Exists(Marker)) After();
            else Before();
        }
        catch (Exception e) { Check(false, "crash", e.ToString()); }
        finally { Log.Info($"SUMMARY {Id}: {_pass} PASS, {_fail} FAIL"); }
    }

    private JsonNode? StoreEntry()
    {
        try { return File.Exists(Store) ? JsonNode.Parse(File.ReadAllText(Store))?["mods"]?[Id]?["enemyDamageFactor.max"] : null; }
        catch (Exception e) when (e is IOException or JsonException) { return null; }
    }

    // ---- start 1 ----
    private void Before()
    {
        var path = Settings.Status.ConfigPath;
        var original = File.ReadAllBytes(path);
        var info = Settings.Info("enemyDamageFactor");
        Check(Math.Abs(info.Max - 2.5) < 1e-6 && Math.Abs(info.Min - 0.25) < 1e-6, "range.game",
            $"Min/Max report the game's own range {info.Min} to {info.Max} (the server readme says 0.25 to 5)");
        var ok = Settings.TrySet("enemyDamageFactor", 8.0, out var change, out var error);
        Check(ok && Math.Abs((double)Settings.Get("enemyDamageFactor") - 8) < 1e-6, "set.outside", ok ? $"{change!.Before} -> {change.After}: not refused" : error);
        var now = Settings.Info("enemyDamageFactor");
        Check(now.OutsideGameRange && Math.Abs(now.Max - 2.5) < 1e-6, "flag.outside",
            $"OutsideGameRange {now.OutsideGameRange}, Max still {now.Max}");
        var entry = StoreEntry();
        Check(entry is not null && Math.Abs(entry.GetValue<double>() - 8) < 1e-6, "store.widened",
            $"kiln/state/settings-bounds.json: {Id} enemyDamageFactor.max = {entry?.ToJsonString() ?? "(none)"}");
        var msg = Settings.Save();
        Directory.CreateDirectory(Context.DataDirectory);
        File.WriteAllText(Marker, JsonSerializer.Serialize(new Dictionary<string, object>
        {
            ["original"] = System.Convert.ToBase64String(original), ["before"] = (double)info.Value,
        }));
        Log.Info($"{Id}: restart check armed ({msg}); restart the server to finish it");
    }

    // ---- start 2 ----
    private void After()
    {
        using var doc = JsonDocument.Parse(File.ReadAllText(Marker));
        var dmg = Settings.Info("enemyDamageFactor");
        Check(Math.Abs((double)dmg.Value - 8) < 1e-6, "restart.kept", $"after the restart enemyDamageFactor is {dmg.Value} (set 8, the game's own bound is {dmg.Max})");
        Check(dmg.OutsideGameRange && Math.Abs(dmg.Max - 2.5) < 1e-6, "restart.flag", $"OutsideGameRange {dmg.OutsideGameRange}, Max {dmg.Max} (the game's own)");
        var health = Settings.Info("enemyHealthFactor");
        Check(Math.Abs((double)health.Value - 8) > 1e-6 && (double)health.Value <= health.Max + 1e-6, "restart.control",
            $"control: enemyHealthFactor 8 in enshrouded_server.json, no mod set it: the game started with {health.Value} (its bound {health.Max})");
        string row = "(none)";
        var named = false;
        try
        {
            var report = JsonNode.Parse(File.ReadAllText(Report))!;
            foreach (var f in report["fields"]!.AsArray())
                if (f?["registry"]?.GetValue<string>() == "difficulty" && f["field"]?.GetValue<string>() == "enemyDamageFactor.max")
                {
                    row = f.ToJsonString();
                    named = f["writers"]!.AsArray().Any(w => w?["mod"]?.GetValue<string>() == Id && w["source"]?.GetValue<string>() == "kiln.settings") &&
                            Math.Abs(f["result"]!.GetValue<double>() - 8) < 1e-6;
                }
        }
        catch (Exception e) when (e is IOException or JsonException or InvalidOperationException) { row = e.Message; }
        Check(named, "registry.json", $"the widened bound with {Id} as its writer: {(row.Length > 600 ? row[..600] : row)}");
        // restore: the file byte for byte, the value back inside the range (its widening goes with it)
        var path = Settings.Status.ConfigPath;
        File.WriteAllBytes(path, System.Convert.FromBase64String(doc.RootElement.GetProperty("original").GetString()!));
        try { File.Delete(path + ".kiln-backup"); } catch (IOException) { }
        Settings.Set("enemyDamageFactor", doc.RootElement.GetProperty("before").GetDouble());
        Check(StoreEntry() is null, "store.dropped", "back inside the game's range: the widening left kiln/state/settings-bounds.json");
        File.Delete(Marker);
        Log.Info($"{Id}: restart check done; enshrouded_server.json restored");
    }
}
