// SPDX-License-Identifier: MIT
// Shared progression (0.2.0-dev.32.13): the managed side of kiln_knowledge.h's appended members against a synthetic table; the
// guard's withheld-XP events (0.2.0-dev.32.17, kindred-api): kiln.knowledge's ring event as the bus event, the amounts from the
// balancing table's view.
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text.Json.Nodes;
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
    private static byte _withheldEvents;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ShareStatusOf(KnowledgeNative.ShareStatus* st)
    {
        var size = Math.Min(st->Size, _shareSize);   // as the native side answers: at most its own size
        var full = new KnowledgeNative.ShareStatus { Guard = 1, QuestGuard = 1, QuestExperienceWithheld = 750, GuardReady = 1, WithheldEvents = _withheldEvents };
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

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int CatchUpAvailable(KnowledgeNative.ShareStatus* st)
    {
        st->CatchUp = 1;
        return KnowledgeNative.Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int CatchUpUnavailable(ulong owner, KnowledgeNative.CatchUpRequest* request, ulong* id) => KnowledgeNative.Unavailable;

    [Fact]
    public void An_unavailable_catch_up_does_not_claim_the_player_is_out_of_game()
    {
        var field = typeof(KnowledgeNative).GetField("_table", BindingFlags.NonPublic | BindingFlags.Static)!;
        var saved = field.GetValue(null);
        var t = (KnowledgeNative.ShareTable*)NativeMemory.AllocZeroed((nuint)sizeof(KnowledgeNative.ShareTable));
        try
        {
            t->V29.V1.Header.Size = (uint)sizeof(KnowledgeNative.ShareTable);
            t->ShareStatusFn = &CatchUpAvailable;
            t->CatchUpStart = &CatchUpUnavailable;
            field.SetValue(null, Pointer.Box(t, typeof(KnowledgeNative.Table*)));
            // The native result also covers a backend/owner path that became unavailable after ShareStatus was read.
            var error = Assert.Throws<NotSupportedException>(() => Knowledge.CatchUp(new EntityId(3), [new KnowledgeValue(19, 1)]));
            Assert.Contains("not loaded", error.Message);
            Assert.Contains("catch-ups are unavailable", error.Message);
            Assert.Contains("Knowledge.ShareStatus", error.Message);
            Assert.DoesNotContain("is not in game", error.Message);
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
    [Fact]
    public void The_share_status_says_whether_the_guard_reports_what_it_withholds()
    {
        var field = typeof(KnowledgeNative).GetField("_table", BindingFlags.NonPublic | BindingFlags.Static)!;
        var saved = field.GetValue(null);
        var t = (KnowledgeNative.ShareTable*)NativeMemory.AllocZeroed((nuint)sizeof(KnowledgeNative.ShareTable));
        try
        {
            t->V29.V1.Header.Size = (uint)sizeof(KnowledgeNative.ShareTable);
            t->ShareStatusFn = &ShareStatusOf;
            field.SetValue(null, Pointer.Box(t, typeof(KnowledgeNative.Table*)));
            _shareSize = 232;
            _withheldEvents = 1;
            Assert.True(Knowledge.ShareStatus!.WithheldEvents);
            _withheldEvents = 0;   // a 0.2.0-dev.32.14 .. 32.16 kiln.knowledge: the byte was reserved
            Assert.False(Knowledge.ShareStatus!.WithheldEvents);
            _withheldEvents = 1;
            _shareSize = 224;      // older still: no byte at all
            Assert.False(Knowledge.ShareStatus!.WithheldEvents);
        }
        finally
        {
            _withheldEvents = 0;
            field.SetValue(null, saved);
            NativeMemory.Free(t);
        }
        KnowledgeNative.ShareStatus ss = default;
        Assert.Equal(225, (int)((byte*)&ss.WithheldEvents - (byte*)&ss));
    }

    // kiln.knowledge's KILN_KNOW_EVENT_XP_WITHHELD: flags 1 knowledge XP (request = entries cut, extra = the experience value id),
    // 2 a quest reward's amount (old_value = amount, new_value = source)
    private static KnowledgeNative.Event Ring(uint flags, uint id, ulong request = 1, uint extra = 0, uint oldValue = 0, uint newValue = 0, uint kind = 7,
        uint player = 3) =>
        new() { Seq = 9, Step = 41, Kind = kind, Target = player, Id = id, Flags = flags, Request = request, Extra = extra, OldValue = oldValue, NewValue = newValue };

    private static bool Values(uint id, out ExperienceSource source, out uint amount)
    {
        (source, amount) = id == 0xabc ? (ExperienceSource.Exploration, 25u) : (ExperienceSource.None, 0u);
        return id == 0xabc;
    }

    private static (string, KnowledgeCategory) Named(uint id, WithheldExperienceKind kind) =>
        (kind == WithheldExperienceKind.QuestReward ? "The Test Quest" : $"place {id:x}", id == 0x700 ? KnowledgeCategory.Discovery : KnowledgeCategory.Unknown);

    [Fact]
    public void A_withheld_event_names_the_id_and_the_amount_for_knowledge_XP_and_quest_rewards()
    {
        var k = ExperienceWithheldEvent.From(Ring(1, 0x700, request: 1, extra: 0xabc), Values, Named)!;
        Assert.Equal(new EntityId(3), k.PlayerEntity);
        Assert.Equal(WithheldExperienceKind.Knowledge, k.Kind);
        Assert.Equal(0x700u, k.KnowledgeId);
        Assert.Equal(0xabcu, k.ExperienceId);
        Assert.True(k.AmountKnown);
        Assert.Equal(25u, k.Amount);
        Assert.Equal(ExperienceSource.Exploration, k.Source);
        Assert.Equal(1, k.Entries);
        Assert.Equal(41ul, k.Step);
        Assert.Equal("place 700", k.DisplayName);
        Assert.Equal(KnowledgeCategory.Discovery, k.Category);
        Assert.Contains("0x00000700 (place 700), 25 (Exploration)", k.ToString());

        // an experience value the table does not have, or an object that did not read: the amount is unknown, never guessed
        var unknown = ExperienceWithheldEvent.From(Ring(1, 0x701, request: 2, extra: 0xdef), Values, Named)!;
        Assert.False(unknown.AmountKnown);
        Assert.Equal((0u, ExperienceSource.None, 0xdefu, 2), (unknown.Amount, unknown.Source, unknown.ExperienceId, unknown.Entries));
        Assert.Contains("amount unknown, 2 entries", unknown.ToString());
        var unread = ExperienceWithheldEvent.From(Ring(1, 0x702, extra: 0), (uint _, out ExperienceSource s, out uint a) =>
        {
            (s, a) = (ExperienceSource.Quest, 1);
            return true;
        }, Named)!;
        Assert.False(unread.AmountKnown);
        Assert.Equal((0u, 0u), (unread.Amount, unread.ExperienceId));

        // a quest reward's amount: as the game resolved it
        var q = ExperienceWithheldEvent.From(Ring(2, 0x77, oldValue: 500, newValue: 3), Values, Named)!;
        Assert.Equal(WithheldExperienceKind.QuestReward, q.Kind);
        Assert.Equal((0x77u, 500u, ExperienceSource.Quest, 0u, 1, true), (q.KnowledgeId, q.Amount, q.Source, q.ExperienceId, q.Entries, q.AmountKnown));
        Assert.Equal("The Test Quest", q.DisplayName);
        Assert.Contains("quest reward 0x00000077", q.ToString());
        var odd = ExperienceWithheldEvent.From(Ring(2, 0x77, oldValue: 500, newValue: 99), Values, Named)!;   // a source with no name here
        Assert.False(odd.AmountKnown);
        Assert.Equal((0u, ExperienceSource.None), (odd.Amount, odd.Source));

        // another kind, flags this Kiln does not know, no player: no event
        Assert.Null(ExperienceWithheldEvent.From(Ring(1, 0x700, kind: 1), Values, Named));
        Assert.Null(ExperienceWithheldEvent.From(Ring(3, 0x700), Values, Named));
        Assert.Null(ExperienceWithheldEvent.From(Ring(1, 0x700, player: 0), Values, Named));
    }

    private static PlayerState _playerState;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int PlayerStatus(void* status)
    {
        new Span<byte>(status, 88).Clear();
        ((uint*)status)[1] = 1;  // PlayerSource.Records
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int PlayerOf(uint entity, void* player)
    {
        new Span<byte>(player, 224).Clear();  // kiln_players.h's KilnPlayer
        var fields = (uint*)player;
        fields[0] = 224;
        fields[1] = entity;
        fields[3] = (uint)_playerState;
        return 0;
    }

    [Fact]
    public void A_withheld_events_player_is_null_when_the_player_is_leaving_or_gone()
    {
        const BindingFlags hidden = BindingFlags.NonPublic | BindingFlags.Static;
        var field = typeof(Players).GetField("_table", hidden)!;
        var looked = typeof(Players).GetField("_looked", hidden)!;
        var saved = field.GetValue(null);
        var wasLooked = looked.GetValue(null);
        var t = (nint*)NativeMemory.AllocZeroed(112);  // kiln.players v1: header, status, list, get, ...
        t[1] = (nint)(delegate* unmanaged[Cdecl]<void*, int>)&PlayerStatus;
        t[3] = (nint)(delegate* unmanaged[Cdecl]<uint, void*, int>)&PlayerOf;
        try
        {
            field.SetValue(null, Pointer.Box(t, field.FieldType));
            var e = ExperienceWithheldEvent.From(Ring(1, 0x700), Values, Named)!;
            _playerState = PlayerState.InGame;
            Assert.NotNull(e.Player);
            _playerState = PlayerState.Leaving;
            Assert.Null(e.Player);
            field.SetValue(null, null);
            looked.SetValue(null, true);
            Assert.Null(e.Player);
        }
        finally
        {
            field.SetValue(null, saved);
            looked.SetValue(null, wasLooked);
            NativeMemory.Free(t);
        }
    }

    [Fact]
    public void A_withheld_events_name_is_never_empty_without_the_journal_or_the_catalog()
    {
        var (name, category) = ExperienceWithheldEvent.NameOf(0x1234, WithheldExperienceKind.QuestReward);   // no kiln.knowledge here
        Assert.False(string.IsNullOrEmpty(name));
        Assert.Contains("1234", name);
        Assert.Equal(KnowledgeCategory.Unknown, category);
        Assert.False(string.IsNullOrEmpty(ExperienceWithheldEvent.NameOf(0x1234, WithheldExperienceKind.Knowledge).Name));
    }

    [Fact]
    public void Experience_values_do_not_pick_an_arbitrary_balancing_resource()
    {
        const string first = "game:table_a", other = "game:table_b";
        RegistryReads.Override = new RegistryReadsFake().Entries(ExperienceValueTable.View, first, other)
            .Value(ExperienceValueTable.View, first, ExperienceValueTable.Field, new JsonArray(
                new JsonObject { ["source"] = "exploration", ["experienceValueId"] = 0xabc, ["experienceGain"] = 25 }))
            .Value(ExperienceValueTable.View, other, ExperienceValueTable.Field, new JsonArray(
                new JsonObject { ["source"] = "exploration", ["experienceValueId"] = 0xabc, ["experienceGain"] = 99 }));
        ExperienceValueTable.Reset();
        try
        {
            Assert.False(ExperienceValueTable.TryGet(0xabc, out var source, out var amount));
            Assert.Equal((ExperienceSource.None, 0u), (source, amount));
            Assert.Contains("multiple", ExperienceValueTable.Why);
        }
        finally { RegistryReads.Override = null; ExperienceValueTable.Reset(); }
    }

    [Fact]
    public void Malformed_experience_ids_are_not_truncated_into_real_ids()
    {
        var values = ExperienceValueTable.Parse(new JsonArray(
            new JsonObject { ["source"] = "exploration", ["experienceValueId"] = 0xabc + 0.5, ["experienceGain"] = 25 }));
        Assert.Empty(values);
    }

    [Fact]
    public void Experience_values_come_from_the_balancing_tables_view_once_a_generation_and_unread_ones_stay_unknown()
    {
        const string entry = "game:balancingtable_82706b40";
        var f = new RegistryReadsFake();
        f.Entries(ExperienceValueTable.View, entry)
         .Value(ExperienceValueTable.View, entry, ExperienceValueTable.Field, new JsonArray(
             new JsonObject { ["source"] = "exploration", ["experienceValueId"] = 0xabc, ["experienceGain"] = 25 },
             new JsonObject { ["source"] = "itemSetCompleted", ["experienceValueId"] = new JsonObject { ["value"] = 0xabd }, ["experienceGain"] = 300 },
             new JsonObject { ["source"] = 4, ["experienceValueId"] = 0xabe, ["experienceGain"] = 7 },
             new JsonObject { ["source"] = "dragonSlaying", ["experienceValueId"] = 0xabf, ["experienceGain"] = 9 },   // no name Kiln knows
             new JsonObject { ["source"] = "lore", ["experienceValueId"] = 0xac0 },                                     // no amount
             new JsonObject { ["source"] = "quest", ["experienceValueId"] = 0xabc, ["experienceGain"] = 99 }));         // the first counts
        RegistryReads.Override = f;
        ExperienceValueTable.Reset();
        try
        {
            Assert.True(ExperienceValueTable.TryGet(0xabc, out var s, out var a));
            Assert.Equal((ExperienceSource.Exploration, 25u), (s, a));
            Assert.True(ExperienceValueTable.TryGet(0xabd, out s, out a));
            Assert.Equal((ExperienceSource.ItemSetCompleted, 300u), (s, a));
            Assert.True(ExperienceValueTable.TryGet(0xabe, out s, out a));
            Assert.Equal((ExperienceSource.Combat, 7u), (s, a));
            Assert.False(ExperienceValueTable.TryGet(0xabf, out _, out _));
            Assert.False(ExperienceValueTable.TryGet(0xac0, out _, out _));
            Assert.False(ExperienceValueTable.TryGet(0x999, out _, out _));
            Assert.Equal("", ExperienceValueTable.Why);
            var reads = f.Asked;
            Assert.True(ExperienceValueTable.TryGet(0xabc, out _, out _));
            Assert.Equal(reads, f.Asked);   // read once a generation

            // a view that does not read the list: every amount unknown, with the reason
            f.Refuse(ExperienceValueTable.View, entry, ExperienceValueTable.Field, RegistryReads.Unavailable, "balancingTable.experienceValues: test refusal");
            f.Generation = 2;
            Assert.False(ExperienceValueTable.TryGet(0xabc, out _, out _));
            Assert.Contains("test refusal", ExperienceValueTable.Why);
            // before the registry stage: nothing read
            f.Generation = 0;
            Assert.False(ExperienceValueTable.TryGet(0xabc, out _, out _));
        }
        finally
        {
            RegistryReads.Override = null;
            ExperienceValueTable.Reset();
        }
    }
}
