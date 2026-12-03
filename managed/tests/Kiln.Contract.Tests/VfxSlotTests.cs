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
    public void A_position_play_does_not_need_attachment_reflection()
    {
        var h = VfxCore.PlayLocal(Guid.NewGuid(), VfxNative.At, default, null, 1, EntityId.None, Slot.Root, default, 0, null);
        Assert.False(h.IsNone);
        Assert.Equal(1, _plays);
    }
}
