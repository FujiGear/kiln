// SPDX-License-Identifier: MIT
// Lab only (kiln#174). Inert without kiln/data/damage-lab/enable. With that control file, the command dmg, typed by a lab
// bot (tools/labbot, never a game client), checks Combat.OnDamageCalculated on the running build:
//   dmg run   a Training Doll next to the bot; then kiln#174's three cases, each hit made by the bot through the game's
//             own applyDamage (impact/hit.kimp; the bonuses, crit damage and crit chance set on the bot with the game's
//             setAttribute, impact/setattr.kimp), chosen so that the game's formula gives cykel-far's normal hits:
//               blizzard  ice 86, Magic+AoE, ice +30 % and +14 % magic, crit damage x1.64: normal 124, crit 179
//               sword     cut 52.564 + ice 52.564, Melee, +20 % (DamageMod) and ice +30 %, x1.78: normal 142, crit 224
//               cut       cut 69.2308, Melee, +17 % (DamageMod), x1.78: normal 81, crit 135
//             each normal (canCrit off), critical with the game's formula, then critical with a handler that makes
//             crit = hit x crit damage (his 203, 253 and 144); then a real Blizzard zone (Zone_Spell_Blizzard_2) on the
//             doll for 6 s: its ticks must reach the handler. "damage-lab: summary: N PASS, M FAIL" at the end.
using System.Collections.Concurrent;
using Kiln;

namespace DamageLab;

public sealed class DamageLabMod : Mod
{
    private const string Doll = "Prop_Castle_TargetDummy_TrainingDoll_01";
    private const string Blizzard = "Zone_Spell_Blizzard_2";
    private const uint BlizzardProgram = 0x396274c4;  // FNV-1a of 62b4d50e-cebd-4e06-902f-b9321fa1bc0d
    private static readonly Guid HitProgram = Guid.Parse("8335754f-d159-4fa5-9df1-c48da0ee399a");
    private const uint HitProgramId = 0xdd2d6e2f;
    private static readonly Guid SetAttrProgram = Guid.Parse("de73a0df-6174-4760-8cbe-ad05ab4104d5");

    // attribute references (GUIDs whose FNV-1a of the bytes is the attribute id; read from the game's resources)
    private static readonly Guid MagicDamageMod = Guid.Parse("92f40832-6ae3-4bc2-b514-6dcc904eb25c");         // 0x222b02e3
    private static readonly Guid MagicIce = Guid.Parse("11cce559-2ebb-44a5-9584-7384a881cacd");               // 0x58522414
    private static readonly Guid MeleeIce = Guid.Parse("b6d2a1ed-294a-4898-8da2-2b3ded039306");               // 0x49feb860
    private static readonly Guid MeleeCut = Guid.Parse("f5f03c4b-1963-46d5-893e-dd9d840116d6");               // 0xfc316434
    private static readonly Guid MeleeBlunt = Guid.Parse("ab9dcc78-4e9e-4795-b93a-d1fc43741d49");             // 0x6e54a812
    private static readonly Guid MagicFire = Guid.Parse("2c6e590c-c3e2-4c90-b7a2-d8d81855ade4");              // 0xa67e2fdc
    private static readonly Guid DamageModMultiplier = Guid.Parse("ee7181db-bb23-441d-b54e-a5351245f8fa");    // 0x91e2fbbf
    private static readonly Guid CritDamageAdder = Guid.Parse("5cb226d7-1e6a-4247-8913-3fc2e88a4b60");        // 0x2ac05b6b
    private static readonly Guid CritChanceMelee = Guid.Parse("1b61182f-9392-4e20-be07-91ee1914158e");        // 0xaca624c1
    private static readonly Guid CritChanceMagic = Guid.Parse("633c6a47-afaf-48c8-a0ba-f078c776de07");        // 0x18f5e41f

