// SPDX-License-Identifier: MIT
// Doors: the game's doors, gates and hatches and whether they are open (docs/kiln/services/queries.md#doors). Read only,
// server world, tick thread. Everything is read through kiln.world by component name and through kiln.types by field name,
// per build: no offset, size or enum number of the game is written here.
namespace Kiln;

/// <summary>What Kiln knows of a door's state. Since 0.2.0-dev.32.12.</summary>
public enum DoorOpenState
{
    /// <summary>Kiln could not read it (<see cref="DoorStateResult.Reason"/> says why). Never to be taken as open.</summary>
    Unknown = 0,
    /// <summary>Closed, or closing: the game's toggle of the door is off. A closed door blocks sight.</summary>
    Closed = 1,
    /// <summary>Open, or opening: the game's toggle of the door is on.</summary>
    Open = 2,
}

/// <summary>A door and its state (<see cref="Doors.State"/>, and <see cref="VoxelSightResult.Door"/>). <see cref="Ok"/>: the
/// state was read. Not <see cref="Ok"/>: <see cref="State"/> is <see cref="DoorOpenState.Unknown"/> and
/// <see cref="Reason"/> says why: <c>EntityGone</c> (no such entity now), <c>NotADoor</c>, <c>NoToggleState</c> (a door
/// without the game's server toggle state), <c>StateUnreadable</c> (its toggle state is there but cannot be read as the
/// type table says). Since 0.2.0-dev.32.12.</summary>
/// <param name="Door">The entity asked about.</param>
/// <param name="State">Open, closed, or unknown.</param>
/// <param name="Reason">Why the state is unknown; null when <see cref="Ok"/>.</param>
public sealed record DoorStateResult(EntityId Door, DoorOpenState State, string? Reason) : IKilnResult
{
    /// <summary>True when <see cref="State"/> was read: open or closed.</summary>
    public bool Ok => State != DoorOpenState.Unknown;

    /// <summary>True only when the door was read and is open (or opening). False when closed and when unknown.</summary>
    public bool IsOpen => State == DoorOpenState.Open;

    /// <summary>The name players see for the door, never null or empty: its template's name (the game's text when Kiln
    /// has it), else a name made from its template, else "Door" and its id.</summary>
    public string DisplayName { get; init; } = DoorReads.Unnamed;

    /// <summary>Where <see cref="DisplayName"/> comes from.</summary>
    public DisplayNameSource DisplayNameSource { get; init; }
}

/// <summary>
/// The game's doors (server world, tick thread, read only). A door is an entity with one of the game's door parts:
/// <c>DirectionalInteraction</c> (doors and gates that swing to either side, the player's and the dungeons'),
/// <c>BlockWater</c> with <c>isDoor</c> set (what water treats as a door: doors, hatches and trapdoors), or
/// <c>PathGridInteraction</c> of the game's type <c>Door</c> (what creatures path through as a door). Its state is the
/// game's server toggle state of the door (<c>ServerToggleState.state</c>): on is open. Since 0.2.0-dev.32.12.
/// </summary>
[ServerOnly]
public static class Doors
{
    /// <summary>Whether <paramref name="door"/> is open, closed or unknown, read now. An entity that is no door, or that
    /// is gone, is <see cref="DoorOpenState.Unknown"/> with its reason (<c>NotADoor</c>, <c>EntityGone</c>).</summary>
    /// <exception cref="KilnUnavailableException"><c>queries.doors</c> is off.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread.</exception>
    [ServerOnly, TickThreadOnly, RequiresCapability("queries.doors")]
    public static DoorStateResult State(EntityId door)
    {
        var layout = Layout("Doors.State");
        if (door.IsNone || !World.TryGetPosition(door, out _)) return DoorReads.Result(door, DoorOpenState.Unknown, "EntityGone", isDoor: false);
        if (!DoorReads.IsDoor(door, layout)) return DoorReads.Result(door, DoorOpenState.Unknown, "NotADoor", isDoor: false);
        var (state, why) = DoorReads.ReadState(door, layout);
        return DoorReads.Result(door, state, why, isDoor: true);
    }

