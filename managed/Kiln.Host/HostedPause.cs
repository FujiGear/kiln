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
    /// <summary>How long without a step before the hosted world counts as paused. This is a no-step heuristic, not the
    /// game's pause flag: a long save or stall can also produce the paused/resumed pair. It never drives world work.</summary>
    public const long PausedMs = 1000;

    // The flag and its log line are one transition. Atomic fields alone let Stepped log a resume between Frame's flag
    // change and its paused line (or while Frame retracts it), leaving an unmatched or out-of-order resume in the report.
    private readonly object Lock = new();
    private long _lastStepAt;   // Environment.TickCount64 of the last step (0: no step since the world started)
    private ulong _lastStep;
    private bool _paused;

    /// <summary>The hosted server world stepped (its thread, every step).</summary>
    public void Stepped(ulong step, long now, Action<string> log)
    {
        lock (Lock)
        {
            var last = _lastStepAt;
            _lastStep = step;
            _lastStepAt = now;
            if (!_paused) return;
            _paused = false;
            log(string.Create(System.Globalization.CultureInfo.InvariantCulture,
                $"lifecycle: hosted world resumed at step {step} after {(now - last) / 1000.0:0.0} s"));
        }
    }

    /// <summary>The game's UI frame while a hosted server world exists (the UI thread): writes the paused line once when
    /// the world has not stepped for <see cref="PausedMs"/>.</summary>
    public void Frame(long now, Action<string> log)
    {
        lock (Lock)
        {
            if (_lastStepAt == 0 || now - _lastStepAt < PausedMs || _paused) return;
            _paused = true;
            log(string.Create(System.Globalization.CultureInfo.InvariantCulture,
                $"lifecycle: hosted world paused at step {_lastStep} (no step for {now - _lastStepAt} ms; the pause menu of a world hosted offline stops it)"));
        }
    }

    /// <summary>A hosted world starts, or none exists: the next world's first step is no resume.</summary>
    public void Reset()
    {
        lock (Lock)
        {
            _lastStepAt = 0;
            _lastStep = 0;
            _paused = false;
        }
    }

    /// <summary>Whether the paused line was written and no step came since (tests).</summary>
    public bool Paused { get { lock (Lock) return _paused; } }
}
