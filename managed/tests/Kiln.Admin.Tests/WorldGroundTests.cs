// SPDX-License-Identifier: MIT
// world_ground's request and answer (Ops.Ground.cs) and build_prop_place's Unloaded flag (Ops.Build.cs), since
// 0.2.0-dev.32.17. The search itself is Kiln.Map's MapGroundFinder (Kiln.Map.Tests FindGroundTests).
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Admin.Tests;

public sealed class WorldGroundTests
{
    private static GroundRequest Request(string json) => GroundRequest.Parse((JsonObject)JsonNode.Parse(json)!);

    [Fact]
    public void A_request_takes_the_map_actions_defaults()
    {
        var r = Request("""{"x":7684.06,"z":1531.44}""");
        Assert.Equal((7684.06, 1531.44, true, TimeSpan.FromMilliseconds(10_000), 1500.0), (r.X, r.Z, r.Load, r.Timeout, r.From));
    }

    [Fact]
    public void A_request_may_wait_longer_and_not_load()
    {
        var r = Request("""{"x":1,"z":2,"load":false,"timeoutMs":60000,"from":800}""");
        Assert.False(r.Load);
        Assert.Equal(TimeSpan.FromMilliseconds(60_000), r.Timeout);
        Assert.Equal(800, r.From);
        Assert.Equal(TimeSpan.FromMilliseconds(0.5), Request("""{"x":1,"z":2,"timeoutMs":0.5}""").Timeout);
    }

    [Theory]
    [InlineData("""{"z":2}""")]
    [InlineData("""{"x":1}""")]
    [InlineData("""{"x":"1","z":2}""")]
    [InlineData("""{"x":1,"z":2,"load":1}""")]
    [InlineData("""{"x":1,"z":2,"timeoutMs":0}""")]
    [InlineData("""{"x":1,"z":2,"timeoutMs":-5}""")]
    [InlineData("""{"x":1,"z":2,"timeoutMs":1e300}""")]
    [InlineData("""{"x":1,"z":2,"from":"high"}""")]
    public void A_request_without_meaning_is_refused(string json)
    {
        Assert.Throws<AdminError>(() => Request(json));
    }

    // 32.18: the search runs until timeoutMs, so over KAP/1 the answer waits that long too, on top of the 30 s every op
    // gets (before, a timeoutMs over 30 s was answered "timeout" at 30 s and the result dropped).
    [Fact]
    public void Over_kap_the_answer_waits_for_the_requests_own_timeout()
    {
        static JsonObject Args(string json) => (JsonObject)JsonNode.Parse(json)!;
        Assert.Equal(30_000 + 60_000, TcpAdmin.BudgetMs("world_ground", Args("""{"x":1,"z":2,"timeoutMs":60000}""")));
        Assert.Equal(30_000 + 1, TcpAdmin.BudgetMs("world_ground", Args("""{"x":1,"z":2,"timeoutMs":0.5}""")));
        Assert.Equal(30_000, TcpAdmin.BudgetMs("world_ground", Args("""{"x":1,"z":2}""")));  // its 10 s default fits
        // what the op refuses adds nothing
        Assert.Equal(30_000, TcpAdmin.BudgetMs("world_ground", Args("""{"x":1,"z":2,"timeoutMs":"60000"}""")));
        Assert.Equal(30_000, TcpAdmin.BudgetMs("world_ground", Args("""{"x":1,"z":2,"timeoutMs":-5}""")));
        Assert.Equal(30_000, TcpAdmin.BudgetMs("world_ground", Args("""{"x":1,"z":2,"timeoutMs":1e300}""")));
        // other ops keep their own budgets
        Assert.Equal(30_000, TcpAdmin.BudgetMs("teleport", Args("""{"timeoutMs":60000}""")));
        Assert.Equal(180_000, TcpAdmin.BudgetMs("mod_test", Args("""{"id":"m"}""")));
    }

    [Fact]
    public void Found_ground_answers_its_height_and_material()
    {
        var o = GroundRequest.Answer(1, 2, 412.5, 2408435457, 0xff1c, true, null);
        Assert.Equal(1, (double)o["x"]!);
        Assert.Equal(2, (double)o["z"]!);
        Assert.Equal(412.5, (double)o["y"]!);
        Assert.True((bool)o["loaded"]!);
        Assert.Equal(2408435457u, (uint)o["material"]!);
        Assert.Equal((ushort)0xff1c, (ushort)o["voxel"]!);
        Assert.False(o.ContainsKey("reason"));
    }

    [Fact]
    public void No_ground_answers_null_and_why()
    {
        var none = GroundRequest.Answer(1, 2, null, null, null, true, "no-crossing");
        Assert.True(none.ContainsKey("y"));
        Assert.Null(none["y"]);
        Assert.True((bool)none["loaded"]!);
        Assert.Equal("no-crossing", (string)none["reason"]!);
        Assert.False(none.ContainsKey("material"));

        var unknown = GroundRequest.Answer(1, 2, null, null, null, false, "not-loaded");
        Assert.False((bool)unknown["loaded"]!);
        Assert.Equal("not-loaded", (string)unknown["reason"]!);
    }

    [Fact]
    public void Unloaded_is_a_flag_of_props_only()
    {
        var flags = JsonNode.Parse("""["Unloaded","InBases"]""");
        Assert.Equal(BuildFlags.Unloaded | BuildFlags.InBases, Ops.BuildFlagSet(flags, allowUnloaded: true));
        Assert.Equal(BuildFlags.Unloaded | BuildFlags.AllowAltars, Ops.BuildFlagSet(JsonValue.Create("AllowAltars,unloaded"), allowUnloaded: true));
        var e = Assert.Throws<AdminError>(() => Ops.BuildFlagSet(flags));
        Assert.Contains("build_prop_place", e.Message);
        Assert.Equal(BuildFlags.InBases | BuildFlags.DryRun, Ops.BuildFlagSet(JsonNode.Parse("""["InBases","DryRun"]""")));
        Assert.Throws<AdminError>(() => Ops.BuildFlagSet(JsonNode.Parse("""["Sideways"]"""), allowUnloaded: true));
    }
}
