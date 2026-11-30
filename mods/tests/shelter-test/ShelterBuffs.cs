// SPDX-License-Identifier: MIT
// Lab only. /sht buffs: an enemy's buffs on the sheltered bot (kiln.combat.shelter's applyBuff attachment). A poison spider
// (Enemy_Wildbeast_SpiderAnt_Poison_Ranger 3 m away, held on the bot with PreferTarget; a stinger or a spider farther away
// if it does not attack) poisons the bot with its own spit before the hold and again after it, and its spits' ImpactHierarchy
// root is the spider. While sheltered nothing of it poisons the bot: the game's applyBuff from an impact rooted at it, a
// Scavenger Bully's melee poison explosion and an acid pool run with it as their root (the way the game spawns an enemy's
// attack impacts), and 20 s with it holding the bot as its target. A wall trap's root, the bot's own and a pool with no
// creature behind it (no root, a hazard's faction) still apply. Each applyBuff call on the bot is watched (ImpactBuffEvent:
// the native's answer, 1 applied, 0 not). Last, what is left (INFO lines): a poison put on before the hold, its ticks over
// 5 s unsheltered and sheltered.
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
    private readonly List<(EntityId Attacker, EntityId Source, int Amount)> _damaged = [];
    private static readonly Guid SpitProgram = new("c0a8231a-f87f-467c-ad9d-6d4fe93ecda7");  // Projectile_Enemy_Wildbeast_SpiderAnt_Acid's
    private readonly List<(EntityId Self, string? Template, uint Root, bool Faction)> _spits = [];
    private EntityId _watched;
    private string _enemy = "no candidate";
    private IDisposable? _buffSub, _damageSub;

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
        _enemy = "no candidate";
        _buffCalls.Clear();
        _buffSub ??= Events.On<ImpactNativeEvent>(e =>
        {
            if (e is ImpactBuffEvent b && b.Target == _watched)
                _buffCalls.Add((b.Step, b.Impact, Abilities.IdOf(b.Buff), b.Result));
        });
        _damageSub ??= Events.On<EntityDamagedEvent>(e =>
        {
            if (e.Target == _watched) _damaged.Add((e.Attacker, e.Source, e.Amount));
        });
        try
        {
            Info(Row());
            Check(Capabilities.Get("combat.shelter").ReasonText.Contains("buffs: true"), $"its text says buffs: true ({Capabilities.Get("combat.shelter").ReasonText})");
            var at = Players.PositionOf(bot) ?? throw new InvalidOperationException("no position for the bot");
            var max = Combat.GetHealth(bot)?.Max ?? 0;
            Combat.SetHealth(bot, max);
            trap = await Spawn.Entity("Trap_Wall_Fireball", new WorldPosition(at.X + 14, at.Y, at.Z));
            Info($"bot {bot} at {at}, health {Hp(bot)}/{max}; trap {trap}");

            // ---- unsheltered: an enemy's own attack poisons the bot (the first candidate that does), and so does each of
            // its impacts ----
            // the real spits as they start: the ImpactHierarchy root the game gave them (the shelter judges a buff by it)
            _spits.Clear();
            var held = Abilities.HoldPrograms(Abilities.Programs.IdOf(SpitProgram));
            var starting = Events.On<ImpactStartingEvent>(e =>
            {
                if (_spits.Count >= 8) return;
                var self = e.Impact.Self;
                var h = World.ReadBytes(self, "ImpactHierarchy");
                _spits.Add((self, Spawn.Inspect(self)?.TemplateName, h is { Length: >= 8 } ? BitConverter.ToUInt32(h, 4) : 0u, World.Has(self, "Faction")));
            });
            var from = _buffCalls.Count;
            var real = false;
            foreach (var (tpl, dx) in new[] { (Spider, 3.0), ("Enemy_Wildlife_Stinger_Poison_Variant", 3.0), (Spider, 10.0) })
            {
                spider = await Spawn.Entity(tpl, new WorldPosition(at.X + dx, at.Y, at.Z));
                await Wait(3);
                if (Creatures.Of(spider).State is EnemyState.Spawning or EnemyState.Invalid)
                    try { Creatures.Of(spider).ForceReady(); Info($"{tpl} was forced ready (lab switch)"); }
                    catch (Exception e) { Info($"no forced readiness: {e.Message}"); }
                Creatures.Of(spider).PreferTarget(bot, 60);  // it attacks the bot even when it did not notice it
                for (var t = 0; t < 5 && !real; t++)
                {
                    real = await WaitBuff(bot, Poisoned, max, 10);
                    Info($"{tpl} {spider} at {dx} m, after {(t + 1) * 10} s: state {Creatures.Of(spider).State}, target {Creatures.Of(spider).Target}, bot {Hp(bot)}/{max}, poisoned {real}");
                }
                if (real) { _enemy = tpl; break; }
                Spawn.Destroy(spider);
                spider = default;
            }
            Check(real, $"unsheltered: {_enemy}'s own attack poisons the bot (calls on the bot: {Calls(from, Poisoned)})");
            Check(_spits.Count > 0 && _spits.All(x => x.Root == spider.Value),
                $"the spider's spits have the spider ({spider}) as their ImpactHierarchy root: {string.Join(", ", _spits.Select(x => $"{x.Template} {x.Self} root {x.Root} own Faction {x.Faction}"))}");
            starting.Dispose();
            held.Dispose();
            if (spider.IsNone) spider = await Spawn.Entity(Spider, new WorldPosition(at.X + 7, at.Y, at.Z));  // a root for the rest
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
            // the spider made to keep the bot as its target (a mod's hold is kept by the shelter): its own attacks still come
            from = _buffCalls.Count;
            var hits = _damaged.Count;
            Creatures.Of(spider).PreferTarget(bot, 25);
            var clean = await NeverBuff(bot, Poisoned, max, 20);
            var spit = _buffCalls.Skip(from).Count(c => c.Impact.Root == spider && c.Buff == Poisoned);
            Check(clean && _buffCalls.Skip(from).All(c => c.Impact.Root != spider || c.Result == 0),
                $"sheltered: 20 s with {_enemy} holding the bot as its target, no poison: {spit} poison call(s) of its attacks on the bot, all answered 'not applied' ({Calls(from, Poisoned)}; spider {Creatures.Of(spider).State}, target {Creatures.Of(spider).Target}; damage events on the bot {_damaged.Count - hits})");
            Creatures.Of(spider).ReleaseTarget();
            Info($"{Row()}");

            // ---- unsheltered again: the spider poisons the bot again ----
            calm.Dispose();
            calm = null;
            Check(!Combat.IsSheltered(bot), "the handle disposed: the bot is not sheltered");
            from = await CallsAfter(() => Abilities.ApplyBuffById(bot, Poisoned, TimeSpan.FromSeconds(8), spider), 6);
            Check(Has(bot, Poisoned), $"unsheltered again: applyBuff from an impact rooted at the spider poisons the bot ({Calls(from, 0)})");
            await Clean(bot, Poisoned, max);
            from = _buffCalls.Count;
            Creatures.Of(spider).PreferTarget(bot, 90);
            real = await WaitBuff(bot, Poisoned, max, 90);
            Check(real, $"unsheltered again: {_enemy}'s own attack poisons the bot again ({Calls(from, Poisoned)}; state {Creatures.Of(spider).State}, target {Creatures.Of(spider).Target})");
            Creatures.Of(spider).ReleaseTarget();
            await Clean(bot, Poisoned, max);
            Spawn.Destroy(spider);  // no more attacks: the ticks below are the poison's own
            spider = default;

            // ---- what is left (INFO): a poison put on before the hold, with the blast's damage; its ticks over 5 s, unsheltered
            // and then sheltered right after it landed ----
            foreach (var hold in new[] { false, true })
            {
                var root = await Spawn.Entity(Spider, new WorldPosition(at.X + 30, at.Y, at.Z));
                Creatures.Of(root).AiEnabled = false;
                await Abilities.RunImpact(PoisonBlast, at, new ImpactOptions { Root = root });
                await Steps(4);
                Combat.SetHealth(bot, max);
                var had = Has(bot, Poisoned);
                if (hold) calm = Combat.Shelter(bot);
                var d0 = _damaged.Count;
                await Wait(5);
                var ticks = _damaged.Skip(d0).ToList();
                Info($"a poison from before the {(hold ? "hold, sheltered" : "check, unsheltered")}: poisoned {had}, after 5 s {Has(bot, Poisoned)}, health {max} -> {Hp(bot)}/{max}, {ticks.Count} damage event(s) on the bot ({string.Join(", ", ticks.Select(t => $"attacker {t.Attacker} source {t.Source} {t.Amount}"))})");
                calm?.Dispose();
                calm = null;
                Spawn.Destroy(root);
                await Clean(bot, Poisoned, max);
            }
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
