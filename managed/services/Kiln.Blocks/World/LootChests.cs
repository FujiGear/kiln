// SPDX-License-Identifier: MIT
// Loot chests (Kiln Shaper K7, since 0.2.0-dev.32.16): a mod makes one chest instance a loot chest with a policy of its own:
// what it is filled with (a loot table or inline entries, how many stacks, the gear's level and rarest rarity), when it fills
// again (a timer from the moment it is seen empty) and an optional lock (an item and an amount, paid once per unlock, one-shot
// or again after every refill). Kiln keeps the policy with the chest in the world's own data, fills it, and holds the lock on
// the server; the mod decides everything a policy says (mechanism, not policy).
//
// The parts: LootChestCore.cs (the rules, pure and tested without a game) and LootChestRuntime.cs (the game behind them:
// kiln.saves' entity data for the record, kiln.items' transactions for the fill and the payment, kiln.gameplay's object
// protection for the lock, Notices for the hint). docs/kiln/services/loot-chests.md.
namespace Kiln;

/// <summary>
/// Loot chests: one chest instance filled by Kiln from a policy of its own, refilled on a timer, and optionally locked behind
/// an item the server takes from the player who opens it. Server side (a dedicated server, or a game that hosts), tick thread.
/// Since 0.2.0-dev.32.16.
/// </summary>
/// <remarks>
/// <para>The policy is kept with the chest in the world's own data (Kiln's entity data, saved with every world save): it is
/// there again after a restart, and gone with the chest when the chest is destroyed. Setting a policy on a chest that is
/// already there (one a player built, one the world has) keeps its look and what it holds; a new chest is a prop placed with
/// <c>Build.PlaceProp</c> and a chest template, then given its policy.</para>
/// <para>Players need no mod: the chest is the game's own chest. While it is locked the server refuses to open it (and any item
/// move into or out of it), the same refusal a protected object gets; a player who holds the item pays it from their own
/// inventory in one all-or-nothing take, and the next press opens it. The hint (what the lock needs) reaches a player's
/// screen through <see cref="Notices"/>, and a game without Kiln gets it as game chat.</para>
/// <para>A policy is the mod's: it is applied while the mod that set it is loaded. Without it, the chest is an ordinary chest
/// (no lock, no refill) and the policy waits for the mod's return.</para>
/// </remarks>
/// <example><code>
/// if (!LootChests.Available || !Build.Available) return;
/// var chest = Build.PlaceProp("Prop_Decoration_T1_Storage_24", at);   // or a chest that is already there
/// var r = LootChests.Set(chest, new LootChestPolicy
/// {
///     Entries = [new LootChestEntry { Item = Items.Lookup("Material_T1_Metal_Scraps")!.Id, CountMin = 2, CountMax = 6 }],
///     Slots = 4, RefillSeconds = 3600,
///     Lock = LootChests.LocksAvailable ? new LootChestLock { Item = Items.Lookup("Lockpick_Scrapy_T0-T4")!.Id, Amount = 1 } : null,
/// });
/// if (!r.Ok) Log.Warn(r.Reason!);
/// </code></example>
[ServerOnly]
public static class LootChests
{
    /// <summary>The capability: policies, fills and refills (kiln.items gives into a chest and Kiln can see what it committed,
    /// kiln.saves keeps entity data with the save, kiln.spawn knows the chest across a restart).</summary>
    public const string Capability = "world.loot_chests";

    /// <summary>The capability of the lock: kiln.gameplay holds a locked chest shut on the server (object protection, the
    /// interaction and item-move checks), on top of <see cref="Capability"/>.</summary>
    public const string LocksCapability = "world.loot_chests.locks";

    /// <summary>True when loot chests work here (<see cref="Capability"/>). The first call starts the service: saved policies
    /// are kept again from then on, so a mod that sets policies asks it in <c>OnLoad</c>.</summary>
    public static bool Available => LootChestRuntime.Available() && Capabilities.Is(Capability);

