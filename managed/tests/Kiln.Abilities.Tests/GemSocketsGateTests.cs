// SPDX-License-Identifier: MIT
// G11b: Gems.AllowSockets as the Gate's front-end of kiln:gemSockets. A mod built for the Gate (ModContext.GateGeneration 1, set
// by Kiln.Host from the start's composition) writes its layer of the registry; an older mod's call, and Kiln's own, keep their
// own allowance and rolls (their numbers stay what they were).
using Kiln;
using Xunit;

namespace Kiln.AbilitiesTests;

public sealed class GemSocketsGateTests
{
    private static ModContext Mod(int generation)
    {
        var m = HostAccess.CreateContext(new ModInfo("gate-sockets", "gate-sockets", "1.0.0", Path.GetTempPath()), 0, Path.GetTempPath());
        m.GateGeneration = generation;
        return m;
    }

    [Fact]
    public void OnlyAModBuiltForTheGateGoesToTheRegistry()
    {
        Assert.True(Gems.UsesRegistry(Mod(1)));
        Assert.False(Gems.UsesRegistry(Mod(0)));  // an older mod: its own path, unchanged
        Assert.False(Gems.UsesRegistry(null));    // Kiln's own call (no mod on the thread)
    }

    [Fact]
    public void AnOlderModsCallKeepsItsOwnAllowance()
    {
        var mod = Mod(0);
        var was = ModContext.CurrentMod;
        ModContext.CurrentMod = mod;
        try
        {
            Gems.AllowSockets(GemSocketKinds.Rings);
            Assert.Equal(GemSocketKinds.Rings, Gems.SocketKinds & GemSocketKinds.Rings);
            Gems.AllowSockets(GemSocketKinds.None);
            Assert.Equal(GemSocketKinds.None, Gems.SocketKinds & GemSocketKinds.Rings);
        }
        finally { ModContext.CurrentMod = was; }
    }
}
