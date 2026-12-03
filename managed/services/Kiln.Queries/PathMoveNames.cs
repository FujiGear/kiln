// SPDX-License-Identifier: MIT
namespace Kiln;

internal static class PathMoveNames
{
    internal static readonly ReflectedEnum<QueryPathMove> Map = new("keen::ecs::PathMoveType", sizeof(byte), move => move switch
    {
        QueryPathMove.Walk => "Move",
        QueryPathMove.JumpAcross => "JumpHorizontal",
        QueryPathMove.WalkUnderWater => "MoveOnWaterGround",
        _ => move.ToString(),
    });
}
