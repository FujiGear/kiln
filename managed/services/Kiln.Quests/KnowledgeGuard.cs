// SPDX-License-Identifier: MIT
// The experience guard's refusals (0.2.0-dev.32.14, kf-api-fixes): which one a refusal is (kiln_knowledge.h
// experience_guard_ex), "not ready yet" apart from "unavailable on this build", and a ready signal to wait for
// (docs/kiln/services/knowledge.md "Shared progression").
using System.Diagnostics;

namespace Kiln;

/// <summary>What <see cref="KnowledgeScope.TryWithholdExperience"/> did. Since 0.2.0-dev.32.14.</summary>
public enum KnowledgeGuardOutcome
{
    /// <summary>The ids are held for the player (an empty list: this mod's ids for the player were released).</summary>
    Held = 0,
    /// <summary>Not yet, nothing changed: quest rewards cannot be withheld on this build, so Kiln must read the journal to
    /// tell a quest's entry id from other ids, and it is not read yet (it is, in the world's first steps). Try again once
    /// <see cref="KnowledgeShareStatus.GuardReady"/> is true (<see cref="Knowledge.WhenGuardReady"/> waits for it).</summary>
    NotReady = 1,
    /// <summary>The player is not in game (not joined yet, left, or there is no world), nothing changed: set the ids again
    /// when they join.</summary>
    PlayerNotInGame = 2,
    /// <summary>The guard does not work on this build, or a fault turned it off (capability <c>quests.experience_guard</c>);
    /// nothing changed.</summary>
    Unavailable = 3,
    /// <summary>An id is a quest's entry id, and quest-reward XP cannot be withheld on this build (capability
    /// <c>quests.quest_reward_guard</c>); nothing changed.</summary>
    QuestRewardsUnavailable = 4,
}

/// <summary>What <see cref="KnowledgeScope.TryWithholdExperience"/> did: the ids are held (<see cref="Ok"/>), or which
/// refusal it was and why. Since 0.2.0-dev.32.14.</summary>
/// <param name="Player">The player.</param>
/// <param name="Outcome">Held, or which refusal.</param>
/// <param name="Reason">Why it was refused, in words; empty when held.</param>
public sealed record KnowledgeGuardResult(EntityId Player, KnowledgeGuardOutcome Outcome, string Reason) : IKilnResult
{
    /// <summary>True when the ids are held (<see cref="KnowledgeGuardOutcome.Held"/>).</summary>
    public bool Ok => Outcome == KnowledgeGuardOutcome.Held;

    string? IKilnResult.Reason => Ok ? null : Reason;

    /// <summary>The player and the outcome, with the reason of a refusal.</summary>
    public override string ToString() => Ok ? $"experience guard of player {Player}: held" : $"experience guard of player {Player}: {Outcome}: {Reason}";
}

public sealed partial class KnowledgeScope
{
    /// <summary><see cref="WithholdExperience"/> with its refusals as a result instead of exceptions: the ids are held for
    /// the player, or <see cref="KnowledgeGuardResult.Outcome"/> says which refusal it was: not ready yet (the journal is not
    /// read: try again once <see cref="KnowledgeShareStatus.GuardReady"/>, <see cref="Knowledge.WhenGuardReady"/>), the
    /// player is not in game, the guard does not work here, or quest rewards cannot be withheld here. Nothing changes on a
    /// refusal. An empty list (a release) is always held. Tick thread, a player scope. Since 0.2.0-dev.32.14.</summary>
    /// <param name="ids">The knowledge ids.</param>
    /// <exception cref="InvalidOperationException">The world scope, not the tick thread, or this mod's access is revoked.</exception>
    /// <exception cref="ArgumentException">More than 65,536 ids, or the entity is no player slot.</exception>
    [TickThreadOnly]
    public KnowledgeGuardResult TryWithholdExperience(IReadOnlyCollection<uint> ids) => Withhold(ids, nameof(TryWithholdExperience));

