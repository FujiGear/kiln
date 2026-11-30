// SPDX-License-Identifier: MIT
using System.Text.Json.Nodes;
using Kiln.Host;
using Xunit;

namespace Kiln.Host.Tests;

// The Gate (DESIGN 3.3): a mod's generation from its kiln.mod.json (GateGeneration.cs), over the cases kiln.content's stage and
// kiln-manage run too (native/services/content/tests/gate_generation_cases.json): the three readers must agree on every signal.
public sealed class GateGenerationTests
{
    // The cases file by this source file's own path (CallerFilePath: where it was compiled), so a build whose output is outside the
    // repository (win1's --artifacts-path) finds it; else up from the test assembly (a build inside the repository).
    private static JsonNode Cases([System.Runtime.CompilerServices.CallerFilePath] string self = "")
    {
        const string rel = "native/services/content/tests/gate_generation_cases.json";
        string? repo = null;
        foreach (var start in new[] { Path.GetDirectoryName(self), AppContext.BaseDirectory })
        {
            var dir = start;
            for (var i = 0; i < 12 && dir is not null && repo is null; i++, dir = Path.GetDirectoryName(dir))
                if (File.Exists(Path.Combine(dir, rel))) repo = dir;
            if (repo is not null) break;
        }
        Assert.True(repo is not null, $"{rel} is not above {self} or {AppContext.BaseDirectory}");
        return JsonNode.Parse(File.ReadAllText(Path.Combine(repo!, rel)))!;
    }

    [Fact]
    public void EveryManifestCaseGivesTheSharedGeneration()
    {
        var cases = Cases();
        Assert.Equal(GateGeneration.SwitchApi, cases["switchApi"]!.GetValue<string>());
        var n = 0;
        var wrong = new List<string>();
        foreach (var c in cases["cases"]!.AsArray())
        {
            if (c!["manifest"] is not { } manifest) continue;  // native.json cases: kiln-manage and the core read those
            // a string is the file's text, parsed as it is (Codex R4-08: a trailing comma or a comment survives); an object is serialized
            var text = manifest is JsonValue v && v.TryGetValue<string>(out var s) ? s : manifest.ToJsonString();
            var got = GateGeneration.Of(Manifest.Parse(text));
            if (got != c["generation"]!.GetValue<int>()) wrong.Add($"case \"{c["name"]}\": generation {got}");
            n++;
        }
        Assert.True(wrong.Count == 0, string.Join("\n", wrong));
        Assert.True(n >= 20, $"{n} manifest cases");
    }

    [Fact]
    public void GateAndKilnBuildApiAreRead()
    {
        var m = Manifest.Parse("""{"id": "m", "version": "1.0.0", "apiVersion": "0.2", "entryAssembly": "M.dll", "gate": 1, "kilnBuild": {"version": "0.2.0-dev+20261128.0f0f0f0", "api": "0.2.29"}}""");
        Assert.Equal(1, m.Gate);
        Assert.Equal("0.2.29", m.BuiltWith?.Api);
        Assert.Empty(m.Warnings);
        var old = Manifest.Parse("""{"id": "m", "version": "1.0.0", "apiVersion": "0.2", "entryAssembly": "M.dll", "kilnBuild": {"version": "0.2.0-dev+20261120.1a2b3c4"}}""");
        Assert.Null(old.Gate);
        Assert.Null(old.BuiltWith?.Api);
        Assert.Equal(0, GateGeneration.Of(old));
    }

    [Fact]
    public void ABadGateOrApiIsAWarningNeverARefusal()
    {
        var m = Manifest.Parse("""{"id": "m", "version": "1.0.0", "apiVersion": "0.2", "entryAssembly": "M.dll", "gate": "yes", "kilnBuild": {"version": "0.2.0-dev", "api": "soon"}}""");
        Assert.Null(m.Gate);
        Assert.Null(m.BuiltWith?.Api);
        Assert.Contains(m.Warnings, w => w.StartsWith("gate must be 0", StringComparison.Ordinal));
        Assert.Contains(m.Warnings, w => w.StartsWith("kilnBuild.api must be", StringComparison.Ordinal));
        Assert.Equal(0, GateGeneration.Of(m));
    }

