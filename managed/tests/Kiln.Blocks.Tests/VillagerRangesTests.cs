// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.Blocks.Tests;

/// <summary>Villager.SetRanges (since mod API 0.2.30) without a game: the arguments and the template fields it names. The
/// edit itself is kiln.gamedata's (a lab: mods/tests/ll-api-test).</summary>
public sealed class VillagerRangesTests
{
    [Theory]
    [InlineData(0.5)]
    [InlineData(0)]
    [InlineData(-3)]
    [InlineData(257)]
    [InlineData(double.NaN)]
    [InlineData(double.PositiveInfinity)]
    public void ARangeOutside1To256IsABadArgument(double v) =>
        Assert.Throws<ArgumentOutOfRangeException>(() => Villager.Check(v, "bed"));

    [Theory]
    [InlineData(null)]
    [InlineData(1d)]
    [InlineData(50d)]
    [InlineData(256d)]
    public void NullKeepsAndAnyRangeInsideIsTaken(double? v) => Villager.Check(v, "work");

    [Fact]
    public void TheRangesAreTheTemplatesBedAndTargetRadius()
    {
        // ActiveNpcState.searchTargetSetup: bedRadius (the game's bed upkeep and Survivors.AssignBed) and targetRadius
        Assert.Equal("ActiveNpcState.searchTargetSetup.bedRadius", Villager.BedPath);
        Assert.Equal("ActiveNpcState.searchTargetSetup.targetRadius", Villager.WorkPath);
        Assert.Equal(256, Villager.MaxRange);
    }
}
