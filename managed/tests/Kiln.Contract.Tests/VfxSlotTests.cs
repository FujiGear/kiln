// SPDX-License-Identifier: MIT
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Xunit;

namespace Kiln.Contract.Tests;

public sealed unsafe class VfxSlotTests : FakeTableTest
{
    private static int _plays;
    private static uint _slot;
    private static void* _type;
    private static NativeStr _typeName;
    private static (NativeStr Name, long Value)[] _values = [];

    private static NativeStr Text(string text)
    {
        var bytes = System.Text.Encoding.UTF8.GetBytes(text);
        var p = (byte*)NativeMemory.Alloc((nuint)bytes.Length);
        bytes.CopyTo(new Span<byte>(p, bytes.Length));
        return new NativeStr { Ptr = p, Len = (nuint)bytes.Length };
    }

    private void Reflect(params (string Name, long Value)[] values)
    {
        _type = Alloc<byte>();
        _typeName = Text(VfxSlots.Type);
        _values = values.Select(v => (Text(v.Name), v.Value)).ToArray();
        var t = Alloc<TypesNative.Table>();
        t->Header = new ServiceHeader { Size = (uint)sizeof(TypesNative.Table), Version = 1 };
        t->TypeByName = &ByName;
        t->TypeInfo = &Info;
        t->TypeEnum = &EnumValue;
        Backend.Tables["kiln.types"] = (nint)t;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void* ByName(NativeStr name) => name.ToString() == VfxSlots.Type ? _type : null;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Info(void* type, TypesNative.TypeInfo* info)
    {
        info->Name = info->QualifiedName = _typeName;
        info->TypeSize = 1;
        info->Kind = (byte)GameTypeKind.Enum;
        info->FieldCount = (uint)_values.Length;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int EnumValue(void* type, uint index, NativeStr* name, long* value)
    {
        if (index >= _values.Length) return 2;
        (*name, *value) = _values[index];
        return 0;
    }

    public VfxSlotTests()
    {
        // Warnings are process-wide in a game; each fake backend needs a fresh process's warning state.
        (typeof(VfxCore).GetField("WarnedAttachments", System.Reflection.BindingFlags.Static | System.Reflection.BindingFlags.NonPublic)
            ?.GetValue(null) as System.Collections.IDictionary)?.Clear();
        _plays = 0;
        var t = Alloc<VfxNative.Table>();
        t->Header = new ServiceHeader { Size = (uint)sizeof(VfxNative.Table), Version = 1 };
        t->GetStatus = &Status;
        t->Play = &Play;
        Swap(typeof(VfxNative), "_table", Box(t));
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Status(VfxNative.Status* s)
    {
        s->Flags = VfxNative.HasGuard | VfxNative.HasPlay;
        return VfxNative.Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static uint Play(ulong owner, VfxNative.Play* p)
    {
        _plays++;
        _slot = p->Slot;
        return 1;
    }

    [Fact]
    public void An_attachment_without_its_reflected_slot_never_reaches_native_play()
    {
        var h = VfxCore.PlayLocal(Guid.NewGuid(), VfxNative.On, default, null, 1, new EntityId(7), Slot.Head, default, -1, null);
        Assert.True(h.IsNone);
        Assert.Equal(0, _plays);
        Assert.Contains(Backend.Lines, l => l.Contains("keen::AttachmentSlot.Head", StringComparison.Ordinal));
    }

    [Fact]
    public void Repeated_attachment_refusals_warn_once_per_distinct_reason()
    {
        Reflect(("Root", 0));
        var vfx = Guid.NewGuid();
        for (var i = 0; i < 4; i++)
        {
            Assert.True(VfxCore.PlayLocal(vfx, VfxNative.On, default, null, 1, new EntityId(7), Slot.Head, default, -1, null).IsNone);
            Assert.True(VfxCore.PlayLocal(vfx, VfxNative.On, default, null, 1, new EntityId(7), Slot.Chest, default, -1, null).IsNone);
        }
        Assert.Equal(0, _plays);
        var warnings = Backend.Lines.Where(l => l.Contains("VFX attachment refused:", StringComparison.Ordinal)).ToArray();
        Assert.Equal(2, warnings.Length);
        Assert.Single(warnings, l => l.Contains("keen::AttachmentSlot.Head", StringComparison.Ordinal));
        Assert.Single(warnings, l => l.Contains("keen::AttachmentSlot.Chest", StringComparison.Ordinal));
        Assert.False(VfxCore.PlayLocal(vfx, VfxNative.On, default, null, 1, new EntityId(7), Slot.Root, default, -1, null).IsNone);
        Assert.False(VfxCore.PlayLocal(vfx, VfxNative.At, default, null, 1, EntityId.None, Slot.Root, default, 0, null).IsNone);
        Assert.Equal(2, _plays);
    }

    [Fact]
    public void A_different_refusal_reason_for_the_same_slot_gets_its_own_warning()
    {
        Reflect(("Head", -1));
        for (var i = 0; i < 3; i++)
            Assert.True(VfxCore.PlayLocal(Guid.NewGuid(), VfxNative.On, default, null, 1, new EntityId(7), Slot.Head, default, -1, null).IsNone);
        Reflect(("Root", 0));
        for (var i = 0; i < 3; i++)
            Assert.True(VfxCore.PlayLocal(Guid.NewGuid(), VfxNative.On, default, null, 1, new EntityId(7), Slot.Head, default, -1, null).IsNone);
        var warnings = Backend.Lines.Where(l => l.Contains("VFX attachment refused:", StringComparison.Ordinal)).ToArray();
        Assert.Equal(2, warnings.Length);
        Assert.Single(warnings, l => l.Contains("out-of-range", StringComparison.Ordinal));
        Assert.Single(warnings, l => l.Contains("has no", StringComparison.Ordinal));
        Assert.Equal(0, _plays);
    }

    [Fact]
    public void Concurrent_attachment_refusals_warn_once()
    {
        Reflect(("Root", 0));
        Assert.False(VfxSlots.TryNative(Slot.Head, out _, out _));  // warm the immutable map before concurrent reads
        Parallel.For(0, 32, _ =>
            Assert.True(VfxCore.PlayLocal(Guid.NewGuid(), VfxNative.On, default, null, 1, new EntityId(7), Slot.Head, default, -1, null).IsNone));
        Assert.Single(Backend.Lines, l => l.Contains("VFX attachment refused:", StringComparison.Ordinal));
        Assert.Equal(0, _plays);
    }

    [Theory]
    [InlineData(Slot.Root)]
    [InlineData(Slot.Head)]
    [InlineData(Slot.Chest)]
    [InlineData(Slot.Pelvis)]
    [InlineData(Slot.FootL)]
    [InlineData(Slot.FootR)]
    [InlineData(Slot.FootRL)]
    [InlineData(Slot.FootRR)]
    [InlineData(Slot.HandR)]
    [InlineData(Slot.HandL)]
    [InlineData(Slot.KneeR)]
    [InlineData(Slot.KneeL)]
    [InlineData(Slot.ArmL)]
    [InlineData(Slot.Block)]
    [InlineData(Slot.HandPalmR)]
    [InlineData(Slot.HandPalmL)]
    [InlineData(Slot.Generic00)]
    [InlineData(Slot.Generic01)]
    [InlineData(Slot.Generic02)]
    [InlineData(Slot.Generic03)]
    [InlineData(Slot.Generic04)]
    [InlineData(Slot.Generic05)]
    [InlineData(Slot.Generic06)]
    [InlineData(Slot.Generic07)]
    [InlineData(Slot.Generic08)]
    [InlineData(Slot.Generic09)]
    [InlineData(Slot.Generic10)]
    [InlineData(Slot.Generic11)]
    [InlineData(Slot.Generic12)]
    [InlineData(Slot.Generic13)]
    [InlineData(Slot.Generic14)]
    [InlineData(Slot.Generic15)]
    [InlineData(Slot.Generic16)]
    [InlineData(Slot.Generic17)]
    [InlineData(Slot.Generic18)]
    [InlineData(Slot.Generic19)]
    public void A_slot_is_mapped_by_name_not_by_its_public_or_relay_number(Slot slot)
    {
        Reflect((slot.ToString(), 200));
        var h = VfxCore.PlayLocal(Guid.NewGuid(), VfxNative.On, default, null, 1, new EntityId(7), slot, default, -1, null);
        Assert.False(h.IsNone);
        Assert.Equal(200u, _slot);
        Assert.Equal(1, _plays);
    }

    [Theory]
    [InlineData(-1)]
    [InlineData(256)]
    public void An_out_of_range_reflected_slot_never_plays(long value)
    {
        Reflect(("Head", value));
        Assert.True(VfxCore.PlayLocal(Guid.NewGuid(), VfxNative.On, default, null, 1, new EntityId(7), Slot.Head, default, -1, null).IsNone);
        Assert.Equal(0, _plays);
    }

    [Fact]
    public void One_missing_slot_holds_only_its_attachment_not_other_slots_or_position_playback()
    {
        Reflect(("Chest", 2));
        var vfx = Guid.NewGuid();
        Assert.True(VfxCore.PlayLocal(vfx, VfxNative.On, default, null, 1, new EntityId(7), Slot.Head, default, -1, null).IsNone);
        Assert.Equal(0, _plays);
        Assert.True(VfxCore.LocalAvailable);
        Assert.False(VfxCore.PlayLocal(vfx, VfxNative.On, default, null, 1, new EntityId(7), Slot.Chest, default, -1, null).IsNone);
        Assert.Equal(2u, _slot);
        Assert.False(VfxCore.PlayLocal(vfx, VfxNative.At, default, null, 1, EntityId.None, Slot.Root, default, 0, null).IsNone);
        Assert.Equal(2, _plays);
        Assert.True(VfxCore.LocalAvailable);
    }

    [Fact]
    public void The_slot_map_is_read_again_for_another_types_table()
    {
        // The map is kept per kiln.types type (plays ask per request): a new table must not reuse the old numbers.
        Reflect(("Head", 200), ("Chest", 201));
        Assert.True(VfxSlots.TryNative(Slot.Head, out var first, out _));
        Assert.True(VfxSlots.TryNative(Slot.Head, out var again, out _));
        Assert.Equal(200u, first);
        Assert.Equal(200u, again);
        Reflect(("Head", 202));
        Assert.True(VfxSlots.TryNative(Slot.Head, out var next, out _));
        Assert.Equal(202u, next);
        Assert.False(VfxSlots.TryNative(Slot.Chest, out _, out var why));
        Assert.Contains("keen::AttachmentSlot.Chest", why);
    }

    [Fact]
    public void A_missing_name_does_not_fall_back_to_the_compiled_number()
    {
        Reflect(("Root", 1));
        Assert.False(VfxSlots.TryNative(Slot.Head, out _, out var why));
        Assert.Contains("keen::AttachmentSlot.Head", why);
    }

    [Fact]
    public void Duplicate_names_are_refused()
    {
        Reflect(("Head", 1), ("Head", 2));
        Assert.False(VfxSlots.TryNative(Slot.Head, out _, out var why));
        Assert.Contains("ambiguous", why);
    }

    [Fact]
    public void Unknown_public_slot_ids_are_refused()
    {
        Reflect(("255", 1));
        Assert.False(VfxSlots.TryNative((Slot)255, out _, out var why));
        Assert.Contains("unknown Kiln VFX slot", why);
    }

    [Fact]
    public void The_relay_keeps_the_Kiln_slot_id_and_maps_on_the_receiving_client()
    {
        Reflect(("Generic19", 201));
        var h = VfxRelay.Loopback(Guid.NewGuid(), default, 1, new EntityId(7), Slot.Generic19, default, -1, null);
        Assert.False(h.IsNone);
        Assert.Equal(201u, _slot);
    }

    [Fact]
    public void An_unknown_relay_slot_does_not_silently_attach_to_Root()
    {
        Reflect(("Root", 0));
        var h = VfxRelay.Loopback(Guid.NewGuid(), default, 1, new EntityId(7), (Slot)255, default, -1, null);
        Assert.True(h.IsNone);
        Assert.Equal(0, _plays);
    }

    [Fact]
    public void A_position_play_does_not_need_attachment_reflection()
    {
        var h = VfxCore.PlayLocal(Guid.NewGuid(), VfxNative.At, default, null, 1, EntityId.None, Slot.Root, default, 0, null);
        Assert.False(h.IsNone);
        Assert.Equal(1, _plays);
    }
}
