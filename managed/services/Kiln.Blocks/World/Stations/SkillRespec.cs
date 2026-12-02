// SPDX-License-Identifier: MIT
// respec-apis (0.2.0-dev.32.11): the game's skill reset's price, for a respec or loadout mod that charges for a respec
// itself (owner 12-02: Kiln gives the data, the mod does the work; no paid respec in Kiln). The count is the game's rule
// (the reset charges the points spent, kiln.progression's scoped sum, which counts Kiln shadow nodes and skill-cost
// discounts as paid), free under the world's free-skills flag (read with the game's own function); the sources are where
// the reset's payer takes the item from, in its order (kiln-items respec_sources: the bag, the Magic chests of the base the
// player stands in, the player's respec links). Read-only. docs/kiln/services/skills.md "Respec and loadout mods".
namespace Kiln;

/// <summary>Where the game's skill reset takes its item from (<see cref="SkillRespecSource.Kind"/>). Since 0.2.0-dev.32.11.</summary>
public enum SkillRespecSourceKind
{
    /// <summary>The player's own inventory (<see cref="SkillRespecSource.Entity"/> is the player).</summary>
    Bag = 1,
    /// <summary>A Magic chest of the base the player stands in (the game's own base stock; only with the player's right to
    /// use the base's storage).</summary>
    BaseChest = 2,
    /// <summary>A container linked for the player with <see cref="CraftSourceOptions.Respec"/> (Kiln's respec links).</summary>
    Link = 3,
}

/// <summary>One place the game's skill reset takes its item from, and what it would take there for this price. Since
/// 0.2.0-dev.32.11.</summary>
/// <param name="Kind">The bag, a base chest or a respec link.</param>
/// <param name="Entity">Whose inventory: the player (bag), the chest, the linked container. Take from it with
/// <see cref="Items.Take"/>.</param>
/// <param name="Holds">How many of the item it holds now.</param>
/// <param name="Take">How many the game's payer would take from it for <see cref="SkillRespecPrice.Count"/>: the sources in
/// order until the count is met. 0 for every source when the sources together are short (the game then takes nothing).</param>
public readonly record struct SkillRespecSource(SkillRespecSourceKind Kind, EntityId Entity, long Holds, int Take);

/// <summary>What the game's skill reset (the Flame Altar's) would charge <see cref="Player"/> now and where it would take it
/// from (<see cref="SkillRespec.Price"/>). Since 0.2.0-dev.32.11.</summary>
/// <param name="Player">The player.</param>
/// <param name="Item">The reset's item: the game's own (its payer's constant, Runes on every build Kiln knows).</param>
/// <param name="Count">What the reset charges now: <paramref name="PointsSpent"/>, or 0 when the world's free-skills flag
/// is on or nothing is spent (the game's payer then takes nothing).</param>
/// <param name="PointsSpent">The player's points spent, as the game's reset sums them (Kiln shadow nodes included; a level
/// taken under a <c>PlayerRules.SkillCost</c> factor counts what was paid for it).</param>
/// <param name="FreeSkills">The world's free-skills flag, read with the game's own function; null when this build could not
/// read it (then <paramref name="Count"/> is the points spent, as the reset charges with the flag off).</param>
/// <param name="Sources">The sources holding the item, in the order the game's payer takes from them: the bag, the Magic
/// chests of the base the player stands in, then Kiln's respec links.</param>
/// <param name="BaseChestsPay">The player may use the base's storage: the base's Magic chests pay (false: the payer skips
/// them and none are listed).</param>
/// <param name="LinksPay">The respec pays from Kiln's respec links on this server (capability
/// <see cref="Crafting.RespecSourcesCapability"/>); false: the links are not listed and the game does not use them.</param>
/// <param name="Reason">Why there is no price (not a player in game, the skill points not readable yet); empty when there is.</param>
public sealed record SkillRespecPrice(EntityId Player, ItemId Item, int Count, int PointsSpent, bool? FreeSkills,
    IReadOnlyList<SkillRespecSource> Sources, bool BaseChestsPay, bool LinksPay, string Reason) : IKilnResult
{
    /// <summary>The price was read: <see cref="Reason"/> is empty.</summary>
    public bool Ok => Reason.Length == 0;
    string? IKilnResult.Reason => Ok ? null : Reason;
    /// <summary>The item's name players see ("Runes"); never null or empty.</summary>
    public string ItemDisplayName => DisplayNames.Item(Item.Value, null).Name;
    /// <summary>What the sources hold together.</summary>
    public long Available => Sources.Sum(s => s.Holds);
    /// <summary>The sources cover <see cref="Count"/> (always for a count of 0).</summary>
    public bool Affordable => Ok && Available >= Count;
    /// <summary>The price on one line, for a log.</summary>
    public override string ToString() => Ok
        ? $"{Count} x {ItemDisplayName} ({PointsSpent} points spent{(FreeSkills == true ? ", free skills" : "")}); {Available} in {Sources.Count} source(s)"
        : $"no price: {Reason}";
}

