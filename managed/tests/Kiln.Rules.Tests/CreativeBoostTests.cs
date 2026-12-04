// SPDX-License-Identifier: MIT
using System.Reflection;
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Rules.Tests;

/// <summary>The glider boost strength (since 0.2.0-dev.32.17): x1 is the boost as before, up to x50; the creative preset's
/// glideBoost.maxStrength caps it; the player's game keeps the pick per world and character and sends it to the server.</summary>
[Collection(nameof(CreativeFlameTests))]
public sealed unsafe class CreativeBoostTests : IDisposable
{
    private static readonly EntityId P = new(77);
    private static readonly CreativePlace A1 = new("0f6c1d2e-world-a", Guid.Parse("11111111-1111-1111-1111-111111111111"));
    private static readonly CreativePlace A2 = A1 with { Character = Guid.Parse("22222222-2222-2222-2222-222222222222") };

    private static EffectiveRules Combine(params PlayerRules[] rules) =>
        RulesMath.Combine(P, rules.Select(r => ((RuleSet?)null, r)).ToList(), RulesLimits.Default);

    private static GlideBoostRule At(double strength) => GlideBoostRule.Default with { Strength = strength };

    // ---- the rules: strength 1 is today's boost, more multiplies it, the bounds hold ----

    [Fact]
    public void StrengthOneIsTodaysBoostExactly()
    {
        Assert.Equal(1, GlideBoostRule.Default.Strength);
        Assert.Same(GlideBoostRule.Default, GlideBoostRule.Default.Strengthened());
        var e = Combine(PlayerRules.Creative);
        Assert.Equal(GlideBoostRule.Default, e.GlideBoost);
        var n = e.Native;
        Assert.Equal((15f, 35f, 0f, 8f, 15f), (n.GlideThrust, n.GlideMaxSpeed, n.GlideLift, n.GlideCoast, n.GlideClimb));
        Assert.Equal(e.Native, Combine(PlayerRules.Creative with { GlideBoost = At(1) }).Native);
        // a mod's boost at strength 1: the values 0.2.0-dev.32.15 gave (only maxGlideSpeed holds the speeds; the native
        // side holds the accelerations at 100 m/s², as before, since nothing marks them a strength's)
        var mod = Combine(new PlayerRules { GlideBoost = new GlideBoostRule { Thrust = 500, Coast = 300, Lift = 101, MaxSpeed = 120 } });
        Assert.Equal((500, 60, 101, 300), (mod.GlideBoost!.Thrust, mod.GlideBoost.MaxSpeed, mod.GlideBoost.Lift, mod.GlideBoost.Coast));
        Assert.Equal((500f, 60f, 101f, 300f), (mod.Native.GlideThrust, mod.Native.GlideMaxSpeed, mod.Native.GlideLift, mod.Native.GlideCoast));
        Assert.Equal(0u, mod.Native.Flags & RulesNative.GlideStrength);
        Assert.Equal(0u, e.Native.Flags & RulesNative.GlideStrength);
        Assert.DoesNotContain("strength", Combine(PlayerRules.Creative).ToString(), StringComparison.Ordinal);
    }

    private static RulesLimits Explicit(double maxGlideSpeed) => RulesLimits.Default with { MaxGlideSpeed = maxGlideSpeed };

    private static EffectiveRules Held(RulesLimits limits, params PlayerRules[] rules) =>
        RulesMath.Combine(P, rules.Select(r => ((RuleSet?)null, r)).ToList(), limits);

