// SPDX-License-Identifier: MIT
// kiln:chatlines v1 through Kiln.Network's real engine over a loopback (one engine in both roles, as CommandIndexLoopbackTests):
// a client's Caps decide what the server thinks that player's chat draws (the connection's player, never the message), the
// RichLine goes to that peer, a server line to a player without the channel is never rich, and a peer's Caps go with it.
using Xunit;

namespace Kiln.Api.Tests;

public sealed class ChatLinesLoopbackTests : KilnTest
{
    private static readonly Player Guest = new() { Entity = new(12), Name = "Guest", SteamId = 76561190000000012,
        State = PlayerState.InGame, Permissions = PlayerPermissions.EditWorld, PermissionsKnown = true };

    private sealed class Loop : INetTransport
    {
        public uint Peer = 0x81;
        public uint Entity;
        public bool DropClientData;
        public readonly Queue<(uint From, byte[] Frame)> Inbox = new();
        public readonly List<(uint To, byte[] Frame)> Sent = [];

        public int Send(uint to, byte[] frame)
        {
            Sent.Add((to, frame));
            if (DropClientData && to == NetNative.PeerServer && Wire.TryHeader(frame, out var type) && type == Wire.Type.Data)
                return NetNative.Ok;
            if (to == NetNative.PeerServer) Inbox.Enqueue((Peer, frame));
            else if (to == Peer) Inbox.Enqueue((NetNative.PeerServer, frame));
            return NetNative.Ok;
        }

        public NetNative.Status Status() => new() { Roles = NetNative.RoleServer | NetNative.RoleClient, MaxFrame = 1200 };
        public NetNative.PeerInfo? Info(uint p) => new NetNative.PeerInfo
            { Peer = p, Flags = p == Peer ? NetNative.PeerProved | NetNative.PeerHasPlayer : 0, Entity = p == Peer ? Entity : 0 };
        public int Kick(uint p, uint reason) => NetNative.Ok;

        public void Pump()
        {
            for (var i = 0; i < 64 && Inbox.Count > 0; i++)
                while (Inbox.TryDequeue(out var f)) NetEngine.OnFrame(f.From, f.Frame);
        }
    }

    private sealed class Gate : NetAdmission.IGate
    {
        public int Set(uint mode) => NetNative.Ok;
        public int Release(uint peer) => NetNative.Ok;
        public NetNative.GateInfo Read() => new() { Caps = NetNative.GateCanHold | NetAdmission.GateCanHoldAll, Mode = uint.MaxValue };
        public int Kick(uint peer, uint reason) => NetNative.Ok;
    }

    private readonly Loop _loop = new();
    private readonly bool _modsLoaded = Lifecycle.ModsLoaded;

    public ChatLinesLoopbackTests()
    {
        Permissions.FindPlayer = id => id == Guest.Entity ? Guest : null;
        NetNative.TestTransport = _loop;
        NetEngine.TestServerRole = true;
        NetEngine.TestHosting = false;
        NetAdmission.ResetForTests();
        NetAdmission.TestGate = new Gate();
        Lifecycle.ModsLoaded = true;
        ChatLinesNetwork.ResetForTests();
        ChatLinesNetwork.LocalState = () => (false, EntityId.None);
    }

    public override void Dispose()
    {
        ChatLinesNetwork.ResetForTests();
        NetEngine.OnPeer(NetNative.PeerServer, false);
        NetEngine.OnPeer(_loop.Peer, false);
        NetEngine.TestHosting = null;
        NetAdmission.ResetForTests();
        NetAdmission.TestGate = null;
        NetEngine.UseConfigForTests(new NetworkConfig());
        NetNative.TestTransport = null;
        NetEngine.TestServerRole = null;
        Lifecycle.ModsLoaded = _modsLoaded;
        base.Dispose();
    }

    private NetPeer Join()
    {
        _loop.Entity = (uint)Guest.Entity.Value;
        NetEngine.OnPeer(_loop.Peer, true);
        var p = NetEngine.ServerPeers().Single(x => x.Id == _loop.Peer);
        NetEngine.RefreshInfo(p);
        NetEngine.OnPeer(NetNative.PeerServer, true);
        NetEngine.ServerLink!.NextHelloAt = DateTime.UtcNow.AddSeconds(-1);
        for (var frame = 0; frame < 3; frame++)
        {
            NetEngine.ClientUiFrame();
            _loop.Pump();
        }
        Assert.Equal(NetPeerState.Ready, p.State);
        return p;
    }

