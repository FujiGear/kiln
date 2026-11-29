// SPDX-License-Identifier: MIT
// The villager graph's join check (VillagerGraphGate): the same hash passes, another one, or the game's own on one side, is refused
// with the difference in words.
using Kiln;
using Xunit;

namespace Kiln.Network.Tests;

public sealed class VillagerGraphGateTests
{
    private const string Game = VillagerGraphGate.GameHash;

    [Fact]
    public void TheSameGraphPasses()
    {
        Assert.Null(VillagerGraphGate.Describe("879f3c947c7cb635", "879f3c947c7cb635"));
        Assert.Null(VillagerGraphGate.Describe(Game, Game));
    }

    [Fact]
    public void AClientWithoutTheMovesIsRefused()
    {
        var text = VillagerGraphGate.Describe("879f3c947c7cb635", Game);
        Assert.Contains("the server's villagers fight with the player's moves, yours have the game's own", text);
        Assert.Contains("Join with the same mods", text);
    }

    [Fact]
    public void AClientWithMovesTheServerLacksIsRefused() =>
        Assert.Contains("the server's villagers have the game's own animations, yours fight with the player's moves",
            VillagerGraphGate.Describe(Game, "879f3c947c7cb635"));

    [Fact]
    public void TwoMergesThatDifferAreRefused() =>
        Assert.Contains("yours have them merged differently", VillagerGraphGate.Describe("879f3c947c7cb635", "1111111111111111"));

    [Fact]
    public void AnOlderPeerCountsAsTheGamesOwn()
    {
        // no key in the handshake (an older Kiln, a client without Kiln) is the game's own graph; this side has no service in the tests
        Assert.Equal(Game, VillagerGraphGate.OwnHash());
        Assert.Null(VillagerGraphGate.Difference(new Dictionary<string, string>()));
        Assert.Null(VillagerGraphGate.Difference(new Dictionary<string, string> { [VillagerGraphGate.KeyHash] = "not a hash" }));
        Assert.NotNull(VillagerGraphGate.Difference(new Dictionary<string, string> { [VillagerGraphGate.KeyHash] = "879f3c947c7cb635" }));
        Assert.Equal(Game, VillagerGraphGate.Properties()[VillagerGraphGate.KeyHash]);
    }
}
