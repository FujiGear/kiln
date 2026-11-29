// SPDX-License-Identifier: MIT
using System.Text.Json.Nodes;
using Kiln.TestKit;
using Xunit;
using Server = Kiln.Admin.Tests.GodReleaseScenarios.Server;

namespace Kiln.Admin.Tests;

/// <summary>Kiln.Admin's per-player powers (powers_get / powers_set, and god through them): they are the player's and end
/// when the player leaves. The real mod in a KilnHarness, over KAP/1 (GodReleaseTests' server), each scenario in its own
/// load context.</summary>
public sealed class PowersTests
{
    [Fact]
    public void Powers_end_when_the_player_leaves_and_never_pass_to_the_next_player_in_the_slot() =>
        GodReleaseTests.RunIsolated(nameof(PowersScenarios.LeaveAndReuse), typeof(PowersScenarios));

    [Fact]
    public void God_goes_through_the_powers_rule_set() =>
        GodReleaseTests.RunIsolated(nameof(PowersScenarios.GodIsARuleSet), typeof(PowersScenarios));

    [Fact]
    public void The_heal_aura_heals_players_within_12_m_every_2_s() =>
        GodReleaseTests.RunIsolated(nameof(PowersScenarios.Aura), typeof(PowersScenarios));

    [Fact]
    public void Bad_switches_are_refused_and_change_nothing() =>
        GodReleaseTests.RunIsolated(nameof(PowersScenarios.BadSwitches), typeof(PowersScenarios));
}

public static class PowersScenarios
{
    private static JsonObject All(EntityId e, bool on) => new()
    {
        ["entity"] = e.Value, ["god"] = on, ["stamina"] = on, ["mana"] = on, ["noFall"] = on, ["aura"] = on,
    };

    private static void Expect(JsonObject p, bool on)
    {
        foreach (var k in new[] { "god", "stamina", "mana", "noFall", "aura" })
            Assert.True(p[k]!.GetValue<bool>() == on, $"{k} should be {on}: {p.ToJsonString()}");
    }

    public static void LeaveAndReuse()
    {
        using var s = new Server();
        var k = s.K;
        var alice = k.Players.Join("Alice", position: new WorldPosition(100, 50, 100));
        k.Step();
        k.Combat.SetHealth(alice.Entity, 100, 100);
        Expect(s.Ok("powers_set", All(alice.Entity, true)), true);
        k.Step(30);
        Expect(s.Ok("powers_get", new JsonObject { ["entity"] = alice.Entity.Value }), true);
        var eff = k.Run(() => Rules.Of(alice.Entity));
        Assert.True(eff.Invulnerable && eff.NoFallDamage && eff.MinStamina == 1 && eff.MinMana == 1, eff.ToString());
        Assert.True(s.God(alice.Entity));

        alice.Leave();
        k.Step(2);
        Assert.False(s.God(alice.Entity), "god mode outlived its player");
        var bob = k.Players.Join("Bob", position: new WorldPosition(100, 50, 100));
        k.Step(2);
        Assert.Equal(alice.Entity, bob.Entity);
        k.Combat.SetHealth(bob.Entity, 100, 100);
        Expect(s.Ok("powers_get", new JsonObject { ["entity"] = bob.Entity.Value }), false);
        Assert.True(k.Run(() => Rules.Of(bob.Entity)).IsDefault, "Bob got Alice's rules");
        Assert.DoesNotContain(k.Run(() => Rules.Active), r => r.Label == "kiln-admin:powers");
        Assert.False(s.God(bob.Entity));
        k.Combat.Hit(bob.Entity, 30);
        k.Step(60);  // no aura either: Bob stays hurt
        Assert.Equal(70, k.Combat.Health(bob.Entity)!.Current);
        Assert.True(k.HasLog("powers of Alice"), k.DumpLogs());
    }

