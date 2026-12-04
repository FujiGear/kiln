// SPDX-License-Identifier: MIT
// Altar classes (Kiln Shaper K9, since 0.2.0-dev.32.16): a Flame Altar marked by a mod, kept with the altar (kiln.saves'
// entity data, the altar matched by its template and place after a restart). What a class can do here:
//   - NoTeleport: players not exempt cannot fast travel to it (the game's teleport is refused on the server, so every
//     player's game obeys it, with or without Kiln).
//   - Uncounted, Hidden: refused with their reasons (rules.altar_classes.uncounted, rules.altar_classes.hidden). The base
//     count is the game's own counter, sent to every player's game (whose build cursor refuses a new altar at the limit);
//     an altar's relevance is the game's replication, which builds every player's base zones and map markers from the
//     replicated altar. Neither has a Kiln mechanism on these builds yet (docs/kiln/services/rule-zones.md "Altar classes").
// The parts: AltarClassCore.cs (the rules, the game behind them). docs/kiln/services/rule-zones.md.
namespace Kiln;

/// <summary>What a mod marks a Flame Altar with. Since 0.2.0-dev.32.16.</summary>
public sealed record AltarClass
{
    /// <summary>The class's name, as events and lists show it (empty: "altar" and the altar's entity).</summary>
    public string Name { get; init; } = "";
    /// <summary>Players who are not exempt cannot fast travel to the altar (the teleport is refused; a respawn there stands).</summary>
    public bool NoTeleport { get; init; }
    /// <summary>The altar does not count toward the base limit. Capability <c>rules.altar_classes.uncounted</c> (not on
    /// any build yet: <see cref="AltarClasses.Set"/> refuses it with the reason).</summary>
    public bool Uncounted { get; init; }
    /// <summary>Other players' games are not sent the altar. Capability <c>rules.altar_classes.hidden</c> (not on any build
    /// yet: <see cref="AltarClasses.Set"/> refuses it with the reason).</summary>
    public bool Hidden { get; init; }
    /// <summary>Who the class does not apply to (the host always).</summary>
    public RuleExemptions Exempt { get; init; } = RuleExemptions.None;
}

/// <summary>What an <see cref="AltarClasses"/> call did. Since 0.2.0-dev.32.16.</summary>
public enum AltarClassStatus
{
    /// <summary>Done.</summary>
    Ok = 0,
    /// <summary>The altar has no class.</summary>
    NotFound = 1,
    /// <summary>The entity is no Flame Altar of <see cref="Build.Bases"/> now; nothing changed.</summary>
    NotAnAltar = 2,
    /// <summary>A part of the class cannot work here (the reason names its capability); nothing changed.</summary>
    PartUnavailable = 3,
}

/// <summary>The result of an <see cref="AltarClasses"/> call. Since 0.2.0-dev.32.16.</summary>
public sealed record AltarClassResult : IKilnResult
{
    internal AltarClassResult(EntityId altar, AltarClassStatus status, string? reason)
    {
        Altar = altar;
        Status = status;
        Reason = status == AltarClassStatus.Ok ? null : reason ?? status.ToString();
    }

    /// <summary>The altar.</summary>
    public EntityId Altar { get; }
    /// <summary>What happened.</summary>
    public AltarClassStatus Status { get; }
    /// <summary>True when <see cref="Status"/> is <see cref="AltarClassStatus.Ok"/>.</summary>
    public bool Ok => Status == AltarClassStatus.Ok;
    /// <summary>Why not, in words; null when <see cref="Ok"/>.</summary>
    public string? Reason { get; }
}

/// <summary>A Flame Altar's class as it stands. Since 0.2.0-dev.32.16.</summary>
public sealed record AltarClassInfo
{
    internal AltarClassInfo() { }

    /// <summary>The altar.</summary>
    public EntityId Altar { get; internal init; }
    /// <summary>The id of the mod that set the class.</summary>
    public string Owner { get; internal init; } = "";
    /// <summary>Its name for players: <see cref="AltarClass.Name"/>, else "altar" and the entity. Never empty.</summary>
    public string DisplayName { get; internal init; } = "";
    /// <summary>The class as set.</summary>
    public AltarClass Class { get; internal init; } = new();
    /// <summary>True while it applies: its mod is loaded.</summary>
    public bool Active { get; internal init; }
    /// <summary>True when the class is kept with the altar for a restart (kiln.saves knows the altar by its template and
    /// place); false: for this session only.</summary>
    public bool Kept { get; internal init; }
}

/// <summary>A player was refused a fast travel to an altar whose class has <see cref="AltarClass.NoTeleport"/> (the
/// teleport was canceled; the player stays where they are). Tick thread. Since 0.2.0-dev.32.16.</summary>
[ServerOnly]
public sealed class AltarTeleportRefusedEvent : KilnEvent
{
    internal AltarTeleportRefusedEvent() { }