/// <summary>The game's skill reset's price data for respec and loadout mods: what the Flame Altar's reset would charge a
/// player and where it would take it from, so a mod charges exactly as the game does (with <see cref="Items.Take"/>) and
/// then resets or restores with <see cref="Progression"/>. Kiln itself charges nothing. Since 0.2.0-dev.32.11.</summary>
[ServerOnly]
public static class SkillRespec
{
    /// <summary>Test seam: the player's progression instead of kiln.progression's.</summary>
    internal static Func<EntityId, ProgressionSnapshot?>? SnapshotHook;

    /// <summary>What the game's skill reset would charge <paramref name="player"/> now, and the sources it would take it from
    /// in its own order (<see cref="SkillRespecPrice"/>). Read-only; changes nothing.</summary>
    /// <remarks>
    /// <para>The count is the game's rule: the reset charges the points spent in its respec item, nothing when the world's
    /// free-skills flag is on (read with the game's own function) or nothing is spent. A <c>PlayerRules.SkillCost</c> factor
    /// is in the points spent (a level taken under it counts what was paid).</para>
    /// <para>The sources are the payer's own: the player's bag, the Magic chests of the base the player stands in (with the
    /// right to use the base's storage), then the player's respec links (<see cref="CraftSourceOptions.Respec"/>) in the order
    /// Kiln's payment takes them. <see cref="SkillRespecSource.Take"/> says what the game would take from each. To charge,
    /// take those counts with <see cref="Items.Take"/> (a dry run of each first, as the game's payment is all or nothing),
    /// and give back what was taken if a later take fails.</para>
    /// <para>Tick thread of the server world (a dedicated server, a hosting player's game). The answer is for this step.</para>
    /// </remarks>
    /// <param name="player">The player's entity (1..1023).</param>
    /// <exception cref="ArgumentException"><paramref name="player"/> is not a player entity id.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread.</exception>
    /// <exception cref="KilnUnavailableException">kiln.progression or kiln.stations is not here, this kiln-items.dll has no
    /// respec price data (older native), or the respec item did not resolve on this build.</exception>
    [ServerOnly, TickThreadOnly, RequiresCapability("kiln.progression"), RequiresCapability(Stations.ReadCapability)]
    public static SkillRespecPrice Price(EntityId player)
    {
        if (player.IsNone || player.Value > 1023) throw new ArgumentException("player must be a player entity (1..1023)", nameof(player));
        Services.RequireTickThread("SkillRespec.Price");
        var answer = CraftingCore.RespecSources(player)
                     ?? throw new KilnUnavailableException(StationsNative.Name, "SkillRespec.Price: this kiln-items.dll has no respec price data (older native)");
        var (rc, info, rows) = answer;
        switch (rc)
        {
            case StationsNative.Ok: break;
            case StationsNative.WrongThread: throw new InvalidOperationException("SkillRespec.Price: call it on the tick thread");
            case StationsNative.InvalidArgument: throw new ArgumentException("player must be a player entity (1..1023)", nameof(player));
            case StationsNative.Unavailable:
                throw new KilnUnavailableException(StationsNative.Name,
                    "SkillRespec.Price: the respec item did not resolve on this build, or no server world reads here");
            default: throw new InvalidOperationException($"SkillRespec.Price: kiln.stations returned {rc}");
        }
        bool? free = info.FreeKnown != 0 ? info.FreeSkills != 0 : null;
        var item = new ItemId(info.Item);
        var snap = SnapshotHook is { } hook ? hook(player) : Progression.Get(player);
        if (snap is null) return new(player, item, 0, 0, free, [], info.BaseAccess != 0, info.Links != 0, "that entity is not a player in game");
        if (!snap.HasSkills)
            return new(player, item, 0, 0, free, [], info.BaseAccess != 0, info.Links != 0, "the player's skill points cannot be read yet");
        return Compose(player, item, Math.Max(snap.SkillPointsSpent, 0), free, info.BaseAccess != 0, info.Links != 0, rows);
    }

    /// <summary>The price from its parts: the count by the game's rule, each source's take in order.</summary>
    internal static SkillRespecPrice Compose(EntityId player, ItemId item, int spent, bool? free, bool baseAccess, bool links,
        StationsNative.RespecSource[] rows)
    {
        var count = free == true ? 0 : spent;
        var available = rows.Aggregate(0L, (sum, r) => sum + (long)Math.Min(r.Holds, (ulong)long.MaxValue));
        var left = available >= count ? (long)count : 0;  // short: the game's payment takes nothing
        var sources = new List<SkillRespecSource>(rows.Length);
        foreach (var r in rows)
        {
            var holds = (long)Math.Min(r.Holds, (ulong)long.MaxValue);
            var take = (int)Math.Min(holds, left);
            left -= take;
            var kind = r.Kind switch
            {
                StationsNative.RespecBag => SkillRespecSourceKind.Bag,
                StationsNative.RespecBaseChest => SkillRespecSourceKind.BaseChest,
                _ => SkillRespecSourceKind.Link,
            };
            sources.Add(new SkillRespecSource(kind, new EntityId(r.Entity), holds, take));
        }
        return new SkillRespecPrice(player, item, count, spent, free, sources, baseAccess, links, "");
    }
}
