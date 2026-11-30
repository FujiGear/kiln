// SPDX-License-Identifier: MIT
// Lab only. /sht buffs: an enemy's buffs on the sheltered bot (kiln.combat.shelter's applyBuff attachment). A poison spider
// (Enemy_Wildbeast_SpiderAnt_Poison_Ranger, whose acid spit poisons) poisons the bot with its own attacks before the hold
// and again after it; while sheltered, nothing of it poisons the bot: the game's applyBuff from an impact rooted at it, its
// kin's melee poison explosion and an acid pool, both run with the spider as their root (the way the game spawns an
// enemy's attack impacts), and 20 s next to it. A trap's (Trap_Wall_Fireball as the root), the bot's own and a pool with no
// creature behind it (no root, a hazard's faction) still do. Each applyBuff call on the bot is watched (ImpactBuffEvent: the native's answer, 1 applied,
// 0 not). Last, what is left: a poison put on before the hold, and its ticks while sheltered (INFO lines only).
using Kiln;

namespace ShelterTest;

public sealed partial class ShelterTestMod
{
    private const uint Poisoned = 0xc1c49a48;  // the spider's spit, the Scavenger Bully's melee poison, the stinger's
    private const uint AcidPool = 0x3ce1aaf6;  // Zone_Enemy_Scavenger_MageHeavy_Acid's debuff (every 0.48 s while inside)
    private const string Spider = "Enemy_Wildbeast_SpiderAnt_Poison_Ranger";
    private const string PoisonBlast = "Explosion_Enemy_Scavenger_Bully_MeleePoison";
    private const string AcidZone = "Zone_Enemy_Scavenger_MageHeavy_Acid";
    private readonly List<(ulong Step, ImpactRef Impact, uint Buff, byte Result)> _buffCalls = [];
    private EntityId _watched;
    private IDisposable? _buffSub;

    private static bool Has(EntityId e, uint id) => Abilities.BuffsOf(e).Any(b => b.Id == id);

    private async Task Steps(int n)
    {
        for (var i = 0; i < n; i++) await Context.Scheduler.NextTick();
    }

    // Waits up to `seconds` for the buff, keeping the bot alive; true when it came.
    private async Task<bool> WaitBuff(EntityId bot, uint id, int max, double seconds)
    {
        var sw = System.Diagnostics.Stopwatch.StartNew();
        while (sw.Elapsed.TotalSeconds < seconds)
        {
            await Context.Scheduler.NextTick();
            if (Hp(bot) is var hp && hp >= 0 && hp < max / 2) Combat.SetHealth(bot, max);
            if (Has(bot, id)) return true;
        }
        return false;
    }

    // Whether the bot gets the buff within `seconds`, never (keeping it alive).
    private async Task<bool> NeverBuff(EntityId bot, uint id, int max, double seconds)
    {
        var sw = System.Diagnostics.Stopwatch.StartNew();
        while (sw.Elapsed.TotalSeconds < seconds)
        {
            await Context.Scheduler.NextTick();
            if (Hp(bot) is var hp && hp >= 0 && hp < max) Combat.SetHealth(bot, max);
            if (Has(bot, id)) return false;
        }
        return true;
    }

    private async Task Clean(EntityId bot, uint id, int max)
    {
        for (var i = 0; i < 5 && Has(bot, id); i++)
        {
            await Abilities.RemoveBuff(bot, id);
            await Steps(3);
        }
        Combat.SetHealth(bot, max);
    }

    private string Calls(int from, uint id) =>
        string.Join(", ", _buffCalls.Skip(from).Where(c => c.Buff == id || id == 0)
            .Select(c => $"self {c.Impact.Self} root {c.Impact.Root} buff 0x{c.Buff:x8} answer {c.Result}"));

    private int Answered(int from, uint id, byte result) => _buffCalls.Skip(from).Count(c => c.Buff == id && c.Result == result);

    private async Task<int> CallsAfter(Func<Task> act, int steps)
    {
        var from = _buffCalls.Count;
        await act();
        await Steps(steps);
        return from;
    }

