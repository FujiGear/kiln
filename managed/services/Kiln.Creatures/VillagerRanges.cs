// SPDX-License-Identifier: MIT
// A villager's bed and work radius (since 0.2.0-dev.31.33, mod API 0.2.30; Living Legends' #2): the template's
// ActiveNpcState.searchTargetSetup.bedRadius (how far from home its bed may be: the game's bed upkeep frees a bed farther
// than this from home, and Survivors.AssignBed refuses one, BedOutOfHomeRange) and .targetRadius (how far it looks for a
// place to work, sit or look at). Each roster villager has a template of its own (the game keeps one entity per NpcId),
// so a template edit is one villager's. The edit is a kiln.gamedata layer of the calling mod: at once (template data is
// read live), again at every world load of this game session, off when the mod unloads. Evidence: docs/re/creatures.md
// §14 (the bed upkeep), §16 (the way home: max(target, bed) + 1 m from home).
namespace Kiln;

/// <summary>A villager's ranges, in metres: <paramref name="Bed"/>, how far from its home its bed may be (the game frees
/// a bed farther away, and <c>Survivors.AssignBed</c> refuses one); <paramref name="Work"/>, how far it looks for a place
/// to work, sit or look at. The game also brings a villager home (it teleports it there) once it is farther from home
/// than the larger of the two + 1 m. Since mod API 0.2.30.</summary>
public sealed record VillagerRanges(double Bed, double Work);

public sealed partial class Villager
{
    internal const string BedPath = "ActiveNpcState.searchTargetSetup.bedRadius", WorkPath = "ActiveNpcState.searchTargetSetup.targetRadius";

    /// <summary>The most metres <see cref="SetRanges"/> takes: farther than the game's path grid reaches around a player
    /// gets nothing.</summary>
    public const double MaxRange = 256;

    /// <summary>Its bed and work radius now (its template's, with every mod's <see cref="SetRanges"/>); null when it is
    /// gone or kiln.gamedata does not read here. Tick thread, server. Since mod API 0.2.30.</summary>
    [TickThreadOnly]
    public VillagerRanges? Ranges
    {
        get
        {
            if (Entry(throwIfMissing: false) is not { } e) return null;
            try { return new VillagerRanges(e.GetNumber(BedPath), e.GetNumber(WorkPath)); }
            catch (Exception x) when (x is KeyNotFoundException or ArgumentException or KilnUnavailableException or InvalidOperationException) { return null; }
        }
    }

    /// <summary>Sets its bed radius and/or work radius (metres, 1 to <see cref="MaxRange"/>; null keeps that one) on top
    /// of its template's (the vanilla villagers have 50 m and 8 m). Only this villager changes: each roster villager has
    /// a template of its own. The game reads it at once: the bed upkeep keeps a bed within the new radius of home,
    /// <c>Survivors.AssignBed</c> takes one, and the villager looks for work that far. It is a layer of the calling mod:
    /// it holds for this game session (also after a world change) and comes off when the mod unloads; after a restart the
    /// mod sets it again (keep your list in <c>WorldData</c> and call this from a <c>WorldLoadedEvent</c> handler: see
    /// docs/kiln/services/npcs.md, "A villager's ranges"). Two mods: the last one's value shows; each one's goes with it.
    /// Server side (a dedicated server, or a game that hosts its world). Since mod API 0.2.30.</summary>
    /// <exception cref="ArgumentOutOfRangeException">A radius is not 1 to <see cref="MaxRange"/>.</exception>
    /// <exception cref="InvalidOperationException">The villager is gone, or not on the tick thread.</exception>
    /// <exception cref="KilnUnavailableException"><c>kiln.gamedata</c> is off.</exception>
    [ServerOnly]
    [TickThreadOnly]
    [RequiresCapability("kiln.gamedata")]
    public void SetRanges(double? bed = null, double? work = null)
    {
        Check(bed, nameof(bed));
        Check(work, nameof(work));
        var e = Entry(throwIfMissing: true)!;
        if (bed is { } b) e.Set(BedPath, b);
        if (work is { } w) e.Set(WorkPath, w);
    }

    /// <summary>Takes the calling mod's <see cref="SetRanges"/> off: the template's values (or another mod's) again.
    /// Since mod API 0.2.30.</summary>
    /// <exception cref="InvalidOperationException">The villager is gone, or not on the tick thread.</exception>
    /// <exception cref="KilnUnavailableException"><c>kiln.gamedata</c> is off.</exception>
    [ServerOnly]
    [TickThreadOnly]
    [RequiresCapability("kiln.gamedata")]
    public void ResetRanges()
    {
        var e = Entry(throwIfMissing: true)!;
        e.Reset(BedPath);
        e.Reset(WorkPath);
    }

    internal static void Check(double? v, string name)
    {
        if (v is { } x && !(x >= 1 && x <= MaxRange))
            throw new ArgumentOutOfRangeException(name, x, $"a range is 1 to {MaxRange} m");
    }

    private GameDataEntry? Entry(bool throwIfMissing)
    {
        var template = Spawn.Inspect(Entity)?.Template;
        var e = template is { } g ? Content.Templates.Get(g) : null;
        if (e is null && throwIfMissing)
            throw new InvalidOperationException($"{this}: not in the world, or its template is not in kiln.gamedata's templates");
        return e;
    }
}
