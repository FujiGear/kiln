// SPDX-License-Identifier: MIT
// Villager.Home and Villager.SetHome (since 0.2.0-dev.31.33, Living Legends #26): a villager's home without moving him.
// The home is ActiveNpcStateSaved.spawnPosition (float3 at +0 on 26430253; docs/re/creatures.md "Home, leash and bed"),
// saved with the world. The game's only writer is its Reset, which also teleports him (Villager.Teleport); SetHome is a
// tracked write of the field alone (kiln.world: the save and replication see it), under kiln.creatures' own declared
// name (native/services/creatures/program.cpp: write_declare), so the calling mod lists nothing in its kiln.mod.json.
using System.Numerics;
using System.Runtime.InteropServices;

namespace Kiln;

public sealed partial class Villager
{
    /// <summary>Its home: where the game takes it back to and keeps it near, and what its bed must be near (the game's
    /// <c>ActiveNpcStateSaved.spawnPosition</c>, saved with the world). Null when it is gone or has none. Tick thread.
    /// Since 0.2.0-dev.31.33.</summary>
    public WorldPosition? Home => GameVillagers.ReadHome(Entity, out var home) ? home : null;

    /// <summary>Makes <paramref name="home"/> its home and leaves it where it stands (since 0.2.0-dev.31.33, Living Legends
    /// #26; <see cref="Teleport"/> moves it there as well). The game's own rules then go by the new home: once a player is
    /// near, it walks back to the new home's surroundings in its routine, the game takes it home when it is farther than
    /// its larger radius + 1 m (51 m for the game's villagers), and the game drops a bed farther than its bed radius
    /// (50 m, or <see cref="SetRanges"/>) from the new home, on both ends and for good, within about a second (or when a
    /// running Follow, Stay or HoldAt ends: its leash layer widens the bed radius too), raising
    /// <c>SurvivorAssignmentChangedEvent</c> (not by Kiln). So a bed it should keep must lie within that. A running
    /// <see cref="Follow"/>, <see cref="Stay"/> or <see cref="HoldAt"/> goes on, measured from the new home. Saved with
    /// the world, like a home the game sets. Kiln checks that the place is in the world, not that he can stand there: the
    /// game takes him to that very place when it takes him home, so give a place on the ground, not in a wall or under
    /// the terrain. Since 0.2.0-dev.32.3, while Kiln holds him and keeps his home (<see cref="Follow"/>,
    /// <see cref="HoldAt"/>, <see cref="Stay"/>, KeepHome on), the home you set is the one kept from the next update on.</summary>
    /// <returns>The write's answer, on the tick thread after the next step: <see cref="WorldWriteResult.Ok"/> when the
    /// game took it (<see cref="WorldWriteStatus.Unchanged"/> when it was that already); a villager gone in between
    /// answers <see cref="WorldWriteStatus.NoComponent"/>.</returns>
    /// <exception cref="ArgumentException"><paramref name="home"/> is not a finite place, is outside the world (10240 m
    /// east and south, 2560 m up, with 512 m to spare), or is (0, 0, 0) (the game's "no home").</exception>
    /// <exception cref="InvalidOperationException">The entity is not a villager now, or not on the tick thread.</exception>
    /// <exception cref="KilnUnavailableException"><c>villagers.home</c> is off.</exception>
    [TickThreadOnly]
    [RequiresCapability(Villagers.HomeCapability)]
    public Task<WorldWriteResult> SetHome(WorldPosition home) => Villagers.SetHome(this, home);
}

public static partial class Villagers
{
    /// <summary>The capability of <see cref="Villager.SetHome"/>: kiln.creatures declared its tracked writes of the
    /// villagers' home (it needs <c>world.tracked_writes</c>). Since mod API 0.2.30.</summary>
    public const string HomeCapability = "villagers.home";

