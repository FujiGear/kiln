// SPDX-License-Identifier: MIT
using Kiln;
using System.Numerics;
using System.Runtime.InteropServices;
using Xunit;
namespace MapTests;
public sealed class NativeActionsTests : MapTestBase, IDisposable
{
    public NativeActionsTests()
    {
        MapNativeActions.SnapshotOverride = () => (1, [new NativeMapAction(17, "emf:teleports", "tp", "Teleport", 1000)]);
        NativeMapActionsRuntime.Clear();
        T.IsHosting = true;
    }
    private KeyPress Press(bool down = true) => new(1, 0, KeyMods.Shift, down, false, false, false)
        { Position = new Vector2(500, 500), Owned = !down };

    [Fact]
    public async Task NativeDispatchUsesAuthenticatedSenderAndSharedRateGate()
    {
        var seen = new List<(NativeMapAction, MapSender, double, double)>();
        MapNativeActions.DispatchOverride = (a, s, x, z) => { seen.Add((a, s, x, z)); return 0; };
        var sender = new MapSender(new EntityId(42), "Ana", 99, null, true);
        var w = new MapActionWire(1, "emf:teleports", "tp", 20, 30, null, 0, 0, null, null);
        Assert.Equal(MapActionStatus.Ok, (await MapActionServer.Serve(w, sender, 1000)).Status);
        Assert.Equal((17ul, 42u, 99ul, 20d, 30d), (seen[0].Item1.Owner, seen[0].Item2.Player.Value, seen[0].Item2.AccountId, seen[0].Item3, seen[0].Item4));
        for (var i = 1; i < 20; i++) await MapActionServer.Serve(w, sender, 1000);
        Assert.Equal(MapActionStatus.Refused, (await MapActionServer.Serve(w, sender, 1000)).Status);
        Assert.Equal(20, seen.Count);
        Assert.NotEqual(MapActionStatus.Ok, (await MapActionServer.Serve(w with { Mod = "other" }, sender, 20_000)).Status);
        Assert.NotEqual(MapActionStatus.Ok, (await MapActionServer.Serve(w, sender with { Player = EntityId.None }, 20_000)).Status);
        Assert.Equal(20, seen.Count);
    }
    [Fact]
    public void HoldCompletesOnceAndKeepsItsRelease()
    {
        Assert.True(MapActionHold.Input(Press()));
        T.NowMs += 999; MapActionHold.Step(); Assert.Empty(T.Client);
        T.NowMs++; MapActionHold.Step(); Assert.Single(T.Client);
        MapActionHold.Step(); Assert.Single(T.Client);
        Assert.True(MapActionHold.Input(Press(false))); Assert.Single(T.Client);
    }
    [Theory]
    [InlineData(KeyOwnEnd.Focus)]
    [InlineData(KeyOwnEnd.World)]
    [InlineData(KeyOwnEnd.Lost)]
    public void SyntheticOwnershipEndsCancelWithoutFiring(KeyOwnEnd end)
    {
        Assert.True(MapActionHold.Input(Press()));
        MapActionHold.Input(Press(false) with { Ended = end });
        T.NowMs += 2000; MapActionHold.Step(); Assert.Empty(T.Client);
    }
    [Fact]
    public void EarlyReleaseCaptureCloseAndSessionChangeCancel()
    {
        Assert.True(MapActionHold.Input(Press()));
        T.NowMs += 500; Assert.True(MapActionHold.Input(Press(false))); Assert.Empty(T.Client);
        Assert.True(MapActionHold.Input(Press()));
        T.NowMs += 2000; MapActionHold.Step(captured: true); Assert.Empty(T.Client);
        Assert.True(MapActionHold.Input(Press()));
        ViewData = null; T.NowMs += 2000; MapActionHold.Step(); Assert.Empty(T.Client);
        ViewData = Data(); Assert.True(MapActionHold.Input(Press()));
        ViewData = ViewData with { Session = 4 }; T.NowMs += 2000; MapActionHold.Step(); Assert.Empty(T.Client);
    }
    [Fact]
    public void DeclarationChunksAreAtomicOrderedAndClearAtDisconnect()
    {
        NativeMapActionsRuntime.Receive(new(2, 0, false, "emf:one", "a", "A", 1000));
        Assert.Empty(NativeMapActionsRuntime.Received);
        NativeMapActionsRuntime.Receive(new(2, 1, false, "emf:two", "b", "B", 500));
        NativeMapActionsRuntime.Receive(new(2, 2, true, "", "", "", 0));
        Assert.Equal(2, NativeMapActionsRuntime.Received.Count);
        NativeMapActionsRuntime.Receive(new(3, 0, false, "emf:three", "c", "C", 1000));
        NativeMapActionsRuntime.Receive(new(3, 2, true, "", "", "", 0));
        Assert.Equal(2, NativeMapActionsRuntime.Received.Count);
        NativeMapActionsRuntime.Receive(new(4, 0, true, "", "", "", 0));
        Assert.Empty(NativeMapActionsRuntime.Received);
        NativeMapActionsRuntime.Clear();
    }
    [Fact]
    public void HostedNativeWorkWaitsForServerDrainRatherThanRunningOnClientThread()
    {
        var ran = false;
        new NetworkMapTransport().PostServer(null, () => ran = true);
        Assert.False(ran);
        NativeMapActionsRuntime.DrainServer();
        Assert.True(ran);
    }
    [Fact]
    public void DeclarationWireRoundTripsWithoutCountCap()
    {
        for (uint i = 0; i < 1100; i++)
        {
            var item = new NativeMapActionsWire(19, i, false, "native-map:19", "id" + i, "Display name", 2000);
            var writer = new NetWriter(); item.Encode(writer);
            var reader = new NetReader(writer.ToArray());
            var copy = NativeMapActionsWire.Decode(ref reader);
            Assert.Equal(item, copy); Assert.True(reader.End);
            NativeMapActionsRuntime.Receive(copy);
        }
        NativeMapActionsRuntime.Receive(new(19, 1100, true, "", "", "", 0));
        Assert.Equal(1100, NativeMapActionsRuntime.Received.Count);
    }
    [Fact]
    public void CompletedGestureIsDroppedOnFocusLossBeforeClientDispatch()
    {
        Assert.True(MapActionHold.Input(Press()));
        T.NowMs += 1000; MapActionHold.Step(); Assert.Single(T.Client);
        MapActionHold.Input(Press(false) with { Ended = KeyOwnEnd.Focus });
        T.Client.Dequeue()(); Assert.Empty(T.Server); Assert.Empty(T.Sent);
    }
    [Fact]
    public void CaptureBetweenCompletionAndDispatchCancelsEvenIfReleasedAgain()
    {
        Assert.True(MapActionHold.Input(Press()));
        T.NowMs += 1000; MapActionHold.Step(); Assert.Single(T.Client);
        MapActionHold.Step(captured: true);
        T.Client.Dequeue()(); Assert.Empty(T.Server);
    }
    [Fact]
    public void HostingDeclarationReplacementInvalidatesStartedGesture()
    {
        Assert.True(MapActionHold.Input(Press()));
        MapNativeActions.SnapshotOverride = () => (2, [new NativeMapAction(17, "emf:teleports", "tp", "Teleport", 5000)]);
        T.NowMs += 1000; MapActionHold.Step();
        while (T.Client.TryDequeue(out var work)) work();
        Assert.Empty(T.Server);
    }
    [Fact]
    public void StaleFrameCannotStartOrCompleteHold()
    {
        ViewData = Data(age: 121); Assert.False(MapActionHold.Input(Press()));
        ViewData = Data(); Assert.True(MapActionHold.Input(Press()));
        ViewData = Data(age: 121); T.NowMs += 1000; MapActionHold.Step(); Assert.Empty(T.Client);
    }
    [Fact]
    public void NativeLayoutMatchesCHeader()
    {
        Assert.Equal(40, Marshal.SizeOf<MapNativeActions.Table>());
        Assert.Equal(64, Marshal.SizeOf<MapNativeActions.Declaration>());
        Assert.Equal(32, Marshal.SizeOf<MapNativeActions.Request>());
    }
    public new void Dispose()
    {
        MapNativeActions.SnapshotOverride = null; MapNativeActions.DispatchOverride = null;
        NativeMapActionsRuntime.Clear(); base.Dispose();
    }
}
