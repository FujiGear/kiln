// SPDX-License-Identifier: MIT
using Kiln.Host;
using Xunit;

namespace Kiln.Host.Tests;

// The registry stage's order from Kiln.Host (RegistryHost.cs): the JSON set_order takes, the OnBoot difference line, kiln.json's
// registry.stage.
public sealed class RegistryHostTests
{
    [Fact]
    public void TheOrderIsEveryModOnceInOrder()
    {
        var json = RegistryHost.OrderJson([("late", "1.0.0"), ("bigmod", "2.0.0"), ("late", "9.9.9")]);
        Assert.Equal("[{\"mod\":\"late\",\"version\":\"1.0.0\"},{\"mod\":\"bigmod\",\"version\":\"2.0.0\"}]", json);
        Assert.Equal("[]", RegistryHost.OrderJson([]));
    }

    // review4 NS1: mods whose code uses the registry API are flagged, so the stage decodes the game's base before packs write.
    [Fact(Timeout = 30_000)]
    public async Task RegistryUsersAreFlaggedInTheOrder()
    {
        await Task.Yield();
        var json = RegistryHost.OrderJson([("late", "1.0.0"), ("author", "2.0.0")], new HashSet<string>(StringComparer.Ordinal) { "author" });
        Assert.Equal("""[{"mod":"late","version":"1.0.0"},{"mod":"author","version":"2.0.0","registry":true}]""", json);
    }
    // dev.32 J1b: mods whose code reads registry views are flagged, so the stage decodes the base for their first read at
    // resources-ready, not on the caller's thread.
    [Fact]
    public void ViewReadersAreFlaggedInTheOrder()
    {
        var json = RegistryHost.OrderJson([("plain", "1.0.0"), ("reader", "1.0.0"), ("both", "1.0.0")],
            new HashSet<string>(StringComparer.Ordinal) { "both" }, null, new HashSet<string>(StringComparer.Ordinal) { "reader", "both" });
        Assert.Equal("""[{"mod":"plain","version":"1.0.0"},{"mod":"reader","version":"1.0.0","views":true},{"mod":"both","version":"1.0.0","registry":true,"views":true}]""", json);
    }
    // TM2 (owner): a mod whose manifest says "views": "advanced" reads only advanced views: the order says so ("views":
    // "advanced"), and the stage prepares no registry values for it at resources-ready
    [Fact]
    public void AdvancedOnlyViewReadersSayItInTheOrder()
    {
        var json = RegistryHost.OrderJson([("reader", "1.0.0"), ("lister", "1.0.0")], null, null,
            new HashSet<string>(StringComparer.Ordinal) { "reader" }, new HashSet<string>(StringComparer.Ordinal) { "lister" });
        Assert.Equal("""[{"mod":"reader","version":"1.0.0","views":true},{"mod":"lister","version":"1.0.0","views":"advanced"}]""", json);
    }
    // The join's registry fingerprint leaves out the fields a one-side mod writes: the stage learns the side from the order.
    [Fact]
    public void OneSideModsCarryTheirSideInTheOrder()
    {
        var sides = new Dictionary<string, ManifestSide>(StringComparer.Ordinal)
            { ["shared"] = ManifestSide.Both, ["admin"] = ManifestSide.Server, ["hud"] = ManifestSide.Client };
        var json = RegistryHost.OrderJson([("shared", "1.0.0"), ("admin", "1.0.0"), ("hud", "1.0.0")], null, sides);
        Assert.Equal("""[{"mod":"shared","version":"1.0.0"},{"mod":"admin","version":"1.0.0","side":"server"},{"mod":"hud","version":"1.0.0","side":"client"}]""", json);
    }

    [Fact]
    public void ADifferentOnBootOrderIsNamed()
    {
        Assert.Null(RegistryHost.OnBootDifference(["a", "b", "c"], ["a", "c"]));  // the mods in both run in the same order
        Assert.Null(RegistryHost.OnBootDifference(["a", "b"], []));
        var line = RegistryHost.OnBootDifference(["zeta", "alpha", "mid"], ["alpha", "zeta"]);
        Assert.NotNull(line);
        Assert.Contains("runs zeta before alpha", line);
        Assert.Contains("their OnBoot ran alpha first", line);
    }

    [Fact]
    public void TheStageModeComesFromKilnJson()
    {
        var dir = Directory.CreateTempSubdirectory("kiln-registry-host-").FullName;
        try
        {
            var file = Path.Combine(dir, "kiln.json");
            Assert.Null(RegistryHost.ModeOf(file));  // no file
            File.WriteAllText(file, "{ // comments as kiln.json allows\n \"registry\": { \"stage\": \"onBoot\" }, }");
            Assert.Equal("onBoot", RegistryHost.ModeOf(file));
            File.WriteAllText(file, "{\"mods\": {}}");
            Assert.Null(RegistryHost.ModeOf(file));
            File.WriteAllText(file, "not json");
            Assert.Null(RegistryHost.ModeOf(file));
        }
        finally
        {
            Directory.Delete(dir, true);
        }
    }
}
