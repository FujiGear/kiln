// SPDX-License-Identifier: MIT
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;

namespace Kiln.Blocks.Tests;

/// <summary>The named description of the 24-byte ImpactVariable records these native-call fixtures create.</summary>
internal sealed unsafe class ImpactReflection : IKilnBackend, IDisposable
{
    private readonly IKilnBackend _previous = Backend.Current;
    private const long HandleBase = 0x61aa0000;
    private static readonly string[] Names = ["keen::ImpactVariable", "keen::uint16", "keen::uint32", "keen::HashKey32"];
    private static readonly NativeStr[] TypeNames = Names.Select(Text).ToArray();
    private static readonly NativeStr[] FieldNames = new[] { "size", "offsetInBytes", "type", "value" }.Select(Text).ToArray();
    private static readonly TypesNative.Table* Table = Create();

    internal ImpactReflection() => Backend.Current = this;
    public string Version => _previous.Version;
    public bool IsTickThread => _previous.IsTickThread;
    public bool HasFeature(string name) => _previous.HasFeature(name);
    public void Log(ulong owner, LogLevel level, string text) => _previous.Log(owner, level, text);
    public ulong OwnerCreate(string id) => _previous.OwnerCreate(id);
    public bool CanRevokeOwners => _previous.CanRevokeOwners;
    public void OwnerRevoke(ulong owner) => _previous.OwnerRevoke(owner);
    public nint Service(string name, uint version) => name == "kiln.types" && version <= 1 ? (nint)Table : _previous.Service(name, version);
    public void Dispose()
    {
        if (ReferenceEquals(Backend.Current, this)) Backend.Current = _previous;
    }

    private static NativeStr Text(string text)
    {
        var bytes = Encoding.UTF8.GetBytes(text);
        var p = (byte*)NativeMemory.Alloc((nuint)bytes.Length);
        bytes.CopyTo(new Span<byte>(p, bytes.Length));
        return new NativeStr { Ptr = p, Len = (nuint)bytes.Length };
    }

    private static TypesNative.Table* Create()
    {
        var t = (TypesNative.Table*)NativeMemory.AllocZeroed((nuint)sizeof(TypesNative.Table));
        t->Header = new ServiceHeader { Size = (uint)sizeof(TypesNative.Table), Version = 1 };
        t->TypeCount = &Count;
        t->TypeAt = &At;
        t->TypeByName = &Find;
        t->TypeInfo = &Info;
        t->TypeField = &Field;
        return t; // static fixture data: cached GameType handles remain valid for the test process
    }

    private static int Index(void* handle) => (int)((long)handle - HandleBase);
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static uint Count() => 4;
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void* At(uint index) => index < 4 ? (void*)(HandleBase + index) : null;
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void* Find(NativeStr name)
    {
        var index = Array.IndexOf(Names, name.ToString());
        return index < 0 ? null : (void*)(HandleBase + index);
    }
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Info(void* handle, TypesNative.TypeInfo* info)
    {
        var i = Index(handle);
        if ((uint)i >= 4) return 2;
        info->Name = info->QualifiedName = TypeNames[i];
        info->TypeSize = i == 0 ? 24u : i == 1 ? 2u : 4u;
        info->Kind = (byte)(i == 0 || i == 3 ? GameTypeKind.Struct : i == 1 ? GameTypeKind.U16 : GameTypeKind.U32);
        info->FieldCount = i == 0 ? 3u : i == 3 ? 1u : 0u;
        return 0;
    }
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Field(void* handle, uint index, TypesNative.TypeField* field)
    {
        var i = Index(handle);
        if (i == 0 && index < 3)
        {
            field->Name = FieldNames[index];
            field->Type = (void*)(HandleBase + (index < 2 ? 1 : 3));
            field->Offset = index == 0 ? 12u : index == 1 ? 14u : 8u;
            return 0;
        }
        if (i == 3 && index == 0)
        {
            field->Name = FieldNames[3];
            field->Type = (void*)(HandleBase + 2);
            field->Offset = 0;
            return 0;
        }
        return 2;
    }
}