    private unsafe KnowledgeGuardResult Withhold(IReadOnlyCollection<uint> ids, string api)
    {
        ArgumentNullException.ThrowIfNull(ids);
        if (IsWorld) throw new InvalidOperationException($"Knowledge.World.{api}: XP is per player; use Knowledge.For(player)");
        Services.RequireTickThread($"Knowledge.{api}");
        var t = KnowledgeNative.T;
        if (t == null) return Refused(KnowledgeGuardOutcome.Unavailable, "kiln.knowledge is not loaded on this server");
        var s = KnowledgeNative.Share(t);
        if (s == null) return Refused(KnowledgeGuardOutcome.Unavailable, "this kiln.knowledge is older than 0.2.0-dev.32.13");
        var ex = KnowledgeNative.GuardEx(t);
        var a = ids.ToArray();
        int rc;
        uint why = KnowledgeNative.GuardOk;
        fixed (uint* p = a)
            rc = ex != null && ex->ExperienceGuardEx != null
                ? ex->ExperienceGuardEx(Services.CallerOwner, Target.Value, p, (uint)a.Length, &why)
                : s->ExperienceGuard(Services.CallerOwner, Target.Value, p, (uint)a.Length);
        if (rc == KnowledgeNative.Ok) return new KnowledgeGuardResult(Target, KnowledgeGuardOutcome.Held, "");
        if (rc != KnowledgeNative.Unavailable) KnowledgeNative.Check(rc, api);   // the wrong thread, bad arguments, a revoked mod
        var st = Knowledge.ShareStatus;
        var detail = st is { Reason.Length: > 0 } ? st.Reason : "see Knowledge.ShareStatus";
        if (ex == null || ex->ExperienceGuardEx == null)
        {
            // a kiln.knowledge before 0.2.0-dev.32.14 does not say which refusal it was: the status says what it can
            if (st is not { ExperienceGuard: true }) why = KnowledgeNative.GuardUnavailable;
            else if (!st.QuestRewardGuard && a.Length > 0)
                return Refused(KnowledgeGuardOutcome.QuestRewardsUnavailable, "an id is a quest's entry id (or the journal is not read yet: " +
                    "this kiln.knowledge is older than 0.2.0-dev.32.14 and does not say which), and quest-reward XP cannot be withheld on this build: " + detail);
            else why = KnowledgeNative.GuardNotInGame;
        }
        return why switch
        {
            KnowledgeNative.GuardNotReady => Refused(KnowledgeGuardOutcome.NotReady,
                "not ready yet: quest rewards cannot be withheld on this build, so Kiln reads the journal first to tell a quest's entry id " +
                "from other ids, and it is not read yet (the world's first steps). Nothing changed: try again once Knowledge.ShareStatus.GuardReady " +
                "is true (await Knowledge.WhenGuardReady())"),
            KnowledgeNative.GuardNotInGame => Refused(KnowledgeGuardOutcome.PlayerNotInGame,
                $"player {Target} is not in game (their knowledge is not loaded, or there is no world); nothing changed: set the ids again when they join"),
            KnowledgeNative.GuardQuestReward => Refused(KnowledgeGuardOutcome.QuestRewardsUnavailable,
                "an id is a quest's entry id, and quest-reward XP cannot be withheld on this build: " + detail),
            _ => Refused(KnowledgeGuardOutcome.Unavailable, "the experience guard does not work on this build: " + detail),
        };

        KnowledgeGuardResult Refused(KnowledgeGuardOutcome outcome, string reason) => new(Target, outcome, reason);
    }
}

public static partial class Knowledge
{
    private static readonly object GuardLock = new();
    private static readonly List<(TaskCompletionSource<KnowledgeShareStatus?> Tcs, long Until)> GuardWaiters = [];
    private static IDisposable? _guardPump;

    /// <summary>Completes when the experience guard takes ids (<see cref="KnowledgeShareStatus.GuardReady"/>), when it cannot
    /// (<see cref="KnowledgeShareStatus.ExperienceGuard"/> false; null: no kiln.knowledge of 0.2.0-dev.32.13 or later), or
    /// after <paramref name="timeout"/> (default 10 minutes; <see cref="TimeSpan.Zero"/>: the status now) with the status of
    /// then. Any thread; checked at each service tick, so it completes on the tick thread (at once when it is settled
    /// already). A timeout ends only this wait; there is no cancellation token (<c>WaitAsync(token)</c> on the task ends
    /// the caller's wait, the entry then ends at the timeout). Since 0.2.0-dev.32.14.</summary>
    /// <param name="timeout">How long to wait at most.</param>
    /// <exception cref="ArgumentOutOfRangeException">A negative timeout.</exception>
    public static Task<KnowledgeShareStatus?> WhenGuardReady(TimeSpan? timeout = null)
    {
        var wait = timeout ?? TimeSpan.FromMinutes(10);
        ArgumentOutOfRangeException.ThrowIfLessThan(wait, TimeSpan.Zero, nameof(timeout));
        var now = ShareStatus;
        if (GuardSettled(now) || wait == TimeSpan.Zero) return Task.FromResult(now);
        var tcs = new TaskCompletionSource<KnowledgeShareStatus?>(TaskCreationOptions.None);  // continuations: tick thread
        var ticks = wait.TotalSeconds * Stopwatch.Frequency;
        var until = ticks >= long.MaxValue / 2 ? long.MaxValue : Stopwatch.GetTimestamp() + (long)ticks;
        lock (GuardLock)
        {
            GuardWaiters.Add((tcs, until));
            _guardPump ??= ServiceTick.Add("kiln.knowledge guard ready", (in TickInfo _) => PumpGuardWaiters());
        }
        return tcs.Task;
    }

    private static bool GuardSettled(KnowledgeShareStatus? s) => s is null || !s.ExperienceGuard || s.GuardReady;

    /// <summary>Completes the waits of <see cref="WhenGuardReady"/> that are settled or timed out (the service tick; tests).</summary>
    internal static void PumpGuardWaiters()
    {
        (TaskCompletionSource<KnowledgeShareStatus?> Tcs, long Until)[] now;
        lock (GuardLock)
        {
            if (GuardWaiters.Count == 0) return;
            now = [.. GuardWaiters];
        }
        var status = ShareStatus;
        var settled = GuardSettled(status);
        var clock = Stopwatch.GetTimestamp();
        foreach (var w in now)
        {
            if (!settled && clock < w.Until) continue;
            lock (GuardLock) GuardWaiters.Remove(w);
            w.Tcs.TrySetResult(status);
        }
    }
}
