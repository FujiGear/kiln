// SPDX-License-Identifier: MIT
// Villager combat bodies (VillagerCombat.cs, docs/kiln/services/villager-bodies.md): VillagerCombatBlock staged in OnBoot and as JSON,
// refused at staging when its shape is wrong, lowered to the patches collector as "villagerCombat@<name>" (kiln.content expands it:
// native/services/content/tests/villagercombat_test.cpp); the companion tuning premade; the downed policies' driver over a fake guard.
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Blocks.Tests;

[Collection("boot generation")]  // BootGeneration is process-wide
public sealed class VillagerCombatTests
{
    private const string Gunther = "game:townsfolk_male_villager_01_gunthergaleforth", Hannah = "game:townsfolk_female_villager_01_hannahreed";

    private static BootContext Boot() => new("living-legends", 1, BootRoles.DedicatedServer, new UnavailableGameData());

    private static string Request(IEnumerable<BootStaged> staged) => new JsonObject
    {
        ["id"] = "living-legends", ["clients"] = "mod",
        ["staged"] = new JsonArray(staged.Select(s => (JsonNode)new JsonObject { ["kind"] = s.Kind, ["key"] = s.Key, ["json"] = s.Json }).ToArray()),
    }.ToJsonString();

    [Fact]
    public void A_villager_combat_block_is_staged_as_its_document_and_goes_to_the_patches_collector_as_villagerCombat_at_its_name()
    {
        var f = Boot();
        var staged = BootDefinitions.For(f).Define("sidekicks", new VillagerCombatBlock
        {
            Villagers = [Gunther, Hannah], Styles = [VillagerFightStyle.SwordAndShield, VillagerFightStyle.DualDaggers],
        });
        Assert.True(staged.Ok, staged.Reason);
        Assert.Equal(new BootBlockId<VillagerCombatBlock>("living-legends", "villagerCombat", "sidekicks"), staged.Reference);
        var one = Assert.Single(f.Staged);
        Assert.Equal("villagerCombat", one.Kind);
        // the document kiln.content reads (villagercombat.hpp parse), keys sorted, styles by their camelCase names
        Assert.Equal($$"""{"brain":"companion","styles":["swordAndShield","dualDaggers"],"villagers":["{{Gunther}}","{{Hannah}}"]}""", one.Json);
        // the defaults: sword and shield, the companion's brain
        var g = Boot();
        Assert.True(BootDefinitions.For(g).Define("plain", new VillagerCombatBlock { Villagers = [Gunther] }).Ok);
        Assert.Equal($$"""{"brain":"companion","styles":["swordAndShield"],"villagers":["{{Gunther}}"]}""", Assert.Single(g.Staged).Json);
        // the same from JSON (a blocks file's "villagerCombat" value)
        var h = Boot();
        Assert.True(BootDefinitions.For(h).DefineJson("villagerCombat", "sidekicks", $$"""
            { "villagers": ["{{Gunther}}", "{{Hannah}}"], "styles": ["swordAndShield", "dualDaggers"], }
            """).Ok);
        Assert.Equal(one.Json, Assert.Single(h.Staged).Json);
        // lowered: one document for the patches collector, keyed so kiln.content tells it from a resource patch; nothing compiled
        var r = JsonNode.Parse(BootLowering.LowerOwner(Request(f.Staged)))!.AsObject();
        Assert.True(r["ok"]!.GetValue<bool>(), (string?)r["reason"]);
        Assert.Equal(["villagerCombat/sidekicks"], r["definitions"]!.AsArray().Select(x => (string)x!));
        var doc = Assert.Single(r["docs"]!["patches"]!.AsArray())!;
        Assert.Equal("villagerCombat@sidekicks", (string?)doc["key"]);
        Assert.Equal(Gunther, (string?)doc["document"]!["villagers"]![0]);
        Assert.Empty(r["docs"]!["content"]!.AsArray());
    }

    [Fact]
    public void A_block_of_the_wrong_shape_throws_at_staging_and_names_the_member()
    {
        var d = BootDefinitions.For(Boot());
        void Bad(VillagerCombatBlock b, string part) => Assert.Contains(part, Assert.Throws<ArgumentException>(() => d.Define("bad", b)).Message);
        Bad(new VillagerCombatBlock(), "Villagers names at least one");
        Bad(new VillagerCombatBlock { Villagers = [""] }, "Villagers[0] is empty");
        Bad(new VillagerCombatBlock { Villagers = [Gunther, Gunther.ToUpperInvariant()] }, "named twice");
        Bad(new VillagerCombatBlock { Villagers = [Gunther], Styles = [] }, "Styles names at least one");
        Bad(new VillagerCombatBlock { Villagers = [Gunther], Styles = [VillagerFightStyle.Hammer, VillagerFightStyle.Hammer] }, "named twice");
        Bad(new VillagerCombatBlock { Villagers = [Gunther], Styles = [(VillagerFightStyle)9] }, "not a fight style");
        Bad(new VillagerCombatBlock { Villagers = [Gunther], Brain = "still" }, "Brain \"still\"");
        Assert.Throws<ArgumentException>(() => d.DefineJson("villagerCombat", "unknown", $$"""{ "villager": ["{{Gunther}}"] }"""));
        Assert.Throws<ArgumentException>(() => d.DefineJson("villagerCombat", "bow", $$"""{ "villagers": ["{{Gunther}}"], "styles": ["bow"] }"""));
        // every brain of the premades a villager fights with
        foreach (var brain in new[] { "companion", "vukah", "scavenger", "heavy" })
            Assert.True(d.Define("brain-" + brain, new VillagerCombatBlock { Villagers = [Gunther], Brain = brain }).Ok);
    }

