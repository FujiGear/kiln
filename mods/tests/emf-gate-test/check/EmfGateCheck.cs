// SPDX-License-Identifier: MIT
// G5b's lab check (dev.32 round 3, the Gate): what kiln.gate shows of an old EMF package, emf_gate_probe
// (mods/tests/emf-gate-test/probe), across three server starts. The lab script removes the probe's folder before start 3
// (emf_gate_idle, an idle copy, stays installed so kiln-emf hosts a package and can say the other one is gone).
//  1. the probe set enemyDamageFactor 8 (outside the game's 2.5, no EMF_WS_PERSIST) and enemyHealthFactor 1.5, and wrote a
//     component in place: kiln.gate's report names emf:emf_gate_probe on the settings and on a raw entry (the diff), lists
//     kiln-emf's packages under loaders[], kiln.settings keeps the package's widened bound ("emf" in settings-bounds.json);
//     then Settings.Save() keeps the values in the configuration file;
//  2. after the restart: enemyDamageFactor is still 8, not clamped to 2.5 (kiln-emf submitted kiln-emf.emf_gate_probe's layer,
//     registry.json names it);
//  3. without the package: its enemyHealthFactor is put back (kiln.gate's removed[] row for emf:emf_gate_probe), and
//     enemyDamageFactor is the game's again (the bound left with the package).
// Prints "PASS <name>: ..." / "FAIL <name>: ..." and a SUMMARY line.
using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Nodes;
using Kiln;

namespace EmfGateCheck;

public sealed class EmfGateCheckMod : Mod
{
    private const string Id = "emf-gate-check", Pkg = "emf:emf_gate_probe";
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
    private string Game => Path.GetFullPath(Path.Combine(Kiln, ".."));
    private string Marker => Path.Combine(Context.DataDirectory, "start.json");
    private bool ProbeInstalled => Directory.Exists(Path.Combine(Game, "emf", "mods", "emf_gate_probe"));

    private async Task Ticks(int n) { for (var i = 0; i < n && !_stop.IsCancellationRequested; i++) await Context.Scheduler.NextTick(); }

    private async Task RunAsync()
    {
        try
        {
            var wait = Stopwatch.StartNew();
            while (!Settings.Ready && wait.Elapsed < TimeSpan.FromSeconds(90) && !_stop.IsCancellationRequested) await Context.Scheduler.NextTick();
            Check(Settings.Ready, "ready", $"live settings after {wait.ElapsedMilliseconds} ms");
            if (!Settings.Ready) return;
            var start = File.Exists(Marker) ? JsonNode.Parse(File.ReadAllText(Marker))!["start"]!.GetValue<int>() + 1 : 1;
            Directory.CreateDirectory(Context.DataDirectory);
            File.WriteAllText(Marker, JsonSerializer.Serialize(new { start }));
            Log.Info($"{Id}: start {start}, probe installed: {ProbeInstalled}");
            if (start == 1) await First();
            else if (start == 2) await Second();
            else await Third();
        }
        catch (Exception e) { Check(false, "crash", e.ToString()); }
        finally { Log.Info($"SUMMARY {Id}: {_pass} PASS, {_fail} FAIL"); }
    }

    private static double Value(string name) => Convert.ToDouble(Settings.Get(name));
    private static string Report() => Gate.Report().Json;

