// SPDX-License-Identifier: MIT
// The game client's own day/night clock (kiln.time v4, client_get; since 0.2.0-dev.32.12). docs/kiln/services/time.md
// "On a game client: the client's clock"; docs/re/time.md "The client's clock".
using System.Runtime.InteropServices;

namespace Kiln;

/// <summary>The game client's day/night clock as of the end of its last client step (<see cref="ClientTime.State"/>).
/// Since 0.2.0-dev.32.12.</summary>
/// <param name="Hours">Time of day, 0..24: the client clock's own time-of-day field, what the game's HUD shows.</param>
/// <param name="IsDay">Day phase (<see cref="DayStart"/> to <see cref="NightStart"/>), as of that step.</param>
/// <param name="DayStart">Start of the day phase in hours (6 by default).</param>
/// <param name="NightStart">Start of the night phase in hours (18 by default).</param>
/// <param name="DayLength">Real time the day phase lasts (the server's <c>dayTimeDuration</c>).</param>
/// <param name="NightLength">Real time the night phase lasts (the server's <c>nightTimeDuration</c>).</param>
/// <param name="TimeScale">1 normally; faster while the server's players sleep (it follows the server).</param>
/// <param name="ChangeCounter">The client copy's change counter.</param>
/// <param name="Step">The client-world step at whose end it was read.</param>
public readonly record struct ClientDayTime(
    double Hours,
    bool IsDay,
    double DayStart,
    double NightStart,
    TimeSpan DayLength,
    TimeSpan NightLength,
    float TimeScale,
    uint ChangeCounter,
    ulong Step)
{
    /// <summary>"HH:mm" of <see cref="Hours"/>.</summary>
    public string Clock
    {
        get
        {
            var minutes = (int)Math.Round(((Hours % 24 + 24) % 24) * 60) % (24 * 60);
            return $"{minutes / 60:D2}:{minutes % 60:D2}";
        }
    }

    /// <summary>A one-line description: the clock, day or night, the day and night lengths in minutes and the time
    /// scale.</summary>
    public override string ToString() =>
        $"{Clock} ({(IsDay ? "day" : "night")}, day {DayLength.TotalMinutes:F0} min, night {NightLength.TotalMinutes:F0} min, " +
        $"scale {TimeScale:F2})";
}

/// <summary>
/// The game client's own day/night clock (service <c>kiln.time</c>, capability <see cref="Capability"/>): the time of day
/// the player sees on a client that joined a server, a vanilla one too, or that hosts its own world. Since
/// 0.2.0-dev.32.12.
/// </summary>
/// <remarks>
/// <para><b>What it is.</b> The client world's <c>g38_daytime::Daytime</c>: the game's client program advances it every
/// client step from the clock the server sends, and the HUD's clock reads it. Kiln copies it at the end of each client step
/// and reads only; nothing is sent to the server. The server's clock itself is <see cref="Time"/> (server side), which can
/// also change it.</para>
/// <para><b>When.</b> There is a clock while a client world runs and its clock has a day phase: not in the main menu, not
/// before its first valid clock, not on a dedicated server (<see cref="Capability"/> is off there for good, reason wrong side).
/// <see cref="TryGetState"/> and <see cref="WhyNot"/> never throw.</para>
/// <para><b>Threads.</b> Any thread: every read answers from the copy of the client world's last step.</para>
/// </remarks>
[ClientOnly]
public static unsafe class ClientTime
{
    /// <summary>The capability row: the client's clock can be read here (pending without a client world; off on a
    /// dedicated server and with an older kiln.time). Since 0.2.0-dev.32.12.</summary>
    public const string Capability = "time.client";

    private const int Ok = 0, Unavailable = 3;
    private const uint Version = 4;

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeState
    {
        public uint Size;
        public byte IsDay, GameClient, R0, R1;
        public double Hours, DayStartHours, NightStartHours, DayLengthS, NightLengthS;
        public float TimeScale;
        public uint ChangeCounter;
        public ulong Step;
        public fixed byte Detail[96];
    }

    // kiln_time.h's KilnTimeApi up to v4's client_get; the members before it are Time's (never called from here)
    [StructLayout(LayoutKind.Sequential)]
    private struct Table
    {
        public ServiceHeader Header;
        public nint Get, SetTimeOfDay, ResetWeather, SetTimeScale, TimeScaleHold, WeatherTable, WeatherLayers, WeatherSet,
            WeatherRoom, WeatherChangeSeq, WeatherChanges, SetTimeOfDayBy, SetTimeScaleBy;
        public delegate* unmanaged[Cdecl]<NativeState*, int> ClientGet;
    }

