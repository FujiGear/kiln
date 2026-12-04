// SPDX-License-Identifier: MIT
// Build.CheckPlacementZones / CheckPlacement (since 0.2.0-dev.32.17): zone_query's marshalling over the fake kiln.build
// table, the older-table and capability refusals, and the pure parts (the boxes the game's build cursor tests for an item,
// and what it refuses for), with the Flame Altar's data as the builds have it (docs/re/build.md section 7).
using System.Numerics;
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace TerrainTests;

[Collection(nameof(BuildGuardTests))]
public sealed class PlacementTests
{
    private const uint Lenient = 1, Strict = 2, Outside = 4;

    // Prop_Building_T0_FlameAltar_Small_Build_Base's equipment fields on every build so far (test data, not a Kiln value)
    private static PlacementData Altar(params PlacementShape[] shapes) => new("Prop_Building_T0_FlameAltar_Small_Build_Base", 3954785428,
        new Vector3(-1.75f, -1, -1.75f), new Vector3(2.25f, 1, 2.25f),
        shapes.Length > 0 ? shapes : [new PlacementShape("Box", new Vector3(2, 1, 2), new Vector3(.25f, 2, .25f), Vector3.Zero, Quaternion.Identity)],
        "Strict", false, true, true);

    private static void Near(double x, double y, double z, WorldPosition p)
    {
        Assert.Equal(x, p.X, 4); Assert.Equal(y, p.Y, 4); Assert.Equal(z, p.Z, 4);
    }

    [Theory]
    [InlineData(0u, PlacementZones.None)]
    [InlineData(Lenient, PlacementZones.NoBuild)]
    [InlineData(Strict, PlacementZones.NoBuildStrict)]
    [InlineData(Outside, PlacementZones.OutsidePlayableArea)]
    [InlineData(Lenient | Strict | Outside, PlacementZones.NoBuild | PlacementZones.NoBuildStrict | PlacementZones.OutsidePlayableArea)]
    [InlineData(8u, PlacementZones.None)]
    public void ZoneQueryMarshalsBothBoxesAndMapsTheAnswer(uint answer, PlacementZones expected)
    {
        FakeBuildTable.ZoneRows(true); FakeBuildTable.ZoneAnswer = answer;
        try
        {
            using var kit = new KilnHarness(); kit.Step(2);
            kit.Capabilities.Override(Build.PlacementCapability, true, "the fake table has zone_query");
            kit.Run(() =>
            {
                Assert.True(Build.PlacementAvailable);
                var zones = Build.CheckPlacementZones(new WorldPosition(1, 2, 3), new WorldPosition(4, 5, 6), new WorldPosition(7, 8, 9),
                    new WorldPosition(10, 11, 12));
                Assert.Equal(expected, zones);
                Assert.Equal(104u, FakeBuildTable.ZoneSize);
                Assert.Equal(new double[] { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 }, FakeBuildTable.ZoneBoxes);
            });
        }
        finally { FakeBuildTable.ZoneRows(false); }
    }

    [Fact]
    public void AnOlderTableIsUnavailableWithoutReadingPastItsSize()
    {
        FakeBuildTable.BlockRows(true); FakeBuildTable.ZoneCalls = 0; // 184 bytes: the block API, no zone_query
        try
        {
            using var kit = new KilnHarness(); kit.Step(2);
            kit.Capabilities.Override(Build.PlacementCapability, true, "switched on by the test: the table alone must refuse");
            kit.Run(() =>
            {
                Assert.False(Build.PlacementAvailable);
                var e = Assert.Throws<KilnUnavailableException>(() => Build.CheckPlacementZones(default, default, default, default));
                Assert.Contains("older", e.Message);
                Assert.Equal(0, FakeBuildTable.ZoneCalls);
            });
        }
        finally { FakeBuildTable.BlockRows(false); }
    }