    // tick thread, queries.doors on, and this build's door layout
    internal static DoorLayout Layout(string api)
    {
        Services.RequireTickThread(api);
        QueriesCaps.Require(QueriesCaps.Doors);
        return DoorReads.Layout ?? throw ServiceCaps.Unavailable(QueriesCaps.Doors, DoorReads.Why);
    }
}

/// <summary>Where a door's parts are on this build, found by name in the game's type table (kiln.types). Only the state
/// is required; a part that is not found takes only its own use away (a door kind found by it, the shape of the water
/// blocker).</summary>
/// <param name="State">The byte of <c>ServerToggleState.state</c> (a bool).</param>
/// <param name="IsDoor"><c>BlockWater.isDoor</c> (a bool), or -1.</param>
/// <param name="Offset"><c>BlockWater.customColliderOffset</c> (three floats, in voxel cells), or null.</param>
/// <param name="Size"><c>BlockWater.customColliderSize</c> (three unsigned ints, in voxel cells), or null.</param>
/// <param name="PathType"><c>PathGridInteraction.interactionObjectType</c> (one byte), or -1.</param>
/// <param name="PathDoor">The value of <c>PathGridInteractionObjectType.Door</c>, or -1.</param>
internal sealed record DoorLayout(int State, int IsDoor, int[]? Offset, int[]? Size, int PathType, long PathDoor);

internal static class DoorReads
{
    internal const string Unnamed = "Door";
    internal const string StateComponent = "ServerToggleState", Directional = "DirectionalInteraction", Water = "BlockWater",
        PathGrid = "PathGridInteraction";

    private static DoorLayout? _layout;
    private static string? _why;
    private static ulong _triedAt = ulong.MaxValue;
    private static int _triedIn = -1;

    /// <summary>The layout of this build, or null (<see cref="Why"/> says why). Found once; a miss is asked again in a
    /// later step (kiln.types may come late in a test kit, never in a game).</summary>
    internal static DoorLayout? Layout
    {
        get
        {
            var (step, generation) = (ServiceTick.Step, ServiceTick.Generation);
            if (_triedIn != generation) _layout = null;
            if (_layout is { } known) return known;
            if (_triedAt == step && _triedIn == generation) return null;
            (_triedAt, _triedIn) = (step, generation);
            (_layout, _why) = Resolve();
            return _layout;
        }
    }

    /// <summary>Why <see cref="Layout"/> is null.</summary>
    internal static string Why => _why ?? "the door layout was not looked up yet";

    /// <summary>Forgets the layout (tests).</summary>
    internal static void Reset()
    {
        _layout = null;
        _why = null;
        _triedAt = ulong.MaxValue;
        _triedIn = -1;
    }

    private static (DoorLayout?, string?) Resolve()
    {
        if (!GameTypes.Available) return (null, "kiln.types is not available: the door's state is found by name in the game's type table");
        if (GameTypes.Find("keen::ecs::" + StateComponent)?.Field("state") is not { Type.Size: 1 } state)
            return (null, "kiln.types has no one-byte keen::ecs::ServerToggleState.state on this build");
        var water = GameTypes.Find("keen::ecs::" + Water);
        var path = GameTypes.Find("keen::ecs::" + PathGrid);
        var door = -1L;
        if (GameTypes.Find("keen::ecs::PathGridInteractionObjectType") is { } kinds)
            foreach (var (name, value) in kinds.EnumValues)
                if (name == "Door") door = value;
        return (new DoorLayout(state.Offset, Byte(water, "isDoor"), Three(water, "customColliderOffset", 4), Three(water, "customColliderSize", 4),
            Byte(path, "interactionObjectType"), door), null);
    }

    private static int Byte(GameType? type, string field) => type?.Field(field) is { Type.Size: 1 } f ? f.Offset : -1;

