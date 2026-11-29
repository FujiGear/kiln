// SPDX-License-Identifier: MIT
// Lab test of villager combat bodies and the villager death guard (docs/kiln/services/villager-bodies.md) on a dedicated server
// without a player. OnBoot stages a VillagerCombatBlock for Base_NPC_Townfolk (the villager template the research probe used: not in
// the roster, so it lives without an unlock); once the world is up it spawns him, a Vukah beside him and, later, a player-ally
// skeleton, and checks:
//   the body: villagers.combat.body names him, he is a villager with Health, his enemy brain does not fight by itself;
//   civilian: a hit on him does not land, Combat.SetHealth(0) leaves 1, the Vukah (held ready) does not take him as its target;
//   fighting (the owning mod's order, set here through Kiln.Combat's internal VillagerGuard, which VillagerCombat drives): a hit
//     lands; a lethal one leaves him at 1 health and downs him; he is still there seconds later (the game deletes a villager who
//     dies); downed, no hit lands;
//   his hits while fighting: none lands on the player-ally skeleton, one lands on the Vukah; downed, his hit lands nowhere;
//   downed policy (the default): 20 s later he is up at a quarter of his health, a civilian again.
// Lines "villager-guard-test: PASS|FAIL|INFO ..." and a closing "summary: N PASS, M FAIL".
using System.Reflection;
using Kiln;

namespace VillagerGuardTest;

public sealed class VillagerGuardTestMod : Mod
{
    private const string Villager = "game:base_npc_townfolk";
    private int _pass, _fail;

    private void Check(bool ok, string what)
    {
        if (ok) { _pass++; Log.Info($"villager-guard-test: PASS {what}"); }
        else { _fail++; Log.Error($"villager-guard-test: FAIL {what}"); }
    }

    private void Info(string what) => Log.Info($"villager-guard-test: INFO {what}");

    public override void OnBoot(BootContext boot)
    {
        var staged = BootDefinitions.For(boot).Define("lab", new VillagerCombatBlock { Villagers = [Villager] });
        if (!staged.Ok) throw new InvalidOperationException($"villager-guard-test: the block was not staged: {staged.Reason}");
    }

    public override void OnLoad()
    {
        if (Mods.Side != ModSide.Server) return;
        _ = Run();
    }

    // Kiln.Combat's internal guard table (VillagerCombat's own; a mod uses VillagerCombat.Fight)
    private static readonly Type Guard = typeof(Combat).Assembly.GetType("Kiln.VillagerGuard", throwOnError: true)!;
    private static int SetMode(EntityId v, uint mode, bool targetable) =>
        (int)Guard.GetMethod("SetMode", BindingFlags.Static | BindingFlags.Public)!.Invoke(null, [v, mode, targetable])!;
    private static (uint Mode, bool Targetable) ModeOf(EntityId v) =>
        ((uint, bool))Guard.GetMethod("ModeOf", BindingFlags.Static | BindingFlags.Public)!.Invoke(null, [v])!;
    private static string Status()
    {
        var s = Guard.GetMethod("Read", BindingFlags.Static | BindingFlags.Public)!.Invoke(null, null);
        if (s is null) return "(no status)";
        string F(string n) => s.GetType().GetField(n)!.GetValue(s)!.ToString()!;
        return $"on {F("On")} armed {F("Armed")} backstop {F("Backstop")} records {F("Records")} droppedOn {F("DroppedOn")} droppedBy {F("DroppedBy")} " +
               $"clamped {F("Clamped")} floors {F("Floors")} backstops {F("Backstops")}";
    }
    private const uint Civilian = 0, Fighting = 1, Downed = 2;

    private async Task Wait(double seconds)
    {
        var sw = System.Diagnostics.Stopwatch.StartNew();
        while (sw.Elapsed.TotalSeconds < seconds) await Context.Scheduler.NextTick();
    }

