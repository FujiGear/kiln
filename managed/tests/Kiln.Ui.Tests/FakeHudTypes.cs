// SPDX-License-Identifier: MIT
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;

namespace Kiln.FakeUi;

/// <summary>A real kiln.types ABI prefix for HUD boundary tests. No game or production override.</summary>
internal sealed unsafe class FakeHudTypes
{
    // Mirrors kiln_types.h through type_enum, so these tests need no access to Kiln.Api internals.
    [StructLayout(LayoutKind.Sequential)]
    private struct Table
    {
        public uint Size, Version;
        public nint Status;
        public delegate* unmanaged[Cdecl]<uint> Count;
        public nint At, ByHash;
        public delegate* unmanaged[Cdecl]<NativeStr, void*> ByName;
        public delegate* unmanaged[Cdecl]<void*, Info*, int> GetInfo;
        public nint Field;
        public delegate* unmanaged[Cdecl]<void*, uint, NativeStr*, long*, int> Enum;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Info
    {
        public uint Size, Index;
        public NativeStr Name, QualifiedName;
        public uint TypeSize;
        public ushort Alignment;
        public byte Kind, Flags;
        public uint Hash, FieldCount;
        public void* Inner, Defaults;
    }

    private static readonly Dictionary<nint, (NativeStr Name, long Value)[]> Rows = [];
    private static readonly NativeStr TypeName = Text("keen::HudScreenType");
    internal static readonly FakeHudTypes Default = new(Enum.GetValues<HudScreen>().Select(h => (h.ToString(), (long)h)).ToArray());
    private static nint _active;
    private readonly nint _handle;
    private readonly Table* _table;

    internal FakeHudTypes(params (string Name, long Value)[] values)
    {
        _handle = (nint)NativeMemory.Alloc(1);
        Rows[_handle] = values.Select(v => (Text(v.Name), v.Value)).ToArray();
        // Reserve the rest of the v1 table too; Services.Get validates its complete header size.
        _table = (Table*)NativeMemory.AllocZeroed(512);
        _table->Size = 512;
        _table->Version = 1;
        _table->Count = &Count;
        _table->ByName = &ByName;
        _table->GetInfo = &GetInfo;
        _table->Enum = &EnumValue;
    }

    internal static nint DefaultTable => Default.Pointer;
    internal nint Pointer { get { _active = _handle; return (nint)_table; } }

    private static NativeStr Text(string text)
    {
        var bytes = Encoding.UTF8.GetBytes(text);
        var p = (byte*)NativeMemory.Alloc((nuint)bytes.Length);
        bytes.CopyTo(new Span<byte>(p, bytes.Length));
        return new NativeStr { Ptr = p, Len = (nuint)bytes.Length };
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static uint Count() => 1;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void* ByName(NativeStr name) => name.ToString() == "keen::HudScreenType" ? (void*)_active : null;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int GetInfo(void* type, Info* info)
    {
        info->Name = info->QualifiedName = TypeName;
        info->TypeSize = 1;
        info->Kind = (byte)GameTypeKind.Enum;
        info->FieldCount = (uint)Rows[(nint)type].Length;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int EnumValue(void* type, uint index, NativeStr* name, long* value)
    {
        var rows = Rows[(nint)type];
        if (index >= rows.Length) return 2;
        (*name, *value) = rows[index];
        return 0;
    }
}

internal sealed class HudReflectionBackend(IKilnBackend inner, FakeHudTypes? types) : IKilnBackend
{
    public string Version => inner.Version;
    public bool IsTickThread => inner.IsTickThread;
    public bool HasFeature(string name) => inner.HasFeature(name);
    public void Log(ulong owner, LogLevel level, string text) => inner.Log(owner, level, text);
    public nint Service(string name, uint minVersion) => name == "kiln.types" ? types?.Pointer ?? 0 : inner.Service(name, minVersion);
}
