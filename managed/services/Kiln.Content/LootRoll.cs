// SPDX-License-Identifier: MIT
using System.Collections.Concurrent;
using System.Diagnostics;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;

namespace Kiln;

/// <summary>The generation path reported by a loot callback. Since 0.2.0-dev.32.2.</summary>
public enum LootRollKind : uint
{
    /// <summary>New random loot for an opened container/body, not a repeated opening, destruction or pickup spawner.</summary>
    Container = 1,
}

/// <summary>A copied final random-loot context, after the randomLoot registry's table modifiers. Only the four level
/// floats are writable. The item's own level range clamps the resulting item later. Since 0.2.0-dev.32.2.</summary>
public struct LootRoll
{
    private float _baseLevel, _levelOffset, _rangeMin, _rangeMax;

    internal LootRoll(EntityId source, EntityId opener, uint sceneNode, LootRollKind kind,
        float baseLevel, float levelOffset, float rangeMin, float rangeMax)
    {
        Source = source;
        Opener = opener;
        SceneNode = sceneNode;
        Kind = kind;
        _baseLevel = baseLevel;
        _levelOffset = levelOffset;
        _rangeMin = rangeMin;
        _rangeMax = rangeMax;
    }

    /// <summary>The actual rolling container/body; not necessarily the original dead enemy.</summary>
    public EntityId Source { get; }
    /// <summary>The actual guest: <see cref="EntityId.None"/> when unknown, or possibly a villager. Check Players before
    /// treating it as a player; capture any player-level scalar on the tick, not through tick-thread APIs here.</summary>
    public EntityId Opener { get; }
    /// <summary>The incoming scene-node id, not a randomLoot registry world-table id. Several tables may contribute.</summary>
    public uint SceneNode { get; }
    /// <summary>The generation path, currently <see cref="LootRollKind.Container"/>.</summary>
    public LootRollKind Kind { get; }

    /// <summary>Base level after table composition. Finite values only; not a floor by itself.</summary>
    /// <exception cref="ArgumentOutOfRangeException">The value is NaN or infinity.</exception>
    public float BaseLevel { get => _baseLevel; set => _baseLevel = Finite(value, nameof(value)); }
    /// <summary>Offset added to base. Finite negative values are allowed.</summary>
    /// <exception cref="ArgumentOutOfRangeException">The value is NaN or infinity.</exception>
    public float LevelOffset { get => _levelOffset; set => _levelOffset = Finite(value, nameof(value)); }
    /// <summary>One endpoint of the random offset range. Finite negative values and reversed ranges are allowed.</summary>
    /// <exception cref="ArgumentOutOfRangeException">The value is NaN or infinity.</exception>
    public float RangeMin { get => _rangeMin; set => _rangeMin = Finite(value, nameof(value)); }
    /// <summary>The other endpoint of the random offset range. Finite negative values and reversed ranges are allowed.</summary>
    /// <exception cref="ArgumentOutOfRangeException">The value is NaN or infinity.</exception>
    public float RangeMax { get => _rangeMax; set => _rangeMax = Finite(value, nameof(value)); }

    /// <summary>Sets base to <paramref name="level"/> and offset/range to zero, before the item's later clamp.</summary>
    /// <exception cref="ArgumentOutOfRangeException">The level is NaN or infinity; no values are changed.</exception>
    public void SetExactLevel(float level)
    {
        _baseLevel = Finite(level, nameof(level));
        _levelOffset = _rangeMin = _rangeMax = 0;
    }

    /// <summary>Raises base so base + offset + min(range endpoints) is at least <paramref name="level"/>. Does nothing
    /// when already satisfied; leaves offset/range alone. The required base rounds upward if needed. This is before
    /// item-definition clamping, not a promise to bypass the item's own level range.</summary>
    /// <exception cref="ArgumentOutOfRangeException">The level is non-finite or the required base cannot be represented
    /// by a finite float. No values are changed.</exception>
    public void SetFloor(float level)
    {
        Finite(level, nameof(level));
        // Add largest magnitudes first so cancellation cannot discard the smaller floor. Keep the round-off
        // residual too: even a subnormal negative offset can require the next float above an exact boundary.
        double a = level, b = -(double)_levelOffset, c = -(double)Math.Min(_rangeMin, _rangeMax);
        if (Math.Abs(a) < Math.Abs(b)) (a, b) = (b, a);
        if (Math.Abs(a) < Math.Abs(c)) (a, c) = (c, a);
        if (Math.Abs(b) < Math.Abs(c)) (b, c) = (c, b);
        var (sum, error) = Add(a, b);
        var (required, tail) = Add(sum, c);
        error += tail;
        if (required < _baseLevel || required == _baseLevel && error <= 0) return;
        var candidate = (float)required;
        if (candidate < required || candidate == required && error > 0) candidate = MathF.BitIncrement(candidate);
        _baseLevel = Finite(candidate, nameof(level));

        static (double Sum, double Error) Add(double x, double y)
        {
            var sum = x + y;
            var recovered = sum - x;
            return (sum, (x - (sum - recovered)) + (y - recovered));
        }
    }

