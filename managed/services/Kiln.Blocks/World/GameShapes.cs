// SPDX-License-Identifier: MIT
// The game's own shapes as kiln.worldtables read them (what a ScaledShapeBlock names), and the client's room for a shape's ghost. Both come from
// kiln.worldtables' status (native/services/worldtables/worldtables.cpp: "gameShapes", "shapePreview") and its capability rows.
using System.Text.Json.Nodes;

namespace Kiln;

/// <summary>One of the game's building or terrain shapes, as a <see cref="ScaledShapeBlock"/> names it. Since 0.2.0-dev.32.16.</summary>
/// <param name="Id">Its Kiln id: <c>game:</c> and its item's debug name in lower case (with <c>~</c> and its GUID's first 8 hex digits when two items share the name).</param>
/// <param name="DebugName">Its item's debug name.</param>
/// <param name="Item">Its item's GUID.</param>
/// <param name="ItemId">Its item's id.</param>
/// <param name="SizeX">Cells across (half a metre each).</param>
/// <param name="SizeY">Cells up.</param>
/// <param name="SizeZ">Cells deep.</param>
/// <param name="Cells">What a placement of it fills in the open: its cells, or for a terrain shape its fill in whole cells.</param>
/// <param name="Terrain">A terrain shape (fill bytes, the terrain materials), not a building one.</param>
public sealed record GameShape(string Id, string DebugName, Guid Item, uint ItemId, int SizeX, int SizeY, int SizeZ, int Cells, bool Terrain)
{
    /// <summary>The name players read for it (the item's own, else a readable form of its debug name). Never null. Since 0.2.0-dev.32.16.</summary>
    public string DisplayName => DisplayNames.Item(ItemId, DebugName).Name;

    /// <summary>The cells of its box: what its ghost under the cursor holds. Since 0.2.0-dev.32.16.</summary>
    public int PreviewCells => SizeX * SizeY * SizeZ;

    /// <summary>Why it can't be made <paramref name="scale"/> times bigger, or null when it can: a scale outside 2..4, a side past 32 cells, a box past
    /// <see cref="ScaledShapeBlock.MaxPreviewCells"/> cells. Since 0.2.0-dev.32.16.</summary>
    public string? WhyNotScale(int scale) => Compiler.ScaleRefusal(SizeX, SizeY, SizeZ, scale);
}

public static partial class WorldTables
{
    /// <summary>The capability of <see cref="ScaledShapeBlock"/>: kiln.worldtables read the game's shapes on this build. Decided when the game's resources are
    /// ready (pending before). Since 0.2.0-dev.32.16.</summary>
    public const string ScaledShapesCapability = "worldtables.scaled_shapes";

    /// <summary>The capability of ghosts past the game's own room: the client draws a shape's ghost of up to <see cref="ScaledShapeBlock.MaxPreviewCells"/>
    /// cells (<see cref="ShapePreviewCapacity"/>). Client only; its hooks go in at a start whose shapes need them. Without it a bigger shape places and shows no
    /// ghost. Since 0.2.0-dev.32.16.</summary>
    public const string LargeShapePreviewCapability = "worldtables.shape_preview_large";

    /// <summary><see cref="ScaledShapesCapability"/> is available now. Since 0.2.0-dev.32.16.</summary>
    [AnyThread]
    public static bool ScaledShapesAvailable => Capabilities.Is(ScaledShapesCapability);

    /// <summary><see cref="LargeShapePreviewCapability"/> is available now. Since 0.2.0-dev.32.16.</summary>
    [AnyThread]
    public static bool LargeShapePreviewAvailable => Capabilities.Is(LargeShapePreviewCapability);

    /// <summary>The game's shapes, by Kiln id: what <see cref="ScaledShapeBlock.Of"/> names. Empty until the game's resources are ready, or when they don't read
    /// on this build (<see cref="ScaledShapesCapability"/> says why). Since 0.2.0-dev.32.16.</summary>
    public static IReadOnlyList<GameShape> GameShapes => WorldTablesNative.GameShapes();

    /// <summary>The most cells a shape's ghost under the cursor can hold on this client: <see cref="ScaledShapeBlock.MaxPreviewCells"/> with
    /// <see cref="LargeShapePreviewCapability"/>, else the game's own room (1024 on the builds of 2026-12). 0: not known yet, or a dedicated server (which draws no
    /// ghosts). Since 0.2.0-dev.32.16.</summary>
    public static int ShapePreviewCapacity => WorldTablesNative.ShapePreviewCapacity();
}

internal static partial class WorldTablesNative
{
    /// <summary>Tests without a game: what kiln.worldtables' status would answer.</summary>
    internal static Func<string>? TestStatus;
    private static IReadOnlyList<GameShape>? _gameShapes;

    private static JsonObject? StatusNode()
    {
        try { return JsonNode.Parse(TestStatus?.Invoke() ?? StatusJson()) as JsonObject; }
        catch (System.Text.Json.JsonException) { return null; }
    }

    internal static IReadOnlyList<GameShape> GameShapes()
    {
        if (TestStatus == null && _gameShapes != null) return _gameShapes;
        if (StatusNode()?["gameShapes"] is not JsonArray rows) return [];
        var list = new List<GameShape>();
        foreach (var row in rows)
        {
            if (row is not JsonObject r || (string?)r["id"] is not { Length: > 0 } id || r["size"] is not JsonArray { Count: 3 } size) continue;
            list.Add(new GameShape(id, (string?)r["debugName"] ?? "", Guid.TryParse((string?)r["item"], out var g) ? g : Guid.Empty, (uint?)r["itemId"] ?? 0,
                (int?)size[0] ?? 0, (int?)size[1] ?? 0, (int?)size[2] ?? 0, (int?)r["cells"] ?? 0, (bool?)r["terrain"] ?? false));
        }
        // the game's shapes don't change after the game read them: kept once they are there
        if (TestStatus == null && list.Count > 0) _gameShapes = list;
        return list;
    }

    internal static int ShapePreviewCapacity() => (int?)StatusNode()?["shapePreview"]?["capacity"] ?? 0;
}