    public static void GodIsARuleSet()
    {
        using var s = new Server();
        var k = s.K;
        var alice = k.Players.Join("Alice");
        k.Step();
        k.Combat.SetHealth(alice.Entity, 100, 100);
        Assert.True(s.Ok("god", new JsonObject { ["entity"] = alice.Entity.Value, ["on"] = true })["god"]!.GetValue<bool>());
        var set = k.Run(() => Assert.Single(Rules.Active, r => r.Label == "kiln-admin:powers"));
        Assert.Equal("kiln-admin", set.Owner);
        Assert.True(set.Rules.Invulnerable);
        var p = s.Ok("powers_get", new JsonObject { ["entity"] = alice.Entity.Value });
        Assert.True(p["god"]!.GetValue<bool>());
        Assert.False(p["stamina"]!.GetValue<bool>());
        // the toggle (no "on") turns it off again, and the rule set ends
        Assert.False(s.Ok("god", new JsonObject { ["entity"] = alice.Entity.Value })["god"]!.GetValue<bool>());
        Assert.False(set.Active);
        Assert.False(s.God(alice.Entity));
        // powers_set keeps what it is not sent
        s.Ok("powers_set", new JsonObject { ["entity"] = alice.Entity.Value, ["stamina"] = true });
        p = s.Ok("powers_set", new JsonObject { ["entity"] = alice.Entity.Value, ["mana"] = true });
        Assert.True(p["stamina"]!.GetValue<bool>() && p["mana"]!.GetValue<bool>() && !p["god"]!.GetValue<bool>());
    }

    public static void Aura()
    {
        using var s = new Server();
        var k = s.K;
        var admin = k.Players.Join("Admin", position: new WorldPosition(100, 50, 100));
        var near = k.Players.Join("Near", position: new WorldPosition(108, 50, 106));   // 10 m away
        var far = k.Players.Join("Far", position: new WorldPosition(115, 50, 100));     // 15 m away
        k.Step(2);
        k.Combat.SetHealth(admin.Entity, 50, 100);
        k.Combat.SetHealth(near.Entity, 50, 200);
        k.Combat.SetHealth(far.Entity, 50, 100);
        s.Ok("powers_set", new JsonObject { ["entity"] = admin.Entity.Value, ["aura"] = true });
        var nearAt = k.Combat.Health(near.Entity)!.Current;
        k.Step(49 * 3);
        // 4 % of the maximum every 2 s: 8 a time for Near (200), 4 for the admin (100); none for Far
        Assert.InRange(k.Combat.Health(near.Entity)!.Current - nearAt, 16, 32);
        Assert.Equal(0, (k.Combat.Health(near.Entity)!.Current - nearAt) % 8);
        Assert.True(k.Combat.Health(admin.Entity)!.Current > 50);
        Assert.Equal(50, k.Combat.Health(far.Entity)!.Current);
        // aura off: nobody heals any more
        s.Ok("powers_set", new JsonObject { ["entity"] = admin.Entity.Value, ["aura"] = false });
        var stop = k.Combat.Health(near.Entity)!.Current;
        k.Step(49 * 2);
        Assert.Equal(stop, k.Combat.Health(near.Entity)!.Current);
    }

    public static void BadSwitches()
    {
        using var s = new Server();
        var k = s.K;
        var alice = k.Players.Join("Alice");
        k.Step();
        k.Combat.SetHealth(alice.Entity, 100, 100);
        foreach (var bad in new JsonNode?[] { "yes", 1, new JsonObject() })
        {
            var r = s.Kap.Call("powers_set", new JsonObject { ["entity"] = alice.Entity.Value, ["god"] = bad?.DeepClone() }, () => k.Step());
            Assert.False(r["ok"]!.GetValue<bool>(), r.ToJsonString());
            Assert.Contains("god must be true or false", r["error"]!.GetValue<string>());
        }
        var g = s.Kap.Call("god", new JsonObject { ["entity"] = alice.Entity.Value, ["on"] = "on" }, () => k.Step());
        Assert.False(g["ok"]!.GetValue<bool>());
        Expect(s.Ok("powers_get", new JsonObject { ["entity"] = alice.Entity.Value }), false);
        Assert.False(s.God(alice.Entity));
        var gone = s.Kap.Call("powers_get", new JsonObject { ["entity"] = 999 }, () => k.Step());
        Assert.False(gone["ok"]!.GetValue<bool>());
    }
}
