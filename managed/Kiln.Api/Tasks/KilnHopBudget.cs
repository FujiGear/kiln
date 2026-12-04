// SPDX-License-Identifier: MIT
using System.Globalization;

namespace Kiln;

/// <summary>
/// A mod's own budget for its tasks' hops each world step (<see cref="KilnTaskContext.ToTick()"/>,
/// <see cref="KilnTaskContext.OnTick{T}(Func{T})"/>, <see cref="KilnTaskContext.PostToTick(Action)"/> and their
/// <see cref="WorldKind"/> overloads), set on <see cref="KilnTasks.HopBudget"/> (since 0.2.0-dev.32.18). A new budget's
/// values are Kiln's defaults, so <c>new KilnHopBudget { HopsPerStep = 512 }</c> changes only the count.
/// </summary>
/// <remarks>
/// <para>There is no upper limit: a mod may give its hops as much of each step as it wants (its frame time is its own
/// call). With a budget of its own the mod's turn runs that whole budget whenever it comes, and its time is not taken
/// from the step budget the other mods share (server 4 ms, client 2 ms, menu frame 2 ms), so their hops are not slowed
/// by it. The rest of its hops waits for the next step, never dropped.</para>
/// </remarks>
public sealed record KilnHopBudget
{
    /// <summary>The most hops of the mod's tasks a step runs, in every world: at least 1, no upper limit. Default 64.</summary>
    public int HopsPerStep { get; init; } = 64;

    /// <summary>Milliseconds of each server world step the mod's hops may take: above 0 and finite, no upper limit (a
    /// hop is never cut short: the time is checked between hops). Default 2.</summary>
    public double ServerMilliseconds { get; init; } = 2;

    /// <summary>Milliseconds of each client world step the mod's hops may take: above 0 and finite, no upper limit.
    /// Default 1.</summary>
    public double ClientMilliseconds { get; init; } = 1;

    /// <summary>Milliseconds of each main-menu UI frame the mod's hops may take: above 0 and finite, no upper limit.
    /// Default 1.</summary>
    public double MenuMilliseconds { get; init; } = 1;

    /// <summary>The budget as text, for logs and UI: "64 hops, 2/1/1 ms a step (server/client/menu)".</summary>
    public string DisplayName =>
        string.Create(CultureInfo.InvariantCulture,
            $"{HopsPerStep} hops, {ServerMilliseconds:0.###}/{ClientMilliseconds:0.###}/{MenuMilliseconds:0.###} ms a step (server/client/menu)");

    /// <summary>Throws for a value no step can use; nothing is set then.</summary>
    internal void Check()
    {
        if (HopsPerStep < 1)
            throw new ArgumentOutOfRangeException(nameof(HopsPerStep), HopsPerStep, "at least 1 hop a step");
        CheckMs(ServerMilliseconds, nameof(ServerMilliseconds));
        CheckMs(ClientMilliseconds, nameof(ClientMilliseconds));
        CheckMs(MenuMilliseconds, nameof(MenuMilliseconds));
    }

    private static void CheckMs(double ms, string name)
    {
        if (!(double.IsFinite(ms) && ms > 0))
            throw new ArgumentOutOfRangeException(name, ms, "above 0 and finite (no upper limit)");
    }

    /// <summary>Milliseconds as the native table's nanoseconds: at least 1, at most <see cref="ulong.MaxValue"/> (the
    /// table's width; any longer is no different from it).</summary>
    internal static ulong Nanoseconds(double ms)
    {
        var ns = Math.Ceiling(ms * 1_000_000);
        return ns >= ulong.MaxValue ? ulong.MaxValue : Math.Max(1UL, (ulong)ns);
    }
}
