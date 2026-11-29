// SPDX-License-Identifier: MIT
using System.Text.Json;
using Xunit;

namespace Kiln.Rules.Tests;

/// <summary>PlayerRules.SkillCost (mod API 0.2.30): range, merge as the smallest, the server's minSkillCost floor, JSON.</summary>
public class SkillCostTests
{
    private static readonly EntityId P = new(3);

    private static EffectiveRules Combine(RulesLimits limits, params PlayerRules[] sets) =>
        RulesMath.Combine(P, sets.Select(r => ((RuleSet?)null, r)).ToList(), limits);

    [Fact]
    public void NoRuleIsTheGamesPrice()
    {
        var e = Combine(RulesLimits.Default);
        Assert.Equal(1, e.SkillCost);
        Assert.True(e.IsDefault);
        Assert.Equal(1, Combine(RulesLimits.Default, new PlayerRules { MinStamina = 1 }).SkillCost);
    }

    [Fact]
    public void TheSmallestFactorWins()
    {
        var e = Combine(RulesLimits.Default, new PlayerRules { SkillCost = 0.5 }, new PlayerRules { SkillCost = 1 }, new PlayerRules());
        Assert.Equal(0.5, e.SkillCost);
        Assert.False(e.IsDefault);
        Assert.Contains("skills x0.5", e.ToString());
        e = Combine(RulesLimits.Default, new PlayerRules { SkillCost = 0.5 }, new PlayerRules { SkillCost = 0 });
        Assert.Equal(0, e.SkillCost);
        Assert.Contains("free skills", e.ToString());
    }

    [Theory]
    [InlineData(-0.01)]
    [InlineData(1.01)]
    [InlineData(double.NaN)]
    [InlineData(double.PositiveInfinity)]
    public void OutOfRangeThrows(double v)
    {
        var e = Assert.Throws<ArgumentOutOfRangeException>(() => new PlayerRules { SkillCost = v });
        Assert.Equal("SkillCost", e.ParamName);
        Assert.Throws<ArgumentOutOfRangeException>(() => new PlayerRules() with { SkillCost = v });
    }

    [Fact]
    public void TheServersFloorHoldsAndSaysSo()
    {
        var limits = RulesLimits.Default with { MinSkillCost = 0.5 };
        var e = Combine(limits, new PlayerRules { SkillCost = 0 });
        Assert.Equal(0.5, e.SkillCost);
        Assert.Contains("skillCost", e.Denied);
        // a factor above the floor is untouched and denies nothing
        e = Combine(limits, new PlayerRules { SkillCost = 0.75 });
        Assert.Equal(0.75, e.SkillCost);
        Assert.Empty(e.Denied);
        // minSkillCost 1 turns skill-cost rules off; a bad file value counts as its nearest bound (NaN as the default 0)
        Assert.Equal(1, Combine(RulesLimits.Default with { MinSkillCost = 1 }, new PlayerRules { SkillCost = 0 }).SkillCost);
        Assert.Equal(1, Combine(RulesLimits.Default with { MinSkillCost = 7 }, new PlayerRules { SkillCost = 0 }).SkillCost);
        Assert.Equal(0, Combine(RulesLimits.Default with { MinSkillCost = double.NaN }, new PlayerRules { SkillCost = 0 }).SkillCost);
        Assert.Equal(0, new RulesPolicy().MinSkillCost);
        Assert.Equal(0.25, new RulesPolicy { MinSkillCost = 0.25 }.Limits.MinSkillCost);
    }

    [Fact]
    public void JsonReadsAndWritesItAndNamesABadValue()
    {
        var r = PlayerRules.FromJson("""{ "skillCost": 0.5 }""");
        Assert.Equal(0.5, r.SkillCost);
        Assert.Contains("\"skillCost\": 0.5", r.ToJson());
        Assert.DoesNotContain("skillCost", new PlayerRules().ToJson());
        var e = Assert.Throws<JsonException>(() => PlayerRules.FromJson("""{ "skillCost": 2 }"""));
        Assert.Contains("skillCost", e.Message);
        Assert.Equal(0.5, new PlayerRules().With(r).SkillCost);
        Assert.Equal(0.5, r.With(new PlayerRules { MinMana = 1 }).SkillCost);
    }
}

