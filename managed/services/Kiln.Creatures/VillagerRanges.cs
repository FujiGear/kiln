// SPDX-License-Identifier: MIT
// A villager's bed and work radius (since 0.2.0-dev.31.33, mod API 0.2.30; Living Legends' #2): its ActiveNpcState's
// searchTargetSetup.bedRadius (how far from home its bed may be: the game's bed upkeep frees a bed farther than this from
// home, and Survivors.AssignBed refuses one, BedOutOfHomeRange) and .targetRadius (how far it looks for a place to work,
// sit or look at). Written as the calling mod's layer on the villager's private ActiveNpcState copy (kiln.creatures'
// CreatureRef.Ai: the engine reads template data through a per-entity slot, so only this villager reads it; the bed
// upkeep, Kiln's AssignBed check and the FSM's way home all read through that slot). Not saved: the copy lives as long as
// the entity, and goes with the mod's unload. Evidence: docs/re/creatures.md §14 (the bed upkeep), §16 (the way home).
namespace Kiln;

/// <summary>A villager's ranges, in metres. The game also brings a villager home (it teleports it there) once it is
/// farther from home than the larger of the two + 1 m. Since mod API 0.2.30.</summary>
/// <param name="Bed">How far from its home its bed may be: the game's bed upkeep frees a bed farther away, and
/// <c>Survivors.AssignBed</c> refuses one (<c>BedOutOfHomeRange</c>).</param>
/// <param name="Work">How far it looks for a place to work, sit or look at.</param>
public sealed record VillagerRanges(double Bed, double Work);

public sealed partial class Villager
{
    internal const string BedPath = "ActiveNpcState.searchTargetSetup.bedRadius", WorkPath = "ActiveNpcState.searchTargetSetup.targetRadius";

    /// <summary>The most metres <see cref="SetRanges"/> takes: farther than the game's path grid reaches around a player
    /// gets nothing.</summary>
    public const double MaxRange = 256;

    /// <summary>Its bed and work radius now, as it reads them (its template's, with the layers on its private copy:
    /// every mod's <see cref="SetRanges"/>, and Kiln's own widening while a Follow takes it far from home); null when it
    /// is gone or kiln.creatures does not read here. Tick thread, server. Since mod API 0.2.30.</summary>
    [TickThreadOnly]
    public VillagerRanges? Ranges
    {
        get
        {
            try
            {
                var ai = Creatures.Of(Entity).Ai;
                return new VillagerRanges(ai.GetNumber(BedPath), ai.GetNumber(WorkPath));
            }
            catch (Exception x) when (x is KeyNotFoundException or ArgumentException or KilnUnavailableException or InvalidOperationException
                                          or NotSupportedException or FormatException) { return null; }
        }
    }

    /// <summary>Sets its bed radius and/or work radius (metres, 1 to <see cref="MaxRange"/>; null keeps that one) over
    /// its template's (the vanilla villagers have 50 m and 8 m). Only this villager changes: it is the calling mod's layer
    /// on its private copy of the template's ActiveNpcState (kiln.creatures), which the engine reads for this entity
    /// alone. The game reads it at once: the bed upkeep keeps a bed within the new radius of home,
    /// <c>Survivors.AssignBed</c> takes one, the villager looks for work that far, and the game's way home (it teleports a
    /// villager home past its larger radius + 1 m) moves with it. Not saved: it lasts as long as the villager's entity (a
    /// world load makes a new one) and comes off when the mod unloads; set it again when the villager is in the world
    /// (keep your list in <c>WorldData</c>: docs/kiln/services/npcs.md, "A villager's ranges"). Two mods: the last one's
    /// value shows; each one's goes with it. Server side (a dedicated server, or a game that hosts its world). Since mod API
    /// 0.2.30.</summary>
    /// <exception cref="ArgumentOutOfRangeException">A radius is not 1 to <see cref="MaxRange"/>.</exception>
    /// <exception cref="KeyNotFoundException">The villager is gone.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread, or not from mod code.</exception>
    /// <exception cref="KilnUnavailableException"><c>kiln.creatures</c> is off.</exception>
    [ServerOnly]
    [TickThreadOnly]
    [RequiresCapability("kiln.creatures")]
    public void SetRanges(double? bed = null, double? work = null)
    {
        Check(bed, nameof(bed));
        Check(work, nameof(work));
        var ai = Creatures.Of(Entity).Ai;
        if (bed is { } b) ai.Set(BedPath, b);
        if (work is { } w) ai.Set(WorkPath, w);
    }

    /// <summary>Takes the calling mod's <see cref="SetRanges"/> off: the template's values (or another mod's) again.
    /// Since mod API 0.2.30.</summary>
    /// <exception cref="InvalidOperationException">Not on the tick thread, or not from mod code.</exception>
    /// <exception cref="KilnUnavailableException"><c>kiln.creatures</c> is off.</exception>
    [ServerOnly]
    [TickThreadOnly]
    [RequiresCapability("kiln.creatures")]
    public void ResetRanges()
    {
        var ai = Creatures.Of(Entity).Ai;
        ai.Reset(BedPath);
        ai.Reset(WorkPath);
    }

    internal static void Check(double? v, string name)
    {
        if (v is { } x && !(x >= 1 && x <= MaxRange))
            throw new ArgumentOutOfRangeException(name, x, $"a range is 1 to {MaxRange} m");
    }
}
