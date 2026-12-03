// SPDX-License-Identifier: MIT
// Player.IsInGameplay / IsInGameplayKnown from kiln.players' flags (KILN_PLAYER_HAS_GAMEPLAY, KILN_PLAYER_IN_GAMEPLAY;
// since 0.2.0-dev.32.17), through the real Players.Convert, without a game.
using Xunit;

namespace Kiln.PlayerTests;

public sealed unsafe class GameplayFlagTests
{
    private const uint FromRecords = 0x10, HasGameplay = 0x40, InGameplay = 0x80;  // kiln_players.h KilnPlayer.flags

    private static Player Map(uint flags)
    {
        var n = new Players.NativePlayer { Entity = 3, State = (uint)PlayerState.InGame, Flags = flags };
        return Players.Convert(&n);
    }

    [Fact]
    public void ReadAndPlaying()
    {
        var p = Map(FromRecords | HasGameplay | InGameplay);
        Assert.True(p.IsInGameplay);
        Assert.True(p.IsInGameplayKnown);
    }

    [Fact]
    public void ReadAndStillLoading()
    {
        var p = Map(FromRecords | HasGameplay);
        Assert.False(p.IsInGameplay);
        Assert.True(p.IsInGameplayKnown);
    }

    [Fact]
    public void NotReadMeansUnknownNeverPlaying()
    {
        var p = Map(FromRecords | InGameplay);  // the bit means nothing without HasGameplay
        Assert.False(p.IsInGameplay);
        Assert.False(p.IsInGameplayKnown);
        Assert.True(p.InGame);
    }
}