    /// <summary>True when a policy may have a lock here (<see cref="LocksCapability"/>).</summary>
    public static bool LocksAvailable => LootChestRuntime.LocksAvailable() && Capabilities.Is(LocksCapability);

    /// <summary>Makes <paramref name="chest"/> a loot chest with <paramref name="policy"/>, replacing the policy it had (its
    /// fill count, timer and lock state start again; what it holds stays). It is filled at once when it is empty, else when
    /// it is next seen empty.</summary>
    /// <param name="chest">A container entity that the game saves (a placed chest, the world's own).</param>
    /// <param name="policy">What it holds, when it fills again and its lock.</param>
    /// <returns>Ok, or why not: <see cref="LootChestStatus.NotAChest"/>, <see cref="LootChestStatus.NotPersistent"/>,
    /// <see cref="LootChestStatus.Busy"/> (a player's payment or a fill is being committed: try again next step).</returns>
    /// <exception cref="ArgumentNullException"><paramref name="policy"/> is null.</exception>
    /// <exception cref="ArgumentException">A value of the policy is out of range (the message names the field).</exception>
    /// <exception cref="KilnUnavailableException"><see cref="Capability"/> is off here, or the policy has a lock and
    /// <see cref="LocksCapability"/> is off.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread.</exception>
    [TickThreadOnly]
    [RequiresCapability("world.loot_chests")]
    public static LootChestResult Set(EntityId chest, LootChestPolicy policy)
    {
        ArgumentNullException.ThrowIfNull(policy);
        var core = LootChestRuntime.Require("LootChests.Set");
        if (policy.Lock is not null && !LocksAvailable)
            throw new KilnUnavailableException(LocksCapability, Capabilities.Get(LocksCapability).ReasonText);
        return core.Set(chest, policy, ModContext.CurrentMod?.Info.Id ?? "");
    }

    /// <summary><see cref="Set"/>, recorded in Build's history: pass a <see cref="BuildTransaction"/>'s
    /// <see cref="BuildTransaction.Options"/> to make the policy part of that edit, or no transaction for an entry of its own
    /// (<c>Journal = false</c>: the same as <see cref="Set"/>). <c>Build.Undo</c> puts the chest's policy from before back,
    /// and <c>Build.Redo</c> this one, each only while the chest still has the policy the other left (a later edit wins and
    /// the result says so). Only <see cref="BuildOptions.Transaction"/>, <see cref="BuildOptions.Journal"/>,
    /// <see cref="BuildOptions.Actor"/> (the history's owner) and <see cref="BuildOptions.Label"/> are read. A refused call
    /// records nothing. Since 0.2.0-dev.32.17.</summary>
    /// <param name="chest">A container entity that the game saves.</param>
    /// <param name="policy">What it holds, when it fills again and its lock.</param>
    /// <param name="options">The history to record in; null: an entry of its own for the calling mod.</param>
    /// <returns>As <see cref="Set"/>.</returns>
    /// <exception cref="ArgumentNullException"><paramref name="policy"/> is null.</exception>
    /// <exception cref="ArgumentException">A value of the policy is out of range, or the options have a transaction and
    /// <c>Journal = false</c>.</exception>
    /// <exception cref="KilnUnavailableException">As <see cref="Set"/>.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread, or the transaction is closed or belongs to another
    /// caller or actor.</exception>
    [TickThreadOnly]
    [RequiresCapability("world.loot_chests")]
    public static LootChestResult SetPolicy(EntityId chest, LootChestPolicy policy, BuildOptions? options = null)
    {
        ArgumentNullException.ThrowIfNull(policy);
        var core = LootChestRuntime.Require("LootChests.SetPolicy");
        if (policy.Lock is not null && !LocksAvailable)
            throw new KilnUnavailableException(LocksCapability, Capabilities.Get(LocksCapability).ReasonText);
        return LootChestHistory.Set(core, LootChestHistory.Live, chest, policy, ModContext.CurrentMod?.Info.Id ?? "",
            options ?? BuildOptions.Default);
    }

