// SPDX-License-Identifier: MIT
// Lane G9's lab probe (dev.32 round 3): worldState through the Gate on a dedicated lab server, two server starts.
//  Start 1 (after the lab script wrote data/worldstate-lab/go.json, with a joined bot player's position):
//   - timeOfDay written through the Gate (13:00): applied, read back through the Gate and through Time.State;
//   - Time.Set (the old API) at once: the Gate's journal of timeOfDay names this mod;
//   - timeScale pinned at 0: the clock stands still; Time.SetSpeed(5) of the old API lies beneath the pin; the pin goes:
//     the old hold beneath it comes back;
//   - weather.layer0 written through the Gate: PENDING, applied in the server's next weather update, Time.Weather shows it;
//   - settings.enemyDamageFactor written through the Gate (3), then Settings.Save() (31.31's save into enshrouded_server.json);
//     settings.playerStaminaFactor pinned at 1.7 after the save (only the Gate's save keeps it);
//   - spawn: a Gate action at the bot's position, its receipt names the entity, the action records name this mod.
//  Start 2: enemyDamageFactor came back 3 (the saved config), playerStaminaFactor 1.7 (the Gate's saved hold re-armed); then
//  enshrouded_server.json is restored and the hold released.
// Prints "PASS <name>: ..." / "FAIL <name>: ..." and a SUMMARY line.
using System.Diagnostics;
using System.Numerics;
using System.Text.Json;
using Kiln;

namespace WorldStateLab;

public sealed class WorldStateLabMod : Mod
{
    private const string Id = "worldstate-lab";
    private int _pass, _fail;
    private readonly CancellationTokenSource _stop = new();
    private static readonly GateKey W = GateKey.World;

    public override void OnLoad()
    {
        Log.Info($"{Id}: loaded");
        _ = RunAsync();
    }

    public override void OnUnload() => _stop.Cancel();

    private void Check(bool ok, string name, string detail)
    {
        if (ok) { _pass++; Log.Info($"PASS {name}: {detail}"); }
        else { _fail++; Log.Error($"FAIL {name}: {detail}"); }
    }

    private string Go => Path.Combine(Context.DataDirectory, "go.json");
    private string Marker => Path.Combine(Context.DataDirectory, "restart-check.json");

    private async Task Ticks(int n)
    {
        for (var i = 0; i < n && !_stop.IsCancellationRequested; i++) await Context.Scheduler.NextTick();
    }

    private async Task<GateResult> Done(GateTicket t, int maxTicks = 600)
    {
        if (!t.Ok) return new GateResult(GateOutcome.Refused, 0, 0, default, default, t.Reason ?? "refused at once");
        var task = t.Result;
        for (var i = 0; i < maxTicks && !task.IsCompleted; i++) await Context.Scheduler.NextTick();
        return task.IsCompleted ? task.Result : new GateResult(GateOutcome.Pending, t.Ticket, 0, default, default, "no answer in time");
    }

    private async Task RunAsync()
    {
        try
        {
            var wait = Stopwatch.StartNew();
            while (!(Settings.Ready && Time.Ready) && wait.Elapsed < TimeSpan.FromSeconds(120) && !_stop.IsCancellationRequested)
                await Context.Scheduler.NextTick();
            Check(Settings.Ready && Time.Ready, "ready", $"settings and the clock after {wait.ElapsedMilliseconds} ms");
            if (File.Exists(Marker)) { await After(); return; }
            Log.Info($"{Id}: waiting for {Go}");
            while (!File.Exists(Go) && !_stop.IsCancellationRequested) await Context.Scheduler.NextTick();
            await Before();
        }
        catch (Exception e) { Check(false, "crash", e.ToString()); }
        finally { Log.Info($"SUMMARY {Id}: {_pass} PASS, {_fail} FAIL"); }
    }

