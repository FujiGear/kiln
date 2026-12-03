// SPDX-License-Identifier: MIT
// Knowledge.List (kf-api-fixes, 0.2.0-dev.32.14): every listed state carries its object's type, never a None that looks
// like data. Against a synthetic kiln.knowledge table (the layout of kiln_knowledge.h, list_states at +320).
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Xunit;

namespace Kiln.QuestTests;

[Collection("Flame service")]   // KnowledgeNative's table is static
public sealed unsafe class KnowledgeListTests
{
    // a player's map: a Bool, a Counter and a Flags object, an id this build has no object for, one whose objects did not read
    private static readonly (uint Id, uint Value, byte Type, byte Why, byte New)[] Map =
        [(0x10, 1, 0, 0, 0), (0x11, 7, 1, 0, 0x2), (0x12, 0b101, 2, 0, 0), (0x13, 1, 0xff, 1, 0), (0x14, 1, 0xff, 2, 0)];

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ListOld(uint target, KnowledgeNative.Entry* out_, uint cap, uint* count)
    {
        *count = (uint)Map.Length;
        for (var i = 0; i < Map.Length && i < cap; i++) out_[i] = new KnowledgeNative.Entry { Id = Map[i].Id, Value = Map[i].Value };
        return cap < Map.Length ? KnowledgeNative.BufferTooSmall : KnowledgeNative.Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ListTyped(uint target, KnowledgeNative.ListState* out_, uint cap, uint* count)
    {
        *count = (uint)Map.Length;
        for (var i = 0; i < Map.Length && i < cap; i++)
            out_[i] = new KnowledgeNative.ListState { Id = Map[i].Id, Value = Map[i].Value, Type = Map[i].Type, TypeReason = Map[i].Why, NewMask = Map[i].New };
        return cap < Map.Length ? KnowledgeNative.BufferTooSmall : KnowledgeNative.Ok;
    }

    private static IReadOnlyList<KnowledgeState> ListWith(uint tableSize)
    {
        var field = typeof(KnowledgeNative).GetField("_table", BindingFlags.NonPublic | BindingFlags.Static)!;
        var saved = field.GetValue(null);
        var t = (KnowledgeNative.ListTable*)NativeMemory.AllocZeroed((nuint)sizeof(KnowledgeNative.ListTable));
        try
        {
            t->V3213.V29.V1.Header.Size = tableSize;
            t->V3213.V29.V1.List = &ListOld;
            t->ListStates = &ListTyped;
            field.SetValue(null, Pointer.Box(t, typeof(KnowledgeNative.Table*)));
            return Knowledge.List(new EntityId(1));
        }
        finally
        {
            field.SetValue(null, saved);
            NativeMemory.Free(t);
        }
    }

    [Fact]
    public void The_list_layout_matches_kiln_knowledge_h()
    {
        Assert.Equal(12, sizeof(KnowledgeNative.ListState));
        KnowledgeNative.ListState e = default;
        Assert.Equal(8, (int)((byte*)&e.Type - (byte*)&e));
        Assert.Equal(9, (int)((byte*)&e.TypeReason - (byte*)&e));
        Assert.Equal(10, (int)((byte*)&e.NewMask - (byte*)&e));
        Assert.Equal(328, sizeof(KnowledgeNative.ListTable));
        KnowledgeNative.ListTable t = default;
        Assert.Equal(320, (int)((byte*)&t.ListStates - (byte*)&t));
    }

    [Fact]
    public void A_listed_state_has_its_objects_type_and_new_markers()
    {
        var list = ListWith((uint)sizeof(KnowledgeNative.ListTable));
        Assert.Equal(5, list.Count);
        Assert.Equal(KnowledgeType.Bool, list[0].Type);
        Assert.Equal(KnowledgeType.Counter, list[1].Type);
        Assert.Equal((byte)0x2, list[1].NewMask);
        Assert.Equal(KnowledgeType.Flags, list[2].Type);
        Assert.True(list[2].HasFlag(2));
        foreach (var s in list.Take(3))
        {
            Assert.Equal("", s.TypeReason);
            Assert.True(s.Present);
            Assert.Equal(new EntityId(1), s.Target);
        }
        // a read type's empty reason is no part of equality: the same state made elsewhere (Get's ctor) equals it
        Assert.Equal(new KnowledgeState(new EntityId(1), 0x10, 1, KnowledgeType.Bool, true, 0, list[0].Step), list[0]);
    }

    [Fact]
    public void A_type_that_cannot_be_read_is_Unknown_with_its_reason_never_None()
    {
        var list = ListWith((uint)sizeof(KnowledgeNative.ListTable));
        Assert.All(list, s => Assert.NotEqual(KnowledgeType.None, s.Type));
        Assert.Equal(KnowledgeType.Unknown, list[3].Type);
        Assert.Contains("no player object", list[3].TypeReason);
        Assert.Contains("0x00000013", list[3].TypeReason);
        Assert.Equal(KnowledgeType.Unknown, list[4].Type);
        Assert.Contains("did not read", list[4].TypeReason);
        Assert.Contains("Unknown", list[3].ToString());
    }

    [Fact]
    public void An_older_kiln_knowledge_lists_Unknown_types_with_the_reason()
    {
        var list = ListWith((uint)sizeof(KnowledgeNative.ShareTable));   // 0.2.0-dev.32.13: list() only, no list_states
        Assert.Equal(5, list.Count);
        Assert.Equal(7u, list[1].Value);
        Assert.All(list, s => Assert.Equal(KnowledgeType.Unknown, s.Type));
        Assert.All(list, s => Assert.Contains("older than 0.2.0-dev.32.14", s.TypeReason));
    }
}