    private async Task Run()
    {
        var spawned = new List<EntityId>();
        try
        {
            var sw = System.Diagnostics.Stopwatch.StartNew();
            while (!(World.Available && Lifecycle.IsServerRunning) && sw.Elapsed.TotalSeconds < 300) await Context.Scheduler.NextTick();
            await Wait(5);
            var state = Mods.BootState(Context.Info.Id);
            Check(state.State == BootModState.Committed, $"the mod's boot content is committed ({state.State}{(state.Issues.Count > 0 ? ": " + state.Issues[0].Reason : "")})");
            Check(Capabilities.Is("combat.villager_guard"), $"combat.villager_guard is on ({Capabilities.Get("combat.villager_guard").ReasonText})");
            var body = Capabilities.Get("villagers.combat.body");
            Check(Capabilities.Is("villagers.combat.body") && body.ReasonText.Contains(Villager), $"villagers.combat.body names him ({body.State}: {body.ReasonText})");
            Check(Capabilities.Is("kiln.combat.villagers"), "the native table kiln.combat.villagers is here");

            var at = new WorldPosition(3845, 900, 1463);
            // the world runs: the spawner may still wait for the save (retried for up to a minute)
            EntityId v = default;
            for (var tries = 0; v.IsNone && tries < 60; tries++)
            {
                try { v = await Spawn.Entity("Base_NPC_Townfolk", at); }
                catch (KilnUnavailableException) { await Wait(1); }
            }
            spawned.Add(v);
            var vukah = await Spawn.Entity("Enemy_Vukah_Melee", new WorldPosition(at.X + 1.5, at.Y, at.Z));
            spawned.Add(vukah);
            await Wait(3);
            Info($"spawned villager {v}, Vukah {vukah}; guard: {Status()}");
            Check(Villagers.Of(v) is not null, $"{v} is a villager (DynamicActiveNpcState)");
            var h = Combat.GetHealth(v);
            Check(h is { Max: > 0 }, $"the body: he has Health ({h?.Current}/{h?.Max})");
            if (h is not { Max: > 0 }) return;
            var max = h.Value.Max;
            Info($"his enemy brain: state {Creatures.Of(v).State}, target {Creatures.Of(v).Target}; features on {Creatures.Of(v).Features.Enabled}");

            // ---- civilian (no order): nothing lands on him, nobody takes him as a target ----
            Check(ModeOf(v).Mode == Civilian, "a civilian without an order");
            var r = await Combat.Damage(v, 50, vukah);
            Check(r.State == HitState.Dropped && Combat.GetHealth(v)!.Value.Current == max, $"civilian: a hit of the Vukah does not land ({r.State}, {Combat.GetHealth(v)?.Current}/{max})");
            var set = Combat.SetHealth(v, 0);
            Check(set == 1 && !Combat.GetHealth(v)!.Value.Dead, $"Combat.SetHealth(0) leaves him at 1 ({set})");
            Combat.SetHealth(v, max);
            Creatures.Of(vukah).ForceReady();
            Creatures.Of(v).ForceReady();
            await Wait(10);
            var vt = Creatures.Of(vukah).Target;
            Info($"after 10 s ready: the Vukah's state {Creatures.Of(vukah).State}, target {vt}; his state {Creatures.Of(v).State}, target {Creatures.Of(v).Target}");
            Check(vt != v, $"civilian: the Vukah does not take him as its target (target {vt})");
            Check(Creatures.Of(v).State != EnemyState.Combat, $"his brain does not fight by itself (state {Creatures.Of(v).State}: no Combat feature without an order)");
            Check(Combat.GetHealth(v)!.Value.Current == max, $"civilian: still {Combat.GetHealth(v)?.Current}/{max} after 10 s beside a ready Vukah");

            // ---- fighting, targetable: hits land, a lethal one downs him at 1 ----
            var rc = SetMode(v, Fighting, true);
            Check(rc == 0 && ModeOf(v) == (Fighting, true), $"the order: fighting and targetable (rc {rc})");
            r = await Combat.Damage(v, 10, vukah);
            Check(r.Applied && r.HealthAfter == max - 10, $"fighting: a hit lands ({r.State}, {r.HealthBefore} -> {r.HealthAfter})");
            // ---- his hits while he fights (the review's rule: a downed villager's hits land nowhere, so before the lethal hit) ----
            var ally = await Spawn.Entity("Player_Companion_Skeleton_Melee_GemOfNecromancy", new WorldPosition(at.X, at.Y, at.Z + 30));
            spawned.Add(ally);
            await Wait(2);
            var allyBefore = Combat.GetHealth(ally)?.Current;
            r = await Combat.Damage(ally, 10, v);
            Check(r.State == HitState.Dropped && Combat.GetHealth(ally)?.Current == allyBefore, $"his hit on a player-ally skeleton does not land ({r.State}, {allyBefore} -> {Combat.GetHealth(ally)?.Current})");
            var vukahBefore = Combat.GetHealth(vukah)?.Current;
            r = await Combat.Damage(vukah, 10, v);
            Check(r.Applied, $"his hit on the Vukah lands ({r.State}, {vukahBefore} -> {r.HealthAfter})");
            r = await Combat.Damage(v, 1_000_000, vukah);
            Check(r.Applied && r.HealthAfter == 1 && !r.KillingBlow, $"a lethal hit leaves him at 1 health ({r.State}, {r.HealthBefore} -> {r.HealthAfter}, killing blow {r.KillingBlow})");
            Check(ModeOf(v).Mode == Downed, $"and downs him (mode {ModeOf(v).Mode})");
            await Wait(5);
            var after = Combat.GetHealth(v);
            Check(World.Exists(v) && Villagers.Of(v) is not null, $"5 s later he is still in the world ({World.Exists(v)})");
            Check(after is { Current: 1, Dead: false }, $"at 1 health, not dead ({after?.Current}/{after?.Max}, dead {after?.Dead})");
            r = await Combat.Damage(v, 10, vukah);
            Check(r.State == HitState.Dropped, $"downed: no hit lands ({r.State})");
            r = await Combat.Kill(v, vukah);
            Check(r.State == HitState.Dropped && World.Exists(v), $"downed: Combat.Kill does not land either ({r.State})");

            vukahBefore = Combat.GetHealth(vukah)?.Current;
            r = await Combat.Damage(vukah, 10, v);
            Check(r.State == HitState.Dropped && Combat.GetHealth(vukah)?.Current == vukahBefore, $"downed: his hit on the Vukah lands nowhere ({r.State}, {vukahBefore} -> {Combat.GetHealth(vukah)?.Current})");

            // ---- the default downed policy: 20 s, then up at a quarter of his health, a civilian ----
            var want = Math.Max(1, (int)Math.Round(max * 0.25, MidpointRounding.AwayFromZero));
            sw.Restart();
            while (sw.Elapsed.TotalSeconds < 40 && ModeOf(v).Mode == Downed) await Context.Scheduler.NextTick();
            var up = Combat.GetHealth(v);
            Info($"stood up after {sw.Elapsed.TotalSeconds:0.0} s of waiting (the lethal hit was about 7 s before): {up?.Current}/{up?.Max}, mode {ModeOf(v)}");
            Check(ModeOf(v).Mode == Civilian && up?.Current == want, $"the default policy: up at a quarter of his health ({up?.Current}, want {want}), a civilian again (mode {ModeOf(v).Mode})");
            r = await Combat.Damage(v, 10, vukah);
            Check(r.State == HitState.Dropped, $"a civilian again: no hit lands ({r.State})");
            Info($"guard at the end: {Status()}");
        }
        catch (Exception e)
        {
            Check(false, $"the run threw: {e}");
        }
        finally
        {
            foreach (var e in spawned) Spawn.Destroy(e);
            Log.Info($"villager-guard-test: summary: {_pass} PASS, {_fail} FAIL");
        }
    }
}