    private static float Finite(float value, string name) => float.IsFinite(value)
        ? value : throw new ArgumentOutOfRangeException(name, value, "Loot level inputs must be finite");
}

/// <summary>A synchronous server-world game-job-thread callback. Be fast and deterministic: no blocking, awaiting,
/// tick-thread APIs or retained call state. Since 0.2.0-dev.32.2.</summary>
public delegate void LootRollHandler(ref LootRoll roll);

public static unsafe partial class Content
{
    /// <summary>Changes a NEW random-loot context for an opened container/body, in the server world (including a
    /// host's server world) only. Not reopening, destruction or pickup-spawner loot. Runs synchronously on a game JOB
    /// thread after randomLoot registry composition and before level consumption; the item's own level range still
    /// clamps the result later. The opener may be None or a villager: check Players before treating it as a player,
    /// and use captured scalar/snapshot state rather than tick-thread APIs in the handler. Handlers must be fast and
    /// deterministic: no blocking, awaiting or retained call state. Values compose in registration order; exceptions
    /// preserve the previous values and are logged once per mod. Dispose to close admission and unlisten; unload does
    /// so automatically, deferring OnUnload while a handler is in flight. Since 0.2.0-dev.32.2.</summary>
    /// <exception cref="NotSupportedException">kiln.loot is missing or its hook is not installed; the message says why.</exception>
    /// <exception cref="ArgumentNullException"><paramref name="handler"/> is null.</exception>
    [AnyThread, ServerOnly]
    [RequiresCapability(ContentCaps.LootRoll)]
    public static IDisposable OnRoll(LootRollHandler handler)
    {
        ArgumentNullException.ThrowIfNull(handler);
        return LootDispatch.Add(handler);
    }
}

internal static unsafe class LootNative
{
    [StructLayout(LayoutKind.Sequential)]
    internal struct Roll
    {
        public uint Size, Source, Opener, SceneNode, Kind;
        public float BaseLevel, LevelOffset, RangeMin, RangeMax;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct Status
    {
        public uint Size;
        public byte Available, Installed;
        public ushort Reserved;
        public uint Listeners;
        public ulong Calls, Changed, Refused, Faults;
        public fixed byte Reason[128];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct Table
    {
        public ServiceHeader Header;
        public delegate* unmanaged[Cdecl]<ulong, delegate* unmanaged[Cdecl]<Roll*, void*, void>, void*, ulong*, int> Listen;
        public delegate* unmanaged[Cdecl]<ulong, int> Unlisten;
        public delegate* unmanaged[Cdecl]<Status*, int> GetStatus;
    }

    internal static (bool Installed, CapabilityReason Cause, string Reason) Availability(out Table* table)
    {
        table = Services.Get<Table>("kiln.loot", 1);
        if (table == null) return (false, CapabilityReason.ServiceMissing, "kiln.loot is not loaded or its table is older than v1");
        if (table->Header.Version < 1 || table->Listen == null || table->Unlisten == null || table->GetStatus == null)
            return (false, CapabilityReason.ServiceOlder, "kiln.loot v1 table is incomplete (update Kiln)");
        Status status = default;
        status.Size = (uint)sizeof(Status);
        if (table->GetStatus(&status) != 0) return (false, CapabilityReason.Faulted, "kiln.loot status could not be read");
        var length = 0;
        while (length < 128 && status.Reason[length] != 0) length++;
        var reason = Encoding.UTF8.GetString(status.Reason, length);
        return status.Installed != 0
            ? (true, CapabilityReason.None, "")
            : (false, CapabilityReason.SymbolMissing, reason.Length > 0 ? reason : "kiln.loot context-built hook is not installed");
    }

    internal static void ReportCapability()
    {
        var status = Availability(out _);
        ServiceCaps.Report(ContentCaps.LootRoll, status.Installed ? CapabilityState.Available : CapabilityState.Unavailable,
            status.Cause, status.Reason);
    }
}

// Static default-load-context thunk + numeric ids, like Kiln.Abilities' attachments: no native GCHandle points into a mod.
internal static unsafe class LootDispatch
{
    private sealed class ModState
    {
        public int Closed, Inflight, Warned;
        public bool Watched;
    }
    private sealed class Entry : IDisposable
    {
        public required long Id;
        public required LootRollHandler Handler;
        public required ModContext? Mod;
        public required ModState State;
        public required LootNative.Table* Table;
        public ulong Native;
        public int Active = 1;
        public void Dispose() => Remove(this);
    }

    private static readonly object Gate = new();
    private static readonly ConcurrentDictionary<long, Entry> Entries = new();
    private static readonly ConditionalWeakTable<ModContext, ModState> States = new();
    private static readonly ModState NoMod = new();
    private static long _ids;
    [ThreadStatic] private static int _inside;