    [Fact]
    public void AnExplicitMaxGlideSpeedHoldsTheFinalSpeed_TheDefaultLeavesOnlyTheStrengthCap()
    {
        Assert.False(RulesLimits.Default.GlideSpeedExplicit);  // rules.json's default 60 m/s
        Assert.True(Explicit(100).GlideSpeedExplicit);
        Assert.True(Explicit(59.5).GlideSpeedExplicit);
        // the default holds the strength-1 boost as before, and the strength multiplies it with only its own cap on top
        Assert.Equal(1750, Held(RulesLimits.Default, PlayerRules.Creative with { GlideBoost = At(50) }).GlideBoost!.MaxSpeed);
        // an explicit 100 m/s: the strength stops where the boost's top speed reaches it (x2 of 35 m/s), every value with it
        var x = Held(Explicit(100), PlayerRules.Creative with { GlideBoost = At(50) }).GlideBoost!;
        Assert.Equal((2, 30, 70, 16, 30), (x.Strength, x.Thrust, x.MaxSpeed, x.Coast, x.Climb));
        // an explicit limit under the boost's own top: x1, exactly the strength-1 boost held as before
        var low = Held(Explicit(30), PlayerRules.Creative with { GlideBoost = At(50) });
        Assert.Equal(Held(Explicit(30), PlayerRules.Creative), low);
        Assert.Equal((1, 30, 15), (low.GlideBoost!.Strength, low.GlideBoost.MaxSpeed, low.GlideBoost.Climb));
        Assert.Equal(0u, low.Native.Flags & RulesNative.GlideStrength);
        // whatever the boosts, strengths and limit: never faster, nor climbing faster, than an explicit maxGlideSpeed
        var boosts = new[]
        {
            GlideBoostRule.Default, new GlideBoostRule { Thrust = 400, MaxSpeed = 120, Climb = 120, Coast = 300, Lift = 50 },
            new GlideBoostRule { MaxSpeed = 0.3, Climb = 0 }, new GlideBoostRule { MaxSpeed = 0, Climb = 0, Thrust = 15 },
        };
        foreach (var limit in new[] { 0, 0.5, 10, 34.9, 35, 59.9, 60.1, 70, 100, 119.9, 120, 500 })
            foreach (var strength in new double[] { 1, 2, 3, 7, 25, 50 })
                foreach (var boost in boosts)
                {
                    var e = Held(Explicit(limit), new PlayerRules { GlideBoost = boost with { Strength = strength } },
                        new PlayerRules { GlideBoost = GlideBoostRule.Default with { Strength = strength } });
                    var top = Math.Clamp(limit, 0, GlideBoostRule.SpeedLimit);
                    Assert.True(e.GlideBoost!.MaxSpeed <= top && e.GlideBoost.Climb <= top, $"{limit} m/s, x{strength}, {boost}: {e.GlideBoost}");
                    Assert.True(e.Native.GlideMaxSpeed <= (float)top && e.Native.GlideClimb <= (float)top, $"{limit} m/s, x{strength}: {e.Native}");
                    Assert.Equal(e.GlideBoost.Strength > 1 ? RulesNative.GlideStrength : 0u, e.Native.Flags & RulesNative.GlideStrength);
                }
    }

    [Fact]
    public void OnlyAStrongerBoostCarriesTheNativeStrengthFlag()
    {
        Assert.Equal(0x800000u, RulesNative.GlideStrength);  // kiln_rules.h KILN_RULES_GLIDE_STRENGTH
        Assert.Equal(0u, Combine(new PlayerRules()).Native.Flags & RulesNative.GlideStrength);
        Assert.Equal(0u, Combine(PlayerRules.Creative with { GlideBoost = At(1) }).Native.Flags & RulesNative.GlideStrength);
        var x2 = Combine(PlayerRules.Creative with { GlideBoost = At(2) }).Native;
        Assert.Equal(RulesNative.GlideStrength | RulesNative.GlideBoost, x2.Flags & (RulesNative.GlideStrength | RulesNative.GlideBoost));
        // it rides kiln:rules to the player's prediction as every flag does, and goes with the rest of the glide
        Assert.Equal(x2.Flags, RulesNet.PartOf(RulesNet.MessageOf(x2)).Flags);
        Assert.Equal(0u, x2.WithoutGlide.Flags & RulesNative.GlideStrength);
        Assert.Equal(0u, x2.WithoutPredicted.Flags & RulesNative.GlideStrength);
    }

    [Fact]
    public void AStrengthMultipliesTheBoostAfterTheServersSpeedLimit()
    {
        var x10 = Combine(PlayerRules.Creative with { GlideBoost = At(10) });
        Assert.Equal(10, x10.GlideBoost!.Strength);
        var n = x10.Native;
        Assert.Equal((150f, 350f, 0f, 80f, 150f), (n.GlideThrust, n.GlideMaxSpeed, n.GlideLift, n.GlideCoast, n.GlideClimb));
        Assert.Contains("(strength x10)", x10.ToString(), StringComparison.Ordinal);
        var x50 = Combine(PlayerRules.Creative with { GlideBoost = At(50) }).Native;
        Assert.Equal((750f, 1750f, 400f, 750f), (x50.GlideThrust, x50.GlideMaxSpeed, x50.GlideCoast, x50.GlideClimb));
        // rules.json's default maxGlideSpeed (60) holds the boost before the strength multiplies it
        var mod = Combine(new PlayerRules { GlideBoost = new GlideBoostRule { MaxSpeed = 100, Climb = 100, Strength = 5 } }).GlideBoost!;
        Assert.Equal((300, 300), (mod.MaxSpeed, mod.Climb));
        // one the server set itself holds the final speed too (AnExplicitMaxGlideSpeedHoldsTheFinalSpeed)
        var held = RulesMath.Combine(P, [(null, PlayerRules.Creative with { GlideBoost = At(5) })], RulesLimits.Default with { MaxGlideSpeed = 10 });
        Assert.Equal((10, 10, 1), (held.GlideBoost!.MaxSpeed, held.GlideBoost.Climb, held.GlideBoost.Strength));
        // the bounds: 50 x the strength-1 bounds (120 m/s, 100 m/s²) at most, whatever the values
        var most = Combine(new PlayerRules { GlideBoost = new GlideBoostRule { Thrust = 1e9, MaxSpeed = 120, Lift = 1e9, Coast = 1e9, Climb = 120, Strength = 50 } },
            new PlayerRules { GlideBoost = new GlideBoostRule() }).Native;
        Assert.Equal((5000f, 1750f, 5000f, 5000f, 1750f), (most.GlideThrust, most.GlideMaxSpeed, most.GlideLift, most.GlideCoast, most.GlideClimb));
        // two owners: the most generous strength, as every other boost value
        Assert.Equal(10, Combine(PlayerRules.Creative with { GlideBoost = At(4) }, new PlayerRules { GlideBoost = At(10) }).GlideBoost!.Strength);
        // allowGlideBoost false still takes the whole boost away
        Assert.Null(RulesMath.Combine(P, [(null, PlayerRules.Creative with { GlideBoost = At(50) })], RulesLimits.Default with { AllowGlideBoost = false }).GlideBoost);
    }