    /// <summary><see cref="Clear"/>, recorded in Build's history as <see cref="SetPolicy"/> records: undo puts the policy
    /// back, with the lock state, fills and timers it had when it was cleared (a fill that was under way is not resumed).
    /// Since 0.2.0-dev.32.17.</summary>
    /// <param name="chest">The loot chest.</param>
    /// <param name="options">The history to record in; null: an entry of its own for the calling mod.</param>
    /// <returns>As <see cref="Clear"/>.</returns>
    /// <exception cref="ArgumentException">The options have a transaction and <c>Journal = false</c>.</exception>
    /// <exception cref="KilnUnavailableException"><see cref="Capability"/> is off here.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread, or the transaction is closed or belongs to another
    /// caller or actor.</exception>
    [TickThreadOnly]
    [RequiresCapability("world.loot_chests")]
    public static LootChestResult ClearPolicy(EntityId chest, BuildOptions? options = null) =>
        LootChestHistory.Clear(LootChestRuntime.Require("LootChests.ClearPolicy"), LootChestHistory.Live, chest,
            options ?? BuildOptions.Default);

    /// <summary>The chest's policy and state; null when it has none.</summary>
    /// <exception cref="KilnUnavailableException"><see cref="Capability"/> is off here.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread.</exception>
    [TickThreadOnly]
    [RequiresCapability("world.loot_chests")]
    public static LootChestInfo? Get(EntityId chest) => LootChestRuntime.Require("LootChests.Get").Get(chest);

    /// <summary>Every loot chest of the world that is loaded now, whichever mod set it.</summary>
    /// <exception cref="KilnUnavailableException"><see cref="Capability"/> is off here.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread.</exception>
    [TickThreadOnly]
    [RequiresCapability("world.loot_chests")]
    public static IReadOnlyList<LootChestInfo> All => LootChestRuntime.Require("LootChests.All").All();

    /// <summary>Saved policies not matched to their chest yet: the world loads its props for some seconds after it starts
    /// (a chest destroyed while its policy waited never matches).</summary>
    /// <exception cref="KilnUnavailableException"><see cref="Capability"/> is off here.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread.</exception>
    [TickThreadOnly]
    [RequiresCapability("world.loot_chests")]
    public static int Waiting => LootChestRuntime.Require("LootChests.Waiting").Waiting;

    /// <summary>Takes the policy off the chest: it is an ordinary chest again (what it holds stays, a lock is gone).</summary>
    /// <returns>Ok, <see cref="LootChestStatus.NoPolicy"/>, or <see cref="LootChestStatus.Busy"/> while a player's payment is
    /// being committed.</returns>
    /// <exception cref="KilnUnavailableException"><see cref="Capability"/> is off here.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread.</exception>
    [TickThreadOnly]
    [RequiresCapability("world.loot_chests")]
    public static LootChestResult Clear(EntityId chest) => LootChestRuntime.Require("LootChests.Clear").Clear(chest);

    /// <summary>Fills the chest at the next check (within a second) whatever its timer says, adding to what it holds. A
    /// repeating lock locks again when the fill is in, as after a timed refill.</summary>
    /// <returns>Ok, <see cref="LootChestStatus.NoPolicy"/> (none, or one that names no loot), or
    /// <see cref="LootChestStatus.Busy"/> while a fill is being given.</returns>
    /// <exception cref="KilnUnavailableException"><see cref="Capability"/> is off here.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread.</exception>
    [TickThreadOnly]
    [RequiresCapability("world.loot_chests")]
    public static LootChestResult RefillNow(EntityId chest) => LootChestRuntime.Require("LootChests.RefillNow").RefillNow(chest);