    private int _pass, _fail;
    private IDisposable? _cmd, _calc, _hurt;
    private volatile bool _formula;
    private readonly ConcurrentQueue<Seen> _seen = new();
    private readonly List<(uint Impact, int Amount, bool Crit, DamageAmounts Parts)> _hurts = [];
    private bool _editHurt;
    private int _partFailures;
    private EntityId _doll;
    private bool _running;

    private sealed record Seen(uint Impact, uint Program, EntityId Target, int Raw, int Hit, int Game, int Applied, bool GameCrit,
        bool Crit, float Factor, float Chance, float BaseSum, float HitSum, float PreSum, float FinalSum, float TargetIce,
        float TargetCut, DamageAmounts Parts, string Line);

    private bool Enabled => File.Exists(Path.Combine(Context.DataDirectory, "enable"));

    public override void OnLoad()
    {
        if (!Enabled) { Info("control file is absent; inert (data/damage-lab/enable)"); return; }
        _cmd = Commands.Register("dmg", Run, CommandPermission.Admin, usage: "run", description: "damage-lab (lab)");
        Info($"loaded; combat.damage_calc: {Capabilities.Get("combat.damage_calc").ReasonText}");
    }

    public override void OnUnload()
    {
        _cmd?.Dispose();
        _calc?.Dispose();
        _hurt?.Dispose();
        if (!_doll.IsNone) try { Spawn.Destroy(_doll); } catch (Exception) { }
    }

    private void Info(string s) => Log.Info("damage-lab: INFO " + s);
    private void Check(bool ok, string what)
    {
        if (ok) _pass++; else _fail++;
        Log.Info($"damage-lab: {(ok ? "PASS" : "FAIL")} {what}");
    }

    private void Run(CommandContext c)
    {
        if (!Enabled) { c.Reply("damage-lab: control file is absent; inert"); return; }
        if (c.Args.FirstOrDefault() != "run" || _running) { c.Reply(_running ? "running" : "dmg run"); return; }
        _running = true;
        _ = Scenario(c.Source.Player);
        c.Reply("started");
    }

    private async Task Steps(int n)
    {
        for (var i = 0; i < n; i++) await Context.Scheduler.NextTick();
    }

    // Combat.OnDamageCalculated: every hit on the doll is recorded; with _formula, crit = hit x crit damage (the sample's)
    private void OnCalc(ref DamageCalculation hit)
    {
        if (hit.Target != _doll && hit.ProgramId != BlizzardProgram) return;
        if (_formula && hit.GameCrit && !hit.IsHealing)
        {
            var total = 0f;
            foreach (var t in DamageTypes.All) total += hit.Hit[t] * hit.CritFactor * hit.TargetFactor(t);
            hit.Amount = (int)MathF.Round(total, MidpointRounding.AwayFromZero);
        }
        _seen.Enqueue(new Seen(hit.ImpactId, hit.ProgramId, hit.Target, hit.RawAmount, hit.HitAmount, hit.GameAmount, hit.Amount,
            hit.GameCrit, hit.Crit, hit.CritFactor, hit.CritChance, hit.Base.Damage, hit.Hit.Damage, hit.PreTarget.Damage,
            hit.Final.Damage, hit.TargetFactor(DamageType.Ice), hit.TargetFactor(DamageType.Cut), hit.DamageByType,
            hit.ToString() + $" | raw [{hit.Raw}] base [{hit.Base}] hit [{hit.Hit}] pre [{hit.PreTarget}] susc [{hit.Susceptible}] final [{hit.Final}] " +
            $"stat {hit.StatScale:0.###} weapon {hit.WeaponScale:0.###} mod {hit.AttackMod:0.###} chance {hit.CritChance:0.###} " +
            $"bonus ice {hit.Bonus(DamageType.Ice):0.###} cut {hit.Bonus(DamageType.Cut):0.###} cat 0x{hit.AttackCategoryMask:x} prog 0x{hit.ProgramId:x8}"));
    }