    [Theory]
    [InlineData(double.NaN, 1)]
    [InlineData(double.NegativeInfinity, 1)]
    [InlineData(0, 1)]
    [InlineData(1.4, 1)]
    [InlineData(2.6, 3)]
    [InlineData(50, 50)]
    [InlineData(1e9, 50)]
    [InlineData(double.PositiveInfinity, 50)]
    public void AStrengthIsAWholeNumberFromOneToFifty(double asked, double used)
    {
        Assert.Equal(used, GlideBoostRule.CleanStrength(asked));
        var e = Combine(PlayerRules.Creative with { GlideBoost = At(asked) });
        Assert.Equal(used, e.GlideBoost!.Strength);
        Assert.All(new[] { e.Native.GlideThrust, e.Native.GlideMaxSpeed, e.Native.GlideCoast, e.Native.GlideClimb }, v => Assert.True(float.IsFinite(v)));
    }

    [Fact]
    public void TheCapIsTheCreativePresetsMaxStrength_AndTheStrengthIsNeverJson()
    {
        var preset = PlayerRules.FromJson("{ \"glideBoost\": { \"thrust\": 15, \"maxStrength\": 10 } }");
        Assert.Equal(10, preset.GlideBoost!.MaxStrength);
        Assert.Equal(10, preset.GlideBoost.StrengthCap);
        Assert.Empty(preset.Problems());
        Assert.Equal(GlideBoostRule.StrengthLimit, GlideBoostRule.Default.StrengthCap);  // left out: 50
        foreach (var bad in new[] { "0.5", "51", "\"NaN\"", "-1" })
            Assert.Contains(PlayerRules.FromJson($"{{ \"glideBoost\": {{ \"maxStrength\": {bad} }} }}").Problems(),
                p => p.StartsWith("glideBoost.maxStrength", StringComparison.Ordinal));
        // Kiln's default creative.json is unchanged: no maxStrength in it, and a strength never reaches a file
        Assert.DoesNotContain("trength", PlayerRules.Creative.ToJson(), StringComparison.Ordinal);
        Assert.DoesNotContain("trength", (PlayerRules.Creative with { GlideBoost = At(20) }).ToJson(), StringComparison.Ordinal);
        Assert.Throws<System.Text.Json.JsonException>(() => PlayerRules.FromJson("{ \"glideBoost\": { \"strength\": 10 } }"));
    }

    // ---- the server: Creative's rule set carries the strength, held to the preset's cap ----

    private static FieldInfo Field(Type t, string name) => t.GetField(name, BindingFlags.Static | BindingFlags.NonPublic)!;
    private static T Get<T>(Type t, string name) => (T)Field(t, name).GetValue(null)!;

    [System.Runtime.InteropServices.UnmanagedCallersOnly(CallConvs = [typeof(System.Runtime.CompilerServices.CallConvCdecl)])]
    private static int Status(RulesNative.Status* s) { s->Hooks = uint.MaxValue; return 0; }
    [System.Runtime.InteropServices.UnmanagedCallersOnly(CallConvs = [typeof(System.Runtime.CompilerServices.CallConvCdecl)])]
    private static int SetNative(uint _, RulesNative.Player* rules) => 0;
    [System.Runtime.InteropServices.UnmanagedCallersOnly(CallConvs = [typeof(System.Runtime.CompilerServices.CallConvCdecl)])]
    private static int LocalNative(RulesNative.Player* rules) => 0;

    // Creative mode on for P with `preset` (as CreativeEffectsIntegrationTests set it up)
    private sealed class Server : IDisposable
    {
        public readonly RuleSet Set;
        private readonly RulesNative.Table* _table;
        private readonly object? _previousTable, _started, _limits, _retiring;
        private readonly Func<CreativeManagedSupport>? _managedProbe;

