// SPDX-License-Identifier: MIT
extern alias rulesapi;
using System.Reflection;
using System.Runtime.Loader;
using Kiln.TestKit;
using Xunit;
using RulesApi = rulesapi::Kiln.Rules;

namespace Kiln.Rules.Tests;

public sealed class CreativeAltarTests
{
    private sealed class Isolated() : AssemblyLoadContext(isCollectible: true)
    {
        protected override Assembly? Load(AssemblyName name) => name.Name!.StartsWith("Kiln.", StringComparison.Ordinal)
            ? LoadFromAssemblyPath(Path.Combine(Path.GetDirectoryName(typeof(CreativeAltarTests).Assembly.Location)!, name.Name + ".dll"))
            : null;
    }

    [Theory]
    [InlineData("on")]
    [InlineData("off")]
    [InlineData("other-owner")]
    [InlineData("policy")]
    [InlineData("preset-omitted")]
    [InlineData("preset-false")]
    [InlineData("preset-true")]
    [InlineData("no-hooks")]
    public void CreativeAltarRemovalFollowsItsPlayerPresetPolicyAndHooks(string scenario)
    {
        var context = new Isolated();
        try
        {
            context.LoadFromAssemblyPath(typeof(CreativeAltarTests).Assembly.Location)
                .GetType(typeof(CreativeAltarScenario).FullName!)!.GetMethod(nameof(CreativeAltarScenario.Run))!.Invoke(null, [scenario]);
        }
        catch (TargetInvocationException e) { Assert.Fail("[FAIL] " + e.InnerException!.ToString().ReplaceLineEndings(" ")); }
        finally { context.Unload(); }
    }