    /// <summary>The player.</summary>
    public EntityId Player { get; internal init; }
    /// <summary>The altar and its class.</summary>
    public AltarClassInfo Altar { get; internal init; } = new();
    /// <summary>Where the player was.</summary>
    public WorldPosition From { get; internal init; }
}

/// <summary>
/// Altar classes: a mod marks a Flame Altar (admin hubs, event areas) so that players cannot fast travel to it, kept with
/// the altar across restarts. Server side, tick thread. Since 0.2.0-dev.32.16.
/// </summary>
/// <remarks>
/// <para>The teleport gate refuses the game's own teleport on the server (<see cref="TeleportEvent"/> canceled when it
/// travels to the altar), so it holds for every player, with Kiln or without. A dead player's respawn there stands.</para>
/// <para><see cref="AltarClass.Uncounted"/> and <see cref="AltarClass.Hidden"/> are defined refusals on every build today
/// (<see cref="UncountedAvailable"/>, <see cref="HiddenAvailable"/>): the base count and an entity's relevance are what the
/// game sends every player's game, and Kiln has no mechanism for either yet.</para>
/// <para>One class per altar: a mod's <see cref="Set"/> replaces another's. The first call on the tick thread starts
/// kiln.saves (classes are found again after a restart once it runs).</para>
/// </remarks>
/// <example><code>
/// if (AltarClasses.Available)
/// {
///     var r = AltarClasses.Set(altar, new AltarClass { Name = "Event hub", NoTeleport = true, Exempt = new RuleExemptions { Admins = true } });
///     if (!r.Ok) Log.Warn(r.Reason!);
/// }
/// </code></example>
[ServerOnly]
public static class AltarClasses
{
    /// <summary>The capability: classes are kept and their teleport gate holds.</summary>
    public const string Capability = "rules.altar_classes";
    /// <summary>The capability of <see cref="AltarClass.Uncounted"/>.</summary>
    public const string UncountedCapability = "rules.altar_classes.uncounted";
    /// <summary>The capability of <see cref="AltarClass.Hidden"/>.</summary>
    public const string HiddenCapability = "rules.altar_classes.hidden";

    /// <summary>True when altar classes work here (<see cref="Capability"/>).</summary>
    public static bool Available => AltarClassRuntime.Available() && Capabilities.Is(Capability);

    /// <summary>True when <see cref="AltarClass.Uncounted"/> works here (<see cref="UncountedCapability"/>; no build yet).</summary>
    public static bool UncountedAvailable => AltarClassRuntime.Available() && Capabilities.Is(UncountedCapability);

    /// <summary>True when <see cref="AltarClass.Hidden"/> works here (<see cref="HiddenCapability"/>; no build yet).</summary>
    public static bool HiddenAvailable => AltarClassRuntime.Available() && Capabilities.Is(HiddenCapability);

    /// <summary>Marks <paramref name="altar"/> with <paramref name="value"/> (replacing its class, whoever set it).</summary>
    /// <returns>Ok; <see cref="AltarClassStatus.NotAnAltar"/>; <see cref="AltarClassStatus.PartUnavailable"/> (the reason
    /// names the capability).</returns>
    /// <exception cref="ArgumentNullException"><paramref name="value"/> is null.</exception>
    /// <exception cref="ArgumentException">A value is out of range (the message names it).</exception>
    /// <exception cref="KilnUnavailableException"><see cref="Capability"/> is off here.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread.</exception>
    [TickThreadOnly]
    [RequiresCapability("rules.altar_classes")]
    public static AltarClassResult Set(EntityId altar, AltarClass value)
    {
        ArgumentNullException.ThrowIfNull(value);
        return AltarClassRuntime.Require("AltarClasses.Set").Set(RuleZoneRuntime.CallerId, altar, value);
    }

    /// <summary>Removes <paramref name="altar"/>'s class (from the altar's kept data too).</summary>
    /// <returns>Ok, or <see cref="AltarClassStatus.NotFound"/>.</returns>
    /// <exception cref="KilnUnavailableException"><see cref="Capability"/> is off here.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread.</exception>
    [TickThreadOnly]
    [RequiresCapability("rules.altar_classes")]
    public static AltarClassResult Remove(EntityId altar) => AltarClassRuntime.Require("AltarClasses.Remove").Remove(altar);

    /// <summary><paramref name="altar"/>'s class; null when it has none.</summary>
    /// <exception cref="KilnUnavailableException"><see cref="Capability"/> is off here.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread.</exception>
    [TickThreadOnly]
    [RequiresCapability("rules.altar_classes")]
    public static AltarClassInfo? Get(EntityId altar) => AltarClassRuntime.Require("AltarClasses.Get").Get(altar);

    /// <summary>Every altar with a class.</summary>
    /// <exception cref="KilnUnavailableException"><see cref="Capability"/> is off here.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread.</exception>
    [TickThreadOnly]
    [RequiresCapability("rules.altar_classes")]
    public static IReadOnlyList<AltarClassInfo> All => AltarClassRuntime.Require("AltarClasses.All").All();
}