    [Fact]
    public void The_companion_premade_fights_without_roaming_investigating_fleeing_calling_or_taunting()
    {
        var c = AIs.Companion;
        Assert.Equal("companion", c.Key);
        Assert.Equal("Player_Companion_Skeleton_Melee_GemOfNecromancy", c.Template);
        Assert.Contains(c, AIBlock.All);
        var off = AiLowering.Disabled(c);
        foreach (var f in new[] { EnemyFeatures.Roaming, EnemyFeatures.Investigate, EnemyFeatures.FleeHome, EnemyFeatures.CallForHelp,
                     EnemyFeatures.TriggerAlarm, EnemyFeatures.Interact, EnemyFeatures.UseTaunt, EnemyFeatures.Prowl, EnemyFeatures.IdleTurn })
            Assert.True((off & f) == f, $"{f} is off");
        Assert.True((AiLowering.Enabled(c) & EnemyFeatures.Run) == EnemyFeatures.Run, "it runs to keep up");
        Assert.Equal(EnemyFeatures.None, AiLowering.Enabled(c) & off);
    }

    // ---- downed villagers (VillagerDowned.cs) over a fake guard ----

    [Fact]
    public void The_guard_says_why_no_villager_fights_and_names_a_missing_death_backstop()
    {
        var armed = new VillagerGuard.Status { On = 1, Armed = 1, Backstop = 1 };
        Assert.Equal("", VillagerGuard.Why(true, armed, bodies: true));
        // bodies made in this start, the server world's first Pre not yet run: no reason (the guard arms there)
        Assert.Equal("", VillagerGuard.Why(true, armed with { Armed = 0, Backstop = 0 }, bodies: true));
        Assert.Contains("no villager combat bodies", VillagerGuard.Why(true, armed with { Armed = 0 }, bodies: false));
        // kiln.decisions' death guard not Kiln's (one guard at a time: dev.32's pets), or lowered: no villager fights
        Assert.Contains("death backstop", VillagerGuard.Why(true, armed with { Backstop = 0 }, bodies: true));
        Assert.Contains("is off", VillagerGuard.Why(true, armed with { On = 0 }, bodies: true));
        Assert.Contains("not loaded", VillagerGuard.Why(false, null, bodies: true));
    }

    private sealed class FakePort : VillagerDowning.IPort
    {
        public bool Armed { get; set; } = true;
        public long NowMs { get; set; }
        public long Session { get; set; } = 1;
        public readonly List<VillagerGuard.Downing> Pending = [];
        public readonly Dictionary<EntityId, (uint Mode, bool Targetable)> Modes = [];
        public readonly Dictionary<EntityId, (int Current, int Max)> Healths = [];
        public IReadOnlyList<VillagerGuard.Downing> ReadDowned()
        {
            var l = Pending.ToList();
            Pending.Clear();
            return l;
        }
        public (uint Mode, bool Targetable) ModeOf(EntityId v) => Modes.GetValueOrDefault(v);
        public int SetMode(EntityId v, uint mode, bool targetable)
        {
            Modes[v] = (mode, targetable);
            return VillagerGuard.Ok;
        }
        public (int Current, int Max)? Health(EntityId v) => Healths.TryGetValue(v, out var h) ? h : null;
        public void SetHealth(EntityId v, int value) => Healths[v] = (value, Healths[v].Max);
        public void Down(EntityId v, EntityId by)
        {
            Pending.Add(new VillagerGuard.Downing { Entity = (uint)v.Value, Attacker = (uint)by.Value, HealthBefore = 30, Damage = 29, HealthAfter = 1, Step = 9 });
            Modes[v] = (VillagerGuard.Downed, Modes.GetValueOrDefault(v).Targetable);
            Healths[v] = (1, Healths.TryGetValue(v, out var h) ? h.Max : 3903);
        }
    }

    private static (FakePort Port, List<string> Log) Driver()
    {
        VillagerDowning.Reset();
        var p = new FakePort();
        VillagerDowning.Port = p;
        var log = new List<string>();
        return (p, log);
    }