    /// <summary>Locks or unlocks the chest's lock without a payment (an admin's reset).</summary>
    /// <returns>Ok, <see cref="LootChestStatus.NoPolicy"/>, <see cref="LootChestStatus.NoLock"/> (its policy has none), or
    /// <see cref="LootChestStatus.Busy"/> while a player's payment is being committed.</returns>
    /// <exception cref="KilnUnavailableException"><see cref="LocksCapability"/> is off here.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread.</exception>
    [TickThreadOnly]
    [RequiresCapability("world.loot_chests.locks")]
    public static LootChestResult SetLocked(EntityId chest, bool locked)
    {
        var core = LootChestRuntime.Require("LootChests.SetLocked");
        if (!LocksAvailable) throw new KilnUnavailableException(LocksCapability, Capabilities.Get(LocksCapability).ReasonText);
        return core.SetLocked(chest, locked);
    }
}

/// <summary>What a loot chest holds, when it fills again, and its lock. Since 0.2.0-dev.32.16.</summary>
/// <remarks>The loot is <see cref="Entries"/> or a <see cref="Table"/> (not both); a policy with neither is a lock only (Kiln
/// never fills the chest). A "tier" is the mod's choice of entries or table and of <see cref="GearLevel"/>: the game keeps no
/// tier of its own.</remarks>
public sealed record LootChestPolicy
{
    /// <summary>The loot, written here: entries, rolled as a loot table's are (<see cref="Rolls"/>, <see cref="Pick"/>).</summary>
    public IReadOnlyList<LootChestEntry>? Entries { get; init; }

    /// <summary>The loot, as a loot table block of a mod: <c>"mod:name"</c> (a <see cref="LootTableHandle"/>'s
    /// <c>ToString()</c>). Rolled when the chest fills, so a table the mod changes is the one used; while no loaded mod has
    /// it, the fill waits.</summary>
    public string? Table { get; init; }

    /// <summary>With <see cref="Entries"/>: how many times they roll, at least 1.</summary>
    public int Rolls { get; init; } = 1;

    /// <summary>With <see cref="Entries"/>: what one roll does (every entry its own chance, or one by weight).</summary>
    public LootPick Pick { get; init; } = LootPick.Each;

    /// <summary>At most this many stacks go in per fill, picked at random from what rolled (0: all of them). What does not
    /// fit in the chest is lost.</summary>
    public int Slots { get; init; }

    /// <summary>The rarest rarity gear comes out at: each piece of gear in a fill gets a rarity drawn evenly from Common up to this
    /// one. Null: gear comes as <c>Items.Give</c> makes it (the game's lowest allowed). Stacks that are not gear are not
    /// affected (choose them in the loot).</summary>
    public ItemRarity? MaxRarity { get; init; }

    /// <summary>The level gear is given at, 1..255; 0: the item's own lowest.</summary>
    public int GearLevel { get; init; }

    /// <summary>Seconds from the moment the chest is seen empty to its next fill, nonnegative; 0: it is filled once
    /// and never again. The time counts while the server is off too.</summary>
    public int RefillSeconds { get; init; }

    /// <summary>The lock, or null for none. Needs <see cref="LootChests.LocksAvailable"/>.</summary>
    public LootChestLock? Lock { get; init; }
}

/// <summary>One stack a <see cref="LootChestPolicy"/> can give (the fields of a <see cref="LootEntry"/>, by the game's item id).
/// Since 0.2.0-dev.32.16.</summary>
public sealed record LootChestEntry
{
    /// <summary>The item (<c>Items.Lookup(name).Id</c>).</summary>
    public required ItemId Item { get; init; }

    /// <summary>How many, at least. 1..65535.</summary>
    public int CountMin { get; init; } = 1;

    /// <summary>How many, at most. Null: the same as <see cref="CountMin"/>.</summary>
    public int? CountMax { get; init; }

    /// <summary>0..1: how often this entry gives anything when it comes up.</summary>
    public double Chance { get; init; } = 1;

    /// <summary>With <see cref="LootPick.One"/>: how likely this entry is to be the one picked.</summary>
    public double Weight { get; init; } = 1;
}

/// <summary>A loot chest's lock: the item and amount a player pays to open it. Since 0.2.0-dev.32.16.</summary>
public sealed record LootChestLock
{
    /// <summary>The item the lock takes (a key, a lockpick, any item).</summary>
    public required ItemId Item { get; init; }

