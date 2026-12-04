// SPDX-License-Identifier: MIT
// Kiln.Gameplay's side of the held client actions (since 0.2.0-dev.32.18; kiln_gameplay_protect.h "Held client
// actions"). kiln.gameplay.protect judges item moves, sorts, area deposit switches, storage upgrades, Flame Altar actions
// and discards (ContainerTransferEvent, ContainerActionEvent, AltarActionEvent, ItemTossEvent, the objects and zones that
// deny Transfer or Altar). For each client action it can judge from a held copy (held_input) this registers one named
// filter (ClientActionFilters): the filter is on while held_input says something judges its action now, so Kiln.Players
// holds that action alone (its own selective lease) and hands each held one back in the next Pre, after the generic
// PlayerClientActionEvent; held_decide runs the checks kiln.gameplay runs in Pre on it and returns the verdict, which
// Kiln.Players answers to kiln.playerstate. Nothing judges an action: nothing is held, the game runs it as before.
namespace Kiln;

/// <summary>Kiln.Gameplay's named filters of the held client actions (started by <see cref="GameplayStartup"/>).</summary>
internal static unsafe class ProtectHolds
{
    private static readonly object Gate = new();
    private static Filter[] _filters = [];
    private static (string Action, string Reason)[] _unreadable = [];
    private static bool _started;
    private static string? _fault;  // the first held action held_decide could not judge (logged once; the row's text)
    private static IDisposable? _tick;

    /// <summary>One client action kiln.gameplay.protect judges from a held copy.</summary>
    internal sealed class Filter(uint index, string action) : ClientActionFilters.IFilter
    {
        /// <summary>held_input / held_decide's index.</summary>
        public uint Index { get; } = index;

        public string Action { get; } = action;

        public bool On => Selective() && Wanted(Index);

        public bool Decide(uint entity, uint version, byte[] payload, bool canceled) => ProtectHolds.Decide(this, entity, version, payload, canceled);
    }

    /// <summary>The filters registered (tests, status).</summary>
    internal static IReadOnlyList<Filter> Filters => Volatile.Read(ref _filters);

    /// <summary>Reads kiln.gameplay.protect's held inputs once and registers a filter for each READY one; reports
    /// <see cref="Gameplay.Caps.HeldInputs"/> now and at every service tick after.</summary>
    public static void Start()
    {
        lock (Gate)
        {
            if (_started) return;
            _started = true;
            var t = ProtectNative.T;
            var filters = new List<Filter>();
            var unreadable = new List<(string, string)>();
            if (t != null && ProtectNative.Has(t, &t->HeldInputInfo) && t->HeldInputInfo != null && ProtectNative.Has(t, &t->HeldDecide) && t->HeldDecide != null)
            {
                for (uint i = 0; ; i++)
                {
                    var info = new ProtectNative.HeldInput { Size = (uint)sizeof(ProtectNative.HeldInput) };
                    if (t->HeldInputInfo(i, &info) != ProtectNative.Ok) break;
                    var action = ProtectNative.Text(info.Action, 48);
                    if (info.State == ProtectNative.HeldReady && action.Length > 0) filters.Add(new Filter(i, action));
                    else if (info.State == ProtectNative.HeldUnreadable) unreadable.Add((action, ProtectNative.Text(info.Reason, 128)));
                }
            }
            Volatile.Write(ref _filters, filters.ToArray());
            _unreadable = unreadable.ToArray();
            foreach (var f in filters) ClientActionFilters.Add(f);
            _tick ??= ServiceTick.Add("kiln.gameplay held inputs", static (in TickInfo _) => Report());
        }
        Report();
    }

    // Kiln.Players is up and can hold one client action alone on this build (client_action_interest).
    private static bool Selective() => ClientActionDecisions.Intake is { } intake && intake.WhyNotSelective() is null;

    // Something judges input `index` now (held_input's `wanted`: tick thread).
    private static bool Wanted(uint index)
    {
        var t = ProtectNative.T;
        if (t == null || !ProtectNative.Has(t, &t->HeldInputInfo) || t->HeldInputInfo == null) return false;
        var info = new ProtectNative.HeldInput { Size = (uint)sizeof(ProtectNative.HeldInput) };
        return t->HeldInputInfo(index, &info) == ProtectNative.Ok && info.Wanted != 0;
    }

    /// <summary>One held action of a filter's name, in Pre: the verdict, true for cancel.</summary>
    internal static bool Decide(Filter f, uint entity, uint version, byte[] payload, bool canceled)
    {
        if (canceled) return true;  // the generic event canceled it: the game never runs it, nothing to judge
        var t = ProtectNative.T;
        if (t == null || !ProtectNative.Has(t, &t->HeldDecide) || t->HeldDecide == null) return false;
        uint cancel = 0;
        int rc;
        fixed (byte* p = payload)
            rc = t->HeldDecide(entity, f.Index, version, p, (uint)payload.Length, &cancel);
        if (rc == ProtectNative.Ok) return cancel != 0;
        if (_fault is null)
        {
            _fault = $"a held {f.Action} could not be judged (kiln error {rc}); such actions run as the game sends them";
            Backend.Current.Log(0, LogLevel.Warn, $"Kiln.Gameplay: {_fault}");
        }
        return false;
    }

    /// <summary>Why the held client actions are not all judged here, or null when they are (the row's text).</summary>
    internal static (CapabilityReason Reason, string Text)? WhyNot()
    {
        var t = ProtectNative.T;
        if (t == null) return (CapabilityReason.ServiceMissing, "kiln.gameplay.protect is not loaded");
        if (!ProtectNative.Has(t, &t->HeldDecide) || t->HeldDecide == null)
            return (CapabilityReason.ServiceOlder, "kiln.gameplay.protect has no held_decide (a kiln-gameplay.dll older than 0.2.0-dev.32.18)");
        if (_unreadable.Length > 0)
            return (CapabilityReason.Faulted, string.Join("; ", _unreadable.Select(u => $"{u.Action}: {u.Reason}")));
        if (_fault is { } fault) return (CapabilityReason.Faulted, fault);
        var intake = ClientActionDecisions.Intake;
        if (intake is null) return (CapabilityReason.ServiceMissing, "Kiln.Players is not running: it holds the client actions");
        foreach (var f in Filters)
            if (intake.WhyNotHeld(f.Action) is { } why) return (CapabilityReason.ServiceOlder, why);
        return null;
    }

    // The row, at the start and at every service tick (ServiceCaps.Report writes only a change).
    private static void Report()
    {
        try
        {
            if (WhyNot() is { } off) ServiceCaps.Report(Gameplay.Caps.HeldInputs, CapabilityState.Unavailable, off.Reason, off.Text);
            else ServiceCaps.Report(Gameplay.Caps.HeldInputs, CapabilityState.Available);
        }
        catch (Exception e)
        {
            Backend.Current.Log(0, LogLevel.Warn, $"Kiln.Gameplay: {Gameplay.Caps.HeldInputs} was not reported: {e.Message}");
        }
    }

    /// <summary>Test hook.</summary>
    internal static void ResetForTests()
    {
        lock (Gate)
        {
            _started = false;
            _fault = null;
            _filters = [];
            _unreadable = [];
            _tick?.Dispose();
            _tick = null;
        }
    }
}
