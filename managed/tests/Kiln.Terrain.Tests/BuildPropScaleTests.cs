// SPDX-License-Identifier: MIT
// BuildOptions.Scale (since 0.2.0-dev.32.17): a prop placed at one uniform scale, and the journal putting it back at that
// scale on undo and redo. The fake kiln.build table stands in for the engine; what the game does with the scale (the
// collider, a joined client, a restart) is lab and client evidence (out/kp-scale/LAB.md).
using System.Numerics;
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace TerrainTests;

[Collection(nameof(BuildGuardTests))]
public sealed class BuildPropScaleTests
{
    private static readonly WorldPosition At = new(32, 52, 32);

    private static KilnHarness Start(bool scale = true)
    {
        FakeBuildTable.Use();
        var kiln = new KilnHarness(); kiln.Step(2); FakeBuildTable.Reset();
        if (scale) kiln.Capabilities.Override("build.prop_scale", true);
        else kiln.Capabilities.Override("build.prop_scale", false, "switched off by the test");
        return kiln;
    }

    // actors 93171-93178: Build's history lives for the process, so no other test of this suite may use them
    private static BuildOptions Options(uint actor, float scale = 1f) => new() { Actor = new EntityId(actor), Scale = scale };

    [Fact]
    public void The_default_scale_is_one_and_the_place_request_carries_it()
    {
        using var kiln = Start();
        Assert.Equal(1f, BuildOptions.Default.Scale);
        var plain = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), At, options: Options(93171)));
        Assert.Equal(112u, FakeBuildTable.LastPlaceSize);
        Assert.Equal(1f, FakeBuildTable.LastPlaceScale);
        Assert.Equal(Vector3.One, kiln.Run(() => Build.Prop(plain))!.Scale);
        var big = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), At, options: Options(93171, 2.5f)));
        Assert.Equal(2.5f, FakeBuildTable.LastPlaceScale);
        Assert.Equal(new Vector3(2.5f), kiln.Run(() => Build.Prop(big))!.Scale);
        Assert.True(kiln.Run(() => Build.PropScaleAvailable));
    }

    [Theory]
    [InlineData(0f)]
    [InlineData(-1f)]
    [InlineData(float.NaN)]
    [InlineData(float.PositiveInfinity)]
    public void A_scale_that_is_not_finite_and_above_zero_throws_and_places_nothing(float scale)
    {
        using var kiln = Start();
        var before = FakeBuildTable.LastPlaced;
        kiln.Run(() => Assert.Throws<ArgumentOutOfRangeException>(() => Build.PlaceProp(Guid.NewGuid(), At, options: Options(93172, scale))));
        Assert.Equal(before, FakeBuildTable.LastPlaced);
        Assert.Empty(Build.History("player:93172"));
    }

    [Fact]
    public void A_scale_other_than_one_needs_build_prop_scale()
    {
        using var kiln = Start(scale: false);
        Assert.False(kiln.Run(() => Build.PropScaleAvailable));
        var e = kiln.Run(() => Assert.Throws<KilnUnavailableException>(() => Build.PlaceProp(Guid.NewGuid(), At, options: Options(93173, 2f))));
        Assert.Equal("build.prop_scale", e.Capability);
        Assert.Empty(Build.History("player:93173"));
        // the template's own size needs no row
        Assert.False(kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), At, options: Options(93173))).IsNone);
    }

    [Fact]
    public async Task Undo_and_redo_of_a_scaled_placement_keep_its_scale()
    {
        using var kiln = Start();
        const string owner = "player:93174";
        var prop = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), At, options: Options(93174, 2f)));
        var undo = await kiln.Run(() => Build.Undo(owner));
        Assert.Equal(1, undo!.PropsRemoved);
        Assert.True(undo.Complete, undo.Reason);
        Assert.Null(kiln.Run(() => Build.Prop(prop)));
        var redo = await kiln.Run(() => Build.Redo(owner));
        Assert.Equal(1, redo!.PropsRestored);
        Assert.True(redo.Complete, redo.Reason);
        Assert.Equal(new Vector3(2f), FakeBuildTable.ScaleOf(FakeBuildTable.LastPlaced));
        var again = await kiln.Run(() => Build.Undo(owner));
        Assert.Equal(1, again!.PropsRemoved);
        Assert.True(again.Complete, again.Reason);
    }

    [Fact]
    public async Task Undo_and_redo_after_a_scaled_removal_restore_the_scale()
    {
        using var kiln = Start();
        const string owner = "player:93175";
        var prop = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), At, options: new BuildOptions { Journal = false, Scale = 3f }));
        Assert.True(kiln.Run(() => Build.RemoveProp(prop, Options(93175))));
        var undo = await kiln.Run(() => Build.Undo(owner));
        Assert.Equal(1, undo!.PropsRestored);
        Assert.True(undo.Complete, undo.Reason);
        var back = FakeBuildTable.LastPlaced;
        Assert.Equal(new Vector3(3f), FakeBuildTable.ScaleOf(back));
        var redo = await kiln.Run(() => Build.Redo(owner));   // removes it again
        Assert.Equal(1, redo!.PropsRemoved);
        Assert.True(redo.Complete, redo.Reason);
        Assert.Null(kiln.Run(() => Build.Prop(back)));
        var undo2 = await kiln.Run(() => Build.Undo(owner));  // and puts it back again, still at 3
        Assert.True(undo2!.Complete, undo2.Reason);
        Assert.Equal(new Vector3(3f), FakeBuildTable.ScaleOf(FakeBuildTable.LastPlaced));
    }

    [Fact]
    public async Task A_scale_undo_cannot_restore_is_put_back_at_one_and_named()
    {
        using var kiln = Start();
        // a non-uniform scale (World.SetTransformScale can set one): the place request takes one factor
        var prop = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), At, options: new BuildOptions { Journal = false }));
        FakeBuildTable.ScaleProp(prop, 1f, 2f, 1f);
        Assert.True(kiln.Run(() => Build.RemoveProp(prop, Options(93176))));
        var undo = await kiln.Run(() => Build.Undo("player:93176"));
        Assert.Equal(1, undo!.PropsRestored);
        Assert.False(undo.Complete);
        Assert.Contains("not uniform", undo.Reason);
        Assert.Equal(Vector3.One, FakeBuildTable.ScaleOf(FakeBuildTable.LastPlaced));

        // a uniform scale while build.prop_scale is off
        var other = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), At, options: new BuildOptions { Journal = false, Scale = 2f }));
        Assert.True(kiln.Run(() => Build.RemoveProp(other, Options(93177))));
        kiln.Capabilities.Override("build.prop_scale", false, "switched off by the test");
        var off = await kiln.Run(() => Build.Undo("player:93177"));
        Assert.Equal(1, off!.PropsRestored);
        Assert.False(off.Complete);
        Assert.Contains("build.prop_scale", off.Reason);
        Assert.Equal(Vector3.One, FakeBuildTable.ScaleOf(FakeBuildTable.LastPlaced));
    }

    [Fact]
    public void A_scaled_placement_is_kept_for_the_next_start_in_the_callers_name()
    {
        using var kiln = Start();
        var kept = new List<(EntityId Entity, float Scale, string Mod)>();
        var before = Build.KeepScale;
        Build.KeepScale = (e, s, mod) => { kept.Add((e, s, mod)); return true; };
        try
        {
            var plain = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), At, options: Options(93178)));
            Assert.Empty(kept);  // the template's own size: nothing to keep
            var big = kiln.Run(() => Build.PlaceProp(Guid.NewGuid(), At, options: Options(93178, 1.5f)));
            var (entity, scale, mod) = Assert.Single(kept);
            Assert.Equal(big, entity);
            Assert.Equal(1.5f, scale);
            Assert.Equal(Build.Caller, mod);
        }
        finally { Build.KeepScale = before; }
    }
}
