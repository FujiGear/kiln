// SPDX-License-Identifier: MIT
// Lab only. /sht commands, typed by a lab bot (tools/labbot: bot.command("sht ...")), check Combat.Shelter on a dedicated lab
// server: a Vukah next to the bot hurts it and takes it as its target before, not while the bot is sheltered (its own
// attacks, and Combat.Damage with the Vukah as attacker, through the same applyHitToEntity hook), and does again after;
// a hit with no creature behind it still lands, so do a trap's and a prop's (HitAll, Environment), while the Vukah made
// HitOthers (an enemy's brain) still does not; a hold ends with the bot's leave.
//   sht run      the whole run for the calling bot (about 90 s); "shelter-test: summary: N PASS, M FAIL" at its end
//   sht hold     a hold for the calling bot, kept: its leave must end it ("PASS the hold ended with the leave")
//   sht status   the row and whether each player is sheltered
//   sht buffs    an enemy's buffs on the sheltered bot (ShelterBuffs.cs, about 3 min); "shelter-test: summary: ..." at its end
using Kiln;

namespace ShelterTest;

public sealed partial class ShelterTestMod : Mod
{
    private int _pass, _fail;
    private IDisposable? _cmd;
    private readonly Dictionary<uint, IDisposable> _held = [];

    public override void OnLoad()
    {
        _cmd = Commands.Register("sht", Run, CommandPermission.Admin, usage: "run | buffs | hold | status", description: "shelter-test (lab)");
        Players.Left += OnLeft;
        Info($"loaded; {Row()}");
    }

    public override void OnUnload() => _cmd?.Dispose();

    private static string Row() => $"combat.shelter {(Capabilities.Is("combat.shelter") ? "on" : "OFF")}: {Capabilities.Get("combat.shelter").ReasonText}";
    private void Info(string s) => Log.Info("shelter-test: INFO " + s);
    private void Check(bool ok, string what)
    {
        if (ok) _pass++; else _fail++;
        Log.Info($"shelter-test: {(ok ? "PASS" : "FAIL")} {what}");
    }

    private void Run(CommandContext c)
    {
        var me = c.Source.Player;
        switch (c.Args.FirstOrDefault())
        {
            case "run":
                _ = Scenario(me);
                c.Reply("started");
                return;
            case "buffs":
                _ = Buffs(me);
                c.Reply("started");
                return;
            case "hold":
                _held[me.Value] = Combat.Shelter(me);
                Info($"hold for {me}: sheltered {Combat.IsSheltered(me)}");
                c.Reply($"held {Combat.IsSheltered(me)}");
                return;
            default:
                var line = $"{Row()}; " + string.Join(", ", Players.All.Select(p => $"{p.Entity} sheltered {Combat.IsSheltered(p.Entity)}"));
                Info(line);
                c.Reply(line);
                return;
        }
    }

    private void OnLeft(Player p)
    {
        if (!_held.Remove(p.Entity.Value, out var h)) return;
        _ = AfterLeave(p.Entity, h);
    }

    private async Task AfterLeave(EntityId e, IDisposable h)
    {
        await Wait(1);
        Check(!Combat.IsSheltered(e), $"the hold ended with the bot's leave (sheltered {Combat.IsSheltered(e)})");
        h.Dispose();  // ended already: does nothing
        Check(!Combat.IsSheltered(e), "a late Dispose of the ended hold is harmless");
        Log.Info($"shelter-test: summary: {_pass} PASS, {_fail} FAIL");
    }

    private async Task Wait(double seconds)
    {
        var sw = System.Diagnostics.Stopwatch.StartNew();
        while (sw.Elapsed.TotalSeconds < seconds) await Context.Scheduler.NextTick();
    }

    private static int Hp(EntityId e) => Combat.GetHealth(e)?.Current ?? -1;

    // Watches for `seconds`: whether the Vukah took the bot as its target and whether the bot lost health (put back at once,
    // so the Vukah never kills it).
    private async Task<(bool Targeted, bool Hurt, int Steps)> Watch(EntityId bot, EntityId vukah, int max, double seconds, bool stopWhenBoth)
    {
        bool targeted = false, hurt = false;
        var steps = 0;
        var sw = System.Diagnostics.Stopwatch.StartNew();
        var next = 0.0;
        while (sw.Elapsed.TotalSeconds < seconds)
        {
            await Context.Scheduler.NextTick();
            var cr = Creatures.Of(vukah);
            if (cr.Target == bot) { targeted = true; steps++; }
            var hp = Hp(bot);
            if (hp >= 0 && hp < max)
            {
                if (!hurt) Info($"the bot lost health: {hp}/{max} (Vukah state {cr.State})");
                hurt = true;
                Combat.SetHealth(bot, max);
            }
            if (sw.Elapsed.TotalSeconds >= next)
            {
                Info($"t {sw.Elapsed.TotalSeconds:0} s: Vukah state {cr.State}, target {cr.Target}; bot {Hp(bot)}/{max}, sheltered {Combat.IsSheltered(bot)}");
                next += 3;
            }
            if (stopWhenBoth && targeted && hurt) break;
        }
        return (targeted, hurt, steps);
    }