        public Server(PlayerRules? preset = null, RulesLimits? limits = null)
        {
            Creative.Forget();
            _managedProbe = CreativeEffects.ManagedProbe;
            CreativeEffects.ManagedProbe = () => new(true, true, true, true);
            _started = Field(typeof(RulesRuntime), "_started").GetValue(null);
            _retiring = Field(typeof(RulesRuntime), "_retiring").GetValue(null);
            _limits = Field(typeof(RulesRuntime), "_limits").GetValue(null);
            Field(typeof(RulesRuntime), "_retiring").SetValue(null, 1);
            Field(typeof(RulesRuntime), "_started").SetValue(null, false);
            Field(typeof(RulesRuntime), "_limits").SetValue(null, limits ?? RulesLimits.Default);
            _previousTable = Field(typeof(RulesNative), "_t").GetValue(null);
            _table = (RulesNative.Table*)System.Runtime.InteropServices.NativeMemory.AllocZeroed((nuint)sizeof(RulesNative.Table));
            _table->GetStatus = &Status;
            _table->Set = &SetNative;
            _table->SetLocal = &LocalNative;
            Field(typeof(RulesNative), "_t").SetValue(null, Pointer.Box(_table, Field(typeof(RulesNative), "_t").FieldType));
            Get<HashSet<EntityId>>(typeof(RulesRuntime), "Characters").Add(P);
            var rules = PlayerRules.CreativeExtras.With(preset ?? PlayerRules.Creative);
            Set = new(RuleScope.ForPlayer(P), rules, "kiln", "creative", null);
            Get<List<RuleSet>>(typeof(RulesRuntime), "SetsList").Add(Set);
            Get<Dictionary<EntityId, RuleSet>>(typeof(Creative), "Sets")[P] = Set;
            Get<Dictionary<EntityId, PlayerRules>>(typeof(Creative), "Defaults")[P] = rules;
        }

        public CreativeEffectState Row => Creative.Effects(P).Single(e => e.Name == "glider-boost");

        // rules.json changed (the runtime follows the file within a second)
        public static void Limits(RulesLimits limits) => Field(typeof(RulesRuntime), "_limits").SetValue(null, limits);

        public void Dispose()
        {
            Get<List<RuleSet>>(typeof(RulesRuntime), "SetsList").Remove(Set);
            Get<HashSet<EntityId>>(typeof(RulesRuntime), "Characters").Remove(P);
            Get<Dictionary<EntityId, HashSet<(long, int)>>>(typeof(RulesRuntime), "Spent").Remove(P);
            Creative.Forget();
            CreativeMenu.OnDisconnected();
            CreativeEffects.ManagedProbe = _managedProbe;
            Field(typeof(RulesRuntime), "_started").SetValue(null, _started);
            Field(typeof(RulesRuntime), "_retiring").SetValue(null, _retiring);
            Field(typeof(RulesRuntime), "_limits").SetValue(null, _limits);
            Field(typeof(RulesNative), "_t").SetValue(null, _previousTable);
            System.Runtime.InteropServices.NativeMemory.Free(_table);
        }
    }

    [Fact]
    public void TheServerAppliesThePickToCreativesBoostAndKeepsItWhileTheSwitchIsOff()
    {
        using var s = new Server();
        Assert.Equal((1, 50), CreativeText.Boost(s.Row.Effective));
        var r = Creative.SetBoostStrength(P, 20);
        Assert.True(r.Ok, r.Message);
        Assert.Equal("Glider boost strength x20.", r.Message);
        Assert.Equal(20, s.Set.Rules.GlideBoost!.Strength);
        Assert.Equal(700f, RulesRuntime.Fresh(P).Native.GlideMaxSpeed);  // 35 m/s x 20, what kiln:rules sends the player's game
        Assert.Equal((20, 50), CreativeText.Boost(s.Row.Effective));
        Assert.Equal("20x strength", CreativeText.Value("glider-boost", s.Row.Effective));
        Assert.Matches(@"Glider boost strength: .+ x20\.", Creative.Status());
        // the switch off and on again: the strength comes back with the boost
        Assert.True(Creative.SetEffect(P, "glider-boost", false).Ok);
        Assert.Null(s.Set.Rules.GlideBoost);
        Assert.Null(CreativeText.Value("glider-boost", s.Row.Effective));  // no strength to show while it is off
        Assert.Equal((20, 50), CreativeText.Boost(s.Row.Effective));       // the slider keeps it
        Assert.True(Creative.SetEffect(P, "glider-boost", true).Ok);
        Assert.Equal(20, s.Set.Rules.GlideBoost!.Strength);
        // back to x1: today's boost exactly
        Assert.True(Creative.SetBoostStrength(P, 1).Ok);
        Assert.Equal(GlideBoostRule.Default, s.Set.Rules.GlideBoost);
        Assert.Equal(35f, RulesRuntime.Fresh(P).Native.GlideMaxSpeed);
        Assert.DoesNotContain("Glider boost strength", Creative.Status(), StringComparison.Ordinal);
    }