    /// <summary>How many it takes per unlock, 1..65535: all of them in one take, or none.</summary>
    public int Amount { get; init; } = 1;

    /// <summary>Once open, open for good; or locked again whenever the chest is refilled.</summary>
    public LootChestLockMode Mode { get; init; } = LootChestLockMode.OneShot;

    /// <summary>What a player whose press it refuses is told (without a Kiln-side length limit). Null: Kiln's line, "Locked: needs 1 x
    /// Lockpick (you have 0)". Empty: nothing (the mod tells them itself, <see cref="LootChestRefusedEvent"/>).</summary>
    public string? Hint { get; init; }
}

/// <summary>When a paid lock locks again. Since 0.2.0-dev.32.16.</summary>
public enum LootChestLockMode
{
    /// <summary>Paid once, the chest stays open.</summary>
    OneShot = 0,
    /// <summary>The chest locks again each time it is refilled: every fill is paid for once.</summary>
    Repeating = 1,
}

/// <summary>Why a loot chest call did not happen. Since 0.2.0-dev.32.16.</summary>
public enum LootChestStatus
{
    /// <summary>It happened.</summary>
    Ok = 0,
    /// <summary>The entity is not a chest here: not there, or no container (a player's or an NPC's inventory is not one).</summary>
    NotAChest = 1,
    /// <summary>The game does not save this chest by its place, so a policy could not be found again after a restart.</summary>
    NotPersistent = 2,
    /// <summary>The chest has no policy (or none that names loot, for a refill).</summary>
    NoPolicy = 3,
    /// <summary>The chest's policy has no lock.</summary>
    NoLock = 4,
    /// <summary>A player's payment or a fill is being committed right now: try again at the next step.</summary>
    Busy = 5,
}

/// <summary>The answer of a <see cref="LootChests"/> call. Since 0.2.0-dev.32.16.</summary>
public sealed record LootChestResult : IKilnResult
{
    internal LootChestResult(EntityId chest, LootChestStatus status, string? reason)
    {
        Chest = chest;
        Status = status;
        Reason = status == LootChestStatus.Ok ? null : reason ?? status.ToString();
    }

    /// <summary>The chest.</summary>
    public EntityId Chest { get; }

    /// <summary>How it went.</summary>
    public LootChestStatus Status { get; }

    /// <summary>True when it happened.</summary>
    public bool Ok => Status == LootChestStatus.Ok;

    /// <summary>Why not, in plain words; null when <see cref="Ok"/>.</summary>
    public string? Reason { get; }

    /// <summary>"loot chest …: Ok", or the reason.</summary>
    public override string ToString() => Ok ? $"loot chest {Chest}: ok" : $"loot chest {Chest}: {Status} ({Reason})";
}

/// <summary>A loot chest as Kiln keeps it: its policy and where it stands. Since 0.2.0-dev.32.16.</summary>
public sealed record LootChestInfo
{
    internal LootChestInfo()
    {
    }

    /// <summary>The chest.</summary>
    public EntityId Chest { get; internal init; }

    /// <summary>The chest's name as players see it (never null or empty).</summary>
    public string DisplayName { get; internal init; } = "";

    /// <summary>Its policy.</summary>
    public LootChestPolicy Policy { get; internal init; } = new();

    /// <summary>The id of the mod that set the policy ("" when no mod did).</summary>
    public string Owner { get; internal init; } = "";

    /// <summary>True while the policy applies: the mod that set it is loaded.</summary>
    public bool Active { get; internal init; }

    /// <summary>True while its lock is shut (a policy with a lock that is not paid, or locked again).</summary>
    public bool Locked { get; internal init; }

    /// <summary>True while a player's payment for the lock is being committed.</summary>
    public bool Unlocking { get; internal init; }

    /// <summary>The name of the lock's item as players see it; empty without a lock.</summary>
    public string LockItemDisplayName { get; internal init; } = "";

    /// <summary>The SteamID64 of the player who paid the lock last (0: nobody, or an admin's unlock).</summary>
    public ulong UnlockedBy { get; internal init; }

