// SPDX-License-Identifier: MIT
// The Gate's frame kind (lane G10, kiln.world's binder; native/services/world/gate_frame.h): per-frame state is not a
// registry (owner decision D3), but its writable values are Gate fields of the "frame" kind, keyed by a live entity, and
// teleport is an action. Docs: docs/kiln/services/gate.md "Per-frame state: the frame kind".
using System.Diagnostics.CodeAnalysis;
using System.Numerics;

namespace Kiln;

/// <summary>Per-frame values of live entities through the Gate: <c>frame[e:4711].transform.scale.x</c>. A write is a tracked
/// write of the entity's CurrentTransform in the next step (its mod must list <c>keen::ecs::CurrentTransform</c> under
/// <c>"writes"</c>); a hold is re-applied after the game's programs every step. Reads on the tick thread are live.</summary>
[Experimental("KILNX032")]
public static class FrameState
{
    /// <summary>The kind's name: <c>frame</c>.</summary>
    public const string Name = "frame";

    /// <summary>CurrentTransform's fields.</summary>
    public static class Transform
    {
        /// <summary>The scale factors (writes and holds).</summary>
        public static class Scale
        {
            /// <summary>The scale along X.</summary>
            public static readonly GateField<double> X = new(Name, "transform.scale.x", GateSpace.Frame);
            /// <summary>The scale along Y (up).</summary>
            public static readonly GateField<double> Y = new(Name, "transform.scale.y", GateSpace.Frame);
            /// <summary>The scale along Z.</summary>
            public static readonly GateField<double> Z = new(Name, "transform.scale.z", GateSpace.Frame);
        }

        /// <summary>The position in metres (read; a write is refused <c>gate:unproven</c>: use <see cref="Teleport"/>).</summary>
        public static class Position
        {
            /// <summary>X in metres.</summary>
            public static readonly GateField<double> X = new(Name, "transform.position.x", GateSpace.Frame);
            /// <summary>Y (up) in metres.</summary>
            public static readonly GateField<double> Y = new(Name, "transform.position.y", GateSpace.Frame);
            /// <summary>Z in metres.</summary>
            public static readonly GateField<double> Z = new(Name, "transform.position.z", GateSpace.Frame);
        }
    }

    /// <summary>The declared Kiln programs' write slots (<c>frame[world].programSlots</c>, JSON): program, mod, who, writes,
    /// updates. A declared program is its mod's write slot for the step (its writes are never queued again).</summary>
    public static readonly GateField<string> ProgramSlots = new(Name, "programSlots", GateSpace.Frame);

    /// <summary>The key of the world-wide frame fields (<see cref="ProgramSlots"/>).</summary>
    public static GateKey World => GateKey.World;

    /// <summary>Moves an entity through the game's own teleport (an action: pending until it moved; its receipt has the
    /// position reached). <paramref name="faceYaw"/>: degrees about +Y; <paramref name="findGround"/>: the game's ground
    /// search (default).</summary>
    public static GateAction Teleport(GateKey entity, Vector3 to, double? faceYaw = null, bool findGround = true, bool checkpoint = false)
    {
        var a = new GateArgs().Set("to", to.X, to.Y, to.Z).Set("findGround", findGround);
        if (faceYaw is { } y) a.Set("yaw", y);
        if (checkpoint) a.Set("checkpoint", true);
        return GateActions.Of(Name, entity, "teleport", a);
    }

    /// <summary>Lands an entity on a spawn point's pads (an altar, a spire) through the game's own teleport.</summary>
    public static GateAction TeleportToSpawnPoint(GateKey entity, EntityId spawnPoint, bool checkpoint = false)
    {
        var a = new GateArgs().Set("spawnPoint", GateKey.Of(spawnPoint));
        if (checkpoint) a.Set("checkpoint", true);
        return GateActions.Of(Name, entity, "teleport", a);
    }
}