    [Fact]
    public void ThePresetsMaxStrengthHoldsThePick()
    {
        using var s = new Server(PlayerRules.Creative with { GlideBoost = GlideBoostRule.Default with { MaxStrength = 10 } });
        Assert.Equal((1, 10), CreativeText.Boost(s.Row.Effective));
        var r = Creative.SetBoostStrength(P, 50);
        Assert.True(r.Ok);
        Assert.Equal("Glider boost strength x10: this server allows up to x10.", r.Message);
        Assert.Equal(10, s.Set.Rules.GlideBoost!.Strength);
        Assert.Equal(350f, RulesRuntime.Fresh(P).Native.GlideMaxSpeed);
        Assert.Equal((10, 10), CreativeText.Boost(s.Row.Effective));
        Assert.Contains(" x10 (picked x50; the server's cap holds it).", Creative.Status(), StringComparison.Ordinal);
    }

    [Fact]
    public void TheCapNeverPassesWhatTheServerLimitsExplicitly()
    {
        using (var s = new Server(limits: Explicit(100)))
        {
            // rules.json's maxGlideSpeed 100: no strength past x2 of Creative's 35 m/s, and the panel says so
            Assert.Equal((1, 2), CreativeText.Boost(s.Row.Effective));
            var r = Creative.SetBoostStrength(P, 50);
            Assert.True(r.Ok, r.Message);
            Assert.Equal("Glider boost strength x2: this server allows up to x2.", r.Message);
            Assert.Equal((2, 70f), (RulesRuntime.Fresh(P).GlideBoost!.Strength, RulesRuntime.Fresh(P).Native.GlideMaxSpeed));
            Assert.Equal((2, 2), CreativeText.Boost(s.Row.Effective));
            Assert.Contains(" x2 (picked x50; ", Creative.Status(), StringComparison.Ordinal);
            // the owner takes the limit out again: the pick applies in full, with nothing to ask again
            Server.Limits(RulesLimits.Default);
            Assert.Equal((50, 1750f), (RulesRuntime.Fresh(P).GlideBoost!.Strength, RulesRuntime.Fresh(P).Native.GlideMaxSpeed));
            Assert.Equal((50, 50), CreativeText.Boost(s.Row.Effective));
            // and lowers it under Creative's own top: x1, today's boost held as before
            Server.Limits(Explicit(20));
            Assert.Equal((1, 20f), (RulesRuntime.Fresh(P).GlideBoost!.Strength, RulesRuntime.Fresh(P).Native.GlideMaxSpeed));
            Assert.Equal((1, 1), CreativeText.Boost(s.Row.Effective));
            // the boost not allowed at all: x1
            Server.Limits(RulesLimits.Default with { AllowGlideBoost = false });
            Assert.Equal((1, 1), CreativeText.Boost(s.Row.Effective));
        }
        // the preset's maxStrength and an explicit maxGlideSpeed: the lower of the two
        using (var s = new Server(PlayerRules.Creative with { GlideBoost = GlideBoostRule.Default with { MaxStrength = 10 } }, Explicit(120)))
        {
            Assert.Equal((1, 3), CreativeText.Boost(s.Row.Effective));
            Assert.True(Creative.SetBoostStrength(P, 10).Ok);
            Assert.Equal(105f, RulesRuntime.Fresh(P).Native.GlideMaxSpeed);
        }
    }

    [Fact]
    public void APresetWithoutTheBoostKeepsItAtOne_AndCreativeModeOffRefuses()
    {
        using (var s = new Server(PlayerRules.Creative with { GlideBoost = null }))
        {
            Assert.Equal((1, 1), CreativeText.Boost(s.Row.Effective));
            Assert.True(Creative.SetBoostStrength(P, 30).Ok);
            Assert.Null(s.Set.Rules.GlideBoost);
            Assert.Equal((1, 1), CreativeText.Boost(s.Row.Effective));
            foreach (var bad in new[] { 0, 0.99, 50.5, double.NaN, double.PositiveInfinity })
                Assert.False(Creative.SetBoostStrength(P, bad).Ok);
        }
        var off = Creative.SetBoostStrength(P, 5);
        Assert.False(off.Ok);
        Assert.Equal("Creative mode must be on before changing the glider boost strength.", off.Message);
    }

    [Fact]
    public void LeavingForgetsThePick()
    {
        using var s = new Server();
        Assert.True(Creative.SetBoostStrength(P, 8).Ok);
        Creative.Forget(P);
        Assert.Empty(Get<Dictionary<EntityId, double>>(typeof(Creative), "BoostWanted"));
    }

    // ---- the request ----