    /// <summary>Kiln can set a villager's home here (<see cref="HomeCapability"/>). Since mod API 0.2.30.</summary>
    public static bool CanSetHome => HomeWrites.Report();

    // The world is 10240 x 2560 x 10240 m from (0, 0, 0) (docs/re/map.md; Kiln.Rules' RulesRuntime.InWorld, the same
    // numbers): positions are 32.32 fixed point, so a value far outside wraps or saturates in the game.
    private const double WorldSize = 10240, WorldHeight = 2560, WorldMargin = 512;

    private static bool InWorld(WorldPosition p) =>
        p.X >= -WorldMargin && p.X <= WorldSize + WorldMargin && p.Z >= -WorldMargin && p.Z <= WorldSize + WorldMargin &&
        p.Y >= -WorldMargin && p.Y <= WorldHeight + WorldMargin;

    internal static Task<WorldWriteResult> SetHome(Villager v, WorldPosition home)
    {
        const string api = "Villager.SetHome";
        if (!double.IsFinite(home.X) || !double.IsFinite(home.Y) || !double.IsFinite(home.Z))
            throw new ArgumentException($"{api}: {home} is not a place", nameof(home));
        // saved with the world, and where the game teleports him once he is past his leash: a place outside the world
        // would leave him there for good (review ll-api2)
        if (!InWorld(home))
            throw new ArgumentException($"{api}: {home} is outside the world (0 to {WorldSize} m east and south, " +
                                        $"0 to {WorldHeight} m up, {WorldMargin} m to spare)", nameof(home));
        var at = new Vector3((float)home.X, (float)home.Y, (float)home.Z);
        if (at == Vector3.Zero) throw new ArgumentException($"{api}: (0, 0, 0) is the game's \"no home\"", nameof(home));
        Services.RequireTickThread(api);
        if (!HomeWrites.Report()) throw CreaturesCaps.Off(HomeCapability, HomeWrites.Why);
        if (World.ComponentSize(v.Entity, HomeWrites.Component) < HomeWrites.Size)
            throw new InvalidOperationException($"{api}: {v.Entity} is not a villager now (no {HomeWrites.Component})");
        return HomeWrites.Write(v.Entity, at);
    }
}

/// <summary>The tracked write of a villager's home under kiln.creatures' declared name.</summary>
internal static unsafe class HomeWrites
{
    internal const string Component = "ActiveNpcStateSaved", Who = CreaturesNative.Name;
    internal const int Size = 12;  // spawnPosition: float3 at +0

    internal static string Why { get; private set; } = "";

    internal static Task<WorldWriteResult> Write(EntityId entity, Vector3 at)
    {
        var t = WorldWrites.Use("Villager.SetHome", entity);
        var bytes = MemoryMarshal.AsBytes(new ReadOnlySpan<Vector3>(in at));
        return WorldWrites.Submit(t, entity, Component, 0, bytes, whole: false, change: null, who: Who);
    }

    /// <summary>Reports <c>villagers.home</c> as it is now and says whether it is on.</summary>
    internal static bool Report()
    {
        if (!Capabilities.Is(World.TrackedWritesCapability))
            return Off(CapabilityReason.ServiceMissing, $"needs {World.TrackedWritesCapability}: {Capabilities.Why(World.TrackedWritesCapability)}");
        var info = WorldWrites.Info(Component, Who);
        if (info.State is WorldWriteState.Ready or WorldWriteState.Pending)
        {
            Why = "";
            ServiceCaps.Report(Villagers.HomeCapability, CapabilityState.Available);
            return true;
        }
        return Off(CapabilityReason.ServiceMissing,
            $"kiln.creatures did not declare its writes of {Component} ({info.State}): kiln.creatures of 0.2.0-dev.31.33 or later declares them at start");
    }

    private static bool Off(CapabilityReason reason, string text)
    {
        Why = text;
        ServiceCaps.Report(Villagers.HomeCapability, CapabilityState.Unavailable, reason, text);
        return false;
    }
}
