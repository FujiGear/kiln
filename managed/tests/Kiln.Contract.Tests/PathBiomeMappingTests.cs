// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.Contract.Tests;

public sealed class PathMoveMappingTests : ManagedReflectionTest
{
    [Theory]
    [InlineData(QueryPathMove.Walk, "Move")]
    [InlineData(QueryPathMove.Fly, "Fly")]
    [InlineData(QueryPathMove.JumpUp, "JumpUp")]
    [InlineData(QueryPathMove.JumpDown, "JumpDown")]
    [InlineData(QueryPathMove.JumpAcross, "JumpHorizontal")]
    [InlineData(QueryPathMove.OpenDoor, "OpenDoor")]
    [InlineData(QueryPathMove.Swim, "Swim")]
    [InlineData(QueryPathMove.Dive, "Dive")]
    [InlineData(QueryPathMove.WalkUnderWater, "MoveOnWaterGround")]
    [InlineData(QueryPathMove.FlyThroughWater, "FlyThroughWater")]
    public void Path_moves_use_the_game_name_not_the_public_number(QueryPathMove move, string name)
    {
        EnumType("keen::ecs::PathMoveType", 1, (name, 200));
        Assert.Equal(move, new QueryPathPoint(default, 200).Move);
        Assert.Equal(move, new QueryPathPoint(default, 200).Move);
        Assert.Equal(1, Lookups);
    }

    [Fact]
    public void Losing_one_path_move_keeps_the_other_moves_and_path_capability()
    {
        EnumType("keen::ecs::PathMoveType", 1, ("FutureMove", 0), ("Fly", 1));
        Backend.Features.Add("queries.path");
        Assert.Null(new QueryPathPoint(default, 0).Move);
        Assert.Equal(QueryPathMove.Fly, new QueryPathPoint(default, 1).Move);
        Assert.True(Capabilities.Is("queries.path"));
    }
}

public sealed class BiomeMappingTests : ManagedReflectionTest
{
    public BiomeMappingTests()
    {
        Biomes.Forget();
        var data = new byte[30];
        BitConverter.GetBytes(2u).CopyTo(data, 8);
        BitConverter.GetBytes(1u).CopyTo(data, 12);
        BitConverter.GetBytes(8u).CopyTo(data, 16);
        BitConverter.GetBytes(8).CopyTo(data, 20);
        BitConverter.GetBytes(2u).CopyTo(data, 24);
        data[28] = 1;
        data[29] = 2;
        Swap(typeof(Biomes), "Read", (Func<byte[]?>)(() => data));
    }

    public override void Dispose()
    {
        Biomes.Forget();
        base.Dispose();
    }

    [Fact]
    public void A_biome_cell_is_named_by_the_running_game()
    {
        EnumType("keen::Biome", 1, ("Desert", 1), ("Grassland", 2));
        Assert.Equal(Biome.Desert, Biomes.At(new WorldPosition(0, 0, 0)));
        Assert.Equal(Biome.Grassland, Biomes.At(new WorldPosition(8, 0, 0)));
        Assert.Equal(1, Lookups);
    }

    [Fact]
    public void An_unknown_biome_refuses_only_that_cell_not_the_map_or_other_cells()
    {
        EnumType("keen::Biome", 1, ("FutureBiome", 1), ("Grassland", 2));
        var e = Assert.Throws<KilnUnavailableException>(() => Biomes.At(new WorldPosition(0, 0, 0)));
        Assert.Contains("keen::Biome", e.Reason);
        Assert.Equal(Biome.Grassland, Biomes.At(new WorldPosition(8, 0, 0)));
        Assert.True(Biomes.Available);
        Assert.True(Capabilities.Is(Biomes.Capability));
    }

    // A mod can ask for a cell's biome or a route point's move every step: the names are mapped once per backend, and a
    // translated answer allocates nothing.
    [Fact]
    public void Translated_cells_and_path_moves_allocate_nothing()
    {
        EnumType("keen::Biome", 1, ("Desert", 1), ("Grassland", 2));
        EnumType("keen::ecs::PathMoveType", 1, ("Move", 7), ("Swim", 3));
        var walk = new QueryPathPoint(default, 7);
        var swim = new QueryPathPoint(default, 3);
        var west = new WorldPosition(0, 0, 0);
        var east = new WorldPosition(8, 0, 0);
        Assert.Equal(Biome.Desert, Biomes.At(west));  // warm-up
        Assert.Equal(Biome.Grassland, Biomes.At(east));
        Assert.Equal(QueryPathMove.Walk, walk.Move);
        Assert.Equal(QueryPathMove.Swim, swim.Move);
        var lookups = Lookups;
        var hits = 0;
        var before = GC.GetAllocatedBytesForCurrentThread();
        for (var i = 0; i < 1_000; i++)
        {
            if (Biomes.At(west) == Biome.Desert && Biomes.At(east) == Biome.Grassland) hits++;
            if (walk.Move == QueryPathMove.Walk && swim.Move == QueryPathMove.Swim) hits++;
        }
        Assert.Equal(0, GC.GetAllocatedBytesForCurrentThread() - before);
        Assert.Equal(2_000, hits);
        Assert.Equal(lookups, Lookups);
    }
}