    [Fact]
    public void TheRequestCarriesAWholeStrength_AndAnythingElseIsDropped()
    {
        var w = new NetWriter().Byte(11).UInt32(0).Int32(1).Int32(-1).Int32(-1).Double(25).Int32(0).UInt64(0);
        var reader = new NetReader(w.ToArray());
        var req = CreativeNet.DecodeRequest(ref reader);
        Assert.Equal(CreativeBoost.Request(25, answer: true), req);
        Assert.True(CreativeNet.ValidBoostRequest(req));
        Assert.True(new CreativeInbox().Enqueue(P, req, false, at: 0));
        foreach (var bad in new[]
                 {
                     req with { Value = 0.5 }, req with { Value = 51 }, req with { Value = double.NaN }, req with { Item = 1 },
                     req with { Count = 2 }, req with { Level = 0 }, req with { Slot = 1 },
                 })
        {
            Assert.False(CreativeNet.ValidBoostRequest(bad));
            Assert.False(new CreativeInbox().Enqueue(P, bad, false, at: 0));
        }
        Assert.Equal(0, CreativeBoost.Request(1.2, answer: false).Count);
        Assert.Equal(1, CreativeBoost.Request(1.2, answer: false).Value);
    }

    // ---- the menu's words ----

    [Theory]
    [InlineData("glideBoost={\"thrust\":150}; strength=10, maxStrength=50", "10x strength")]
    [InlineData("glideBoost={\"thrust\":15}; strength=1, maxStrength=50", null)]
    [InlineData("glideBoost=game; strength=10, maxStrength=50", null)]
    [InlineData("glideBoost={\"thrust\":15}", null)]
    public void TheRowSaysTheStrengthWhileTheBoostIsOn(string display, string? expected) =>
        Assert.Equal(expected, CreativeText.Value("glider-boost", display));

    [Theory]
    [InlineData("glideBoost=game; strength=10, maxStrength=50", 10, 50)]
    [InlineData("glideBoost={}; strength=1, maxStrength=1", 1, 1)]
    public void TheSliderReadsTheServersStrengthAndCap(string display, double strength, double cap) =>
        Assert.Equal((strength, cap), CreativeText.Boost(display));

    [Theory]
    [InlineData("glideBoost={\"thrust\":15}")]                  // an older server: no slider
    [InlineData("glideBoost=game; strength=10")]
    [InlineData("glideBoost=game; strength=60, maxStrength=50")]
    [InlineData("glideBoost=game; strength=20, maxStrength=10")]
    [InlineData("glideBoost=game; strength=2.5, maxStrength=50")]
    [InlineData("glideBoost=game; strength=0, maxStrength=50")]
    public void AStateWithoutAUsableStrengthHasNoSlider(string display) => Assert.Null(CreativeText.Boost(display));

    [Fact]
    public void StatusSaysNothingWhileEveryBoostIsAtOne()
    {
        Assert.Equal("", CreativeStatusText.BoostLine([]));
        Assert.Equal("Glider boost strength: Alice x10 and Bob x5 (picked x50; the server's cap holds it).",
            CreativeStatusText.BoostLine([("Alice", 10, 10), ("Bob", 50, 5)]));
    }

    // ---- the player's game: the pick, kept per world and character, sent when the server says otherwise ----

    private readonly string _dir = Path.Combine(Path.GetTempPath(), "kiln-boost-" + Guid.NewGuid().ToString("N"));
    private readonly List<CreativeRequest> _sent = new();
    private string? _refuse;  // what the send seam answers (null: it went)
    private long _now = 100_000;
    private string File => Path.Combine(_dir, CreativeMapBook.FileName);

    public CreativeBoostTests()
    {
        CreativeFlame.Reset();
        CreativeFlame.Probe = () => false;
        CreativeMap.Reset();
        CreativeBoost.Reset();
        CreativeMap.Book = new CreativeMapBook(() => File);
        CreativeBoost.Send = r =>
        {
            _sent.Add(r);
            return _refuse;
        };
        CreativeBoost.Clock = () => _now;
    }

    public void Dispose()
    {
        CreativeBoost.Reset();
        CreativeMap.Reset();
        CreativeMap.Book.Pending.GetAwaiter().GetResult();
        CreativeBoost.Send = static r => CreativeNet.Send(r, out _);
        CreativeBoost.Clock = static () => Environment.TickCount64;
        CreativeMap.Book = new CreativeMapBook(() => null);
        CreativeFlame.Probe = null;
        CreativeFlame.Reset();
        try { Directory.Delete(_dir, true); } catch (IOException) { }
    }

    private static CreativeStateMsg State(bool on, string? boost) => new(on ? CreativeAccess.On : CreativeAccess.None, TimeCycle.Normal, -1, "", "",
        boost is null ? null : [new CreativeEffectState("glider-boost", "Glider boost", true, "glideBoost={}" + boost, "", null, false)]);

    private static void Flush()
    {
        CreativeMap.Book.Pending.GetAwaiter().GetResult();
        CreativeBoost.Tick();
    }

    private void Load(CreativePlace place, bool on, string? boost)
    {
        CreativeBoost.OnPlace(place);
        CreativeBoost.OnState(State(on, boost));
        Flush();
    }

