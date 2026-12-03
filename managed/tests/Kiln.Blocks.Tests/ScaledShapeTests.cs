// SPDX-License-Identifier: MIT
// K11 (since 0.2.0-dev.32.16): a game shape at 2, 3 or 4 times its size (ScaledShapeBlock), the game's shapes as kiln.worldtables reads
// them (WorldTables.GameShapes) and the client's room for a ghost (WorldTables.ShapePreviewCapacity). kiln.worldtables' half is
// native/services/worldtables/tests/test_merge.cpp (scaled_shapes_test, shape_preview_test).
using System.Text.Json.Nodes;
using Xunit;
namespace Kiln.Blocks.Tests;

[Collection("item icons")]
public sealed class ScaledShapeTests : IDisposable
{
    private const string Wall = "game:blueprint_voxel_block_wall_straight_4m";
    private static ModBlocks Mod() => new("scaled-shapes-test", 1) { ManifestClients = "mod" };

    public void Dispose()
    {
        WorldTablesNative.TestDefine = null;
        WorldTablesNative.TestStatus = null;
        DisplayNames.ResetForTests();
    }

    // What kiln.worldtables answers for a scaled shape it has in this start's table: the game shape it is made from and how big it is.
    private static Func<string, string?> Answer(string status, List<JsonObject> asked, bool terrain = false) => document =>
    {
        var doc = JsonNode.Parse(document)!.AsObject();
        var (name, block) = doc["scaledShapes"]!.AsObject().First();
        asked.Add(block!.AsObject());
        return new JsonObject
        {
            ["blocks"] = new JsonArray(new JsonObject
            {
                ["name"] = name, ["kind"] = "scaledShape", ["status"] = status, ["item"] = (string?)block["item"], ["of"] = (string?)block["of"],
                ["scale"] = (int?)block["scale"], ["base"] = "Blueprint_Voxel_Block_Wall_Straight_4m", ["terrain"] = terrain,
                ["size"] = new JsonArray(16, 16, 2), ["previewCells"] = 512, ["baseItemId"] = 77, ["cells"] = 512,
            }),
            ["errors"] = new JsonArray(),
        }.ToJsonString();
    };

    [Fact]
    public void A_scaled_shape_reads_from_its_section_and_every_player_needs_the_mod()
    {
        var b = BlockJson.Parse<ScaledShapeBlock>("""{"of":"game:blueprint_voxel_block_wall_straight_4m","scale":3,"name":"Rampart"}""");
        Assert.Equal(Wall, b.Of);
        Assert.Equal(3, b.Scale);
        Assert.Equal("Rampart", b.Name);
        Assert.Equal("scaledShapes", BlockJson.SectionOf(typeof(ScaledShapeBlock)));
        Assert.Equal(ClientsLevel.Mod, typeof(ScaledShapeBlock).GetCustomAttributes(typeof(BlockClientsAttribute), false).Cast<BlockClientsAttribute>().Single().Level);
    }