    [Fact]
    public void A_downed_villager_is_down_for_his_policys_time_then_up_at_its_share_of_his_health_with_its_outcome()
    {
        var (p, log) = Driver();
        void OnStart(VillagerDowning.Down d) => log.Add($"start {d.Villager.Value} by {d.Attacker.Value}");
        void OnEnd(VillagerDowning.Down d, VillagerDownedOutcome o) => log.Add($"end {d.Villager.Value} {o}");
        VillagerDowning.Started += OnStart;
        VillagerDowning.Ended += OnEnd;
        try
        {
            EntityId gunther = new(2022), vukah = new(2023), hannah = new(2024), oscar = new(2025);
            p.Healths[gunther] = (30, 3903);
            VillagerDowning.Fighting(gunther, targetable: true);
            p.Down(gunther, vukah);
            VillagerDowning.Pump();
            Assert.Equal(["start 2022 by 2023"], log);
            Assert.NotNull(VillagerDowning.Of(gunther));
            // the default: 20 s down at 1 health
            p.NowMs = 19_999;
            VillagerDowning.Pump();
            Assert.Equal((1, 3903), p.Healths[gunther]);
            Assert.Equal(VillagerGuard.Downed, p.Modes[gunther].Mode);
            p.NowMs = 20_000;
            VillagerDowning.Pump();
            Assert.Equal((976, 3903), p.Healths[gunther]);  // a quarter of 3903, rounded
            Assert.Equal((VillagerGuard.Civilian, false), p.Modes[gunther]);  // home: a civilian again
            Assert.Equal("end 2022 GoHome", log[^1]);
            Assert.Null(VillagerDowning.Of(gunther));
            // Recover: up at half, fighting again, targetable as he was
            VillagerDowning.SetPolicy(hannah, new VillagerDownedPolicy { Duration = TimeSpan.FromSeconds(5), RecoverHealth = 0.5, Then = VillagerDownedOutcome.Recover });
            VillagerDowning.Fighting(hannah, targetable: false);
            p.Healths[hannah] = (10, 100);
            p.Down(hannah, vukah);
            VillagerDowning.Pump();
            p.NowMs += 5_000;
            VillagerDowning.Pump();
            Assert.Equal((50, 100), p.Healths[hannah]);
            Assert.Equal((VillagerGuard.Fighting, false), p.Modes[hannah]);
            Assert.Equal("end 2024 Recover", log[^1]);
            // StayDown: down until released
            VillagerDowning.SetPolicy(oscar, new VillagerDownedPolicy { Then = VillagerDownedOutcome.StayDown });
            p.Healths[oscar] = (5, 100);
            p.Down(oscar, vukah);
            VillagerDowning.Pump();
            p.NowMs += 3_600_000;
            VillagerDowning.Pump();
            Assert.Equal((1, 100), p.Healths[oscar]);
            Assert.NotNull(VillagerDowning.Of(oscar));
            Assert.True(VillagerDowning.Release(oscar));
            Assert.Equal("end 2025 StayDown", log[^1]);
            Assert.False(VillagerDowning.Release(oscar));
            // a villager gone while down: forgotten, no end
            var count = log.Count;
            p.Down(gunther, vukah);
            VillagerDowning.Pump();
            p.Healths.Remove(gunther);
            p.NowMs += 20_000;
            VillagerDowning.Pump();
            Assert.Equal(count + 1, log.Count);
            Assert.Null(VillagerDowning.Of(gunther));
        }
        finally
        {
            VillagerDowning.Started -= OnStart;
            VillagerDowning.Ended -= OnEnd;
        }
    }

    [Fact]
    public void Downings_belong_to_their_server_world_and_nothing_runs_without_villager_combat_bodies()
    {
        var (p, _) = Driver();
        EntityId gunther = new(2022);
        p.Healths[gunther] = (30, 3903);
        p.Down(gunther, new EntityId(2023));
        VillagerDowning.Pump();
        Assert.NotNull(VillagerDowning.Of(gunther));
        p.Session = 2;  // a client hosts another world: entity 2022 is someone else there
        VillagerDowning.Pump();
        Assert.Null(VillagerDowning.Of(gunther));
        // a start without bodies: the guard's downings are never read
        (p, _) = Driver();
        p.Armed = false;
        p.Down(gunther, new EntityId(2023));
        VillagerDowning.Pump();
        Assert.Null(VillagerDowning.Of(gunther));
        Assert.Single(p.Pending);
        // policies that cannot be carried out are refused
        Assert.Throws<ArgumentException>(() => VillagerDowning.SetPolicy(gunther, new VillagerDownedPolicy { Duration = TimeSpan.Zero }));
        Assert.Throws<ArgumentException>(() => VillagerDowning.SetPolicy(gunther, new VillagerDownedPolicy { RecoverHealth = 0 }));
        Assert.Throws<ArgumentException>(() => VillagerDowning.SetPolicy(gunther, new VillagerDownedPolicy { RecoverHealth = double.NaN }));
        Assert.Throws<ArgumentException>(() => VillagerDowning.SetPolicy(gunther, new VillagerDownedPolicy { Then = (VillagerDownedOutcome)7 }));
        Assert.Same(VillagerDownedPolicy.Default, VillagerDowning.PolicyOf(gunther));
        Assert.Equal(TimeSpan.FromSeconds(20), VillagerDownedPolicy.Default.Duration);
        Assert.Equal(0.25, VillagerDownedPolicy.Default.RecoverHealth);
        Assert.Equal(VillagerDownedOutcome.GoHome, VillagerDownedPolicy.Default.Then);
        VillagerDowning.Port = new FakePort { Armed = false };
        VillagerDowning.Reset();
    }
}
