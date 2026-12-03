// SPDX-License-Identifier: MIT
// kiln:playerRules (PlayerRulesRegistry.cs; lane G13): the named rule sets are the registry's entries (kiln:creative for Kiln's,
// server:<file>), and Rules.Preset gives a preset with the registry's values; values the rules refuse keep the preset's.
extern alias rulesapi;
using System.Text.Json.Nodes;
using Kiln.Registry;
using RulesApi = rulesapi::Kiln.Rules;
using Xunit;
#pragma warning disable KILNX031

namespace Kiln.RulesTests;

[Collection("declared registries")]
public sealed class PlayerRulesRegistryTests : IDisposable
{
    private sealed class Fake : DeclaredNative.IBackend
    {
        public string Given = "";
        public JsonObject Entries = [];
        public bool EchoEntries;
        public bool RefuseEntries;
        public int Publications;
        public (int Rc, string Text) Declare(ulong owner, string schema) => (0, "{}");
        (int Rc, string Text) DeclaredNative.IBackend.Entries(ulong owner, string registry, string entries)
        {
            Publications++;
            Given = entries;
            if (RefuseEntries) return (1, """{"error":"binder entries refused"}""");
            if (EchoEntries) Entries = JsonNode.Parse(entries)!.AsObject();
            return (0, """{"ok":true}""");
        }
        public (int Rc, string Text) Resolved(string registry) =>
            (0, new JsonObject { ["registry"] = registry, ["generation"] = 2, ["staged"] = true, ["entries"] = Entries.DeepClone() }.ToJsonString());
        public (int Rc, ulong Handle, string Text) Change(ulong owner, string ir) => (3, 0, "{}");
        public int Revert(ulong owner, ulong handle) => 2;
        public bool SubscribeAll(Action<string, string> fn) => true;
        public (int Rc, string Text) List() => (0, "{\"declared\":[]}");
    }

    private readonly Fake _fake = new();
    private readonly string _dir = Path.Combine(Path.GetTempPath(), "kiln-rules-declared-" + Guid.NewGuid().ToString("N"));
    private readonly string? _outer = RulesPresets.FolderOverride;
    public PlayerRulesRegistryTests()
    {
        Directory.CreateDirectory(_dir);
        RulesPresets.FolderOverride = _dir;
        DeclaredNative.TestBackend = _fake;
    }
    public void Dispose()
    {
        DeclaredNative.TestBackend = null;
        RulesPresets.FolderOverride = _outer;
        Directory.Delete(_dir, true);
    }

    [Fact]
    public void APresetIsAnEntryAndTheRegistrysValuesComeBack()
    {
        File.WriteAllText(Path.Combine(_dir, "builders.json"), "{\"buildCost\": 0.5, \"flyAnywhere\": true}");
        Assert.Equal(0.5, RulesPresets.Get("builders")!.BuildCost);  // nothing resolved: the file's values
        var given = JsonNode.Parse(_fake.Given)!;
        Assert.Equal(0.5, given["server:builders"]!["buildCost"]!.GetValue<double>());
        Assert.True(given["kiln:creative"] is JsonObject);
        // a pack sets the builders' cost to 0 and asks a min health of 3 (refused by the rules: the preset's stays)
        _fake.Entries = new JsonObject
        {
            ["server:builders"] = new JsonObject { ["buildCost"] = 0.0, ["flyAnywhere"] = true },
            ["kiln:creative"] = new JsonObject { ["minHealth"] = 3.0 },
        };
        _fake.Given = "";
        DeclaredWatchers.Dispatch("kiln:playerRules", ((DeclaredNative.IBackend)_fake).Resolved("kiln:playerRules").Text);  // the registry's push
        var r = RulesPresets.Get("builders")!;
        Assert.Equal("", _fake.Given);  // the same presets: not given again
        Assert.Equal(0.0, r.BuildCost);
        Assert.True(r.FlyAnywhere);
        Assert.Equal(PlayerRules.Creative.MinHealth, RulesPresets.Get("creative")!.MinHealth);
    }