    internal static IDisposable Add(LootRollHandler handler)
    {
        var status = LootNative.Availability(out var table);
        LootNative.ReportCapability();
        if (!status.Installed) throw new NotSupportedException($"Content.OnRoll: {status.Reason}");
        var mod = ModContext.CurrentMod ?? ModContext.OwnerOf(handler);
        var state = mod is null ? NoMod : States.GetValue(mod, _ => new ModState());
        lock (Gate)
        {
            if (mod is not null && !state.Watched)
            {
                state.Watched = true;
                mod.UnloadStarting += () => Close(state);
                mod.Retiring += () => Retire(mod, state);
            }
            // Watch before checking admission: BeginUnload may otherwise finish its snapshot before we subscribe.
            // If it raced the subscriptions, reject here before publishing any callback into the mod.
            if (mod is { Alive: false } or { Unloading: true } || Volatile.Read(ref state.Closed) != 0)
                throw new InvalidOperationException("Content.OnRoll: the calling mod is unloading");
            var entry = new Entry { Id = Interlocked.Increment(ref _ids), Handler = handler, Mod = mod, State = state, Table = table };
            Entries[entry.Id] = entry;
            ulong handle = 0;
            var rc = table->Listen(mod?.Owner ?? 0, &Dispatch, (void*)entry.Id, &handle);
            entry.Native = handle;
            if (rc != 0 || handle == 0 || Volatile.Read(ref state.Closed) != 0)
            {
                Remove(entry);
                if (rc == 3)
                {
                    var reason = LootNative.Availability(out _).Reason;
                    throw new NotSupportedException($"Content.OnRoll: {(reason.Length > 0 ? reason : "kiln.loot refused the listener as unavailable")}");
                }
                throw new InvalidOperationException($"Content.OnRoll: kiln.loot refused the listener ({rc}), or its mod is unloading");
            }
            return entry;
        }
    }

    private static void Remove(Entry entry)
    {
        lock (Gate)
        {
            if (Interlocked.Exchange(ref entry.Active, 0) == 0) return;
            Entries.TryRemove(entry.Id, out _);
            if (entry.Native != 0) entry.Table->Unlisten(entry.Native);
            entry.Native = 0;
        }
    }

    private static string? Close(ModState state)
    {
        Interlocked.Exchange(ref state.Closed, 1);
        // Match native wraps' bounded admission wait; never wait on our own handler. The host defers OnUnload while busy.
        var timer = Stopwatch.StartNew();
        while (_inside == 0 && Volatile.Read(ref state.Inflight) != 0 && timer.ElapsedMilliseconds < 2) Thread.Yield();
        var inside = Volatile.Read(ref state.Inflight);
        return inside == 0 ? null : $"{inside} call(s) still inside kiln.loot handlers";
    }

    private static void Retire(ModContext mod, ModState state)
    {
        Interlocked.Exchange(ref state.Closed, 1);
        lock (Gate)
            foreach (var entry in Entries.Values)
                if (ReferenceEquals(entry.Mod, mod)) Remove(entry);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void Dispatch(LootNative.Roll* native, void* user)
    {
        var outer = ModContext.CurrentMod;
        try
        {
            if (native == null || native->Size < sizeof(LootNative.Roll) || native->Kind != (uint)LootRollKind.Container ||
                !Entries.TryGetValue((long)user, out var entry)) return;
            Interlocked.Increment(ref entry.State.Inflight);
            try
            {
                if (Volatile.Read(ref entry.Active) == 0 || Volatile.Read(ref entry.State.Closed) != 0 || entry.Mod is { Alive: false }) return;
                ModContext.CurrentMod = entry.Mod;
                _inside++;
                try
                {
                    var roll = new LootRoll(new EntityId(native->Source), new EntityId(native->Opener),
                        native->SceneNode, (LootRollKind)native->Kind, native->BaseLevel, native->LevelOffset,
                        native->RangeMin, native->RangeMax);
                    entry.Handler(ref roll);
                    // Commit only after success; never copy the record's identity fields back to native.
                    native->BaseLevel = roll.BaseLevel;
                    native->LevelOffset = roll.LevelOffset;
                    native->RangeMin = roll.RangeMin;
                    native->RangeMax = roll.RangeMax;
                }
                catch (Exception error)
                {
                    if (Interlocked.Exchange(ref entry.State.Warned, 1) == 0)
                        Backend.Current.Log(entry.Mod?.Owner ?? 0, LogLevel.Error,
                            $"content: loot roll handler threw: {error.GetType().Name}: {error.Message}");
                }
                finally { _inside--; }
            }
            finally { Interlocked.Decrement(ref entry.State.Inflight); }
        }
        catch { /* no managed exception may cross the unmanaged callback boundary */ }
        finally { ModContext.CurrentMod = outer; }
    }
}
