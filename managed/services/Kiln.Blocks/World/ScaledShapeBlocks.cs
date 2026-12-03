// SPDX-License-Identifier: MIT
// A game shape at two, three or four times its size, as a hammer entry of its own: the 4 m wall as an 8 m wall, a stair as a grand stair. Two things, as a
// BlueprintBlock's shape:
//  - an entry in the game's shapes' table (VoxelBlueprintItemRegistryResource): kiln.worldtables makes it from the game shape's own at its start, each cell k x k x k
//    cells, and serves the game shape's preview model at k times its size (docs/kiln/services/worldtables.md, "Scaled game shapes");
//  - a clone of the game shape's item, its boxes, snap offsets and placement colliders k times theirs (kiln.gamedata's {"mul": k} on the game's own values), its
//    preview model the scaled one. A mod names the game shape by its Kiln id (WorldTables.GameShapes lists them) and never by anything of the game's own.
// A ghost past the game's own room (1024 cells on the builds of 2026-12) needs worldtables.shape_preview_large on the client: without it the shape places, and
// shows no ghost under the cursor.
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;

namespace Kiln;

/// <summary>One of the game's building or terrain shapes at 2, 3 or 4 times its size, as a hammer entry of its own: <c>Of = "game:blueprint_voxel_block_wall_straight_4m",
/// Scale = 2</c> is an 8 m wall. Each cell of the game's shape becomes <c>Scale</c> x <c>Scale</c> x <c>Scale</c> cells; it takes the materials the game's shape takes,
/// and a placement takes one block per cell it fills. <see cref="WorldTables.GameShapes"/> lists the shapes and what each can be scaled to. The game reads its
/// shapes once at start: a scaled shape new to this game is there from the next start (<see cref="TableBlockHandle{T}.Status"/>). Every player needs the mod.
/// Since 0.2.0-dev.32.16.</summary>
[BlockClients(ClientsLevel.Mod)]
public sealed record ScaledShapeBlock : IBlock, ITweakable
{
    /// <summary>The smallest <see cref="Scale"/>. Since 0.2.0-dev.32.16.</summary>
    public const int MinScale = 2;
    /// <summary>The largest <see cref="Scale"/>. Since 0.2.0-dev.32.16.</summary>
    public const int MaxScale = 4;
    /// <summary>The most cells a scaled shape's box has (its ghost is one cell per cell of its box): Kiln's bound, past the game's own room. Since 0.2.0-dev.32.16.</summary>
    public const int MaxPreviewCells = 4096;

    /// <summary>The game shape, by its Kiln id: <c>game:</c> and its debug name in lower case (<see cref="GameShape.Id"/>). Required. Since 0.2.0-dev.32.16.</summary>
    public required string Of { get; init; }

    /// <summary>How many times bigger each way: 2, 3 or 4. Required. Since 0.2.0-dev.32.16.</summary>
    public required int Scale { get; init; }

    /// <summary>The name players read in the build menu. Null: the game shape's name and the scale (<c>Wall ×2</c>). Since 0.2.0-dev.32.16.</summary>
    public string? Name { get; init; }

    /// <summary>The description. Null: none of its own. Since 0.2.0-dev.32.16.</summary>
    public string? Description { get; init; }

    /// <summary>How it is made. Null: it is not crafted, as the game's own shapes aren't. Since 0.2.0-dev.32.16.</summary>
    public RecipeBlock? Recipe { get; init; }

    /// <inheritdoc cref="WeaponBlock.Was"/>
    public string? Was { get; init; }

    /// <summary>Game fields this block does not cover, set on the shape's item: <c>Tweak = { { GameFields.Items.MaxStackSize, 5 } }</c>. Since 0.2.0-dev.32.16.</summary>
    [JsonConverter(typeof(ItemTweakConverter))]
    public FieldValues Tweak { get; init; } = new();
}

internal static partial class Compiler
{
    // What scales with a shape, as the game's shape item has it: its two boxes (metres), the snap boxes' offsets and the basement (cells), and every placement
    // collider's centre and half size (metres). kiln.gamedata multiplies the game's own values, whatever they are on a build.
    private static readonly string[] ScaledItemPaths = BuildScaledItemPaths();

    private static string[] BuildScaledItemPaths()
    {
        var paths = new List<string>();
        foreach (var box in new[] { "placementAABBmin", "placementAABBmax", "snappingAABBmin", "snappingAABBmax", "voxelSnappingConfig.snapBoxOffsetMin", "voxelSnappingConfig.snapBoxOffsetMax" })
            foreach (var axis in new[] { "x", "y", "z" })
                paths.Add($"equipment.{box}.{axis}");
        paths.Add("equipment.voxelSnappingConfig.basementHeight");
        foreach (var part in new[] { "offset", "shape.halfSize" })
            foreach (var axis in new[] { "x", "y", "z" })
                paths.Add($"equipment.placementColliders[*].dataArray[*].{part}.{axis}");
        return paths.ToArray();
    }

    /// <summary>Why a game shape of this size can't be made <paramref name="scale"/> times bigger, or null: the factor, a side past 32 cells, a box past
    /// <see cref="ScaledShapeBlock.MaxPreviewCells"/>. The same bounds as kiln.worldtables' (merge.cpp scale_refusal).</summary>
    internal static string? ScaleRefusal(int x, int y, int z, int scale)
    {
        if (scale is < ScaledShapeBlock.MinScale or > ScaledShapeBlock.MaxScale) return $"scale {scale}: a shape scales by 2, 3 or 4";
        long sx = (long)x * scale, sy = (long)y * scale, sz = (long)z * scale;
        var side = Math.Max(sx, Math.Max(sy, sz));
        if (side > MaxCells) return $"x{scale} makes it {sx} x {sy} x {sz}, and a side of {side} cells is past the {MaxCells} a shape fits in ({MaxCells / 2} m)";
        var cells = sx * sy * sz;
        if (cells > ScaledShapeBlock.MaxPreviewCells) return $"x{scale} makes its preview {sx} x {sy} x {sz} = {cells} cells, past the {ScaledShapeBlock.MaxPreviewCells} a shape's preview holds";
        return null;
    }