    private async Task Buffs(EntityId bot)
    {
        EntityId spider = default, trap = default;
        IDisposable? calm = null;
        _watched = bot;
        _buffCalls.Clear();
        _buffSub ??= Events.On<ImpactNativeEvent>(e =>
        {
            if (e is ImpactBuffEvent b && b.Target == _watched)
                _buffCalls.Add((b.Step, b.Impact, Abilities.IdOf(b.Buff), b.Result));
        });
        try
        {
            Info(Row());
            Check(Capabilities.Get("combat.shelter").ReasonText.Contains("buffs: true"), $"its text says buffs: true ({Capabilities.Get("combat.shelter").ReasonText})");
            var at = Players.PositionOf(bot) ?? throw new InvalidOperationException("no position for the bot");
            var max = Combat.GetHealth(bot)?.Max ?? 0;
            Combat.SetHealth(bot, max);
            spider = await Spawn.Entity(Spider, new WorldPosition(at.X + 7, at.Y, at.Z));
            trap = await Spawn.Entity("Trap_Wall_Fireball", new WorldPosition(at.X + 14, at.Y, at.Z));
            await Wait(3);
            if (Creatures.Of(spider).State is EnemyState.Spawning or EnemyState.Invalid)
                try { Creatures.Of(spider).ForceReady(); Info("the spider was forced ready (lab switch)"); }
                catch (Exception e) { Info($"no forced readiness: {e.Message}"); }
            Info($"bot {bot} at {at}, health {Hp(bot)}/{max}; spider {spider} state {Creatures.Of(spider).State}; trap {trap}");

            // ---- unsheltered: the spider's own attack poisons the bot, and so does each of its impacts ----
            var from = _buffCalls.Count;
            var real = await WaitBuff(bot, Poisoned, max, 90);
            Check(real, $"unsheltered: the spider's own attack poisons the bot (calls on the bot: {Calls(from, Poisoned)})");
            await Clean(bot, Poisoned, max);
            from = await CallsAfter(() => Abilities.ApplyBuffById(bot, Poisoned, TimeSpan.FromSeconds(8), spider), 6);
            Check(Has(bot, Poisoned) && Answered(from, Poisoned, 1) > 0,
                $"unsheltered: the game's applyBuff from an impact rooted at the spider poisons the bot ({Calls(from, 0)})");
            await Clean(bot, Poisoned, max);
            from = await CallsAfter(() => Abilities.RunImpact(PoisonBlast, at, new ImpactOptions { Root = spider }), 12);
            Check(Has(bot, Poisoned), $"unsheltered: {PoisonBlast} rooted at the spider poisons the bot (health {Hp(bot)}/{max}; {Calls(from, 0)})");
            await Clean(bot, Poisoned, max);
            var zone = EntityId.None;
            from = await CallsAfter(async () => zone = await Abilities.RunImpact(AcidZone, at, new ImpactOptions { Root = spider }), 40);
            Check(Has(bot, AcidPool), $"unsheltered: {AcidZone} rooted at the spider gives the bot its acid ({Calls(from, 0)})");
            if (!zone.IsNone) Spawn.Destroy(zone);
            await Clean(bot, AcidPool, max);

            // ---- sheltered: nothing of the spider's reaches the bot ----
            calm = Combat.Shelter(bot);
            Check(Combat.IsSheltered(bot), "Combat.Shelter: the bot is sheltered");
            await Clean(bot, Poisoned, max);  // a spit that landed before the hold
            await Clean(bot, AcidPool, max);
            from = await CallsAfter(() => Abilities.ApplyBuffById(bot, Poisoned, TimeSpan.FromSeconds(8), spider), 6);
            Check(!Has(bot, Poisoned) && Answered(from, Poisoned, 0) > 0 && Answered(from, Poisoned, 1) == 0,
                $"sheltered: the game's applyBuff from an impact rooted at the spider gives no poison, answered 'not applied' ({Calls(from, 0)})");
            from = await CallsAfter(() => Abilities.RunImpact(PoisonBlast, at, new ImpactOptions { Root = spider }), 12);
            Check(!Has(bot, Poisoned) && Hp(bot) == max && Answered(from, Poisoned, 1) == 0,
                $"sheltered: {PoisonBlast} rooted at the spider neither hurts nor poisons the bot (health {Hp(bot)}/{max}; {Calls(from, 0)})");
            zone = EntityId.None;
            from = await CallsAfter(async () => zone = await Abilities.RunImpact(AcidZone, at, new ImpactOptions { Root = spider }), 75);
            Check(!Has(bot, AcidPool) && Answered(from, AcidPool, 0) >= 2 && Answered(from, AcidPool, 1) == 0,
                $"sheltered: 3 s in {AcidZone} rooted at the spider give the bot no acid, each tick answered 'not applied' ({Answered(from, AcidPool, 0)} ticks)");
            if (!zone.IsNone) Spawn.Destroy(zone);
            // a trap's, the bot's own, and a pool with no creature behind it: applied as before
            from = await CallsAfter(() => Abilities.ApplyBuffById(bot, Poisoned, TimeSpan.FromSeconds(8), trap), 6);
            Check(Has(bot, Poisoned), $"sheltered: applyBuff from an impact rooted at the wall trap still poisons the bot ({Calls(from, 0)})");
            await Clean(bot, Poisoned, max);
            from = await CallsAfter(() => Abilities.RunImpact(PoisonBlast, at, new ImpactOptions { Root = trap }), 12);
            Check(Has(bot, Poisoned), $"sheltered: {PoisonBlast} rooted at the wall trap still poisons the bot (health {Hp(bot)}/{max}; {Calls(from, 0)})");
            await Clean(bot, Poisoned, max);
            from = await CallsAfter(() => Abilities.ApplyBuffById(bot, Poisoned, TimeSpan.FromSeconds(8)), 6);
            Check(Has(bot, Poisoned), $"sheltered: the bot's own applyBuff (its own root) still applies ({Calls(from, 0)})");
            await Clean(bot, Poisoned, max);
            zone = EntityId.None;
            from = await CallsAfter(async () => zone = await Abilities.RunImpact(AcidZone, at, new ImpactOptions { Faction = 1 }), 40);
            Check(Has(bot, AcidPool), $"sheltered: {AcidZone} with no creature behind it (no root, a hazard's HitAll) still gives the acid ({Calls(from, 0)})");
            if (!zone.IsNone) Spawn.Destroy(zone);
            await Clean(bot, AcidPool, max);
            from = _buffCalls.Count;
            var clean = await NeverBuff(bot, Poisoned, max, 20);
            Check(clean, $"sheltered: 20 s next to the spider, no poison ({Calls(from, 0)}; spider target {Creatures.Of(spider).Target})");
            Info($"{Row()}");

            // ---- unsheltered again: the spider poisons the bot again ----
            calm.Dispose();
            calm = null;
            Check(!Combat.IsSheltered(bot), "the handle disposed: the bot is not sheltered");
            from = await CallsAfter(() => Abilities.ApplyBuffById(bot, Poisoned, TimeSpan.FromSeconds(8), spider), 6);
            Check(Has(bot, Poisoned), $"unsheltered again: applyBuff from an impact rooted at the spider poisons the bot ({Calls(from, 0)})");
            await Clean(bot, Poisoned, max);
            from = _buffCalls.Count;
            real = await WaitBuff(bot, Poisoned, max, 90);
            Check(real, $"unsheltered again: the spider's own attack poisons the bot again ({Calls(from, Poisoned)})");
            await Clean(bot, Poisoned, max);

            // ---- what is left (INFO): a poison put on before the hold keeps its own ticks ----
            await Abilities.ApplyBuffById(bot, Poisoned, TimeSpan.FromSeconds(6), spider);
            await Steps(4);
            var before = Hp(bot);
            calm = Combat.Shelter(bot);
            await Wait(5);
            Info($"a poison from before the hold: on the bot {Has(bot, Poisoned)} after 5 s sheltered, health {before} -> {Hp(bot)}/{max}");
            calm.Dispose();
            calm = null;
            await Clean(bot, Poisoned, max);
        }
        catch (Exception e)
        {
            Check(false, $"the buffs run threw: {e}");
        }
        finally
        {
            calm?.Dispose();
            _watched = EntityId.None;
            if (!spider.IsNone) Spawn.Destroy(spider);
            if (!trap.IsNone) Spawn.Destroy(trap);
            Log.Info($"shelter-test: summary: {_pass} PASS, {_fail} FAIL");
        }
    }
}