    // ---- start 1 ----
    private async Task Before()
    {
        using var go = JsonDocument.Parse(File.ReadAllText(Go));
        if (go.RootElement.TryGetProperty("only", out var only) && only.GetString() == "hold")
        {
            await HoldOnly();
            return;
        }
        var at = new Vector3(go.RootElement.GetProperty("x").GetSingle(), go.RootElement.GetProperty("y").GetSingle(),
            go.RootElement.GetProperty("z").GetSingle());

        // the time of day through the Gate
        var r = await Done(Gate.Write(WorldState.TimeOfDay, W, 13 * 3600.0, source: "lab: 13:00"));
        var read = Gate.Read(WorldState.TimeOfDay, W);
        Check(r.Outcome == GateOutcome.Applied && Math.Abs(read - 13 * 3600) < 120 && Math.Abs(Time.State.Hours - 13) < 0.05, "tod.gate",
            $"{r.Outcome} {r.Reason}; Gate.Read {read:F0} s, Time.State {Time.State.Hours:F3} h (the game re-sends the anchor to joined players)");
        Time.Set(14);
        await Ticks(2);
        var journal = Gate.Journal(WorldState.TimeOfDay, W);
        Check(Math.Abs(Time.State.Hours - 14) < 0.05 && journal.Contains(Id), "tod.old_api_noted",
            $"Time.Set(14) at once ({Time.State.Hours:F3} h); the journal names the mod: {Cut(journal)}");

        // the clock's speed: a pin above the old hold
        var pin = Gate.Hold(WorldState.TimeScale, W, GateHoldKind.Pin, 0.0);
        await Ticks(3);
        var h0 = Time.State.Hours;
        await Ticks(90);  // ~3.6 s
        var h1 = Time.State.Hours;
        Check(pin.Ok && Time.HeldSpeed == 0 && Math.Abs(h1 - h0) < 0.002, "scale.pin",
            $"pinned: HeldSpeed {Time.HeldSpeed}, the clock {h0:F4} -> {h1:F4} h over 90 steps ({pin.Reason})");
        Time.SetSpeed(5);
        await Ticks(2);
        Check(Time.HeldSpeed == 0, "scale.old_beneath", $"Time.SetSpeed(5) under the pin: HeldSpeed {Time.HeldSpeed} (the pin above)");
        pin.Release();
        await Ticks(3);
        Check(Time.HeldSpeed == 5, "scale.released", $"the pin went: HeldSpeed {Time.HeldSpeed} (the old hold beneath it is back)");
        Time.SetSpeed(null);

        // the weather of layer 0 through the Gate
        if (Time.WeatherChoiceAvailable)
        {
            var layer = Time.Weather[0];
            var pick = layer.Choices.FirstOrDefault(c => c.Index >= 0 && c.Index != (layer.Current?.Index ?? -9));
            if (pick != null)
            {
                var w = await Done(Gate.Write(WorldState.Weather.Layer0, W, pick.Index, source: "lab: weather"));
                await Ticks(2);
                var now = Time.Weather[0].Current;
                Check(w.Outcome == GateOutcome.Applied && now?.Index == pick.Index, "weather.gate",
                    $"layer 0 -> {pick.Name} (table {pick.Index}): {w.Outcome} {w.Reason}; Time.Weather says {now?.Name} ({now?.Index})");
            }
            else Check(false, "weather.gate", "layer 0 has no other phenomenon to choose");
        }
        else Check(false, "weather.gate", "Time.WeatherChoiceAvailable is false (the server's weather has not run yet)");

        // world settings: a Gate write, saved by the old Settings.Save; a Gate hold after the save
        var s = await Done(Gate.Write(WorldState.Settings.EnemyDamageFactor, W, 3.0, source: "lab: enemy damage"));
        Check(s.Outcome == GateOutcome.Applied && Math.Abs(Convert.ToDouble(Settings.Get("enemyDamageFactor")) - 3) < 1e-6, "settings.gate",
            $"{s.Outcome} {s.Reason}; Settings.Get {Settings.Get("enemyDamageFactor")}");
        var config = Settings.Status.ConfigPath;
        var original = File.Exists(config) ? File.ReadAllBytes(config) : [];
        var msg = Settings.Save();
        Log.Info($"{Id}: {msg}");
        var stamina = Gate.Hold(WorldState.Settings.PlayerStaminaFactor, W, GateHoldKind.Pin, 1.7);
        await Ticks(3);
        Check(stamina.Ok && Math.Abs(Convert.ToDouble(Settings.Get("playerStaminaFactor")) - 1.7) < 1e-5, "settings.hold",
            $"playerStaminaFactor pinned: {Settings.Get("playerStaminaFactor")} ({stamina.Reason})");

        // a spawn action at the bot
        var t = Gate.Act(WorldState.Spawn(W, "Animal_Wildlife_Dog_05_white_AG2", at + new Vector3(3, 0.5f, 0), tag: "worldstate-lab"));
        var a = await t.ResultWithReceipt();
        var records = GateActions.Records();
        Check(a.Ok && (a.Receipt ?? "").Contains("e:") && records.Contains("\"worldState.spawn\",\"who\":\"" + Id + "\""), "spawn.action",
            $"{a.Result.Outcome} {a.Result.Reason}; receipt {a.Receipt}; records {Cut(records)}");
        var refused = await Done(Gate.Act(WorldState.Spawn(W, "No_Such_Template_G9", at)));
        Check(refused.Outcome == GateOutcome.Refused && refused.Reason.StartsWith("gate:no_key"), "spawn.refused", $"{refused.Outcome} {refused.Reason}");

        var report = Gate.Report().Json;
        Check(report.Contains("worldState") && report.Contains(Id), "report", Cut(report, 900));
        Directory.CreateDirectory(Context.DataDirectory);
        File.WriteAllText(Marker, JsonSerializer.Serialize(new Dictionary<string, object>
        {
            ["original"] = Convert.ToBase64String(original), ["config"] = config,
        }));
        Log.Info($"{Id}: restart check armed; restart the server to finish it");
    }