    // x, y and z of a three-element field (keen::float3, keen::uint3), each of `size` bytes, by name
    private static int[]? Three(GameType? type, string field, int size)
    {
        if (type?.Field(field) is not { } f) return null;
        var at = new int[3];
        var names = new[] { "x", "y", "z" };
        for (var i = 0; i < 3; i++)
        {
            if (f.Type.Resolved.Field(names[i]) is not { } c || c.Type.Size != size) return null;
            at[i] = f.Offset + c.Offset;
        }
        return at;
    }

    /// <summary>Whether the entity has one of the game's door parts.</summary>
    internal static bool IsDoor(EntityId e, DoorLayout layout) => Marker(e, layout) is not null;

    /// <summary>Which part makes the entity a door: <c>DirectionalInteraction</c>, <c>BlockWater</c> (isDoor), or
    /// <c>PathGridInteraction</c> (Door); null for none.</summary>
    internal static string? Marker(EntityId e, DoorLayout layout)
    {
        if (World.Has(e, Directional)) return Directional;
        if (layout.IsDoor >= 0 && World.ReadBytes(e, Water) is { } w && w.Length > layout.IsDoor && w[layout.IsDoor] != 0) return Water;
        if (layout.PathType >= 0 && layout.PathDoor >= 0 && World.ReadBytes(e, PathGrid) is { } p && p.Length > layout.PathType &&
            p[layout.PathType] == layout.PathDoor) return PathGrid;
        return null;
    }

    /// <summary>The door's state now: its toggle's byte, 0 closed, 1 open; anything else is unknown.</summary>
    internal static (DoorOpenState State, string? Why) ReadState(EntityId e, DoorLayout layout)
    {
        if (World.ReadBytes(e, StateComponent) is not { } s) return (DoorOpenState.Unknown, "NoToggleState");
        if (s.Length <= layout.State) return (DoorOpenState.Unknown, "StateUnreadable");
        return s[layout.State] switch
        {
            0 => (DoorOpenState.Closed, null),
            1 => (DoorOpenState.Open, null),
            _ => (DoorOpenState.Unknown, "StateUnreadable"),
        };
    }

    /// <summary>The water blocker's box of the door in its own frame, in voxel cells: the low corner and the size; null
    /// when it has none (no BlockWater, a size of 0 on an axis, numbers out of reason, or the layout lacks them).</summary>
    internal static (float[] Corner, uint[] Size)? WaterBox(EntityId e, DoorLayout layout)
    {
        if (layout.Offset is not { } o || layout.Size is not { } z || World.ReadBytes(e, Water) is not { } w) return null;
        var corner = new float[3];
        var size = new uint[3];
        for (var i = 0; i < 3; i++)
        {
            if (o[i] + 4 > w.Length || z[i] + 4 > w.Length) return null;
            corner[i] = BitConverter.ToSingle(w, o[i]);
            size[i] = BitConverter.ToUInt32(w, z[i]);
            if (!float.IsFinite(corner[i]) || Math.Abs(corner[i]) > DoorSight.MaxCells || size[i] == 0 || size[i] > DoorSight.MaxCells) return null;
        }
        return (corner, size);
    }

    /// <summary>A result with the door's name (never null or empty).</summary>
    internal static DoorStateResult Result(EntityId e, DoorOpenState state, string? why, bool isDoor)
    {
        var (name, source) = Name(e, isDoor);
        return new DoorStateResult(e, state, state == DoorOpenState.Unknown ? why ?? "StateUnreadable" : null) { DisplayName = name, DisplayNameSource = source };
    }

    // The template's name through kiln.spawn when it knows the entity's template, else a derived "Door 0000002a".
    private static (string, DisplayNameSource) Name(EntityId e, bool isDoor)
    {
        try
        {
            if (!e.IsNone && Capabilities.Is("kiln.spawn") && Spawn.Inspect(e) is { Template: not null } info)
                return (info.DisplayName, info.DisplayNameSource);
        }
        catch (Exception x) when (x is KilnUnavailableException or InvalidOperationException or ArgumentException)
        {
            // named below
        }
        return (DisplayNames.Derived(null, $"{(isDoor ? "door" : "entity")}_{e.Value:x8}"), DisplayNameSource.Derived);
    }
}
