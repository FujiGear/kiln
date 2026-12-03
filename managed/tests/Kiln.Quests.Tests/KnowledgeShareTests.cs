// SPDX-License-Identifier: MIT
// Shared progression (0.2.0-dev.32.13): the managed side of kiln_knowledge.h's appended members against a synthetic table.
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Xunit;

namespace Kiln.QuestTests;

[Collection("Flame service")]   // KnowledgeNative's table is static
public sealed unsafe class KnowledgeShareTests
{
    private static uint _state;
    private static int _cancels;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Status(ulong id, KnowledgeNative.CatchUpStatus* st)
    {
        if (id != 7) return KnowledgeNative.NotFound;
        st->State = _state;
        st->Id = id;
        st->Entries = 3;
        st->Reached = _state >= 2 ? 3u : 1u;
        st->Applied = 2;
        return KnowledgeNative.Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Cancel(ulong id)
    {
        if (_state >= 2) return KnowledgeNative.NotFound;
        _cancels++;
        _state = 3;
        return KnowledgeNative.Ok;
    }

    private static uint _shareSize;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ShareStatusOf(KnowledgeNative.ShareStatus* st)
    {
        var size = Math.Min(st->Size, _shareSize);   // as the native side answers: at most its own size
        var full = new KnowledgeNative.ShareStatus { Guard = 1, QuestGuard = 1, QuestExperienceWithheld = 750 };
        Buffer.MemoryCopy(&full, st, size, size);
        st->Size = size;
        return KnowledgeNative.Ok;
    }

    [Fact]
    public void The_quest_reward_part_of_the_share_status_needs_its_size()
    {
        var field = typeof(KnowledgeNative).GetField("_table", BindingFlags.NonPublic | BindingFlags.Static)!;
        var saved = field.GetValue(null);
        var t = (KnowledgeNative.ShareTable*)NativeMemory.AllocZeroed((nuint)sizeof(KnowledgeNative.ShareTable));
        try
        {
            t->V29.V1.Header.Size = (uint)sizeof(KnowledgeNative.ShareTable);
            t->ShareStatusFn = &ShareStatusOf;
            field.SetValue(null, Pointer.Box(t, typeof(KnowledgeNative.Table*)));
            _shareSize = 224;
            var s = Knowledge.ShareStatus!;
            Assert.True(s.ExperienceGuard && s.QuestRewardGuard);
            Assert.Equal(750ul, s.QuestExperienceWithheld);
            Assert.Contains("quest rewards on", s.ToString());
            _shareSize = 216;   // a kiln.knowledge from before kf-quest-xp: its byte 40 was reserved
            s = Knowledge.ShareStatus!;
            Assert.True(s.ExperienceGuard);
            Assert.False(s.QuestRewardGuard);
            Assert.Equal(0ul, s.QuestExperienceWithheld);
        }
        finally
        {
            field.SetValue(null, saved);
            NativeMemory.Free(t);
        }
    }

    [Fact]
    public void The_layouts_match_kiln_knowledge_h()
    {
        Assert.Equal(184, sizeof(KnowledgeNative.Result));
        KnowledgeNative.Result r = default;
        Assert.Equal(41, (int)((byte*)&r.Experience - (byte*)&r));
        Assert.Equal(42, (int)((byte*)&r.ExperienceDropped - (byte*)&r));
        Assert.Equal(48, (int)((byte*)&r.Step - (byte*)&r));
        Assert.Equal(32, sizeof(KnowledgeNative.CatchUpRequest));
        Assert.Equal(200, sizeof(KnowledgeNative.CatchUpStatus));
        Assert.Equal(232, sizeof(KnowledgeNative.ShareStatus));   // 224 before 0.2.0-dev.32.14, 216 before kf-quest-xp
        KnowledgeNative.ShareStatus ss = default;
        Assert.Equal(28, (int)((byte*)&ss.QuestGuard - (byte*)&ss));
        Assert.Equal(32, (int)((byte*)&ss.ExperienceDropped - (byte*)&ss));
        Assert.Equal(216, (int)((byte*)&ss.QuestExperienceWithheld - (byte*)&ss));
        Assert.Equal(320, sizeof(KnowledgeNative.ShareTable));
        KnowledgeNative.ShareTable t = default;
        Assert.Equal(264, (int)((byte*)&t.ShareStatusFn - (byte*)&t));
        Assert.Equal(312, (int)((byte*)&t.ExperienceGuard - (byte*)&t));
    }

    [Fact]
    public void An_older_table_has_no_share_members_and_a_catch_up_completes_when_it_is_final()
    {
        var field = typeof(KnowledgeNative).GetField("_table", BindingFlags.NonPublic | BindingFlags.Static)!;
        var saved = field.GetValue(null);
        var t = (KnowledgeNative.ShareTable*)NativeMemory.AllocZeroed((nuint)sizeof(KnowledgeNative.ShareTable));
        try
        {
            t->V29.V1.Header.Size = 264;   // a 0.2.0-dev.29 .. 32.12 kiln.knowledge
            Assert.True(KnowledgeNative.Share(&t->V29.V1) == null);
            t->V29.V1.Header.Size = (uint)sizeof(KnowledgeNative.ShareTable);
            Assert.True(KnowledgeNative.Share(&t->V29.V1) == t);

            t->CatchUpStatusFn = &Status;
            t->CatchUpCancel = &Cancel;
            field.SetValue(null, Pointer.Box(t, typeof(KnowledgeNative.Table*)));
            _state = 1;
            _cancels = 0;
            var c = new KnowledgeCatchUp(7, new EntityId(1), 3);
            Assert.False(c.Poll());
            Assert.False(c.Completion.IsCompleted);
            Assert.Equal(KnowledgeCatchUpState.Running, c.Progress.State);
            Assert.Equal(1, c.Progress.Reached);

            Assert.True(c.Cancel());
            Assert.Equal(1, _cancels);
            Assert.False(c.Completion.IsCompleted);  // Cancel can run off-tick: only the service pump completes the task
            Assert.True(c.Poll());
            Assert.True(c.Completion.IsCompleted);
            Assert.Equal(KnowledgeCatchUpState.Cancelled, c.Completion.Result.State);
            Assert.True(c.Completion.Result.IsFinal);
            Assert.False(c.Cancel());   // final already

            // A final native status may be evicted after 64 later completions before this pump runs.
            // The task must fail explicitly, not wait forever on a result that can never reappear.
            var forgotten = new KnowledgeCatchUp(99, new EntityId(1), 3);
            Assert.True(forgotten.Poll());
            Assert.True(forgotten.Completion.IsCompleted);
            Assert.Equal(KnowledgeCatchUpState.Failed, forgotten.Completion.Result.State);
            Assert.Contains("retained", forgotten.Completion.Result.Reason);

            field.SetValue(null, null);   // kiln.knowledge went away: the last progress stays readable
            Assert.Equal(KnowledgeCatchUpState.Cancelled, c.Progress.State);
        }
        finally
        {
            field.SetValue(null, saved);
            NativeMemory.Free(t);
        }
    }
}