    private static Table* _table;
    private static Table* T => _table != null ? _table : (_table = Services.Get<Table>(TimeCaps.Service, Version));

    /// <summary>The client's clock is readable now (capability <c>time.client</c>), not merely supported by this Kiln.
    /// False before its first valid step, after leaving the world, on a dedicated server, without world.lifecycle or with
    /// an older kiln.time. This is not the client's gameplay/area-loaded latch. Since 0.2.0-dev.32.12.</summary>
    [AnyThread, CapabilityGuard(Capability)]
    public static bool Available => Read(out _) == Ok;

    /// <summary>The client's clock now. Since 0.2.0-dev.32.12.</summary>
    /// <exception cref="KilnUnavailableException">There is no client clock here now (<see cref="Capability"/>; the
    /// message says why: no client world yet, a dedicated server, an older kiln.time).</exception>
    [AnyThread]
    [RequiresCapability(Capability)]
    public static ClientDayTime State
    {
        get
        {
            if (TryGetState(out var state)) return state;
            throw TimeCaps.Off(Capability, "ClientTime.State: " + WhyNot());
        }
    }

    /// <summary>Like <see cref="State"/>, without throwing: false when there is no client clock now
    /// (<see cref="WhyNot"/>). Since 0.2.0-dev.32.12.</summary>
    [AnyThread]
    public static bool TryGetState(out ClientDayTime state)
    {
        state = default;
        if (Read(out var s) != Ok) return false;
        state = Convert(in s);
        return true;
    }

    /// <summary>Why there is no client clock now; null when there is one. Since 0.2.0-dev.32.12.</summary>
    [AnyThread]
    public static string? WhyNot()
    {
        if (T == null)
            return Services.Get<ServiceHeader>(TimeCaps.Service, 1) == null
                ? "kiln.time is not loaded"
                : "kiln.time has no client clock (an older Kiln)";
        if (T->ClientGet == null) return "kiln.time has no client clock (an older Kiln)";
        var rc = Read(out var s);
        if (rc == Ok) return null;
        var detail = Text(s);
        return detail.Length > 0 ? detail : $"kiln.time answered {rc}";
    }

    // the capability row (TimeCaps.Report: at Kiln.Time's start, then every 25 service steps)
    internal static void Report()
    {
        if (T == null || T->ClientGet == null)
        {
            var missing = Services.Get<ServiceHeader>(TimeCaps.Service, 1) == null;
            ServiceCaps.Static(Capability, false, missing ? CapabilityReason.ServiceMissing : CapabilityReason.ServiceOlder,
                missing ? "kiln.time is not loaded" : "kiln.time has no client clock (an older Kiln)", TimeCaps.Service);
            return;
        }
        var rc = Read(out var s);
        if (rc != Ok && s.GameClient == 0)
        {
            ServiceCaps.Report(Capability, CapabilityState.Unavailable, CapabilityReason.WrongSide,
                "a dedicated server has no client world: the server's clock is Time.State");
            return;
        }
        ServiceCaps.Session(Capability, rc == Ok, rc == Ok ? "" : Text(s) is { Length: > 0 } t ? t : "no client clock yet",
            TimeCaps.Service, "time.read", "world.lifecycle");
    }

    private static int Read(out NativeState s)
    {
        s = default;
        var t = T;
        if (t == null || t->ClientGet == null) return Unavailable;
        s.Size = (uint)sizeof(NativeState);
        fixed (NativeState* p = &s) return t->ClientGet(p);
    }

    private static string Text(NativeState s)
    {
        var n = 0;
        while (n < 96 && s.Detail[n] != 0) n++;
        return System.Text.Encoding.UTF8.GetString(s.Detail, n);
    }

    private static ClientDayTime Convert(in NativeState s) => new(
        s.Hours, s.IsDay != 0, s.DayStartHours, s.NightStartHours, TimeSpan.FromSeconds(s.DayLengthS),
        TimeSpan.FromSeconds(s.NightLengthS), s.TimeScale, s.ChangeCounter, s.Step);
}
