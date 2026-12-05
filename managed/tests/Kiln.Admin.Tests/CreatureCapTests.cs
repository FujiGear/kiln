// SPDX-License-Identifier: MIT
using System.Reflection;
using System.Text.Json.Nodes;
using Kiln.TestKit;
using Xunit;

namespace Kiln.Admin.Tests;

public sealed class CreatureCapTests
{
    [Theory]
    [InlineData(51)]
    [InlineData(int.MaxValue)]
    public void An_admin_can_request_more_than_fifty_creatures(int count) =>
        Assert.Equal(count, CreatureOrders.Count((JsonObject)JsonNode.Parse($"{{\"count\":{count}}}")!));

    [Theory]
    [InlineData("1.5")]
    [InlineData("2147483648")]
    public void Counts_must_fit_a_positive_whole_Int32(string count) =>
        Assert.Contains("count", Assert.Throws<AdminError>(() => CreatureOrders.Count((JsonObject)JsonNode.Parse($"{{\"count\":{count}}}")!)).Message);

    [Fact]
    public void Spawn_op_accepts_counts_above_twenty_and_spread_above_fifty() =>
        GodReleaseTests.RunIsolated(nameof(CreatureCapScenarios.SpawnOp), typeof(CreatureCapScenarios));

    [Fact]
    public void More_than_256_private_variants_can_be_registered() =>
        GodReleaseTests.RunIsolated(nameof(CreatureCapScenarios.PrivateVariants), typeof(CreatureCapScenarios));
}

public static class CreatureCapScenarios
{
    public sealed class Owner : Mod { }

    public static void SpawnOp()
    {
        using var server = new GodReleaseScenarios.Server();
        var guid = server.K.Spawned.AddTemplate("Enemy_Wolf");
        var result = server.Ok("spawn", new JsonObject { ["guid"] = guid.ToString(), ["count"] = 51, ["x"] = 0, ["y"] = 0, ["z"] = 0, ["spread"] = 100 });
        Assert.Equal(51, result["spawned"]!.GetValue<int>());
        Assert.Equal(51, server.K.Spawned.All.Count);
        Assert.Equal(100, server.K.Spawned.All[0].Position!.Value.X);
    }

    public static void PrivateVariants()
    {
        using var kiln = new KilnHarness();
        kiln.Step(2);
        kiln.Spawned.AddTemplate("Enemy_Wolf");
        var mod = kiln.Load<Owner>(new ModManifest("variant-cap-test"));
        var host = new GameCreatureHost(new Logger(1), false);
        var variantFor = typeof(GameCreatureHost).GetMethod("VariantFor", BindingFlags.Instance | BindingFlags.NonPublic)!;
        var ids = new HashSet<string>();
        kiln.As(mod, () =>
        {
            for (var i = 0; i < 257; i++)
            {
                var order = new CreatureOrder("Enemy_Wolf", default, i + 1, null, null, "game", "test", true, true);
                var id = (string)variantFor.Invoke(host, [order])!;
                Assert.NotNull(CreatureVariants.Get(id));
                Assert.True(ids.Add(id));
            }
        });
        Assert.Equal(257, ids.Count);
    }
}