    [Fact]
    public void A_registered_scaled_shape_is_a_clone_of_the_game_shape_scaled_by_its_factor()
    {
        var asked = new List<JsonObject>();
        WorldTablesNative.TestDefine = Answer("registered", asked);
        DisplayNames.ItemOverride = (id, _) => id == 77 ? ("Wall", DisplayNameSource.Game) : null;
        var (handle, low, _) = Compiler.Lower(Mod(), "big_wall", new ScaledShapeBlock { Of = Wall, Scale = 2 });
        var guid = BlockIds.Derive("scaled-shapes-test", "item", "big_wall");
        // what kiln.worldtables is asked: the item, the game shape by its Kiln id, the factor; nothing of the game's own
        var block = Assert.Single(asked);
        Assert.Equal(guid.ToString(), (string?)block["item"]);
        Assert.Equal(Wall, (string?)block["of"]);
        Assert.Equal(2, (int?)block["scale"]);
        Assert.Null(block["name"]);
        var h = Assert.IsType<TableBlockHandle<ScaledShapeBlock>>(handle);
        Assert.Equal(TableBlockStatus.Registered, h.Status);
        Assert.Equal(guid, h.Guid);
        // the item: a clone of the game shape's, named after it with the factor, its preview the scaled model under its own GUID
        var item = low.Json["items"]![0]!;
        Assert.Equal(guid.ToString(), (string?)item["guid"]);
        Assert.Equal("Blueprint_Voxel_Block_Wall_Straight_4m", (string?)item["base"]);
        Assert.Equal("Wall ×2", (string?)item["displayName"]);
        Assert.Equal(guid.ToString(), (string?)item["refs"]!["equipment.voxelObject"]);
        Assert.Null(item["refs"]!["equipment.terrainVoxelObject"]);
        // its boxes, snap offsets, basement and colliders: the game's own values times the factor, whatever they are on a build
        var rules = low.Json["itemDataRules"]!.AsObject();
        foreach (var path in new[] { "equipment.placementAABBmin.x", "equipment.placementAABBmax.z", "equipment.snappingAABBmax.y",
                     "equipment.voxelSnappingConfig.snapBoxOffsetMin.x", "equipment.voxelSnappingConfig.basementHeight",
                     "equipment.placementColliders[*].dataArray[*].offset.y", "equipment.placementColliders[*].dataArray[*].shape.halfSize.z" })
            Assert.Equal(2, (int?)rules[path]!["mul"]);
        Assert.Equal(512, (long?)rules["equipment.requiredCraftingIngredients[0].count"]);
        Assert.Equal(Wall, (string?)low.Json["of"]);
        Assert.Equal(2, (int?)low.Json["scale"]);
        Assert.Equal("registered", (string?)low.Json["status"]);
    }

    [Fact]
    public void A_scaled_terrain_shape_points_its_terrain_model_at_its_own_and_takes_the_name_given()
    {
        var asked = new List<JsonObject>();
        WorldTablesNative.TestDefine = Answer("registered", asked, terrain: true);
        var (_, low, _) = Compiler.Lower(Mod(), "big_cube", new ScaledShapeBlock { Of = "game:terrain_cube", Scale = 4, Name = "Great Cube" });
        Assert.Equal("Great Cube", (string?)Assert.Single(asked)["name"]);
        var item = low.Json["items"]![0]!;
        Assert.Equal("Great Cube", (string?)item["displayName"]);
        Assert.Equal((string?)item["guid"], (string?)item["refs"]!["equipment.terrainVoxelObject"]);
        Assert.Null(item["refs"]!["equipment.voxelObject"]);
    }

    [Fact]
    public void A_pending_scaled_shape_makes_no_item_until_the_table_has_it()
    {
        var asked = new List<JsonObject>();
        WorldTablesNative.TestDefine = Answer("pending", asked);
        var (handle, low, _) = Compiler.Lower(Mod(), "big_wall", new ScaledShapeBlock { Of = Wall, Scale = 2 });
        Assert.Equal(TableBlockStatus.Pending, Assert.IsType<TableBlockHandle<ScaledShapeBlock>>(handle).Status);
        Assert.Null(low.Json["items"]);
        Assert.Null(low.Json["itemDataRules"]);
        Assert.Equal("pending", (string?)low.Json["status"]);
    }

    [Fact]
    public void A_scaled_shape_is_refused_with_a_reason_before_and_after_kiln_worldtables()
    {
        WorldTablesNative.TestDefine = Answer("registered", []);
        var of = Assert.Throws<BlockError>(() => Compiler.Lower(Mod(), "x", new ScaledShapeBlock { Of = "Blueprint_Voxel_Block_Wall_Straight_4m", Scale = 2 }));
        Assert.Equal("of", of.Field);
        Assert.Contains("game:<its name>", of.Problem);
        var scale = Assert.Throws<BlockError>(() => Compiler.Lower(Mod(), "x", new ScaledShapeBlock { Of = Wall, Scale = 5 }));
        Assert.Equal("scale", scale.Field);
        Assert.Equal("5: a shape scales by 2, 3 or 4", scale.Problem);
        // kiln.worldtables' word on the game shape (one this build doesn't have, or one too big) comes back on its field
        WorldTablesNative.TestDefine = _ => new JsonObject
        {
            ["blocks"] = new JsonArray(),
            ["errors"] = new JsonArray("code: block scaledShape too_big, of: x4 makes it 64 x 64 x 8, and a side of 64 cells is past the 32 a shape fits in (16 m)"),
        }.ToJsonString();
        var big = Assert.Throws<BlockError>(() => Compiler.Lower(Mod(), "too_big", new ScaledShapeBlock { Of = Wall, Scale = 4 }));
        Assert.Equal("of", big.Field);
        Assert.StartsWith("x4 makes it 64 x 64 x 8", big.Problem);
        // a mod that doesn't say every player needs it
        WorldTablesNative.TestDefine = Answer("registered", []);
        var clients = Assert.Throws<BlockError>(() => Compiler.Lower(new ModBlocks("scaled-shapes-test", 1) { ManifestClients = "kiln" }, "x", new ScaledShapeBlock { Of = Wall, Scale = 2 }));
        Assert.Contains("every player's game", clients.Problem);
    }