    [Fact]
    public void AModBuiltForTheGateCarriesGateInTheOrder()
    {
        var json = RegistryHost.OrderJson([("bigstacks", "1.5.0"), ("registry-mixed-test", "1.0.0")], null, null,
            gate: new HashSet<string>(StringComparer.Ordinal) { "bigstacks" });
        Assert.Equal("""[{"mod":"bigstacks","version":"1.5.0","gate":1},{"mod":"registry-mixed-test","version":"1.0.0"}]""", json);
        // an old set: the same text as before the Gate
        Assert.Equal("""[{"mod":"a","version":"1"}]""", RegistryHost.OrderJson([("a", "1")], null, null, gate: new HashSet<string>(StringComparer.Ordinal)));
    }

    // start speed (dev.32 round 3): a registry user's code and inputs fingerprint, which lets the stage serve its GameStart OnRegistry
    // from a kept plan: the same folder and configuration give the same one; any input file or its configuration changes it
    [Fact]
    public void TheInputsFingerprintFollowsTheModsFilesAndConfiguration()
    {
        var root = Directory.CreateTempSubdirectory("kiln-gamestart-inputs-").FullName;
        try
        {
            var mod = Path.Combine(root, "mods", "leveler");
            var config = Path.Combine(root, "config");
            var data = Path.Combine(root, "data");
            Directory.CreateDirectory(Path.Combine(mod, "content"));
            Directory.CreateDirectory(config);
            File.WriteAllText(Path.Combine(mod, "kiln.mod.json"), """{"id": "leveler", "version": "1.0.0", "apiVersion": "0.2", "entryAssembly": "L.dll"}""");
            File.WriteAllBytes(Path.Combine(mod, "L.dll"), [1, 2, 3]);
            File.WriteAllText(Path.Combine(config, "leveler.json"), """{"rate": 2}""");
            string Fp() => ModManager.InputsFingerprint("leveler", mod, data, config)!;
            var a = Fp();
            Assert.Matches("^[0-9a-f]{64}$", a);
            Assert.Equal(a, Fp());
            File.WriteAllText(Path.Combine(config, "leveler.json"), """{"rate": 3}""");
            var b = Fp();
            Assert.NotEqual(a, b);
            File.WriteAllText(Path.Combine(config, "other.json"), """{"x": 1}""");  // another mod's configuration
            Assert.Equal(b, Fp());
            File.WriteAllBytes(Path.Combine(mod, "L.dll"), [1, 2, 4]);  // the code
            var c = Fp();
            Assert.NotEqual(b, c);
            File.WriteAllText(Path.Combine(mod, "content", "table.json"), "{}");  // a file the callback may read
            Assert.NotEqual(c, Fp());
            // review of G2: every config file of the mod (Config.Register's <id>[-<name>][-server|-client].json), not only <id>.json:
            // a server mod's OnRegistry reading its leveler-server.json was served the kept plan after the operator changed it
            var d = Fp();
            File.WriteAllText(Path.Combine(config, "leveler-server.json"), """{"rate": 4}""");
            var e = Fp();
            Assert.NotEqual(d, e);
            File.WriteAllText(Path.Combine(config, "leveler-server.json"), """{"rate": 5}""");
            var f = Fp();
            Assert.NotEqual(e, f);
            File.WriteAllText(Path.Combine(config, "leveler-tuning-client.json"), """{"x": 1}""");
            Assert.NotEqual(f, Fp());
            var g = Fp();
            File.WriteAllText(Path.Combine(config, "levelerx.json"), """{"x": 1}""");  // another mod's id that only starts the same
            Assert.Equal(g, Fp());
            var json = RegistryHost.OrderJson([("leveler", "1.0.0")], new HashSet<string>(StringComparer.Ordinal) { "leveler" }, null,
                inputs: new Dictionary<string, string>(StringComparer.Ordinal) { ["leveler"] = a });
            Assert.Equal($$"""[{"mod":"leveler","version":"1.0.0","registry":true,"inputs":"{{a}}"}]""", json);
        }
        finally
        {
            Directory.Delete(root, true);
        }
    }

    [Theory]
    [InlineData("0.2", "0.2.0")]
    [InlineData(">=0.2.29 <0.3", "0.2.29")]
    [InlineData("0.2.20 - 0.2.24 || >=0.2.29", "0.2.20")]
    [InlineData("[0.2.29,0.3)", "0.2.29")]
    [InlineData("<0.3", "0.0.0")]
    [InlineData("0.2.x", "0.2.0")]
    public void TheFloorOfARange(string range, string floor)
    {
        Assert.Equal(GateGeneration.Parse(floor), GateGeneration.Floor(range));
    }
}