    private async Task SetAttr(EntityId bot, Guid attr, float value)
    {
        var at = World.Position(bot) ?? default;
        var e = await Abilities.RunProgram(SetAttrProgram, at, new ImpactOptions
        {
            Root = bot,
            Configs = new ImpactConfigs { [Cfg("dmglab.Attr")] = attr, [Cfg("dmglab.Value")] = value },
            Tag = "damage-lab",
        });
        await Steps(2);
        try { Spawn.Destroy(e); } catch (Exception) { }
    }

    private async Task<(Seen? Hit, int Delta, int Before)> HitDoll(EntityId bot, DamageSetup damage, int category, float attackMod, bool canCrit)
    {
        Combat.SetHealth(_doll, Combat.GetHealth(_doll)?.Max ?? 10000);
        await Steps(2);
        var h0 = Combat.GetHealth(_doll)?.Current ?? 0;
        while (_seen.TryDequeue(out _)) { }
        var at = World.Position(_doll)!.Value;
        var e = await Abilities.RunProgram(HitProgram, at, new ImpactOptions
        {
            Root = bot,
            Configs = new ImpactConfigs
            {
                [Cfg("dmglab.Target")] = _doll, [Cfg("dmglab.Damage")] = damage, [Cfg("dmglab.Category")] = category,
                [Cfg("dmglab.CanCrit")] = canCrit, [Cfg("dmglab.AttackMod")] = attackMod,
                [Cfg("dmglab.At")] = new[] { (float)at.X, (float)at.Y, (float)at.Z }.SelectMany(BitConverter.GetBytes).ToArray(),
            },
            Tag = "damage-lab",
        });
        await Steps(8);
        try { Spawn.Destroy(e); } catch (Exception) { }
        var h1 = Combat.GetHealth(_doll)?.Current ?? 0;
        Seen? mine = null;
        while (_seen.TryDequeue(out var s)) if (s.Program == HitProgramId && s.Target == _doll) mine = s;
        return (mine, h0 - h1, h0);
    }

    // One hit kind: the bonuses set on the bot, then a normal hit (canCrit off), a critical one with the game's formula
    // (must be `crit`, = hit + (factor - 1) x base) and a critical one with crit = hit x crit damage (must be `wanted`).
    private async Task Hit(EntityId bot, string name, DamageSetup damage, int category, float attackMod, int normal, int crit, int wanted)
    {
        _formula = false;
        var (n, nd, n0) = await HitDoll(bot, damage, category, attackMod, canCrit: false);
        Info($"{name} normal: {n?.Line ?? "no hook call"}; doll -{nd} of {n0}");
        Check(n is { GameCrit: false } && n.Game == normal && nd == Math.Min(normal, n0),
            $"{name}: the game's normal hit is {normal}: hook {n?.Game} (hit {n?.Hit}, target factor ice {n?.TargetIce:0.###} cut {n?.TargetCut:0.###}), doll -{nd}");
        var (g, gd, g0) = await HitDoll(bot, damage, category, attackMod, canCrit: true);
        Info($"{name} crit (game): {g?.Line ?? "no hook call"}; doll -{gd} of {g0}");
        var gameRule = g is null ? -1 : (int)MathF.Round(g.HitSum + (g.Factor - 1) * g.BaseSum, MidpointRounding.AwayFromZero);
        Check(g is { GameCrit: true } && g.Game == crit && gd == Math.Min(crit, g0) && gameRule == crit,
            $"{name}: the game's crit is {crit} = hit + (x{g?.Factor:0.###} - 1) x base ({g?.HitSum:0.##} + {(g?.Factor - 1) * g?.BaseSum:0.##} = {gameRule}): hook {g?.Game}, doll -{gd}");
        _formula = true;
        var (f, fd, f0) = await HitDoll(bot, damage, category, attackMod, canCrit: true);
        _formula = false;
        Check(n?.Parts.Total == n?.Applied && g?.Parts.Total == g?.Applied && f?.Parts.Total == f?.Applied,
            $"{name}: per-type points sum to every normal, game-crit and edited-crit amount: [{f?.Parts}]");
        Info($"{name} crit (handler): {f?.Line ?? "no hook call"}; doll -{fd} of {f0}");
        var hurt = _hurts.LastOrDefault(h => f is not null && h.Impact == f.Impact);
        Check(f is { GameCrit: true } && f.Game == crit && f.Applied == wanted && fd == Math.Min(wanted, f0) && (hurt.Impact == 0 || hurt.Amount == wanted),
            $"{name}: with crit = hit x crit damage the hit is {wanted} (game {f?.Game}): handler set {f?.Applied}, doll -{fd}, EntityHurtEvent {hurt.Amount}{(hurt.Crit ? " crit" : "")}");
    }