    [Fact]
    public void ATableThatGrowsBetweenHarnessesHasThePlacementChecksAgain()
    {
        // the kit's registry binding outlives a harness: what kiln.build lowered for an older table must not outlive it
        foreach (var older in new Action<bool>[] { _ => FakeBuildTable.BlockRows(false), FakeBuildTable.BlockRows })
        {
            older(true);  // 136 bytes (older than the block API), then 184 (the block API, no zone_query)
            try
            {
                using var kit = new KilnHarness(); kit.Step(2);
                kit.Capabilities.Override(Build.PlacementCapability, true, "switched on by the test: the table alone must refuse");
                kit.Run(() =>
                {
                    Assert.False(Build.PlacementAvailable);
                    Assert.Throws<KilnUnavailableException>(() => Build.CheckPlacementZones(default, default, default, default));
                });
            }
            finally { FakeBuildTable.BlockRows(false); }
        }
        FakeBuildTable.ZoneRows(true);
        try
        {
            using var kit = new KilnHarness(); kit.Step(2);
            kit.Capabilities.Override(Build.PlacementCapability, true, "the fake table has zone_query");
            kit.Run(() =>
            {
                Assert.True(Build.PlacementAvailable);
                Assert.Equal(PlacementZones.None, Build.CheckPlacementZones(default, default, default, default));
                Assert.Equal(1, FakeBuildTable.ZoneCalls);
            });
        }
        finally { FakeBuildTable.ZoneRows(false); }
    }

    [Fact]
    public void TheFeatureOffOnThisBuildIsUnavailable()
    {
        FakeBuildTable.ZoneRows(true);
        try
        {
            using var kit = new KilnHarness(); kit.Step(2);
            kit.Capabilities.Override(Build.PlacementCapability, false, "the game's query does not resolve (test)");
            kit.Run(() =>
            {
                Assert.False(Build.PlacementAvailable);
                Assert.Throws<KilnUnavailableException>(() => Build.CheckPlacementZones(default, default, default, default));
                Assert.Equal(0, FakeBuildTable.ZoneCalls);
            });
        }
        finally { FakeBuildTable.ZoneRows(false); }
    }

    [Fact]
    public void BoxesWithoutMeaningAreRefusedBeforeTheGameIsAsked()
    {
        FakeBuildTable.ZoneRows(true);
        try
        {
            using var kit = new KilnHarness(); kit.Step(2);
            kit.Capabilities.Override(Build.PlacementCapability, true, "the fake table has zone_query");
            kit.Run(() =>
            {
                var ok = new WorldPosition(0, 0, 0);
                Assert.Throws<ArgumentException>(() => Build.CheckPlacementZones(new WorldPosition(double.NaN, 0, 0), ok, ok, ok));
                Assert.Throws<ArgumentException>(() => Build.CheckPlacementZones(ok, ok, ok, new WorldPosition(0, double.PositiveInfinity, 0)));
                Assert.Throws<ArgumentException>(() => Build.CheckPlacementZones(new WorldPosition(1, 0, 0), ok, ok, ok));
                Assert.Throws<ArgumentException>(() => Build.CheckPlacementZones(ok, ok, ok, new WorldPosition(0, -1, 0)));
                Assert.Equal(0, FakeBuildTable.ZoneCalls);
                // a point box is a box
                Assert.Equal(PlacementZones.None, Build.CheckPlacementZones(ok, ok, ok, ok));
                Assert.Equal(1, FakeBuildTable.ZoneCalls);
            });
        }
        finally { FakeBuildTable.ZoneRows(false); }
    }

    [Theory]
    [InlineData(7, typeof(BuildException))]
    [InlineData(3, typeof(BuildException))]
    [InlineData(4, typeof(InvalidOperationException))]
    public void TheServiceFailingIsAnException(int code, Type expected)
    {
        FakeBuildTable.ZoneRows(true); FakeBuildTable.ZoneCode = code; FakeBuildTable.ZoneAnswer = Strict;
        try
        {
            using var kit = new KilnHarness(); kit.Step(2);
            kit.Capabilities.Override(Build.PlacementCapability, true, "the fake table has zone_query");
            kit.Run(() =>
            {
                var e = Record.Exception(() => Build.CheckPlacementZones(default, default, default, default));
                Assert.IsType(expected, e);
            });
        }
        finally { FakeBuildTable.ZoneRows(false); }
    }

    [Fact]
    public void TheAltarsBoxesAtNoTurnAreItsAabbAndItsNoBuildBoxAbove()
    {
        var (lo, hi, nlo, nhi) = PlacementGeometry.Boxes(Altar(), new WorldPosition(100, 50, 200), Quaternion.Identity);
        Near(98.25, 49, 198.25, lo); Near(102.25, 51, 202.25, hi);
        // the Box shape: centre (0.25, 2, 0.25), half (1, 0.5, 1): y up to 2.5, inside the AABB on x and z
        Near(98.25, 49, 198.25, nlo); Near(102.25, 52.5, 202.25, nhi);
    }

