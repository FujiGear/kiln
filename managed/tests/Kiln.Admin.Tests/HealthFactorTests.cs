// SPDX-License-Identifier: MIT
// Health factors (Ops.Creatures.cs HealthFactors): health ×h is 1/h of every hit's damage, the fraction a hit leaves
// carried to the next one, for any number of creatures; and a server without Kiln.Combat's hits refuses the
// factor instead of saving one that does nothing.
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Admin.Tests;

public sealed class HealthFactorTests
{
    private static EntityRef Creature(uint id) => new(new EntityId(id), 7);

    [Fact]
    public void Health_x2_halves_each_hit_and_carries_the_half_points_to_the_next()
    {
        var f = new HealthFactors();
        f.Add(Creature(10), 2);
        Assert.Equal(2, f.Scale(new EntityId(10), 5));   // 2.5: 2 now, 0.5 carried
        Assert.Equal(3, f.Scale(new EntityId(10), 5));   // 2.5 + 0.5
        Assert.Equal(20, f.Scale(new EntityId(10), 40));
        Assert.Null(f.Scale(new EntityId(11), 40));      // no factor: the hit is left alone
    }

    [Fact]
    public void Health_below_1_multiplies_the_damage()
    {
        var f = new HealthFactors();
        f.Add(Creature(10), 0.25);
        Assert.Equal(40, f.Scale(new EntityId(10), 10));
        Assert.Equal(0, f.Scale(new EntityId(10), -3));  // the event's amount is never negative; nor is ours
    }

    [Fact]
    public void Many_hits_add_up_to_the_total_over_the_factor()
    {
        var f = new HealthFactors();
        f.Add(Creature(10), 3);
        var total = 0;
        for (var i = 0; i < 1000; i++) total += f.Scale(new EntityId(10), 7)!.Value;
        Assert.Equal(7000 / 3, total);
    }

    [Fact]
    public void A_factor_of_1_is_none_and_any_number_of_creatures_can_have_one()
    {
        var f = new HealthFactors();
        f.Add(Creature(10), 2);
        f.Add(Creature(10), 1);
        Assert.Null(f.FactorOf(new EntityId(10)));
        // no count limit of Kiln's (it was 1024): past kiln.combat's 4096-entity hold filter every hit is held instead
        for (uint i = 1; i <= 5000; i++) f.Add(Creature(1000 + i), 2);
        f.Add(Creature(1001), 4);  // one it has: replaced
        Assert.Equal(4, f.FactorOf(new EntityId(1001)));
        Assert.Equal(5000, f.Count);
        f.Add(Creature(99), 100);  // a boss tier: each hit does 1/100
        Assert.Equal(1, f.Scale(new EntityId(99), 150));
    }

    [Fact]
    public void Nonsense_factors_are_refused()
    {
        var f = new HealthFactors();
        foreach (var bad in new[] { 0, -1, double.NaN, double.PositiveInfinity })
            Assert.Throws<ArgumentOutOfRangeException>(() => f.Add(Creature(10), bad));
    }

    [Fact]
    public void Gone_creatures_are_forgotten()
    {
        var f = new HealthFactors();
        f.Add(Creature(10), 2);
        f.Add(Creature(11), 2);
        Assert.Equal(1, f.Prune(r => r.Id.Value == 11));
        Assert.Equal([new EntityId(11)], f.Entities);
        Assert.True(f.Remove(new EntityId(11)));
        Assert.Equal(0, f.Count);
    }

    [Fact]
    public void A_server_without_combat_hits_refuses_a_health_factor_but_keeps_level_and_damage()
    {
        CreatureOrders.CheckHealth = () => "health needs Kiln.Combat's hits";
        try
        {
            static JsonObject Req(string extra) => (JsonObject)JsonNode.Parse("""{"name":"Wolves","what":"Enemy_Wolf","x":1,"y":2,"z":3""" + extra + "}")!;
            Assert.Contains("Kiln.Combat's hits", Assert.Throws<AdminError>(() => SpawnerSpec.Parse(Req(""","health":2"""))).Message);
            Assert.Null(SpawnerSpec.Parse(Req(""","health":1""")).Health);  // the game's: nothing to apply
            var s = SpawnerSpec.Parse(Req(""","level":20,"damage":2"""));
            Assert.Equal(20, s.Level);
            Assert.Equal(2, s.Damage);
        }
        finally
        {
            CreatureOrders.CheckHealth = null;
        }
    }
}
