// SPDX-License-Identifier: MIT
// The experience guard's refusals (kf-api-fixes, 0.2.0-dev.32.14): "not ready yet" (the journal is not read) is its own
// defined result, apart from "unavailable on this build", with a ready signal to wait for. Against a synthetic table.
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Xunit;

namespace Kiln.QuestTests;

[Collection("Flame service")]   // KnowledgeNative's table is static
public sealed unsafe class KnowledgeGuardTests
{
    // what the synthetic kiln.knowledge says: the guard on, quest rewards off, the journal read or not, the player in game
    private static bool _guard = true, _questGuard, _journal, _inGame = true;
    private static uint _statusSize = 232;
    private static int _sets;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Status(KnowledgeNative.ShareStatus* st)
    {
        var size = Math.Min(st->Size, _statusSize);
        var full = new KnowledgeNative.ShareStatus
        {
            Size = 232, Guard = _guard ? (byte)1 : (byte)0, QuestGuard = _guard && _questGuard ? (byte)1 : (byte)0,
            GuardReady = _guard && (_questGuard || _journal) ? (byte)1 : (byte)0,
        };
        Buffer.MemoryCopy(&full, st, size, size);
        st->Size = size;
        return KnowledgeNative.Ok;
    }

    // kiln_knowledge.h's experience_guard_ex: the native order (guard, player, quest rewards and the journal)
    private static int Set(uint player, uint count, uint* why)
    {
        *why = KnowledgeNative.GuardOk;
        if (count == 0) return KnowledgeNative.Ok;
        if (!_guard) { *why = KnowledgeNative.GuardUnavailable; return KnowledgeNative.Unavailable; }
        if (!_inGame) { *why = KnowledgeNative.GuardNotInGame; return KnowledgeNative.Unavailable; }
        if (!_questGuard && !_journal) { *why = KnowledgeNative.GuardNotReady; return KnowledgeNative.Unavailable; }
        _sets++;
        return KnowledgeNative.Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int GuardEx(ulong owner, uint player, uint* ids, uint count, uint* why) => Set(player, count, why);

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int GuardOld(ulong owner, uint player, uint* ids, uint count)
    {
        uint why;
        return Set(player, count, &why);
    }

    private static T With<T>(uint tableSize, Func<T> body)
    {
        var field = typeof(KnowledgeNative).GetField("_table", BindingFlags.NonPublic | BindingFlags.Static)!;
        var saved = field.GetValue(null);
        var t = (KnowledgeNative.GuardTable*)NativeMemory.AllocZeroed((nuint)sizeof(KnowledgeNative.GuardTable));
        try
        {
            t->V3214.V3213.V29.V1.Header.Size = tableSize;
            t->V3214.V3213.ShareStatusFn = &Status;
            t->V3214.V3213.ExperienceGuard = &GuardOld;
            t->ExperienceGuardEx = &GuardEx;
            field.SetValue(null, Pointer.Box(t, typeof(KnowledgeNative.Table*)));
            return body();
        }
        finally
        {
            field.SetValue(null, saved);
            NativeMemory.Free(t);
        }
    }

    private static void Reset(bool guard = true, bool questGuard = false, bool journal = false, bool inGame = true, uint statusSize = 232)
    {
        (_guard, _questGuard, _journal, _inGame, _statusSize, _sets) = (guard, questGuard, journal, inGame, statusSize, 0);
    }

    private static readonly uint Full = (uint)sizeof(KnowledgeNative.GuardTable);
    private static KnowledgeScope Player => Knowledge.For(new EntityId(1));

    [Fact]
    public void The_guard_layouts_match_kiln_knowledge_h()
    {
        Assert.Equal(232, sizeof(KnowledgeNative.ShareStatus));   // 224 before 0.2.0-dev.32.14
        KnowledgeNative.ShareStatus s = default;
        Assert.Equal(224, (int)((byte*)&s.GuardReady - (byte*)&s));
        Assert.Equal(336, sizeof(KnowledgeNative.GuardTable));
        KnowledgeNative.GuardTable t = default;
        Assert.Equal(328, (int)((byte*)&t.ExperienceGuardEx - (byte*)&t));
    }

    [Fact]
    public void Not_ready_is_its_own_result_and_not_the_feature_being_off()
    {
        Reset(journal: false);
        var r = With(Full, () => Player.TryWithholdExperience([0x77u]));
        Assert.False(r.Ok);
        Assert.Equal(KnowledgeGuardOutcome.NotReady, r.Outcome);
        Assert.Contains("journal", r.Reason);
        Assert.Contains("GuardReady", r.Reason);
        Assert.Equal(new EntityId(1), r.Player);
        Assert.Equal(0, _sets);
        var status = With(Full, () => Knowledge.ShareStatus!);
        Assert.True(status.ExperienceGuard);
        Assert.False(status.GuardReady);

        // WithholdExperience: still the exception 0.2.0-dev.32.13 threw for it (a catch of KilnUnavailableException keeps
        // working), with a message that says it is a wait
        var e = With(Full, () => Record.Exception(() => Player.WithholdExperience([0x77u])));
        Assert.Equal("quests.quest_reward_guard", Assert.IsType<KilnUnavailableException>(e).Capability);
        Assert.Contains("not ready", e!.Message);

        // once the journal is read: held
        Reset(journal: true);
        Assert.True(With(Full, () => Knowledge.ShareStatus!.GuardReady));
        r = With(Full, () => Player.TryWithholdExperience([0x77u]));
        Assert.True(r.Ok);
        Assert.Equal(KnowledgeGuardOutcome.Held, r.Outcome);
        Assert.Equal("", r.Reason);
        Assert.Null(((IKilnResult)r).Reason);
        Assert.Equal(1, _sets);
    }

    [Fact]
    public void Each_refusal_says_which_it_is()
    {
        Reset(guard: false);
        var r = With(Full, () => Player.TryWithholdExperience([0x10u]));
        Assert.Equal(KnowledgeGuardOutcome.Unavailable, r.Outcome);
        Assert.False(With(Full, () => Knowledge.ShareStatus!.GuardReady));
        var e = With(Full, () => Record.Exception(() => Player.WithholdExperience([0x10u])));
        Assert.Equal("quests.experience_guard", Assert.IsType<KilnUnavailableException>(e).Capability);

        Reset(inGame: false, journal: true);
        r = With(Full, () => Player.TryWithholdExperience([0x10u]));
        Assert.Equal(KnowledgeGuardOutcome.PlayerNotInGame, r.Outcome);
        Assert.Contains("not in game", r.Reason);
        e = With(Full, () => Record.Exception(() => Player.WithholdExperience([0x10u])));
        Assert.IsNotType<KilnUnavailableException>(Assert.IsAssignableFrom<NotSupportedException>(e));

        // a release is always held, whatever the state
        Reset(guard: false);
        Assert.True(With(Full, () => Player.TryWithholdExperience([])).Ok);
        Assert.Throws<InvalidOperationException>(() => With(Full, () => Knowledge.World.TryWithholdExperience([1u])));
    }

    [Fact]
    public void An_older_kiln_knowledge_cannot_tell_not_ready_and_says_so_as_before()
    {
        // 0.2.0-dev.32.13: experience_guard only, a 224-byte status: the old refusal (quest rewards, "or the journal is not
        // read yet"), GuardReady as ExperienceGuard
        Reset(journal: false, statusSize: 224);
        var r = With((uint)sizeof(KnowledgeNative.ListTable), () => Player.TryWithholdExperience([0x77u]));
        Assert.Equal(KnowledgeGuardOutcome.QuestRewardsUnavailable, r.Outcome);
        Assert.Contains("journal is not read yet", r.Reason);
        Assert.True(With((uint)sizeof(KnowledgeNative.ListTable), () => Knowledge.ShareStatus!.GuardReady));
    }

    [Fact]
    public void WhenGuardReady_completes_once_the_guard_takes_ids_or_cannot()
    {
        Reset(journal: false);
        With(Full, () =>
        {
            var wait = Knowledge.WhenGuardReady(TimeSpan.FromMinutes(1));
            Knowledge.PumpGuardWaiters();
            Assert.False(wait.IsCompleted);
            _journal = true;
            Knowledge.PumpGuardWaiters();
            Assert.True(wait.IsCompletedSuccessfully);
            Assert.True(wait.Result!.GuardReady);

            // ready already: at once; the guard off: at once, with the status that says so
            Assert.True(Knowledge.WhenGuardReady().IsCompletedSuccessfully);
            _guard = false;
            var off = Knowledge.WhenGuardReady();
            Assert.True(off.IsCompletedSuccessfully);
            Assert.False(off.Result!.ExperienceGuard);

            // a timeout ends the wait with the status of then
            Reset(journal: false);
            var timed = Knowledge.WhenGuardReady(TimeSpan.Zero);
            Assert.True(timed.IsCompletedSuccessfully);
            Assert.False(timed.Result!.GuardReady);
            var later = Knowledge.WhenGuardReady(TimeSpan.FromMilliseconds(1));
            Thread.Sleep(20);
            Knowledge.PumpGuardWaiters();
            Assert.True(later.IsCompletedSuccessfully);
            Assert.False(later.Result!.GuardReady);
            return 0;
        });
    }
}