    [Fact]
    public void ThePickIsKeptPerWorldAndCharacter_AndSentWhenTheServerSaysOtherwise()
    {
        Load(A1, true, "; strength=1, maxStrength=50");
        Assert.Equal(1, CreativeBoost.Want);
        Assert.Empty(_sent);  // today's boost on both sides: nothing to ask
        Assert.Null(CreativeBoost.Set(20));
        Assert.Equal([CreativeBoost.Request(20, answer: true)], _sent);
        CreativeBoost.OnState(State(true, "; strength=20, maxStrength=50"));  // the server's answer
        Assert.Single(_sent);

        // another character in the same world keeps its own; a new game start reads the same file
        CreativeBoost.Reset();
        Load(A2, true, "; strength=1, maxStrength=50");
        Assert.Equal(1, CreativeBoost.Want);
        CreativeBoost.Reset();
        CreativeMap.Book.Pending.GetAwaiter().GetResult();
        var root = JsonNode.Parse(System.IO.File.ReadAllText(File))!;
        Assert.Equal(20, root["glider"]![A1.World]![A1.CharacterKey]!.GetValue<double>());
        Assert.Null(root["glider"]![A1.World]![A2.CharacterKey]);
        var again = new CreativeMapBook(() => File);
        again.Pending.GetAwaiter().GetResult();
        Assert.Equal(20, again.GetBoost(A1));
        Assert.Equal(1, again.GetBoost(A2));

        // the next load of that world and character: the server starts at x1 (a join), the game asks for the pick again
        _sent.Clear();
        Load(A1, true, "; strength=1, maxStrength=50");
        Assert.Equal(20, CreativeBoost.Want);
        Assert.Equal([CreativeBoost.Request(20, answer: false)], _sent);
    }

    [Fact]
    public void AResyncIsAskedOnceAndAgainOnlyAfterAWhile()
    {
        Assert.Null(CreativeMap.Book.Pending.Exception);
        Load(A1, true, "; strength=1, maxStrength=50");
        Assert.Null(CreativeBoost.Set(5));
        CreativeBoost.OnState(State(true, "; strength=1, maxStrength=50"));  // an older state still on the way
        CreativeBoost.Tick();
        Assert.Single(_sent);
        _now += CreativeBoost.RetryMs;
        CreativeBoost.Tick();
        Assert.Equal(2, _sent.Count);
        Assert.Equal(0, _sent[^1].Count);
        CreativeBoost.OnState(State(true, "; strength=5, maxStrength=50"));
        _now += CreativeBoost.RetryMs;
        CreativeBoost.Tick();
        Assert.Equal(2, _sent.Count);
    }

    [Fact]
    public void APickOverTheCapIsKept_AndNotAskedForAgainAndAgain()
    {
        Load(A1, true, "; strength=1, maxStrength=10");
        Assert.Null(CreativeBoost.Set(40));
        Assert.Single(_sent);
        CreativeBoost.OnState(State(true, "; strength=10, maxStrength=10"));  // held to the cap: that is agreement
        _now += 10 * CreativeBoost.RetryMs;
        CreativeBoost.Tick();
        Assert.Single(_sent);
        Assert.Equal(40, CreativeBoost.Want);  // still the pick: a server with a higher cap uses more of it
    }

    [Fact]
    public void TheSliderSaysWhenItsRequestWasNotSent_AndTheTickAsksAgain()
    {
        // 32.16 answered null (success) after a refused send: the slider showed the pick as taken while nothing went
        Load(A1, true, "; strength=1, maxStrength=50");
        _refuse = "Too many requests are waiting: try again in a moment.";
        Assert.Equal(_refuse, CreativeBoost.Set(20));
        Assert.Single(_sent);
        Assert.Equal(20, CreativeBoost.Want);  // the pick is kept
        Assert.Equal(20, CreativeMap.Book.GetBoost(A1));
        // the tick asks again after a while, quietly, and once it goes the slider has nothing more to say
        _refuse = null;
        CreativeBoost.Tick();
        Assert.Single(_sent);
        _now += CreativeBoost.RetryMs;
        CreativeBoost.Tick();
        Assert.Equal([CreativeBoost.Request(20, answer: true), CreativeBoost.Request(20, answer: false)], _sent);
        Assert.Null(CreativeBoost.Set(20));
    }

    [Fact]
    public void ReturningTheSliderToTheLastStateReplacesAPickStillWaitingForTheTick()
    {
        var environment = typeof(UnlimitedFlightScenario).GetNestedType("Environment", BindingFlags.NonPublic)!;
        using var env = (IDisposable)Activator.CreateInstance(environment, [new EntityId(7), uint.MaxValue, ClientState.Hosting])!;
        Load(A1, true, "; strength=1, maxStrength=50");
        var q = new CreativeInbox();
        CreativeBoost.Send = r => q.Enqueue(new(7), r, true, at: _now) ? null : "refused";
        Assert.Null(CreativeBoost.Set(20));
        Assert.Null(CreativeBoost.Set(1));
        _now += CreativeBoost.RetryMs;
        CreativeBoost.Tick();
        Assert.True(q.TryDequeue(out var pick));
        Assert.Equal(CreativeBoost.Request(1, answer: true), pick.Req);
        Assert.False(q.TryDequeue(out _));
    }

