// SPDX-License-Identifier: MIT
using System.Diagnostics;
using System.Text;

namespace Kiln;

/// <summary>
/// The managed host's Pre, timed per handler (0.2.0-dev.32.17; player report Dw7ar2f5D: a 2.3 s Pre of the whole
/// "host" that tick-stats.jsonl could not attribute): each Kiln service tick handler and queued event
/// (<see cref="ServiceTick"/>), each part of Kiln.Host's own step and each mod's Pre. A call longer than
/// <see cref="WarnMs"/> logs "&lt;name&gt; took N ms in Pre" once per name per session (<see cref="NewSession"/>); the
/// step's longest call of at least <see cref="NoteMs"/> (<see cref="Worst"/>) is what Kiln.Host hands the core for
/// tick-stats.jsonl's worst step (<c>worst.hostSlow</c>).
/// </summary>
/// <remarks>The thread that drives the mods (Kiln.Host drives one world at a time, under its drive lock). A timed call
/// uses <see cref="Stopwatch.GetTimestamp"/> and compares and allocates nothing: a handler's name is made once,
/// its UTF-8 copy alongside it, a log line only when it warns.</remarks>
internal static class PreTiming
{
    /// <summary>One timed handler: its name, made once, and the session it last warned in.</summary>
    internal sealed class Label(string name)
    {
        public readonly string Name = name;
        internal int WarnedIn = -1;
        /// <summary>The name as UTF-8, prepared with the label, never on its first slow note.</summary>
        public byte[] Utf8 { get; } = Encoding.UTF8.GetBytes(name);
    }

    /// <summary>A call longer than this logs once per handler per session.</summary>
    public const double WarnMs = 250;

    /// <summary>The shortest call that counts as the step's worst for tick-stats (its "over50" mark).</summary>
    public const double NoteMs = 50;

    internal static long WarnTicks = TicksOf(WarnMs), NoteTicks = TicksOf(NoteMs);

    /// <summary>Tests: a clock in Stopwatch ticks in place of <see cref="Stopwatch.GetTimestamp"/>.</summary>
    internal static Func<long>? Clock;

    /// <summary>Where a warning goes (Kiln's log; tests record it).</summary>
    internal static Action<string> Warn = DefaultWarn;

    private static int _session;
    private static Label? _worst;
    private static long _worstTicks;

    /// <summary>Now, in Stopwatch ticks.</summary>
    public static long Now() => Clock is null ? Stopwatch.GetTimestamp() : Clock();

    /// <summary>Accounts the call that began at <paramref name="start"/> to <paramref name="label"/> and returns now (the
    /// next call's start).</summary>
    public static long Lap(Label label, long start)
    {
        var now = Now();
        Account(label, now - start);
        return Now(); // warning output can block: never charge its time to the next handler
    }

    /// <summary>One call of <paramref name="label"/> that took <paramref name="ticks"/> Stopwatch ticks.</summary>
    public static void Account(Label label, long ticks)
    {
        if (ticks < NoteTicks) return;
        if (ticks > _worstTicks)
        {
            _worstTicks = ticks;
            _worst = label;
        }
        if (ticks <= WarnTicks || label.WarnedIn == _session) return;
        label.WarnedIn = _session;
        try
        {
            Warn($"{label.Name} took {MsOf(ticks):F0} ms in Pre");
        }
        catch
        {
            // a log that cannot be written never stops the step
        }
    }

    /// <summary>A step of the mods begins: the last step's worst is forgotten.</summary>
    public static void BeginStep()
    {
        _worst = null;
        _worstTicks = 0;
    }

    /// <summary>This step's longest call of at least <see cref="NoteMs"/>, null when none; <paramref name="ms"/> its time.</summary>
    public static Label? Worst(out double ms)
    {
        ms = MsOf(_worstTicks);
        return _worst;
    }

    /// <summary>A new session (a hosted world started): each handler may warn once more.</summary>
    public static void NewSession() => _session++;

    internal static long TicksOf(double ms) => (long)(ms * Stopwatch.Frequency / 1000.0);

    internal static double MsOf(long ticks) => ticks * 1000.0 / Stopwatch.Frequency;

    /// <summary>Test hook.</summary>
    internal static void ResetForTests()
    {
        WarnTicks = TicksOf(WarnMs);
        NoteTicks = TicksOf(NoteMs);
        Clock = null;
        Warn = DefaultWarn;
        _session++;
        BeginStep();
    }

    private static void DefaultWarn(string text) => Backend.Current.Log(0, LogLevel.Warn, text);
}
