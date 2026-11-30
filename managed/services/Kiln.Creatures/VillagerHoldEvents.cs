// SPDX-License-Identifier: MIT
// Since 0.2.0-dev.32 (mod API 0.2.33; Living Legends #44): the game moved a villager Kiln holds at a spot. The game's
// own unstuck step teleports a villager whose walk makes no headway (in place, then home, then to his bed: npc_active_behavior,
// NpcCommon.unstuckTries; docs/re/creatures.md §18), whatever holds him. VillagerHolds.cs sees it and posts this event.
namespace Kiln;

/// <summary>Where the game took a held villager (<see cref="VillagerHoldMovedEvent.Reason"/>). Since mod API 0.2.33.</summary>
public enum VillagerHoldMove
{
    /// <summary>To his home (within 4 m of <see cref="Villager.Home"/>): the game's unstuck step after a walk that made no
    /// headway (the usual case: a spot his walk cannot reach), or the game's way home (its leash).</summary>
    Home,
    /// <summary>Somewhere else: the unstuck step's later teleports (to his bed, ...), or another mod's teleport.</summary>
    Elsewhere,
}

/// <summary>A teleport took a villager Kiln holds at a spot (<see cref="Villager.HoldAt"/>) off it: mostly the game's own
/// unstuck step, which teleports a villager whose walk makes no headway for about a second (in place, then home, then to
/// his bed), whatever holds him; also the game's way home, or another mod's teleport. Also posted when two of the step's
/// teleports in a row each moved him less than 4 m and left him off the spot (a spot near his home: its "home" teleport
/// barely moves him, and his walk to the spot never gets anywhere): then <see cref="From"/> and <see cref="To"/> are a few
/// metres apart at most. The hold goes on
/// (<see cref="Villager.IsHeld"/> stays true). Unless a handler sets <see cref="Return"/> to false, Kiln then takes him back
/// to the spot with the engine's teleport (fast travel's, which leaves his home alone), at most once every 10 s (a move in
/// between waits for that, the hold's GoTo meanwhile); where it lands (the game's ground search) counts as the spot from
/// then on. Posted on the tick thread at Kiln's next look at the hold (about once a second), before Kiln acts. A handler
/// may also <see cref="Villager.Release"/> him or give him another hold. Server side. Since mod API 0.2.33.</summary>
[ServerOnly, TickThreadOnly]
public sealed class VillagerHoldMovedEvent : KilnEvent
{
    internal VillagerHoldMovedEvent(Villager villager, WorldPosition spot, WorldPosition from, WorldPosition to, VillagerHoldMove reason,
        ModInfo? owner)
    {
        Villager = villager;
        Spot = spot;
        From = from;
        To = to;
        Reason = reason;
        Owner = owner;
    }

    /// <summary>The villager.</summary>
    public Villager Villager { get; }
    /// <summary>The spot his hold keeps him at.</summary>
    public WorldPosition Spot { get; }
    /// <summary>Where he stood at Kiln's look before (up to about a second before the teleport).</summary>
    public WorldPosition From { get; }
    /// <summary>Where the teleport put him.</summary>
    public WorldPosition To { get; }
    /// <summary>Where that is: home, or somewhere else.</summary>
    public VillagerHoldMove Reason { get; }
    /// <summary>The mod whose hold it is (null: none, Kiln's own).</summary>
    public ModInfo? Owner { get; }
    /// <summary>Kiln takes him back to <see cref="Spot"/> with the engine's teleport (default true; false when the spot lies
    /// beyond his leash and Kiln could not widen it on this build, as the game's way home would take him straight back).
    /// False: he stays where the game put him for now, and the hold's GoTo walks him back as it does after any
    /// interruption.</summary>
    public bool Return { get; set; } = true;
    /// <summary>The villager and the move, for a log line.</summary>
    public override string ToString() => $"{Villager}: moved off his spot {Spot} from {From} to {To} ({Reason})";
}

/// <summary>Why a held villager's spot appears unreachable, after repeated walks ended without progress.
/// Since 0.2.0-dev.32.2.</summary>
public enum VillagerHoldUnreachableReason
{
    /// <summary>A loaded voxel ray from 2 m above the spot found no surface down to 4 m below it. The spot may be in
    /// the air. This is the ray's answer, not proof that no ground exists farther down or beside it.</summary>
    NoGround,
    /// <summary>The ray hit voxels more than 0.5 m above the spot: rock, a wall, or a ceiling too low to stand under.
    /// A ray starting deep inside solid voxels is not guaranteed to identify this case.</summary>
    InsideGround,
    /// <summary>The walks ended without progress despite nearby ground, or the ground ray was unavailable or refused.
    /// This is a fallback, not a separate path-query result or proof that no route can ever exist.</summary>
    NoPath,
}

/// <summary>A villager's walks to his <see cref="Villager.HoldAt"/> spot repeatedly ended where he stood, still off
/// the spot. Posted on the server's tick thread after three consecutive failed attempts, each observed for at least
/// 4 s; a walk still in Roam is not counted. A ground ray then supplies <see cref="Reason"/> (not a path-query result).
/// Posted once for that spot, armed again only when he reaches it (including Kiln's accepted return-teleport landing)
/// or the spot changes. Renewing the hold at the same spot (less than 0.5 m away) neither repeats the event nor restarts
/// an attempt already being observed.
/// <para>The hold stays and its GoTo retries continue. Kiln neither releases nor teleports him because of this event.
/// The holding mod decides: <see cref="Villager.Release"/>, another <see cref="Villager.HoldAt"/>, or no action. All
/// subscribers see the event: check <see cref="Owner"/> before changing another mod's hold. Unlike
/// <see cref="VillagerHoldMovedEvent"/>, this event needs no teleport and has no Return switch.
/// Since 0.2.0-dev.32.2.</para></summary>
[ServerOnly, TickThreadOnly]
public sealed class VillagerHoldUnreachableEvent : KilnEvent
{
    internal VillagerHoldUnreachableEvent(Villager villager, WorldPosition spot, WorldPosition at,
        VillagerHoldUnreachableReason reason, int attempts, ModInfo? owner)
    {
        Villager = villager;
        Spot = spot;
        At = at;
        Reason = reason;
        Attempts = attempts;
        Owner = owner;
    }

    /// <summary>The villager whose hold is still active.</summary>
    public Villager Villager { get; }
    /// <summary>The requested hold spot, not the villager's current position.</summary>
    public WorldPosition Spot { get; }
    /// <summary>Where he stands when Kiln posts the event.</summary>
    public WorldPosition At { get; }
    /// <summary>The ground-ray classification after repeated failed walks; NoPath is also the fallback when the ray
    /// cannot answer. Not a proof that no path exists.</summary>
    public VillagerHoldUnreachableReason Reason { get; }
    /// <summary>The consecutive failed attempts that triggered this event (currently 3), not every GoTo a renewing mod
    /// sent. Each attempt is observed for at least 4 s; renewals during it do not count as extra attempts.</summary>
    public int Attempts { get; }
    /// <summary>The mod whose hold it is (null: none, Kiln's own).</summary>
    public ModInfo? Owner { get; }
    /// <summary>The villager, spot and failed attempts, for a log line (no live world read).</summary>
    public override string ToString() => $"villager {Villager.Entity}: cannot reach his spot {Spot} from {At} ({Reason}, {Attempts} attempts)";
}