    private async Task Bonuses(EntityId bot, (Guid Attr, float Value)[] set, Guid critChance, float critAdder)
    {
        foreach (var (a, v) in set) await SetAttr(bot, a, v);
        await SetAttr(bot, CritDamageAdder, critAdder);
        await SetAttr(bot, critChance, 1f);  // every crit roll lands (the adder is added after the clamp)
    }

    private async Task Reset(EntityId bot)
    {
        foreach (var a in new[] { MagicIce, MagicDamageMod, MeleeIce, MeleeCut, MeleeBlunt, MagicFire, DamageModMultiplier }) await SetAttr(bot, a, 1f);
        await SetAttr(bot, CritDamageAdder, 0f);
        await SetAttr(bot, CritChanceMelee, 0f);
        await SetAttr(bot, CritChanceMagic, 0f);
    }

    private async Task Scenario(EntityId bot)
    {
        try
        {
            var row = Capabilities.Get("combat.damage_calc");
            Check(Capabilities.Is("combat.damage_calc"), $"combat.damage_calc is available: {row.ReasonText}");
            if (!Capabilities.Is("combat.damage_calc")) return;
            _calc = Combat.OnDamageCalculated(OnCalc);
            _hurt = Events.On<EntityHurtEvent>(e =>
            {
                if (e.Target != _doll) return;
                if (_editHurt) e.Amount++;
                var parts = e.DamageByType;
                if (parts.Total != e.Amount || parts.Unattributed != 0) _partFailures++;
                _hurts.Add((e.ImpactId, e.Amount, e.Flags.HasFlag(HitFlags.Crit), parts));
            });
            var p = Players.PositionOf(bot) ?? throw new InvalidOperationException("the bot's position is unknown");
            _doll = Build.PlaceProp(Doll, new WorldPosition(p.X + 3, p.Y + 0.5, p.Z), options: new BuildOptions { Flags = BuildFlags.InBases });
            await Steps(4);
            Check(!_doll.IsNone && Combat.GetHealth(_doll) is not null, $"a Training Doll with health next to the bot: {_doll} {Combat.GetHealth(_doll)}");
            if (_doll.IsNone) return;

            // kiln#174's Blizzard tick (Iceman 3 and Staff/Wand mastery on an ice spell, crit damage x1.64): 124 / 179
            await Bonuses(bot, [(MagicIce, 1.30f), (MagicDamageMod, 1.14f)], CritChanceMagic, 0.14f);
            await Hit(bot, "blizzard", DamageSetup.IceOnly(86f), 0x24, 1f, normal: 124, crit: 179, wanted: 203);
            await Reset(bot);
            // cykel-far's runs A-G (comment 7324473658; vanilla skills, crit x1.5, a target with every susceptibility 1):
            // base 92 cut (Rune Apprentice's Sword) or 46 cut + 46 ice (Aurora Sword); Strength 11 (x1.55) and Warrior's
            // Path 3 (one-handed sword +15 %) are the multiplicative part (here AttackMod, which the game multiplies into
            // the base the same way); Slasher 3 (melee cut +30 %) and Iceman 3 (ice +30 %) the per-type bonuses; the third
            // hit of a combo x1.5. Each: hits 1-2 and hit 3, normal / the game's crit / crit = hit x crit damage.
            var sword = new DamageSetup { Cut = 92f };
            var aurora = new DamageSetup { Cut = 46f, Ice = 46f };
            var hammer = new DamageSetup { Blunt = 138f };
            var greatsword = new DamageSetup { Cut = 138f };
            var wand = new DamageSetup { Fire = 68f };
            const float strength = 1.55f, path = 1.15f;  // Strength 11; a weapon-type node +15 % (Warrior's/Barbarian's Path, Titan Edge, Wand Mastery)
            // name, damage, category, crit chance adder, bonuses, the multiplicative part, combo hits: (factor, normal, game crit, crit = hit x 1.5)
            var runs = new (string Name, DamageSetup Damage, int Category, Guid CritChance, (Guid, float)[] Set, float Mod, (string Hit, float Combo, int N, int C, int W)[] Hits)[]
            {
                ("A", sword, 0x1, CritChanceMelee, [], 1f, [("1", 1f, 92, 138, 138), ("3", 1.5f, 138, 207, 207)]),
                ("B", sword, 0x1, CritChanceMelee, [], path, [("1", 1f, 106, 159, 159), ("3", 1.5f, 159, 238, 238)]),
                ("C", sword, 0x1, CritChanceMelee, [(MeleeCut, 1.3f)], 1f, [("1", 1f, 120, 166, 179), ("3", 1.5f, 179, 248, 269)]),
                ("D", aurora, 0x1, CritChanceMelee, [], 1f, [("1", 1f, 92, 138, 138), ("3", 1.5f, 138, 207, 207)]),
                ("E", aurora, 0x1, CritChanceMelee, [(MeleeIce, 1.3f)], 1f, [("1", 1f, 106, 152, 159), ("3", 1.5f, 159, 228, 238)]),
                ("F", sword, 0x1, CritChanceMelee, [(MeleeCut, 1.3f)], strength * path, [("1", 1f, 213, 295, 320), ("3", 1.5f, 320, 443, 480)]),
                ("G", aurora, 0x1, CritChanceMelee, [(MeleeCut, 1.3f)], strength * path, [("1", 1f, 189, 271, 283), ("3", 1.5f, 283, 406, 424)]),
                ("H", hammer, 0x1, CritChanceMelee, [], 1f, [("1", 1f, 138, 207, 207), ("2", 1.3f, 179, 269, 269), ("3", 2f, 276, 414, 414)]),
                ("I", hammer, 0x1, CritChanceMelee, [], path, [("1", 1f, 159, 238, 238), ("2", 1.3f, 206, 309, 309), ("3", 2f, 317, 476, 476)]),
                ("J", hammer, 0x1, CritChanceMelee, [(MeleeBlunt, 1.3f)], 1f, [("1", 1f, 179, 248, 269), ("2", 1.3f, 233, 323, 350), ("3", 2f, 359, 497, 538)]),
                ("K", greatsword, 0x1, CritChanceMelee, [], 1f, [("1", 1f, 138, 207, 207), ("3", 1.5f, 207, 311, 311)]),
                ("L", greatsword, 0x1, CritChanceMelee, [], path, [("1", 1f, 159, 238, 238), ("3", 1.5f, 238, 357, 357)]),
                ("M", wand, 0x4, CritChanceMagic, [], 1f, [("1", 1f, 68, 102, 102)]),
                ("N", wand, 0x4, CritChanceMagic, [], path, [("1", 1f, 78, 117, 117)]),
                ("O", wand, 0x4, CritChanceMagic, [(MagicDamageMod, 1.15f)], 1f, [("1", 1f, 78, 112, 117)]),
                ("P", wand, 0x4, CritChanceMagic, [(MagicFire, 1.3f)], 1f, [("1", 1f, 88, 122, 133)]),
            };
            foreach (var r in runs)
            {
                await Bonuses(bot, r.Set, r.CritChance, 0f);
                foreach (var h in r.Hits)
                    await Hit(bot, $"run {r.Name} hit {h.Hit}", r.Damage, r.Category, r.Mod * h.Combo, h.N, h.C, h.W);
                await Reset(bot);
            }

            // a real Blizzard zone on the doll: its ticks are applyDamage calls of the zone's program
            while (_seen.TryDequeue(out _)) { }
            var hurts0 = _hurts.Count;
            Combat.SetHealth(_doll, Combat.GetHealth(_doll)?.Max ?? 10000);
            // without a used spell item the zone's Damage config stands (empty): give it kiln#174's 48 ice per tick
            var zone = await Abilities.RunImpact(Blizzard, World.Position(_doll)!.Value, new ImpactOptions
            {
                Root = bot, Tag = "damage-lab", Configs = new ImpactConfigs { ["0x72864524"] = DamageSetup.IceOnly(48f) },
            });
            var ticks = new List<Seen>();
            for (var i = 0; i < 150; i++)
            {
                await Steps(1);
                while (_seen.TryDequeue(out var s)) if (s.Program == BlizzardProgram) ticks.Add(s);
                if (i % 25 == 24) Combat.SetHealth(_doll, Combat.GetHealth(_doll)?.Max ?? 10000);
            }
            try { Spawn.Destroy(zone); } catch (Exception) { }
            await Steps(4);  // the last tick's EntityHurtEvent (held one step)
            foreach (var t in ticks.Take(3)) Info($"blizzard tick: {t.Line}");
            var onDoll = ticks.Count(t => t.Target == _doll);
            var hurts = _hurts.Count - hurts0;
            Check(onDoll > 0 && onDoll <= 20, $"a Blizzard zone's ticks reach Combat.OnDamageCalculated once each (6 s): {onDoll} on the doll, {ticks.Count} calls of its program 0x{BlizzardProgram:x8} in all (zone {zone})");
            Check(onDoll > 0 && hurts == onDoll, $"every tick that landed raised an EntityHurtEvent: {hurts} for {onDoll} ticks (kiln#174: only the first did in 0.2.0-dev.32.3)");
            Check(_hurts.Count > 0 && _partFailures == 0,
                $"all {_hurts.Count} EntityHurtEvents, including Blizzard ticks, have attributed per-type points summing to Amount ({_partFailures} failures)");
            _calc?.Dispose();
            _calc = null;
            _editHurt = true;
            var (_, eventDelta, _) = await HitDoll(bot, new DamageSetup { Cut = 46f, Ice = 46f }, 0x1, 1f, canCrit: false);
            _editHurt = false;
            var edited = _hurts.Last();
            Check(eventDelta == 93 && edited.Amount == 93 && edited.Parts[DamageType.Cut] == 47 && edited.Parts[DamageType.Ice] == 46,
                $"without a calculation handler, hurt Amount edit applies 93 = Cut 47 + Ice 46: health -{eventDelta}, event {edited.Amount} [{edited.Parts}]");
        }
        catch (Exception e)
        {
            Check(false, $"scenario threw: {e.GetType().Name}: {e.Message}");
        }
        finally
        {
            _calc?.Dispose();
            _calc = null;
            _hurt?.Dispose();
            _hurt = null;
            Log.Info($"damage-lab: summary: {_pass} PASS, {_fail} FAIL");
            _running = false;
        }
    }

    private static uint Fnv(string s)
    {
        var h = 0x811c9dc5u;
        foreach (var b in System.Text.Encoding.UTF8.GetBytes(s)) h = (h ^ b) * 0x01000193u;
        return h;
    }

    private static string Cfg(string name) => $"0x{Fnv(name):x8}";
}