    // the rerun of the hold check alone (go.json {"only": "hold"}): a Gate pin of a world setting, kept by the Gate's save
    private async Task HoldOnly()
    {
        var stamina = Gate.Hold(WorldState.Settings.PlayerStaminaFactor, W, GateHoldKind.Pin, 1.7);
        await Ticks(3);
        Check(stamina.Ok && Math.Abs(Convert.ToDouble(Settings.Get("playerStaminaFactor")) - 1.7) < 1e-5, "settings.hold",
            $"playerStaminaFactor pinned: {Settings.Get("playerStaminaFactor")} ({stamina.Reason})");
        Directory.CreateDirectory(Context.DataDirectory);
        File.WriteAllText(Marker, JsonSerializer.Serialize(new Dictionary<string, object> { ["only"] = "hold" }));
        Log.Info($"{Id}: restart check armed (the hold alone); restart the server to finish it");
    }

    // ---- start 2 ----
    private async Task After()
    {
        await Ticks(30);  // the Gate's saved holds are re-armed at the world's load (G1b), the first turns run
        using var doc = JsonDocument.Parse(File.ReadAllText(Marker));
        if (doc.RootElement.TryGetProperty("only", out _))
        {
            // the Gate re-arms its saved records when the world's save is loaded (Kiln.Saves' world load), which comes after
            // the settings are ready: wait for it (at most two minutes)
            var wait = Stopwatch.StartNew();
            while (Math.Abs(Convert.ToDouble(Settings.Get("playerStaminaFactor")) - 1.7) > 1e-5 && wait.Elapsed < TimeSpan.FromSeconds(120) &&
                   !_stop.IsCancellationRequested)
                await Context.Scheduler.NextTick();
            Log.Info($"{Id}: waited {wait.ElapsedMilliseconds} ms for the world's load");
            var pinned = Convert.ToDouble(Settings.Get("playerStaminaFactor"));
            Check(Math.Abs(pinned - 1.7) < 1e-5, "restart.gate_hold",
                $"playerStaminaFactor after the restart: {pinned} (the Gate's saved pin re-armed); journal {Cut(Gate.Journal(WorldState.Settings.PlayerStaminaFactor, W))}");
            var release = Gate.Hold(WorldState.Settings.PlayerStaminaFactor, W, GateHoldKind.Pin, 1.0);
            await Ticks(3);
            release.Release(GateRemoval.Keep);
            File.Delete(Marker);
            return;
        }
        var dmg = Convert.ToDouble(Settings.Get("enemyDamageFactor"));
        Check(Math.Abs(dmg - 3) < 1e-6, "restart.saved_setting", $"enemyDamageFactor after the restart: {dmg} (written through the Gate, saved by Settings.Save)");
        var st = Convert.ToDouble(Settings.Get("playerStaminaFactor"));
        var j = Gate.Journal(WorldState.Settings.PlayerStaminaFactor, W);
        Check(Math.Abs(st - 1.7) < 1e-5, "restart.gate_hold",
            $"playerStaminaFactor after the restart: {st} (pinned through the Gate after the save: the Gate's saved hold); journal {Cut(j)}");
        // restore: the config byte for byte, the hold released, the setting back to the world's value
        var config = doc.RootElement.GetProperty("config").GetString()!;
        var original = Convert.FromBase64String(doc.RootElement.GetProperty("original").GetString()!);
        if (original.Length > 0) File.WriteAllBytes(config, original);
        try { File.Delete(config + ".kiln-backup"); } catch (IOException) { }
        var held = Gate.Hold(WorldState.Settings.PlayerStaminaFactor, W, GateHoldKind.Pin, 1.0);
        await Ticks(3);
        held.Release(GateRemoval.Keep);
        Settings.Reset("enemyDamageFactor");
        File.Delete(Marker);
        Log.Info($"{Id}: restart check done; enshrouded_server.json restored");
    }

    private static string Cut(string s, int n = 400) => s.Length > n ? s[..n] + "..." : s;
}