    [Fact]
    public void AQuarterTurnTurnsTheBoxesAndTheShapesOffset()
    {
        var yaw = Quaternion.CreateFromAxisAngle(Vector3.UnitY, MathF.PI / 2);
        var (lo, hi, nlo, nhi) = PlacementGeometry.Boxes(Altar(), new WorldPosition(0, 0, 0), yaw);
        // x' = z, z' = -x: x in [-1.75, 2.25] becomes z in [-2.25, 1.75]
        Near(-1.75, -1, -2.25, lo); Near(2.25, 1, 1.75, hi);
        Near(-1.75, -1, -2.25, nlo); Near(2.25, 2.5, 1.75, nhi);
        // a zero rotation is no turn
        var (zlo, zhi, _, _) = PlacementGeometry.Boxes(Altar(), new WorldPosition(0, 0, 0), default);
        Near(-1.75, -1, -1.75, zlo); Near(2.25, 1, 2.25, zhi);
    }

    [Fact]
    public void RangeShapesGrowEveryAxisByRangeXAndWorldOffsetsAreNotTurned()
    {
        var yaw = Quaternion.CreateFromAxisAngle(Vector3.UnitY, MathF.PI / 2);
        var range = new PlacementShape("Range", new Vector3(3, 0, 0), Vector3.Zero, new Vector3(10, 0, 0), Quaternion.Identity);
        var (_, _, nlo, nhi) = PlacementGeometry.Boxes(Altar(range), new WorldPosition(0, 0, 0), yaw);
        Near(-1.75, -3, -3, nlo); Near(13, 3, 3, nhi);
        // a shape kind the cursor does not know adds nothing
        var other = new PlacementShape("Capsule", new Vector3(50, 50, 50), Vector3.Zero, Vector3.Zero, Quaternion.Identity);
        var (lo, hi, olo, ohi) = PlacementGeometry.Boxes(Altar(other), new WorldPosition(0, 0, 0), Quaternion.Identity);
        Assert.Equal(lo, olo); Assert.Equal(hi, ohi);
    }

    [Fact]
    public void AFarSpotKeepsItsMetres()
    {
        var (lo, _, _, _) = PlacementGeometry.Boxes(Altar(), new WorldPosition(4_000_000.5, 0, -4_000_000.5), Quaternion.Identity);
        Assert.Equal(4_000_000.5 - 1.75, lo.X, 6); Assert.Equal(-4_000_000.5 - 1.75, lo.Z, 6);
    }

    [Theory]
    [InlineData("None", PlacementZones.OutsidePlayableArea)]
    [InlineData("Lenient", PlacementZones.NoBuildStrict | PlacementZones.OutsidePlayableArea)]
    [InlineData("Strict", PlacementZones.NoBuild | PlacementZones.NoBuildStrict | PlacementZones.OutsidePlayableArea)]
    [InlineData("SomethingNew", PlacementZones.NoBuild | PlacementZones.NoBuildStrict | PlacementZones.OutsidePlayableArea)]
    public void WhatTheGameRefusesFollowsTheItemsInhibitCheck(string inhibit, PlacementZones refused)
    {
        var all = PlacementZones.NoBuild | PlacementZones.NoBuildStrict | PlacementZones.OutsidePlayableArea;
        Assert.Equal(refused, PlacementGeometry.Refused(all, inhibit));
        Assert.Equal(PlacementZones.None, PlacementGeometry.Refused(PlacementZones.None, inhibit));
        Assert.Equal(refused & PlacementZones.NoBuild, PlacementGeometry.Refused(PlacementZones.NoBuild, inhibit));
    }

    [Fact]
    public void ACheckIsOkOnlyWithNothingRefusedAndNamesItsItem()
    {
        var c = new PlacementCheck { Item = "Prop_Building_T0_FlameAltar_Small_Build_Base", Zones = PlacementZones.NoBuild };
        Assert.True(c.Ok);
        Assert.False((c with { Refused = PlacementZones.NoBuild }).Ok);
        Assert.False(string.IsNullOrEmpty(c.DisplayName));
        Assert.Equal(DisplayNameSource.Derived, c.DisplayNameSource);
        Assert.False(string.IsNullOrEmpty(new PlacementCheck().DisplayName));
    }
}