    // Exact default emitted from dev.24 through dev.32.14; keep independent of future preset changes.
    private const string PreviousDefault = "// Kiln's \"creative\" rules (Kiln.Rules: docs/kiln/services/rules.md). Edit to change what /creative and Rules.Preset(\"creative\") give;\n" +
        "// delete the file to get Kiln's defaults back. The server's limits (rules.json next to this folder) still apply.\n" +
        "// Steered glider off: \"glideSteer\": null, or delete its block (the glide is then the plane path); for every player: \"allowGlideSteer\": false in rules.json.\n" + """
        {
          "flyAnywhere": true,
          "flightCarriesBody": true,
          "buildOutsideBases": true,
          "ignoreNoBuildZones": true,
          "ignoreEnemiesNearby": true,
          "buildInShroud": true,
          "keepBuildsOutsideBases": true,
          "buildCost": 0,
          "buildRefund": 0,
          "digDamage": 1000,
          "invulnerable": true,
          "minHealth": 1,
          "minStamina": 1,
          "minMana": 1,
          "freezeShroudTimer": true,
          "unlimitedGliding": true,
          "glideSink": 0,
          "glideBoost": {
            "thrust": 15,
            "maxSpeed": 35,
            "lift": 0,
            "coast": 8,
            "climb": 15
          },
          "glideSteer": {
            "maxClimbAngle": 85
          },
          "water": {
            "chargesPerSecond": "Infinity"
          }
        }
        """ + "\n";

    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public void UneditedPreviousDefaultUpgradesButOwnerEditsStay(bool windows)
    {
        var dir = Path.Combine(Path.GetTempPath(), "kiln-creative-altar-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(dir);
        var previous = RulesPresets.FolderOverride;
        RulesPresets.FolderOverride = dir;
        try
        {
            var file = Path.Combine(dir, "creative.json");
            var jsonStart = PreviousDefault.IndexOf('{');
            var text = windows ? PreviousDefault[..jsonStart] + PreviousDefault[jsonStart..^1].Replace("\n", "\r\n") + "\n" : PreviousDefault;
            Assert.Equal(PlayerRules.Creative with { IgnoreActiveAltarRemovalInhibitors = null }, PlayerRules.FromJson(text));
            // Byte for byte what 32.14 wrote (this preset without the new rule, its one header note): a snapshot that only
            // parsed the same would never match a real server's file, and the fix would not reach it.
            var glideNote = PreviousDefault.Split('\n')[2] + "\n";
            Assert.Equal(PreviousDefault, RulesPresets.DefaultText("creative",
                (PlayerRules.Creative with { IgnoreActiveAltarRemovalInhibitors = null }).ToJson(), glideNote));
            File.WriteAllText(file, text);
            Assert.True(RulesPresets.IsEarlierDefault("creative", file));
            Assert.True(RulesPresets.Get("creative")!.IgnoreActiveAltarRemovalInhibitors);
            Assert.False(RulesPresets.IsEarlierDefault("creative", file));
            var current = File.ReadAllText(file);
            string[] edits =
            [
                text.Replace("\"digDamage\": 1000", "\"digDamage\": 10"),
                current.Replace("  \"ignoreActiveAltarRemovalInhibitors\": true,\n", ""),
                current.Replace("\"ignoreActiveAltarRemovalInhibitors\": true", "\"ignoreActiveAltarRemovalInhibitors\": false"),
            ];
            foreach (var edited in edits)
            {
                File.WriteAllText(file, edited);
                Assert.False(RulesPresets.IsEarlierDefault("creative", file));
                Assert.NotEqual(true, RulesPresets.Get("creative")!.IgnoreActiveAltarRemovalInhibitors);
                RulesPresets.WriteDefaults();
                Assert.Equal(edited, File.ReadAllText(file));
            }
        }
        finally
        {
            RulesPresets.FolderOverride = previous;
            Directory.Delete(dir, true);
        }
    }
}

public static class CreativeAltarScenario
{
    public static void Run(string scenario)
    {
        using var k = new KilnHarness();
        if (scenario == "policy")
            File.WriteAllText(Path.Combine(k.ConfigDirectory, "rules.json"), """{"allowIgnoreActiveAltarRemovalInhibitors":false}""");
        if (scenario.StartsWith("preset-", StringComparison.Ordinal))
        {
            var folder = Path.Combine(k.ConfigDirectory, "rules");
            Directory.CreateDirectory(folder);
            File.WriteAllText(Path.Combine(folder, "creative.json"), scenario switch
            {
                "preset-false" => """{"ignoreActiveAltarRemovalInhibitors":false}""",
                "preset-true" => """{"ignoreActiveAltarRemovalInhibitors":true}""",
                _ => "{}",
            });
        }
        var host = k.Players.Join("SyntheticHost", rights: PlayerPermissions.KickBan);
        k.Step();
        var hooks = scenario == "no-hooks"
            ? uint.MaxValue & ~(RulesNative.HookActiveAltarPlacement | RulesNative.HookActiveAltarRemoval)
            : uint.MaxValue;
        // Same synthetic native-rule and hosting-client tables used by the existing lifecycle tests. No real game.
        var environment = typeof(UnlimitedFlightScenario).GetNestedType("Environment", BindingFlags.NonPublic)!;
        using var env = (IDisposable)Activator.CreateInstance(environment, [host.Entity, hooks, ClientState.Hosting])!;
        var entered = k.Run(() => Creative.Set(host.Entity, true));
        Assert.True(entered.Ok, entered.Message);
        k.Step(6); // deliver the host's local cursor snapshot as well as the server-side rules
        Assert.True(Creative.IsOn(host.Entity));
        var set = k.Run(() => Assert.Single(RulesApi.Active, s => s.Label == "creative"));
        var expected = scenario is not ("preset-omitted" or "preset-false");
        Assert.Equal(scenario == "preset-omitted" ? (bool?)null : expected, set.Rules.IgnoreActiveAltarRemovalInhibitors);
        var effective = k.Run(() => RulesApi.Of(host.Entity));
        var granted = expected && scenario is not ("policy" or "no-hooks");
        Assert.Equal(granted, effective.IgnoreActiveAltarRemovalInhibitors);
        Assert.Equal(granted ? RulesNative.IgnoreActiveAltarRemoval : 0u, effective.Native.Flags & RulesNative.IgnoreActiveAltarRemoval);
        Assert.Equal(granted ? RulesNative.IgnoreActiveAltarRemoval : 0u,
            (uint)environment.GetProperty("ServerFlags")!.GetValue(env)! & RulesNative.IgnoreActiveAltarRemoval);
        Assert.Equal(granted ? RulesNative.IgnoreActiveAltarRemoval : 0u,
            (uint)environment.GetProperty("LocalFlags")!.GetValue(env)! & RulesNative.IgnoreActiveAltarRemoval);
        // Placement remains the existing global cursor route, not a new scoped placement rule.
        Assert.Null(set.Rules.ActiveAltarPlacement);
        if (scenario == "policy") Assert.Contains("ignoreActiveAltarRemovalInhibitors", effective.Denied);
        if (scenario == "on")
        {
            Assert.True(k.Run(() => Creative.SetEffect(host.Entity, "no-build-zones", false)).Ok);
            var placementOff = k.Run(() => RulesApi.Of(host.Entity));
            Assert.False(placementOff.IgnoreNoBuildZones);
            Assert.True(placementOff.IgnoreActiveAltarRemovalInhibitors);
        }
        if (scenario == "no-hooks")
        {
            Assert.Contains("activeAltarRemovalUnavailable", effective.Denied);
            Assert.True(effective.BuildOutsideBases);
            Assert.True(effective.IgnoreNoBuildZones);
            Assert.True(effective.FlyAnywhere);
            k.Step(24);
            Assert.True(k.Run(() => Creative.Set(host.Entity, false)).Ok);
            Assert.True(k.Run(() => Creative.Set(host.Entity, true)).Ok);
            k.Step(24);
            Assert.Single(k.FindLogs("active altar removal stays off: the native rules.active_altar_removal hook is unavailable on this build"));
        }
        if (scenario is "off" or "other-owner")
        {
            using var other = scenario == "other-owner"
                ? k.Run(() => RulesApi.Apply(host.Entity, new PlayerRules { IgnoreActiveAltarRemovalInhibitors = true }))
                : null;
            Assert.True(k.Run(() => Creative.Set(host.Entity, false)).Ok);
            k.Step(6);
            Assert.False(Creative.IsOn(host.Entity));
            Assert.False(set.Active);
            Assert.Equal(scenario == "other-owner", k.Run(() => RulesApi.Of(host.Entity)).IgnoreActiveAltarRemovalInhibitors);
            Assert.Equal(scenario == "other-owner" ? RulesNative.IgnoreActiveAltarRemoval : 0u,
                (uint)environment.GetProperty("ServerFlags")!.GetValue(env)! & RulesNative.IgnoreActiveAltarRemoval);
            Assert.Equal(scenario == "other-owner" ? RulesNative.IgnoreActiveAltarRemoval : 0u,
                (uint)environment.GetProperty("LocalFlags")!.GetValue(env)! & RulesNative.IgnoreActiveAltarRemoval);
        }
    }
}