    /// <summary>When the lock was last opened; null when never.</summary>
    public DateTimeOffset? UnlockedAt { get; internal init; }

    /// <summary>How many times the lock was paid since the policy was set.</summary>
    public int Unlocks { get; internal init; }

    /// <summary>How many fills went in since the policy was set.</summary>
    public int Fills { get; internal init; }

    /// <summary>True while a fill is being given into the chest.</summary>
    public bool Filling { get; internal init; }

    /// <summary>When the last fill went in; null when never.</summary>
    public DateTimeOffset? LastFill { get; internal init; }

    /// <summary>When the chest was seen empty, which started its refill timer; null when it is not counting.</summary>
    public DateTimeOffset? EmptySince { get; internal init; }

    /// <summary>When the next fill is due; null when none is (not empty yet, or no refill).</summary>
    public DateTimeOffset? RefillDue { get; internal init; }
}

/// <summary>A player paid a loot chest's lock: the item was taken and the chest opens at their next press. Server side, tick
/// thread. Since 0.2.0-dev.32.16.</summary>
[ServerOnly]
public sealed class LootChestUnlockedEvent : KilnEvent
{
    internal LootChestUnlockedEvent(EntityId chest, EntityId player, ItemId item, int amount)
    {
        Chest = chest;
        Player = player;
        Item = item;
        Amount = amount;
    }

    /// <summary>The chest.</summary>
    public EntityId Chest { get; }
    /// <summary>The player who paid.</summary>
    public EntityId Player { get; }
    /// <summary>The item taken.</summary>
    public ItemId Item { get; }
    /// <summary>How many were taken.</summary>
    public int Amount { get; }

    /// <summary>For a log line.</summary>
    public override string ToString() => $"loot chest {Chest}: unlocked by {Player} ({Amount} x {Item})";
}

/// <summary>A loot chest's lock refused a player's press: they hold too few of its item, or the take found too few. Server
/// side, tick thread. Since 0.2.0-dev.32.16.</summary>
[ServerOnly]
public sealed class LootChestRefusedEvent : KilnEvent
{
    internal LootChestRefusedEvent(EntityId chest, EntityId player, ItemId item, int need, int have)
    {
        Chest = chest;
        Player = player;
        Item = item;
        Need = need;
        Have = have;
    }

    /// <summary>The chest.</summary>
    public EntityId Chest { get; }
    /// <summary>The player.</summary>
    public EntityId Player { get; }
    /// <summary>The lock's item.</summary>
    public ItemId Item { get; }
    /// <summary>How many the lock takes.</summary>
    public int Need { get; }
    /// <summary>How many the player held when Kiln looked.</summary>
    public int Have { get; }

    /// <summary>For a log line.</summary>
    public override string ToString() => $"loot chest {Chest}: refused {Player} ({Have}/{Need} x {Item})";
}

/// <summary>A loot chest's fill went in. Server side, tick thread. Since 0.2.0-dev.32.16.</summary>
[ServerOnly]
public sealed class LootChestFilledEvent : KilnEvent
{
    internal LootChestFilledEvent(EntityId chest, IReadOnlyList<LootStack> stacks, int lost, int fills)
    {
        Chest = chest;
        Stacks = stacks;
        Lost = lost;
        Fills = fills;
    }

    /// <summary>The chest.</summary>
    public EntityId Chest { get; }
    /// <summary>The stacks the fill gave (by the game's item names), as rolled.</summary>
    public IReadOnlyList<LootStack> Stacks { get; }
    /// <summary>How many items did not fit, saturated at Int32.MaxValue.</summary>
    public int Lost { get; }
    /// <summary>The chest's fills so far, this one included.</summary>
    public int Fills { get; }

    /// <summary>For a log line.</summary>
    public override string ToString() => $"loot chest {Chest}: fill {Fills}: {Stacks.Count} stack(s){(Lost > 0 ? $", {Lost} did not fit" : "")}";
}