    [Fact]
    public void The_bounds_of_a_scale_are_kiln_worldtables_own()
    {
        Assert.Null(Compiler.ScaleRefusal(8, 8, 2, 2));
        Assert.Null(Compiler.ScaleRefusal(8, 8, 1, 4));
        Assert.Equal("scale 1: a shape scales by 2, 3 or 4", Compiler.ScaleRefusal(8, 8, 2, 1));
        Assert.Equal("x4 makes it 64 x 64 x 8, and a side of 64 cells is past the 32 a shape fits in (16 m)", Compiler.ScaleRefusal(16, 16, 2, 4));
        Assert.Equal("x2 makes its preview 32 x 32 x 8 = 8192 cells, past the 4096 a shape's preview holds", Compiler.ScaleRefusal(16, 16, 4, 2));
    }

    [Fact]
    public void The_game_shapes_and_the_preview_room_come_from_kiln_worldtables_status()
    {
        WorldTablesNative.TestStatus = () => """
            {"state":"merged",
             "gameShapes":[
               {"id":"game:blueprint_voxel_block_wall_straight_4m","debugName":"Blueprint_Voxel_Block_Wall_Straight_4m","item":"0b7c4f9e-0000-4000-8000-000000000001","itemId":77,"size":[8,8,1],"cells":64,"terrain":false,"model":true},
               {"id":"game:terrain_cube","debugName":"Terrain_Cube","item":"0b7c4f9e-0000-4000-8000-000000000002","itemId":78,"size":[16,16,16],"cells":4096,"terrain":true,"model":true},
               {"id":"","size":[1,1,1]}],
             "shapePreview":{"gameCells":1024,"capacity":4096,"armed":false,"grown":0}}
            """;
        DisplayNames.ItemOverride = (id, _) => id == 77 ? ("Wall", DisplayNameSource.Game) : null;
        var shapes = WorldTables.GameShapes;
        Assert.Equal(2, shapes.Count);
        var wall = shapes[0];
        Assert.Equal(Wall, wall.Id);
        Assert.Equal(Guid.Parse("0b7c4f9e-0000-4000-8000-000000000001"), wall.Item);
        Assert.Equal(77u, wall.ItemId);
        Assert.Equal((8, 8, 1), (wall.SizeX, wall.SizeY, wall.SizeZ));
        Assert.Equal(64, wall.PreviewCells);
        Assert.Equal(64, wall.Cells);
        Assert.False(wall.Terrain);
        Assert.Equal("Wall", wall.DisplayName);
        Assert.Null(wall.WhyNotScale(4));
        Assert.Equal("x3 makes it 48 x 48 x 48, and a side of 48 cells is past the 32 a shape fits in (16 m)", shapes[1].WhyNotScale(3));
        Assert.Equal("x2 makes its preview 32 x 32 x 32 = 32768 cells, past the 4096 a shape's preview holds", shapes[1].WhyNotScale(2));
        // no name of the game's for it: one made from its debug name, never null
        Assert.False(string.IsNullOrEmpty(shapes[1].DisplayName));
        Assert.True(shapes[1].Terrain);
        Assert.Equal(4096, WorldTables.ShapePreviewCapacity);
        // before the game's resources are ready: no shapes, and no room known
        WorldTablesNative.TestStatus = () => """{"state":"waiting"}""";
        Assert.Empty(WorldTables.GameShapes);
        Assert.Equal(0, WorldTables.ShapePreviewCapacity);
        Assert.Equal("worldtables.scaled_shapes", WorldTables.ScaledShapesCapability);
        Assert.Equal("worldtables.shape_preview_large", WorldTables.LargeShapePreviewCapability);
    }
}
