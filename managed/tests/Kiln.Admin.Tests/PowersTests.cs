// SPDX-License-Identifier: MIT
using System.Text.Json.Nodes;
using Kiln.TestKit;
using Xunit;

namespace Kiln.Admin.Tests;

/// <summary>Kiln.Admin's per-player powers on the kit's fake players and fake kiln.combat: a power is the player's,
/// never the slot's (entity ids are reused by the next player who joins).</summary>
public sealed class PowersTests
{
    /// <summary>Runs Kiln.Admin's ops in a harness, as the kiln-admin mod (its own ModContext and native owner).</summary>
    private sealed class AdminOps : IDisposable
    {
        private readonly KilnHarness _k;
        private readonly ModContext _ctx;
        private readonly Bridge _bridge;

        public AdminOps(KilnHarness k)
        {
            _k = k;
            var dir = Path.Combine(k.DataDirectory, "kiln-admin");
            Directory.CreateDirectory(dir);
            _ctx = HostAccess.CreateContext(new ModInfo("kiln-admin", "Admin", "test", Path.Combine(k.ModsDirectory, "kiln-admin")), 0x4b41_0001, dir);
            _bridge = new Bridge(Path.Combine(dir, "bridge"), _ctx.Log);
            As(() =>
            {
                Ops.DataDirectory = dir;
                Ops.RegisterAll(_bridge, _ctx.Log);
                Ops.RegisterRulesSafe(_bridge, _ctx.Log);
            });
        }

        public void As(Action a) => _k.Run(() =>
        {
            var previous = ModContext.CurrentMod;
            ModContext.CurrentMod = _ctx;
            try
            {
                a();
            }
            finally
            {
                ModContext.CurrentMod = previous;
            }
        });

        public JsonObject Call(string op, JsonObject args)
        {
            JsonObject? result = null;
            args["op"] = op;
            var wire = (JsonObject)JsonNode.Parse(args.ToJsonString())!;  // as a request arrives: parsed JSON
            As(() =>
            {
                _bridge.Execute(wire, r => result = r);
                _bridge.FinishPending();
            });
            Assert.NotNull(result);
            return result!;
        }

        public JsonNode? Ok(string op, JsonObject args)
        {
            var r = Call(op, args);
            Assert.True(r["ok"]?.GetValue<bool>() == true, $"{op}: {r.ToJsonString()}");
            return r["data"];
        }

        public void Dispose()
        {
            _k.Run(() => _ctx.Retire());
            _bridge.Dispose();
        }
    }

    [Fact]
    public void God_mode_from_the_god_op_ends_when_the_player_leaves_and_never_passes_to_the_next_player_in_the_slot()
    {
        using var k = new KilnHarness();
        using var ops = new AdminOps(k);
        var alice = k.Players.Join("Alice");
        k.Step();
        k.Combat.SetHealth(alice.Entity, 100, 100);
        var god = ops.Ok("god", new JsonObject { ["entity"] = alice.Entity.Value, ["on"] = true })!;
        Assert.True(god["god"]!.GetValue<bool>());
        k.Step(2);
        Assert.True(k.Run(() => Combat.IsInvulnerable(alice.Entity)));

        alice.Leave();
        k.Step(8);
        var bob = k.Players.Join("Bob");
        k.Step(8);
        Assert.Equal(alice.Entity, bob.Entity);  // the slot, and with it the entity id, is Alice's old one
        k.Combat.SetHealth(bob.Entity, 100, 100);
        Assert.False(k.Run(() => Combat.IsInvulnerable(bob.Entity)), "Bob inherited Alice's god mode through the reused entity id");
        k.Combat.Hit(bob.Entity, 30);
        k.Step(3);
        Assert.Equal(70, k.Combat.Health(bob.Entity)!.Current);
    }
}
