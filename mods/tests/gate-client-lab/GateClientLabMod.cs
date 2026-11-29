// SPDX-License-Identifier: MIT
// G15's lab probe (a server mod): what a server can and cannot do with the Gate's client-owned kinds.
//  - localCamera (registered here by kiln.camera, client-owned): a server mod's apply is refused gate:client_owned;
//  - localScreen / localAudio / localRender / localUi / localPlayer (their services do not run on a dedicated server;
//    kiln.client names them there, review of G15): refused gate:client_owned like localCamera;
//  - a view of a client-owned kind reads here (the server process's own camera core: no lease of any client);
//  - playerCamera (server-owned, keyed by the player): Kiln.Gate's mode for the command's player, and the old
//    Kiln.Camera.SetMode, both recorded per (action, mod) in kiln.gate.actions' records;
//  - playerMarkers (server-owned, keyed by the player): a compass marker sent to the command's player with Kiln.Markers,
//    then suppressed and taken back through Kiln.Gate (suppress and unsend);
// 'g15 probe' logs one line per check ("gate-client-lab: PASS ..." / "FAIL ...") and the records (the lab reads kiln.log).
using System.Text;
using Kiln;

namespace GateClientLab;

public sealed class GateClientLabMod : Mod
{
    public override void OnLoad() => Log.Info("gate-client-lab: loaded ('g15 probe')");

    [Command("g15 probe", Description = "probes the Gate's client-owned kinds from the server")]
    private async Task Probe(CommandContext c)
    {
        var sb = new StringBuilder();
        void Line(bool ok, string what)
        {
            var l = (ok ? "PASS " : "FAIL ") + what;
            sb.AppendLine(l);
            Log.Info("gate-client-lab: " + l);
        }
        async Task<GateResult> Of(GateTicket t) => await t.Result.WaitAsync(TimeSpan.FromSeconds(10));
        static bool ClientOwned(GateResult r) => r.Outcome == GateOutcome.Refused && r.Reason.StartsWith("gate:client_owned", StringComparison.Ordinal);

        // the old API first, on the tick thread the command runs on (Kiln.Camera.SetMode is tick-thread only)
        if (c.Source.IsPlayer)
        {
            try
            {
                var old = Camera.SetMode(c.Source.Player, CameraMode.PlayerCameraSpawning, TimeSpan.FromMilliseconds(1500));
                Line(true, $"server: the old Kiln.Camera.SetMode for e:{c.Source.Player.Value} was taken ({(old.IsCompleted ? old.Result.ToString() : "decided at the next Pre")})");
            }
            catch (Exception e)
            {
                Line(true, $"server: the old Kiln.Camera.SetMode for e:{c.Source.Player.Value} answered {e.GetType().Name}: {e.Message}");
            }
        }

        // a marker for the Gate's suppress below, sent on the tick thread too (Kiln.Markers' Send is tick-thread only)
        MarkerResult? sent = null;
        if (c.Source.IsPlayer)
        {
            try { sent = Markers.Send(c.Source.Player, new MarkerSpec("g15-camp", new WorldPosition(100, 60, 100), "camp", MarkerIcon.None, MarkerSurface.Compass)); }
            catch (Exception e) { Line(false, $"server: Kiln.Markers.Send threw {e.GetType().Name}: {e.Message}"); }
        }

        var cam = await Of(Gate.Act(LocalCamera.Apply(GateKey.World, durationMs: 1000, fov: 40)));
        Line(cam.Outcome == GateOutcome.Refused && cam.Reason.StartsWith("gate:client_owned", StringComparison.Ordinal),
             $"server: localCamera.apply refused as client-owned ({cam.Outcome}: {cam.Reason})");
        var screen = await Of(Gate.Act(LocalScreen.Play(GateKey.World, exposure: -1)));
        Line(ClientOwned(screen), $"server: localScreen.play refused as client-owned ({screen.Outcome}: {screen.Reason})");
        var audio = await Of(Gate.Act(LocalAudio.Play(GateKey.World, "00112233-4455-6677-8899-aabbccddeeff")));
        Line(ClientOwned(audio), $"server: localAudio.play refused as client-owned ({audio.Outcome}: {audio.Reason})");
        foreach (var (reg, act) in new[] { ("localRender", "clearOutlines"), ("localUi", "closeDetails"), ("localPlayer", "build") })
        {
            var r = await Of(Gate.Act(GateActions.Of(reg, GateKey.World, act)));
            Line(ClientOwned(r), $"server: {reg}.{act} refused as client-owned ({r.Outcome}: {r.Reason})");
        }
        string leases;
        try { leases = Gate.Read(LocalCamera.Leases, GateKey.World).ToString(); }
        catch (Exception e) { leases = e.GetType().Name + ": " + e.Message; }
        Line(true, $"server: localCamera.leases reads here as {leases} (the server process's own camera core)");

        if (c.Source.IsPlayer)
        {
            var key = GateKey.Of(c.Source.Player);
            var mode = await Of(Gate.Act(PlayerCamera.Mode(key, camera: 2, durationMs: 1500)));
            Line(mode.Outcome is GateOutcome.Applied or GateOutcome.Refused,
                 $"server: playerCamera[{key}].mode through the Gate: {mode.Outcome} {mode.Reason}");
            Line(sent is { Committed: true }, $"server: a compass marker for {key} stored by Kiln.Markers ({sent})");
            var sup = await Of(Gate.Act(PlayerMarkers.Suppress(key, "g15-camp")));
            Line(sup.Outcome == GateOutcome.Applied, $"server: playerMarkers[{key}].suppress through the Gate: {sup.Outcome} {sup.Reason}");
            var uns = await Of(Gate.Act(PlayerMarkers.Unsend(key, "g15-camp")));
            Line(uns.Outcome == GateOutcome.Applied, $"server: playerMarkers[{key}].unsend through the Gate: {uns.Outcome} {uns.Reason}");
        }
        await Task.Delay(500);
        var rec = GateActions.Records();
        // a write refused before any binder (the side, the mapping) is in the Gate's report (refusals[]), not the actions' records
        var report = Gate.Report().Json;
        Line(report.Contains("gate:client_owned", StringComparison.Ordinal) && report.Contains("gate-client-lab", StringComparison.Ordinal),
             "server: the Gate's report counts the refused client-owned call under this mod (refusals)");
        if (c.Source.IsPlayer)
            Line(rec.Contains("\"action\":\"playerCamera.mode\"", StringComparison.Ordinal), "server: ... and the player's camera mode calls");
        Log.Info("gate-client-lab: records " + rec);
        Log.Info("gate-client-lab: done");
    }
}