    [Fact]
    public void AJoinedClientsMatchingPickKeepsItsExistingSendAndRetryBehavior()
    {
        var environment = typeof(UnlimitedFlightScenario).GetNestedType("Environment", BindingFlags.NonPublic)!;
        using var env = (IDisposable)Activator.CreateInstance(environment, [new EntityId(7), uint.MaxValue, ClientState.Remote])!;
        Load(A1, true, "; strength=1, maxStrength=50");
        Assert.Null(CreativeBoost.Set(20));
        Assert.Null(CreativeBoost.Set(1));
        Assert.Equal([CreativeBoost.Request(20, answer: true)], _sent);
        CreativeBoost.OnState(State(true, "; strength=20, maxStrength=50"));
        Assert.Equal([CreativeBoost.Request(20, answer: true), CreativeBoost.Request(1, answer: false)], _sent);
    }

    [Fact]
    public void NothingIsAskedWithCreativeModeOff_OrOfAnOlderServer()
    {
        CreativeMap.Book.Pending.GetAwaiter().GetResult();
        Assert.Null(CreativeMap.Book.PutBoost(A1, 30));
        Load(A1, false, "; strength=1, maxStrength=50");
        Assert.Empty(_sent);
        Assert.Equal(30, CreativeBoost.Want);
        CreativeBoost.OnState(State(true, null));  // an older server: no effect rows
        Assert.Null(CreativeBoost.Server);
        CreativeBoost.OnState(State(true, ""));  // one without a strength in its glider boost row
        Assert.Null(CreativeBoost.Server);
        CreativeBoost.Tick();
        Assert.Empty(_sent);
        Assert.False(CreativeNet.Ask(CreativeBoost.Request(30, answer: true)));
        // creative mode turned on there: the pick goes
        CreativeBoost.OnState(State(true, "; strength=1, maxStrength=50"));
        Assert.Equal([CreativeBoost.Request(30, answer: false)], _sent);
    }

    [Fact]
    public void WithoutAPlaceThePickLastsTheSession_ThenIsKeptForThePlace()
    {
        CreativeMap.Book.Pending.GetAwaiter().GetResult();
        CreativeBoost.OnState(State(true, "; strength=1, maxStrength=50"));
        Assert.Null(CreativeBoost.Set(7));
        Assert.False(CreativeBoost.KeptHere);
        Assert.Equal(7, CreativeBoost.Want);
        CreativeBoost.OnPlace(A1);
        Flush();
        Assert.True(CreativeBoost.KeptHere);
        Assert.Equal(7, CreativeMap.Book.GetBoost(A1));
        // the world left: nothing is asked and the next world starts from its own kept pick
        CreativeMenu.OnDisconnected();
        Assert.Null(CreativeBoost.Server);
        Assert.Equal(1, CreativeBoost.Want);
    }

    [Fact]
    public void TheMapRevealAndTheStrengthShareTheFileWithoutLosingEachOther()
    {
        var book = CreativeMap.Book;
        book.Pending.GetAwaiter().GetResult();
        Assert.Null(book.MarkWarned());
        Assert.Null(book.Put(A1, 2));
        Assert.Null(book.PutBoost(A1, 12));
        Assert.Null(book.PutBoost(A2, 1));  // x1 is not kept
        book.Pending.GetAwaiter().GetResult();
        var again = new CreativeMapBook(() => File);
        again.Pending.GetAwaiter().GetResult();
        Assert.Equal((2, 12.0, 1.0), (again.Get(A1), again.GetBoost(A1), again.GetBoost(A2)));
        Assert.Null(again.PutBoost(A1, 1));
        Assert.Null(again.Put(A1, 3));
        again.Pending.GetAwaiter().GetResult();
        var root = JsonNode.Parse(System.IO.File.ReadAllText(File))!.AsObject();
        Assert.False(root.ContainsKey("glider"));  // nothing kept: the section is left out, as before 32.16
        Assert.Equal("whole", root["worlds"]![A1.World]![A1.CharacterKey]!.GetValue<string>());
        // a hand-edited file: only whole strengths 2..50 for known places are read
        System.IO.File.WriteAllText(File, $$"""
            { "warned": true, "worlds": {}, "glider": { "{{A1.World}}": { "{{A1.CharacterKey}}": 2.5, "{{A2.CharacterKey}}": 50 },
              "bad\u0001world": { "{{A1.CharacterKey}}": 9 }, "{{A1.World}}x": { "not-a-guid": 9 } } }
            """);
        var read = new CreativeMapBook(() => File);
        read.Pending.GetAwaiter().GetResult();
        Assert.Equal((1.0, 50.0), (read.GetBoost(A1), read.GetBoost(A2)));
    }
}