    private static BlockHandle DefineScaledShape(BlockContext ctx, Lowered low, string name, ScaledShapeBlock b)
    {
        ctx.Need(ClientsLevel.Mod, null, "a new shape has to be in every player's game: each one merges its shapes' table from the mods' files at its start");
        if (string.IsNullOrWhiteSpace(b.Of) || !b.Of.StartsWith("game:", StringComparison.Ordinal) || b.Of.Length == 5)
            throw new BlockError(ctx.Block, "of", "the game shape's Kiln id, game:<its name> (WorldTables.GameShapes lists them)");
        if (b.Scale is < ScaledShapeBlock.MinScale or > ScaledShapeBlock.MaxScale) throw new BlockError(ctx.Block, "scale", $"{b.Scale}: a shape scales by 2, 3 or 4");
        if (b.Name != null) RequireName(ctx, b.Name, "a shape");
        var key = b.Was ?? name;
        var guid = BlockIds.Derive(ctx.Mod.Id, "item", key);
        var game = $"{ctx.Mod.Id}.{name}";
        var descriptor = new JsonObject { ["item"] = guid.ToString(), ["of"] = b.Of, ["scale"] = b.Scale };
        if (b.Name != null) descriptor["name"] = b.Name;
        var (status, report) = AskScaledShape(ctx, low, name, descriptor);
        low.Json["of"] = b.Of;
        low.Json["scale"] = b.Scale;
        // A shape item with no entry in the shapes' table is one the game can't place: it is made once the table has it, from the game shape it scales.
        if (status == TableBlockStatus.Registered)
        {
            var baseName = (string?)report?["base"];
            if (string.IsNullOrEmpty(baseName)) throw new BlockError(ctx.Block, "of", "kiln.worldtables registered it without its game shape");
            var terrain = (bool?)report?["terrain"] ?? false;
            var cells = (long?)report?["cells"] ?? 0;
            var d = new Draft(ctx, low, key, name, baseName) { Guid = guid };
            foreach (var path in ScaledItemPaths) d.DataRules[path] = new JsonObject { ["mul"] = b.Scale };
            // What a placement in the open takes, as a BlueprintBlock lists it: the game doesn't read this count for a shape.
            if (cells > 0) d.DataRules["equipment.requiredCraftingIngredients[0].count"] = cells;
            // what the client draws under the cursor: kiln.worldtables serves the scaled model under the item's own GUID
            d.Refs[terrain ? "equipment.terrainVoxelObject" : "equipment.voxelObject"] = d.Guid.ToString();
            var baseId = (uint?)report?["baseItemId"] ?? 0;
            var displayName = b.Name ?? $"{DisplayNames.Item(baseId, baseName).Name} ×{b.Scale}";
            d.Commit(displayName, b.Description);
            if (b.Recipe is { } recipe) DefineRecipe(ctx, low, key, d.Game, recipe);
            low.Json["base"] = baseName;
            low.Json["size"] = report?["size"]?.DeepClone();
        }
        return new TableBlockHandle<ScaledShapeBlock>(ctx.Mod.Id, name, guid, game, b, status, -1);
    }

    /// <summary>kiln.worldtables' word on a scaled shape, and its report of the block: the game shape it is made from (<c>base</c>, <c>baseItemId</c>), its
    /// size, whether it is a terrain shape and the cells a placement fills.</summary>
    private static (TableBlockStatus Status, JsonObject? Report) AskScaledShape(BlockContext ctx, Lowered low, string name, JsonObject block)
    {
        var mod = ctx.Mod;
        mod.ManifestClients ??= BlocksBridge.ManifestClients(mod.Id);
        var doc = new JsonObject { ["format"] = 1, ["mod"] = mod.Id, ["dir"] = BlocksBridge.ModDirectory(mod.Id), ["clients"] = mod.ManifestClients, ["scaledShapes"] = new JsonObject { [name] = block } };
        var report = WorldTablesNative.DefineJson(doc.ToJsonString());
        JsonObject? r = null;
        try { r = report != null ? JsonNode.Parse(report) as JsonObject : null; }
        catch (System.Text.Json.JsonException) { }
        foreach (var e in r?["errors"] as JsonArray ?? [])
        {
            var (field, text) = TableError(e?.GetValue<string>() ?? "", name);
            throw new BlockError(ctx.Block, field, text);
        }
        foreach (var x in r?["blocks"] as JsonArray ?? [])
        {
            if ((string?)x?["name"] != name || (string?)x?["kind"] != "scaledShape") continue;
            low.Json["status"] = (string?)x["status"];
            var status = (string?)x["status"] switch { "registered" => TableBlockStatus.Registered, "pending" => TableBlockStatus.Pending, _ => TableBlockStatus.Off };
            return (status, x as JsonObject);
        }
        low.Json["status"] = "off";
        low.AfterCommit(() =>
        {
            var text = $"{name}: kiln.worldtables on this build keeps no scaled shapes: the shape is checked and nothing is made";
            lock (mod.Warnings)
                if (!mod.Warnings.Contains(text)) mod.Warnings.Add(text);
            mod.ReportDirty = true;
            BlocksBridge.Log(LogLevel.Warn, $"blocks: {mod.Id}: {text}");
        });
        return (TableBlockStatus.Off, null);
    }
}