/// <summary>The rules channel's skill cost fields (appended to message 0 in 0.2.0-dev.31.33) and the saved paid record.</summary>
public class SkillCostWireTests
{
    [Fact]
    public void AnOlderServersMessageMeansTheGamesPriceAndNothingPaid()
    {
        // an older server writes everything up to the glider steering limit, and no more
        var w = new NetWriter();
        w.UInt32(0).Single(1).Single(1).Single(1).Single(0).Single(1).Single(0).Single(0).Single(0).Single(0).Single(0).Single(30);
        var r = new NetReader(w.WrittenSpan);
        var part = RulesNet.PartOf(RulesNet.ReadRules(ref r));
        Assert.Equal(1f, part.SkillCost);
        Assert.Equal(0, part.SkillDiscount);
        Assert.Equal(30f, part.GlideSteerLimit);
    }

    [Fact]
    public void TheFactorAndTheCountGoThroughAndBadValuesAreTheGamesPrice()
    {
        var sent = RulesNativePart.Default with { SkillCost = 0.5f, SkillDiscount = 7 };
        var w = new NetWriter();
        RulesNet.WriteRules(RulesNet.MessageOf(sent), w);
        var r = new NetReader(w.WrittenSpan);
        Assert.Equal(sent, RulesNet.PartOf(RulesNet.ReadRules(ref r)));
        Assert.True(RulesNativePart.Default.IsDefault);
        Assert.False(sent.IsDefault);
        foreach (var bad in new[] { -1f, 2f, float.NaN })
        {
            w = new NetWriter();
            RulesNet.WriteRules(RulesNet.MessageOf(RulesNativePart.Default with { SkillCost = bad, SkillDiscount = -5 }), w);
            r = new NetReader(w.WrittenSpan);
            var got = RulesNet.PartOf(RulesNet.ReadRules(ref r));
            Assert.Equal(1f, got.SkillCost);
            Assert.Equal(0, got.SkillDiscount);
        }
    }

    [Fact]
    public void EffectiveRulesCarryTheFactorToTheClientPart()
    {
        var e = RulesMath.Combine(new EntityId(3), [(null, new PlayerRules { SkillCost = 0 })], RulesLimits.Default);
        Assert.Equal(0f, e.Native.SkillCost);
        Assert.Equal(1f, EffectiveRules.None(new EntityId(3)).Native.SkillCost);
    }

    [Fact]
    public void TheSavedRecordRoundTripsAndIgnoresJunk()
    {
        var rows = new[]
        {
            new RulesSkillCost.Paid { Node = 0xc01ee111, Discount = 2 },
            new RulesSkillCost.Paid { Node = 0xa598792e, Discount = 1 },
            new RulesSkillCost.Paid { Node = 0xa598792e, Discount = 0 },
        };
        var rec = RulesSkillCost.ToRecord(rows);
        Assert.Equal([1, 0], rec.Nodes["0xa598792e"]);
        var back = RulesSkillCost.FromRecord(rec);
        Assert.Equal(rows.OrderBy(p => p.Node).ThenByDescending(p => p.Discount), back.OrderBy(p => p.Node).ThenByDescending(p => p.Discount));
        rec.Nodes["nonsense"] = [3];
        rec.Nodes["0x00000000"] = [3];
        rec.Nodes["0x0000000b"] = [-4, 70000, 5];
        var junk = RulesSkillCost.FromRecord(rec);
        Assert.DoesNotContain(junk, p => p.Node == 0);
        // a row per level: a value that can't be a discount keeps its level's place, at the game's price
        Assert.Equal([0, 0, 5], junk.Where(p => p.Node == 0xb).Select(p => (int)p.Discount));
    }

    [Fact]
    public void EachCharacterHasItsOwnRecord()
    {
        // the game keeps a tree per character: a record kept per account would give one character's discounts to another
        var a = Guid.Parse("0f1e2d3c-4b5a-6978-8796-a5b4c3d2e1f0");
        var b = Guid.Parse("11111111-2222-3333-4444-555555555555");
        Assert.Equal("skillCostPaid:0f1e2d3c4b5a69788796a5b4c3d2e1f0", RulesSkillCost.DataKeyOf(a));
        Assert.NotEqual(RulesSkillCost.DataKeyOf(a), RulesSkillCost.DataKeyOf(b));
        Assert.Equal("skillCostPaid", RulesSkillCost.DataKeyOf(Guid.Empty));  // a build without the character id: the account's
    }
}
