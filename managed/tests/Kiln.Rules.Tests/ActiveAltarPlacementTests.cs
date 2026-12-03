// SPDX-License-Identifier: MIT
using System.Runtime.InteropServices;
using Xunit;

namespace Kiln.Rules.Tests;

public sealed class ActiveAltarPlacementTests
{
    private const ActiveAltarPlacementRules Waivers = ActiveAltarPlacementRules.IgnoreNoBuildZones |
        ActiveAltarPlacementRules.IgnoreWaterSourceLimit | ActiveAltarPlacementRules.IgnoreTameAnimalLimit;

    private static EffectiveRules Combine(RulesLimits limits, params PlayerRules[] sets) =>
        RulesMath.Combine(new EntityId(7), sets.Select(r => ((RuleSet?)null, r)).ToList(), limits);

    [Fact]
    public void ScopedRulesCombineWithoutGrantingGlobalWaivers()
    {
        var a = new PlayerRules { ActiveAltarPlacement = Waivers, IgnoreActiveAltarRemovalInhibitors = true };
        var b = new PlayerRules { ActiveAltarPlacement = ActiveAltarPlacementRules.RequireFullCoverage };
        var both = Combine(RulesLimits.Default, a, b);
        Assert.Equal(Waivers | ActiveAltarPlacementRules.RequireFullCoverage, both.ActiveAltarPlacement);
        Assert.Equal(RulesNative.IgnoreActiveAltarRemoval, both.Native.Flags);
        Assert.False(both.IgnoreNoBuildZones);
        Assert.False(both.IgnoreBasePermissions);
        Assert.False(both.BuildOutsideBases);
        Assert.False(both.KeepBuildsOutsideBases);
        Assert.Equal(1, both.BuildCost);
        Assert.False(both.IsDefault);
        Assert.Equal(a, PlayerRules.FromJson(a.ToJson()));
        Assert.Equal(b.ActiveAltarPlacement, a.With(b).ActiveAltarPlacement);

        var decline = new PlayerRules
        {
            ActiveAltarPlacement = ActiveAltarPlacementRules.None,
            IgnoreActiveAltarRemovalInhibitors = false,
        };
        Assert.True(Combine(RulesLimits.Default, a, b, decline).IsDefault);
        var denyNoBuild = new PlayerRules { IgnoreNoBuildZones = false };
        Assert.Equal(Waivers & ~ActiveAltarPlacementRules.IgnoreNoBuildZones,
            Combine(RulesLimits.Default, a, denyNoBuild).ActiveAltarPlacement);
    }

    [Fact]
    public void PolicyAndNativeAvailabilityApplyIndependently()
    {
        var policy = RulesLimits.Default with { AllowIgnoreNoBuildZones = false, AllowIgnoreActiveAltarRemovalInhibitors = false };
        var a = new PlayerRules { ActiveAltarPlacement = Waivers, IgnoreActiveAltarRemovalInhibitors = true };
        var held = Combine(policy, a);
        Assert.Equal(Waivers & ~ActiveAltarPlacementRules.IgnoreNoBuildZones, held.ActiveAltarPlacement);
        Assert.False(held.IgnoreActiveAltarRemovalInhibitors);
        Assert.Contains("activeAltarPlacement", held.Denied);
        Assert.Contains("ignoreActiveAltarRemovalInhibitors", held.Denied);

        var unsupported = RulesCrafting.Supported(Combine(RulesLimits.Default, a), RulesNative.HookActiveAltarRemoval);
        Assert.True(unsupported.IgnoreActiveAltarRemovalInhibitors);
        Assert.Equal(ActiveAltarPlacementRules.None, unsupported.ActiveAltarPlacement);
        Assert.Contains("activeAltarPlacementUnavailable", unsupported.Denied);
    }

    [Fact]
    public void WireAppendsScopeAndDefaultsAnOlderMessage()
    {
        var part = RulesNativePart.Default with { ActiveAltarPlacement = Waivers, FallSpeed = 0.5f };
        var w = new NetWriter();
        RulesNet.WriteRules(RulesNet.MessageOf(part), w);
        var body = w.ToArray();
        Assert.Equal(76, body.Length);
        Assert.Equal((uint)Waivers, BitConverter.ToUInt32(body, 72));
        Assert.Equal(72, Marshal.OffsetOf<RulesNative.Player>(nameof(RulesNative.Player.ActiveAltarPlacement)).ToInt32());
        var fresh = new NetReader(body);
        Assert.Equal(part, RulesNet.PartOf(RulesNet.ReadRules(ref fresh)));
        for (var padding = 0; padding < 4; padding++)
        {
            var older = new NetReader(body[..72].Concat(new byte[padding]).ToArray());
            Assert.Equal(part with { ActiveAltarPlacement = ActiveAltarPlacementRules.None }, RulesNet.PartOf(RulesNet.ReadRules(ref older)));
        }
    }
}
