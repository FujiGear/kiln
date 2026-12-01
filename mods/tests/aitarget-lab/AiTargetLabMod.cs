// SPDX-License-Identifier: MIT
// Lab only. kiln.world's ai.target binder takes DynamicAggro / SelectedTargets' layout from the build's reflection (server
// 27054986 laid DynamicAggro out anew: 0xaf0, AggroTarget 0x1a8). Inert without kiln/data/aitarget-lab/enable.
// With that control file, the command ait, typed by a lab bot (tools/labbot,
// never a game client), drives a creature's combat target through it on the running build:
//   ait run   three Vukahs next to the calling bot (sheltered meanwhile, so they fight each other): one made a player ally
//             is made to prefer each of the other two in turn (CreatureRef.PreferTarget: selected and held), then a Gate
//             write of frame[e:<ally>].ai.target, a Gate pin of it held 100 steps, and the field's journal (both writers
//             under this mod); "aitarget-lab: summary: N PASS, M FAIL" at its end.
using Kiln;

namespace AiTargetLab;

public sealed class AiTargetLabMod : Mod
{
    private const string Vukah = "Enemy_Vukah_Melee";
    private int _pass, _fail;
    private IDisposable? _cmd;
    private readonly List<EntityId> _mine = [];

    private bool Enabled => File.Exists(Path.Combine(Context.DataDirectory, "enable"));

    public override void OnLoad()
    {
        if (!Enabled) { Info("control file is absent; inert (data/aitarget-lab/enable)"); return; }
        _cmd = Commands.Register("ait", Run, CommandPermission.Admin, usage: "run", description: "aitarget-lab (lab)");
        Info($"loaded; {Row()}");
    }

    public override void OnUnload()
    {
        _cmd?.Dispose();
        Gone();
    }

    private static string Row() => $"combat.shelter: {Capabilities.Get("combat.shelter").ReasonText}";
    private void Info(string s) => Log.Info("aitarget-lab: INFO " + s);
    private void Check(bool ok, string what)
    {
        if (ok) _pass++; else _fail++;
        Log.Info($"aitarget-lab: {(ok ? "PASS" : "FAIL")} {what}");
    }

    private void Run(CommandContext c)
    {
        if (!Enabled) { c.Reply("aitarget-lab: control file is absent; inert"); return; }
        if (c.Args.FirstOrDefault() != "run") { c.Reply(Row()); return; }
        _ = Scenario(c.Source.Player);
        c.Reply("started");
    }

    private async Task Steps(int n)
    {
        for (var i = 0; i < n; i++) await Context.Scheduler.NextTick();
    }

    private void Gone()
    {
        foreach (var e in _mine) try { Spawn.Destroy(e); } catch (Exception) { }
        _mine.Clear();
    }

    private async Task<EntityId> One(WorldPosition at, double dx, double dz)
    {
        var e = await Spawn.Entity(Vukah, new WorldPosition(at.X + dx, at.Y, at.Z + dz));
        _mine.Add(e);
        return e;
    }

    private static EntityId TargetOf(EntityId e) => Creatures.Of(e).Inspect()?.Target ?? default;

    // 100 steps: how many saw `want` as e's target (and `also`), and the others as "; other: step=target ..." (the first 8,
    // with the creature's state and the wanted entity's health: a held target that dies or leaves is the game's to drop)
    private async Task<(int Held, string Seen)> Held(EntityId e, EntityId want, Func<bool> also)
    {
        var held = 0;
        var other = new List<string>();
        for (var i = 0; i < 100; i++)
        {
            await Steps(1);
            var t = TargetOf(e);
            if (t == want && also()) held++;
            else if (other.Count < 8) other.Add($"{i}={t.Value}/{Creatures.Of(e).State}/hp {Combat.GetHealth(want)?.Current ?? -1}");
        }
        return (held, other.Count == 0 ? "" : "; other: " + string.Join(" ", other));
    }

    private async Task Scenario(EntityId bot)
    {
        IDisposable? shelter = null;
        try
        {
            Info(Row());
            Check(Capabilities.Get("combat.shelter").ReasonText.Contains("aggro: true"),
                $"combat.shelter says aggro: true: kiln.world's binder can apply on this build ({Capabilities.Get("combat.shelter").ReasonText})");
            shelter = Combat.Shelter(bot);  // the Vukahs fight each other, not the bot
            var at = Players.PositionOf(bot) ?? throw new InvalidOperationException("no position for the bot");
            var a = await One(at, 0, 12);
            var b = await One(at, 2, 12);
            var cc = await One(at, -2, 12);
            var ca = Creatures.Of(a);
            ca.Faction = Faction.PlayerAlly;
            foreach (var e in new[] { a, b, cc })
            {
                Creatures.Of(e).Level = 60;
                try { Creatures.Of(e).ForceReady(); } catch (Exception x) { Info($"no forced readiness for {e}: {x.Message}"); }
            }
            await Steps(50);
            ca.Command.Attack(b, 5000);
            await Steps(60);
            Info($"ally {a} target {TargetOf(a)} (b {b}, c {cc}), state {ca.State}");

            // CreatureRef.PreferTarget: selected within 50 steps, then held 100 (the switch timer at "never")
            foreach (var want in new[] { cc, b, cc })
            {
                ca.PreferTarget(want, 30);
                var n = 0;
                while (TargetOf(a) != want && n < 50) { await Steps(1); n++; }
                var (held, seen) = await Held(a, want, () => true);
                Check(n < 50 && held == 100, $"PreferTarget: the target is {want} after {n} steps, and held for {held} of 100{seen}");
            }
            ca.ReleaseTarget();
            await Steps(30);
            Info($"PreferTarget released: target {TargetOf(a)}, state {ca.State}");

            // the Gate's frame[e:<ally>].ai.target: a once write applies, a pin holds every step
            var key = GateKey.Of(a);
            var other = TargetOf(a) == b ? cc : b;
            var w = Gate.Write(FrameState.Ai.Target, key, other);
            GateResult? r = null;
            for (var i = 0; i < 20 && r == null; i++) { await Steps(1); if (w.Result.IsCompleted) r = w.Result.Result; }
            Check(w.Ok && r != null && r.Ok && r.After.Integer == other.Value,
                $"Gate.Write(frame[e:{a.Value}].ai.target, {other}) applied ({(r == null ? w.Reason ?? "no result" : $"{r.Outcome} {r.Before} -> {r.After} {r.Reason}")})");
            var pinTo = other == b ? cc : b;
            var pin = Gate.Hold(FrameState.Ai.Target, key, GateHoldKind.Pin, pinTo);
            await Steps(5);
            var (pinned, other2) = await Held(a, pinTo, () => Gate.Read(FrameState.Ai.Target, key) == pinTo);
            Check(pin.Ok && pinned == 100, $"Gate.Hold pin of frame[e:{a.Value}].ai.target to {pinTo}: held {pinned} of 100 steps ({pin.Reason ?? "armed"}){other2}");
            pin.Dispose();
            await Steps(10);
            var j = Gate.Journal(FrameState.Ai.Target, key);
            Check(j.Contains("aitarget-lab", StringComparison.Ordinal) && j.Contains("CreatureRef.PreferTarget", StringComparison.Ordinal),
                "the field's journal names this mod and PreferTarget: " + j[..Math.Min(500, j.Length)]);
        }
        catch (Exception e) { Check(false, "threw: " + e); }
        finally
        {
            Gone();
            shelter?.Dispose();
            Log.Info($"aitarget-lab: summary: {_pass} PASS, {_fail} FAIL");
        }
    }
}