    [Fact]
    public void ViewDistancesArePublishedAndResolvedPerPresetAndInvalidEditsKeepThePreset()
    {
        File.WriteAllText(Path.Combine(_dir, "view-ranges.json"),
            """{"playerCompassDistance":500,"playerNameplateDistance":120,"playerNearDistance":80}""");
        var original = RulesApi.Preset("view-ranges")!;
        var given = JsonNode.Parse(_fake.Given)!["server:view-ranges"]!;
        Assert.Equal(500f, given["playerCompassDistance"]!.GetValue<float>());
        Assert.Equal(120f, given["playerNameplateDistance"]!.GetValue<float>());
        Assert.Equal(80f, given["playerNearDistance"]!.GetValue<float>());
        _fake.Entries = new JsonObject
        {
            ["server:view-ranges"] = new JsonObject { ["playerCompassDistance"] = 300f, ["playerNameplateDistance"] = 90f, ["playerNearDistance"] = 30f },
        };
        DeclaredWatchers.Dispatch("kiln:playerRules", ((DeclaredNative.IBackend)_fake).Resolved("kiln:playerRules").Text);
        var changed = RulesApi.Preset("view-ranges")!;
        Assert.Equal((300f, 90f, 30f), (changed.PlayerCompassDistance, changed.PlayerNameplateDistance, changed.PlayerNearDistance));
        _fake.Entries["server:view-ranges"]!["playerCompassDistance"] = 0;
        DeclaredWatchers.Dispatch("kiln:playerRules", ((DeclaredNative.IBackend)_fake).Resolved("kiln:playerRules").Text);
        Assert.Equal(original, RulesApi.Preset("view-ranges"));
    }

    [Fact]
    public void ActiveAltarRulesRoundTripThroughThePresetRegistry()
    {
        File.WriteAllText(Path.Combine(_dir, "altar.json"),
            """{"activeAltarPlacement":"BuildInWater","ignoreActiveAltarRemovalInhibitors":false}""");
        var initial = RulesApi.Preset("altar")!;
        var entry = JsonNode.Parse(_fake.Given)!["server:altar"]!;
        Assert.Equal("buildInWater", Assert.Single(entry["activeAltarPlacement"]!.AsArray())!.GetValue<string>());
        Assert.False(entry["ignoreActiveAltarRemovalInhibitors"]!.GetValue<bool>());
        _fake.Entries = new JsonObject
        {
            ["server:altar"] = new JsonObject
            {
                ["activeAltarPlacement"] = new JsonArray("requireFullCoverage", "buildInWater"),
                ["ignoreActiveAltarRemovalInhibitors"] = true,
            },
        };
        DeclaredWatchers.Dispatch("kiln:playerRules", ((DeclaredNative.IBackend)_fake).Resolved("kiln:playerRules").Text);
        var resolved = RulesApi.Preset("altar")!;
        Assert.Equal(initial.ActiveAltarPlacement | ActiveAltarPlacementRules.RequireFullCoverage, resolved.ActiveAltarPlacement);
        Assert.True(resolved.IgnoreActiveAltarRemovalInhibitors);
        _fake.Entries["server:altar"]!["activeAltarPlacement"] = new JsonArray();
        DeclaredWatchers.Dispatch("kiln:playerRules", ((DeclaredNative.IBackend)_fake).Resolved("kiln:playerRules").Text);
        Assert.Equal(ActiveAltarPlacementRules.None, RulesApi.Preset("altar")!.ActiveAltarPlacement);
    }

    [Fact]
    public void APresetReadsTheFreshFileAndRetriesARefusedPublication()
    {
        const string name = "builders-reload";
        var file = Path.Combine(_dir, name + ".json");
        _fake.EchoEntries = true;
        File.WriteAllText(file, """{"buildCost":1}""");
        Assert.Equal(1.0, RulesApi.Preset(name)!.BuildCost);

        File.WriteAllText(file, """{"buildCost":101}""");
        _fake.RefuseEntries = true;
        Assert.Equal(101.0, RulesApi.Preset(name)!.BuildCost);
        Assert.Equal(101.0, RulesApi.Preset(name)!.BuildCost);
        Assert.Equal(3, _fake.Publications);

        _fake.RefuseEntries = false;
        Assert.Equal(101.0, RulesApi.Preset(name)!.BuildCost);
        Assert.Equal(101.0, RulesApi.Preset(name)!.BuildCost);
        Assert.Equal(4, _fake.Publications);
        Assert.Equal(101.0, _fake.Entries["server:builders-reload"]!["buildCost"]!.GetValue<double>());
    }
}
