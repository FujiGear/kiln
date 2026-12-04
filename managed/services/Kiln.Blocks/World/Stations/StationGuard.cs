// SPDX-License-Identifier: MIT
// A production station's buttons through Kiln's protection (since 0.2.0-dev.32.17; Jace's #14d follow-up, OWNER GO
// 12-03). The game's server checks none of select / resume, use-all, stop and water, and only the user group's access
// to inventories (inside a base) for fill from chests (docs/re/stations.md). A client's playerCraftingAction runs in the
// sim step it arrives in, before any Pre (docs/re/player-state.md, "How a client's input gets there"), so it can be
// refused only while Kiln.Players holds it: this guard asks Kiln.Players to hold that one action (a named filter,
// ClientActionFilters) while a StationPlayerActionEvent handler listens or a zone or protected object denies
// GameplayActions.Station, and decides it in the next Pre: a protected object first, then the zones at the station
// (kiln.gameplay.protect host_denies), then the event's handlers. Nothing denies Station and nobody listens: nothing is
// held, the game runs every button as before.
namespace Kiln;

/// <summary>Started at the first service tick (an entry ("Kiln.Blocks", "Kiln.StationGuardStartup") in
/// ServiceTick.AutoStart), so that a zone or a protected object denying <see cref="GameplayActions.Station"/> is honoured
/// also when no mod listens to the station events.</summary>
internal static class StationGuardStartup
{
    static StationGuardStartup() => StationGuard.Start();
}

internal static class StationGuard
{
    private static readonly object Gate = new();
    private static IDisposable? _tick;
    private static EventSubscription? _generic;
    private static volatile bool _on;

    /// <summary>The filter Kiln.Players asks for each held <c>playerCraftingAction</c>.</summary>
    internal static readonly Filter Instance = new();

    internal sealed class Filter : ClientActionFilters.IFilter
    {
        public string Action => StationsCore.CraftingActionName;
        public bool On
        {
            get
            {
                // The intake's pump may precede this guard's service tick (Add starts it). Read the current
                // subscription/protection here, not last Pre's: the very first protected step must already hold.
                Update(Events.HasSubscribers<StationPlayerActionEvent>(), Protecting(), Selective());
                return _on;
            }
        }
        public bool Decide(uint entity, uint version, byte[] payload, bool canceled) => StationGuard.Decide(new EntityId(entity), payload, canceled);
    }

    /// <summary>True while the named filter wants the action held (tests, status).</summary>
    internal static bool On => _on;

    /// <summary>True while the generic event is followed instead (Kiln.Players cannot hold the action alone here).</summary>
    internal static bool FollowsGeneric => _generic is not null;

    public static void Start()
    {
        lock (Gate)
        {
            ClientActionFilters.Add(Instance);  // once: a second Add of the same filter adds nothing
            _tick ??= ServiceTick.Add("kiln.stations.guard", Tick);
        }
    }

    private static void Tick(in TickInfo tick) => Update(Events.HasSubscribers<StationPlayerActionEvent>(), Protecting(), Selective());

    /// <summary>One Pre's choice: hold the action alone (the filter), follow the generic event (no selective hold
    /// here), or nothing.</summary>
    internal static void Update(bool listened, bool protecting, bool selective)
    {
        var want = listened || protecting;
        _on = want && selective;
        StationsCore.Follow(ref _generic, want && !selective, () => Events.On<PlayerClientActionEvent>(StationsCore.OnClientAction));
    }

    // Something denies Station now (zones or protected objects; kiln.gameplay.protect denies_any).
    private static bool Protecting()
    {
        if (ProtectionInterestOverride is { } f) return f();
        try { return Gameplay.ProtectionDenies(GameplayActions.Station) != GameplayActions.None; }
        catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException) { return false; }
    }

    // Kiln.Players is up and can hold one client action alone on this build (client_action_interest).
    private static bool Selective() => ClientActionDecisions.Intake is { } intake && intake.WhyNotSelective() is null;

    /// <summary>A held <c>playerCraftingAction</c>, in Pre: returns the verdict, true for cancel.</summary>
    internal static bool Decide(EntityId player, byte[] payload, bool canceled)
    {
        if (canceled) return true;  // the generic event canceled it: the game never runs it, nothing to ask
        var ev = StationsCore.Decode(player, payload, true);
        if (ev is null) return false;
        Protect(ev);
        if (Events.HasSubscribers<StationPlayerActionEvent>()) Events.Post(ev);
        if (!ev.Canceled) StationsCore.Press(ev.Station, ev.Player, ev.Action);
        return ev.Canceled;
    }

    /// <summary>Kiln's protection of one button: a protected object of the station (or the entity it is part of), then the
    /// zones at the station, that deny <see cref="GameplayActions.Station"/> to the player. The event is canceled with the
    /// refusal's id. A bench craft (<see cref="StationPlayerAction.Craft"/>) is left to <c>CraftEvent</c>.</summary>
    internal static void Protect(StationPlayerActionEvent ev)
    {
        if (ev.Action == StationPlayerAction.Craft || ev.Station.IsNone) return;
        if (!Denied(ev.Player, ev.Station, out var obj, out var zone)) return;
        ev.DeniedByObject = obj;
        ev.DeniedByZone = zone;
        ev.Canceled = true;
    }

    /// <summary>The current protection interest (a test seam: null = kiln.gameplay.protect).</summary>
    internal static Func<bool>? ProtectionInterestOverride;

    /// <summary>The refusal test (a test seam: null = kiln.gameplay.protect).</summary>
    internal static DeniedFn? DeniedOverride;

    internal delegate bool DeniedFn(EntityId player, EntityId station, out uint objectId, out uint zoneId);

    private static bool Denied(EntityId player, EntityId station, out uint obj, out uint zone)
    {
        if (DeniedOverride is { } f) return f(player, station, out obj, out zone);
        try { return Gameplay.HostDenied(player, station, GameplayActions.Station, out obj, out zone); }
        catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException)
        {
            obj = zone = 0;
            return false;
        }
    }

    /// <summary>Test hook.</summary>
    internal static void ResetForTests()
    {
        _on = false;
        _generic?.Dispose();
        _generic = null;
        ProtectionInterestOverride = null;
        DeniedOverride = null;
    }
}