    private async Task Scenario(EntityId bot)
    {
        EntityId vukah = default;
        IDisposable? calm = null;
        try
        {
            Info(Row());
            Check(Capabilities.Is("combat.shelter"), "combat.shelter is on");
            Check(Capabilities.Get("combat.shelter").ReasonText.Contains("aggro: true"), $"its text says aggro: true ({Capabilities.Get("combat.shelter").ReasonText})");
            var at = Players.PositionOf(bot) ?? throw new InvalidOperationException("no position for the bot");
            vukah = await Spawn.Entity("Enemy_Vukah_Melee", new WorldPosition(at.X + 1.5, at.Y, at.Z));
            await Wait(3);
            if (Creatures.Of(vukah).State is EnemyState.Spawning or EnemyState.Invalid)
                try { Creatures.Of(vukah).ForceReady(); Info("the Vukah was forced ready (lab switch)"); }
                catch (Exception e) { Info($"no forced readiness: {e.Message}"); }
            var max = Combat.GetHealth(bot)?.Max ?? 0;
            Combat.SetHealth(bot, max);
            Info($"bot {bot} at {at}, health {Hp(bot)}/{max}; Vukah {vukah} state {Creatures.Of(vukah).State}, health {Hp(vukah)}");

            // ---- unsheltered: the Vukah's hits land and it targets the bot ----
            var r = await Combat.Damage(bot, 10, vukah);
            Check(r.Applied, $"unsheltered: Combat.Damage with the Vukah as attacker lands ({r.State}, {r.HealthBefore} -> {r.HealthAfter})");
            Combat.SetHealth(bot, max);
            var before = await Watch(bot, vukah, max, 40, stopWhenBoth: true);
            Check(before.Targeted, $"unsheltered: the Vukah takes the bot as its target ({before.Steps} steps)");
            Check(before.Hurt, "unsheltered: the Vukah's own attacks hurt the bot");
            Combat.SetHealth(bot, max);

            // ---- sheltered: nothing of the Vukah lands, it lets go and does not target the bot ----
            calm = Combat.Shelter(bot);
            Check(Combat.IsSheltered(bot), "Combat.Shelter: the bot is sheltered");
            r = await Combat.Damage(bot, 10, vukah);
            Check(r.State == HitState.Dropped && Hp(bot) == max, $"sheltered: Combat.Damage with the Vukah as attacker does not land ({r.State}, {Hp(bot)}/{max})");
            await Wait(1);
            Check(Creatures.Of(vukah).Target != bot, $"sheltered: within 1 s the Vukah let go of the bot (target {Creatures.Of(vukah).Target}, state {Creatures.Of(vukah).State})");
            var during = await Watch(bot, vukah, max, 25, stopWhenBoth: false);
            Check(!during.Targeted, $"sheltered: in 25 s next to it the Vukah never takes the bot as its target ({during.Steps} steps)");
            Check(!during.Hurt, "sheltered: in 25 s next to it the bot loses no health");
            r = await Combat.Damage(bot, 10);
            Check(r.Applied, $"sheltered: a hit with no creature behind it still lands ({r.State}, {r.HealthBefore} -> {r.HealthAfter})");
            Combat.SetHealth(bot, max);
            // traps and hazards are no creatures: a wall trap (HitAll) and a training doll (Environment) as attackers land;
            // spawned 12 m away and gone at once
            foreach (var tpl in new[] { "Trap_Wall_Fireball", "Prop_Castle_TargetDummy_TrainingDoll_01" })
            {
                var trap = EntityId.None;
                try
                {
                    trap = await Spawn.Entity(tpl, new WorldPosition(at.X + 12, at.Y, at.Z));
                    await Wait(0.5);
                    r = await Combat.Damage(bot, 10, trap);
                    Check(r.Applied, $"sheltered: a hit with {tpl} ({trap}) as attacker still lands ({r.State}, {r.HealthBefore} -> {r.HealthAfter})");
                }
                catch (Exception e)
                {
                    Check(false, $"sheltered: {tpl} as attacker: {e.Message}");
                }
                finally
                {
                    if (!trap.IsNone) Spawn.Destroy(trap);
                    Combat.SetHealth(bot, max);
                }
            }
            // a creature of a trap's faction with an enemy's brain (as the HitOthers plant spitters): the Vukah made HitOthers
            // for a moment still does not land
            var cr = Creatures.Of(vukah);
            var was = cr.Faction;
            try
            {
                cr.Faction = Faction.HitOthers;
                await Wait(0.2);
                r = await Combat.Damage(bot, 10, vukah);
                Check(r.State == HitState.Dropped && Hp(bot) == max,
                      $"sheltered: the Vukah as HitOthers (faction now {cr.Faction}, it has DynamicAggro) does not land ({r.State}, {Hp(bot)}/{max})");
            }
            finally
            {
                cr.Faction = was;
                Combat.SetHealth(bot, max);
            }
            Info($"the Vukah's faction is {cr.Faction} again");
            r = await Combat.Damage(vukah, 10, bot);
            Check(r.Applied, $"sheltered: the bot's own hit on the Vukah lands ({r.State}, {r.HealthBefore} -> {r.HealthAfter})");
            Info($"{Row()}");

            // ---- unsheltered again: the Vukah's hits land and it targets the bot again ----
            calm.Dispose();
            calm = null;
            Check(!Combat.IsSheltered(bot), "the handle disposed: the bot is not sheltered");
            r = await Combat.Damage(bot, 10, vukah);
            Check(r.Applied, $"unsheltered again: Combat.Damage with the Vukah as attacker lands ({r.State}, {r.HealthBefore} -> {r.HealthAfter})");
            Combat.SetHealth(bot, max);
            var after = await Watch(bot, vukah, max, 40, stopWhenBoth: true);
            Check(after.Targeted, $"unsheltered again: the Vukah takes the bot as its target ({after.Steps} steps)");
            Check(after.Hurt, "unsheltered again: the Vukah's own attacks hurt the bot again");
            Combat.SetHealth(bot, max);
        }
        catch (Exception e)
        {
            Check(false, $"the run threw: {e}");
        }
        finally
        {
            calm?.Dispose();
            if (!vukah.IsNone) Spawn.Destroy(vukah);
            Log.Info($"shelter-test: summary: {_pass} PASS, {_fail} FAIL");
        }
    }
}
