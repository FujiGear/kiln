// SPDX-License-Identifier: MIT
using System.Collections.Concurrent;
using Xunit;

namespace Kiln.Network.Tests;

/// <summary>A lab peer stands in for a lab bot's player (PETS-2: a player's Kiln game, on the wire, for a bot whose game
/// speaks no Kiln): the server's messages to that player go to the lab peer and the lab peer's messages are that player's;
/// it ends when asked or when the lab peer leaves; only a lab peer with its handshake done, for a player, and one at a time.</summary>
[Collection(nameof(SteamGuardRelayTests))]  // the engine's statics (TestTransport): never at once with the others
public sealed class LabStandInTests : IDisposable
{
    private const uint Game = 0x21, Game2 = 0x22, Lab = NetNative.PeerLab | 0x5, Lab2 = NetNative.PeerLab | 0x6;
    private static readonly EntityId Bot = new(7);
    private readonly Fake _net = new();

    private sealed class Fake : INetTransport
    {
        public readonly ConcurrentDictionary<uint, uint> Players = new();
        public int Send(uint peer, byte[] frame) => NetNative.Ok;
        public NetNative.Status Status() => new() { Roles = NetNative.RoleServer, MaxFrame = 1200 };
        public NetNative.PeerInfo? Info(uint peer) => Players.TryGetValue(peer, out var e)
            ? new NetNative.PeerInfo { Peer = peer, Flags = NetNative.PeerHasPlayer, Entity = e, Account = 1 }
            : new NetNative.PeerInfo { Peer = peer };
        public int Kick(uint peer, uint reason) => NetNative.Ok;
    }

    public LabStandInTests()
    {
        NetNative.TestTransport = _net;
        NetEngine.TestServerRole = true;
    }

    public void Dispose()
    {
        foreach (var p in new[] { Game, Game2, Lab, Lab2 }) NetEngine.OnPeer(p, false);
        NetNative.TestTransport = null;
        NetEngine.TestServerRole = null;
    }

    private NetPeer Up(uint id, bool ready = true)
    {
        NetEngine.OnPeer(id, true);
        var p = NetEngine.ServerPeers().Single(x => x.Id == id);
        if (ready) p.State = NetPeerState.Ready;
        return p;
    }

    [Fact]
    public void A_lab_peer_stands_in_for_a_bots_player_until_it_stops_or_leaves()
    {
        _net.Players[Game] = Bot.Value;
        var game = Up(Game, ready: false);   // the bot's own game: no Kiln, never Ready
        Assert.Equal(Bot, game.Player);
        Assert.Same(game, NetEngine.PeerOfPlayer(Bot));
        var lab = Up(Lab);
        NetEngine.StandIn(lab, Bot);
        Assert.Same(lab, NetEngine.PeerOfPlayer(Bot));
        Assert.Equal(Bot, lab.Player);   // its messages are the player's (NetContext.Player)
        NetEngine.StandIn(lab, EntityId.None);
        Assert.Same(game, NetEngine.PeerOfPlayer(Bot));
        Assert.True(lab.Player.IsNone);
        NetEngine.StandIn(lab, Bot);
        NetEngine.OnPeer(Lab, false);
        Assert.Same(game, NetEngine.PeerOfPlayer(Bot));
    }

    [Fact]
    public void Only_a_ready_lab_peer_stands_in_for_a_player_and_one_at_a_time()
    {
        _net.Players[Game] = Bot.Value;
        var game = Up(Game);
        Assert.Throws<ArgumentException>(() => NetEngine.StandIn(game, Bot));   // a player's game never may
        var lab = Up(Lab);
        Assert.Throws<ArgumentException>(() => NetEngine.StandIn(lab, new EntityId(5000)));   // not a player
        var waiting = Up(Lab2, ready: false);
        Assert.Throws<InvalidOperationException>(() => NetEngine.StandIn(waiting, Bot));   // handshake not done
        NetEngine.StandIn(lab, Bot);
        waiting.State = NetPeerState.Ready;
        Assert.Throws<InvalidOperationException>(() => NetEngine.StandIn(waiting, Bot));   // another stands in
        Assert.Same(lab, NetEngine.PeerOfPlayer(Bot));
    }

    // review of PETS-2: a stand-in outlived the player's own connection. A player's entity id goes to the next player who
    // joins, so the lab peer then spoke for that one (its messages were theirs, the server's messages to them came to it)
    [Fact]
    public void A_stand_in_ends_when_the_players_own_connection_ends()
    {
        _net.Players[Game] = Bot.Value;
        Up(Game, ready: false);
        var lab = Up(Lab);
        NetEngine.StandIn(lab, Bot);
        Assert.Same(lab, NetEngine.PeerOfPlayer(Bot));
        NetEngine.OnPeer(Game, false);   // the bot left: its leave, a kick, a crash
        Assert.True(lab.Player.IsNone);
        Assert.Null(NetEngine.PeerOfPlayer(Bot));
        _net.Players[Game2] = Bot.Value;   // the next player gets the same entity id
        var next = Up(Game2, ready: false);
        Assert.Same(next, NetEngine.PeerOfPlayer(Bot));
        Assert.True(lab.Player.IsNone);
    }
}