    // ---- start 1 ----
    private async Task First()
    {
        var before = Value("enemyHealthFactor");
        File.WriteAllText(Path.Combine(Context.DataDirectory, "before.json"), JsonSerializer.Serialize(new { enemyHealthFactor = before }));
        // the probe writes ~10 s after the world steps; wait for the Gate to name it (at most 60 s)
        string r = "";
        var wait = Stopwatch.StartNew();
        while (wait.Elapsed < TimeSpan.FromSeconds(60) && !_stop.IsCancellationRequested)
        {
            await Ticks(25);
            r = Report();
            if (r.Contains("emf get_component") && r.Contains(Pkg) && Math.Abs(Value("enemyDamageFactor") - 8) < 1e-6) break;
        }
        var doc = JsonNode.Parse(r)!;
        var raw = doc["raw"]?.AsArray().Where(x => (string?)x?["who"] == Pkg).ToList() ?? new();
        Check(raw.Any(x => ((string?)x?["source"] ?? "").StartsWith("emf get_component CurrentTransform")), "raw.diff",
            $"the in-place component write is a raw entry of {Pkg}: {string.Join("; ", raw.Select(x => x!.ToJsonString()))}");
        var settings = (doc["instance"]?.AsArray() ?? new JsonArray())
            .Where(x => ((string?)x?["field"] ?? "").StartsWith("settings.") && x!.ToJsonString().Contains(Pkg)).Select(x => (string)x!["field"]!).ToList();
        Check(settings.Contains("settings.enemyDamageFactor") && settings.Contains("settings.enemyHealthFactor"), "settings.owner",
            $"worldState's settings rows name {Pkg}: {string.Join(", ", settings)}");
        var emf = doc["loaders"]?.AsArray().FirstOrDefault(x => (string?)x?["loader"] == "emf");
        Check(emf is not null && (string?)emf["how"] == "hosted" && emf["packages"]!.AsArray().Select(p => (string)p!).Contains(Pkg) &&
                  emf["packages"]!.AsArray().Select(p => (string)p!).Contains("emf:emf_gate_idle"),
            "loaders", $"kiln.gate's loaders[] lists kiln-emf's packages: {emf?.ToJsonString() ?? "(none)"}");
        Check(Math.Abs(Value("enemyDamageFactor") - 8) < 1e-6 && Math.Abs(Value("enemyHealthFactor") - 1.5) < 1e-6, "values",
            $"enemyDamageFactor {Value("enemyDamageFactor")}, enemyHealthFactor {Value("enemyHealthFactor")} (was {before})");
        var store = Path.Combine(Kiln, "state", "settings-bounds.json");
        var widened = File.Exists(store) ? JsonNode.Parse(File.ReadAllText(store))?["emf"]?["emf_gate_probe"]?["enemyDamageFactor.max"] : null;
        Check(widened is not null && Math.Abs(widened.GetValue<double>() - 8) < 1e-6, "store.emf",
            $"settings-bounds.json emf.emf_gate_probe enemyDamageFactor.max = {widened?.ToJsonString() ?? "(none)"} (the beta 2 limit: none)");
        var msg = Settings.Save();
        Log.Info($"{Id}: Settings.Save(): {msg}; restart check armed");
    }

    // ---- start 2 ----
    private async Task Second()
    {
        await Ticks(50);
        var v = Value("enemyDamageFactor");
        Check(Math.Abs(v - 8) < 1e-6, "kept.unclamped", $"enemyDamageFactor {v} after Settings.Save and the restart (8 expected; the game's bound is 2.5)");
        var reg = Path.Combine(Kiln, "state", "registry.json");
        var row = File.Exists(reg)
            ? JsonNode.Parse(File.ReadAllText(reg))?["fields"]?.AsArray().FirstOrDefault(f => (string?)f?["registry"] == "difficulty" &&
                                                                                          (string?)f?["field"] == "enemyDamageFactor.max")
            : null;
        Check(row is not null && row.ToJsonString().Contains("kiln-emf.emf_gate_probe"), "layer",
            $"registry.json difficulty enemyDamageFactor.max: {row?.ToJsonString() ?? "(none)"}");
    }

    // ---- start 3: without the package ----
    private async Task Third()
    {
        Check(!ProbeInstalled, "removed", "emf/mods/emf_gate_probe is not installed at this start");
        var before = JsonNode.Parse(File.ReadAllText(Path.Combine(Context.DataDirectory, "before.json")))!["enemyHealthFactor"]!.GetValue<double>();
        string r = "";
        var wait = Stopwatch.StartNew();
        while (wait.Elapsed < TimeSpan.FromSeconds(60) && !_stop.IsCancellationRequested)
        {
            await Ticks(25);
            r = Report();
            if (r.Contains("\"removed\"") && r.Contains(Pkg) && Math.Abs(Value("enemyHealthFactor") - before) < 1e-6) break;
        }
        var removed = JsonNode.Parse(r)?["removed"]?.AsArray().Where(x => (string?)x?["mod"] == Pkg).Select(x => x!.ToJsonString()).ToList() ?? new();
        Check(removed.Any(x => x.Contains("settings.enemyHealthFactor") && x.Contains("reverted")), "removed.reverted",
            $"kiln.gate removed {Pkg}'s value: {string.Join("; ", removed)}");
        var h = Value("enemyHealthFactor");
        Check(Math.Abs(h - before) < 1e-6, "removed.value", $"enemyHealthFactor {h} (the world's own {before} back; the package set 1.5)");
        var d = Value("enemyDamageFactor");
        Check(d <= 2.5 + 1e-6, "removed.bound", $"enemyDamageFactor {d}: the game's range again (the package's widened bound left with it)");
    }
}
