// SPDX-License-Identifier: MIT
using Xunit;
using static Kiln.InstanceHarness;

namespace Kiln;

[Collection("instance data")]
public sealed class InstanceBuildChestTests : IDisposable
{
    private readonly InstanceHarness _h = new();

    public void Dispose() => _h.Dispose();

    [Theory]
    [InlineData(false, false)]
    [InlineData(true, false)]
    [InlineData(false, true)]
    [InlineData(true, true)]
    public void ANewChestStagesItsWholeInventoryAndRestoresCustomGearData(bool staged, bool background)
    {
        using var native = background ? new FakeSavesTable() : null;
        var w = _h.World;
        var chest = w.Chest(ChestTemplate, A);
        // A newly placed chest, filled after its inventory initializes, as Build's callers do.
        var gear = w.Give(chest, 2, Rec.Of(Rec.Sword, level: 23, perksAvailable: 4, perksUnlocked: 3));
        _h.Tag(gear, 17);
        w.Give(chest, 3, Rec.Of(Rec.Can, fuel: 2133, fuelMax: 6400));
        if (staged) _h.StageOnly(1);
        else _h.Save(1);

        var holder = _h.Bundle(1, "instances/sword-mod")!["holders"]![0]!;
        Assert.Equal(1u, holder["records"]![0]!["seen"]!.GetValue<uint>());
        Assert.NotNull(holder["witness"]!["1"]);
        Assert.Equal(staged ? DataMatch.Staged : DataMatch.Exact, _h.Restart(1, FakeInstanceWorld.Load(w.SaveGame())));
        var back = _h.World.HolderAt(ChestTemplate, A);
        Assert.Equal(17, _h.Count(_h.World.At(back, 2)));
        Assert.Equal(InstanceMatch.Exact, Assert.Single(_h.Of<InstanceDataRestoredEvent>()).Match);
        Assert.Empty(_h.Of<InstanceDataLostEvent>());
        Assert.Empty(_h.Parked());
    }

    [Fact]
    public void RecreatingAnUnsavedChestSetsOldItemDataAsideBeforeAnySaveOrRestart()
    {
        var w = _h.World;
        var chest = w.Chest(ChestTemplate, A);
        var gear = w.Give(chest, 2, Rec.Of(Rec.Sword));
        _h.Tag(gear, 17);

        // The reported 32.18 log removes the holder first, then its items, before their first save.
        // Undo later creates a new chest and new items at the same position; it does not transfer instance data.
        w.Unload(chest);
        Assert.Equal(InstanceParkReason.HolderAway, Assert.Single(_h.Of<InstanceDataParkedEvent>()).Reason);
        var back = w.Chest(ChestTemplate, A);
        var replacement = w.Give(back, 2, Rec.Of(Rec.Sword));
        _h.Tick();

        Assert.Null(_h.Count(replacement));
        var lost = Assert.Single(_h.Of<InstanceDataLostEvent>());
        Assert.Equal(InstanceLossReason.Ambiguous, lost.Reason);
        Assert.Contains(InstanceMatcher.NoListReason, lost.Detail);
        Assert.Equal(ParkedState.SetAside, Assert.Single(_h.Parked()).State);
        Assert.Equal(17, _h.Parked()[0].Value!.Count);

        // Staging records the already-set-aside state; it did not cause the missing witness.
        _h.Save(1);
        var record = _h.Bundle(1, "instances/sword-mod")!["holders"]![0]!["records"]![0]!;
        Assert.Equal("aside", record["state"]!.GetValue<string>());
        Assert.Equal(0u, record["seen"]!.GetValue<uint>());
        _h.Events.Clear();
        Assert.Equal(DataMatch.Exact, _h.Restart(1, FakeInstanceWorld.Load(w.SaveGame())));
        back = _h.World.HolderAt(ChestTemplate, A);
        Assert.Null(_h.Count(_h.World.At(back, 2)));
        Assert.Empty(_h.Of<InstanceDataLostEvent>());
        Assert.Equal(ParkedState.SetAside, Assert.Single(_h.Parked()).State);
    }
}
