// SPDX-License-Identifier: MIT
// A game hosting its world: when the hosted server world stops stepping and when it steps again, one kiln.log line each.
// The pause menu of a world hosted offline stops the world, and with it everything Kiln runs on its tick (the service
// tick, the mods' Pre and Post, the requests Kiln's menus queue for it: Creative, talents, mod configs). Without a line a
// report of "the menu did nothing" could not tell a stopped world from a refused request (Ugano27, 0.2.0-dev.32.16).
// The server world's thread reports each step (Entry.Drive); the game's UI frame, which still runs while the world is
// stopped, notices the stop (Entry.UiTick).
namespace Kiln.Host;

internal sealed class HostedPause
{
    /// <summary>How long without a step before the hosted world counts as paused. Longer than any hitch of a running
    /// world's step (an autosave, a load), so that a line means the world was stopped.</summary>
    public const long PausedMs = 1000;

    private long _lastStepAt;   // Environment.TickCount64 of the last step (0: no step since the world started)
    private ulong _lastStep;
    private int _paused;        // 1 from the paused line to the resumed one

    /// <summary>The hosted server world stepped (its thread, every step).</summary>
    public void Stepped(ulong step, long now, Action<string> log)
    {
        var last = Volatile.Read(ref _lastStepAt);
        Volatile.Write(ref _lastStep, step);
        Volatile.Write(ref _lastStepAt, now);
        if (Interlocked.Exchange(ref _paused, 0) == 1)
            log(string.Create(System.Globalization.CultureInfo.InvariantCulture,
                $"lifecycle: hosted world resumed at step {step} after {(now - last) / 1000.0:0.0} s"));
    }

    /// <summary>The game's UI frame while a hosted server world exists (the UI thread): writes the paused line once when
    /// the world has not stepped for <see cref="PausedMs"/>.</summary>
    public void Frame(long now, Action<string> log)
    {
        var last = Volatile.Read(ref _lastStepAt);
        if (last == 0 || now - last < PausedMs || Volatile.Read(ref _paused) == 1) return;
        if (Interlocked.CompareExchange(ref _paused, 1, 0) != 0) return;
        // a step that came in between: not a pause (its own Stepped saw no paused flag yet, so take it back quietly)
        if (Volatile.Read(ref _lastStepAt) != last)
        {
            Interlocked.CompareExchange(ref _paused, 0, 1);
            return;
        }
        log(string.Create(System.Globalization.CultureInfo.InvariantCulture,
            $"lifecycle: hosted world paused at step {Volatile.Read(ref _lastStep)} (no step for {now - last} ms; the pause menu of a world hosted offline stops it)"));
    }

    /// <summary>A hosted world starts, or none exists: the next world's first step is no resume.</summary>
    public void Reset()
    {
        Volatile.Write(ref _lastStepAt, 0);
        Volatile.Write(ref _lastStep, 0);
        Volatile.Write(ref _paused, 0);
    }

    /// <summary>Whether the paused line was written and no step came since (tests).</summary>
    public bool Paused => Volatile.Read(ref _paused) == 1;
}