    [Fact]
    public void Caps_from_a_client_decide_its_players_features_and_the_RichLine_reaches_that_peer()
    {
        ChatLinesNetwork.Start();
        var peer = Join();
        Assert.True(peer.HasChannel(ChatLinesNetwork.ChannelName));
        Assert.Equal(ChatClientFeatures.None, ChatLinesNetwork.FeaturesOf(Guest.Entity));  // the Caps sent at Ready said none
        Assert.True(ChatLinesNetwork.Channel!.SendToServer(new ChatLinesCaps(1, ChatClientFeatures.Rich | ChatClientFeatures.Click)));
        _loop.Pump();
        Assert.Equal(ChatClientFeatures.Rich | ChatClientFeatures.Click, ChatLinesNetwork.FeaturesOf(Guest.Entity));
        Assert.Equal(ChatClientFeatures.None, ChatLinesNetwork.FeaturesOf(new EntityId(13)));  // another player: not this peer's

        var body = ChatLinesCodec.Write(new ChatRichLine(0x80000007, ChatLineCategory.System, "kiln", ChatText.Parse("<gold>hello</gold>")));
        var sent = _loop.Sent.Count;
        Assert.True(ChatLinesNetwork.Deliver(Guest.Entity, body));
        var frame = Assert.Single(_loop.Sent.Skip(sent));
        Assert.Equal(_loop.Peer, frame.To);
        Assert.True(frame.Frame.AsSpan().IndexOf(body.AsSpan()) > 0);  // the body as it is, after the header and message id
        _loop.Pump();  // the client's handler (ChatLinesClient.Deliver) takes it without a word

        // the connection goes: so do its Caps
        NetEngine.OnPeer(_loop.Peer, false);
        Assert.Equal(ChatClientFeatures.None, ChatLinesNetwork.FeaturesOf(Guest.Entity));
    }

    [Fact]
    public void A_reused_peer_id_does_not_inherit_the_previous_connections_caps()
    {
        ChatLinesNetwork.Start();
        var old = Join();
        ChatLinesNetwork.OnCaps(old, new ChatLinesCaps(1, ChatClientFeatures.Rich));
        Assert.Equal(ChatClientFeatures.Rich, ChatLinesNetwork.FeaturesOf(Guest.Entity));
        NetEngine.OnPeer(_loop.Peer, false);
        NetEngine.OnPeer(NetNative.PeerServer, false);
        _loop.DropClientData = true;  // a new Ready connection, before its first Caps reaches the server
        var replacement = Join();
        Assert.NotSame(old, replacement);
        Assert.Equal(old.Id, replacement.Id);
        Assert.Equal(ChatClientFeatures.None, ChatLinesNetwork.FeaturesOf(Guest.Entity));
    }

    [Fact]
    public void A_feature_flag_change_is_sent_even_if_the_epoch_was_sampled_during_a_fault()
    {
        var previous = ChatLinesClient.Sink;
        var sink = new MutableSink { Flags = ChatClientFeatures.Rich };
        try
        {
            ChatLinesClient.Sink = sink;
            ChatLinesNetwork.Start();
            Join();
            Assert.Equal(ChatClientFeatures.Rich, ChatLinesNetwork.FeaturesOf(Guest.Entity));
            // Native FEATURES reads flags before its change counter. A fault between those reads can return the
            // previous flags with the new epoch, followed by the new flags with that same epoch on the next poll.
            sink.Flags = ChatClientFeatures.None;
            typeof(ChatLinesNetwork).GetMethod("SendCaps", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Static)!
                .Invoke(null, [false]);
            _loop.Pump();
            Assert.Equal(ChatClientFeatures.None, ChatLinesNetwork.FeaturesOf(Guest.Entity));
        }
        finally { ChatLinesClient.Sink = previous; }
    }

    private sealed class MutableSink : ChatLinesClient.ISink
    {
        internal ChatClientFeatures Flags;
        public bool Deliver(object? link, ReadOnlySpan<byte> body) => true;
        public ChatClientFeatures Features(out uint changes) { changes = 1; return Flags; }
    }

    [Fact]
    public void A_server_line_to_a_player_whose_game_lacks_the_channel_is_never_rich()
    {
        Join();  // the handshake before the channel was opened: this peer has no kiln:chatlines
        ChatLinesNetwork.Start();
        Assert.Equal(ChatClientFeatures.None, ChatLinesNetwork.FeaturesOf(Guest.Entity));
        var sent = _loop.Sent.Count;
        Assert.False(ChatLinesNetwork.Deliver(Guest.Entity, [1, 2, 3]));
        Assert.Equal(sent, _loop.Sent.Count);
    }
}
