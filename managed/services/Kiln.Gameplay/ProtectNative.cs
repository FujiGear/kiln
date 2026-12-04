// SPDX-License-Identifier: MIT
// Mirror of native/core/abi/services/kiln_gameplay_protect.h (v1): host kinds, zone kinds, protected objects.
using System.Runtime.InteropServices;

namespace Kiln;

internal static unsafe class ProtectNative
{
    public const string Name = "kiln.gameplay.protect";
    public const uint Version = 1;
    public const int Ok = 0, ErrInvalidArgument = 1, ErrNotFound = 2, ErrUnavailable = 3, ErrWrongThread = 4, ErrBufferTooSmall = 5;
    public const uint AllowAdmins = 1;
    public const uint NoSlot = 0xFFFFFFFF;

    [StructLayout(LayoutKind.Sequential)]
    public struct Object
    {
        public uint Size, Entity, Deny, Flags;
        public ulong* Allowed;
        public uint AllowedCount, SlotCount;
        public uint* Slots;
        public NativeStr Name;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Status
    {
        public uint Size;
        public byte Transfer, ContainerOps, AltarActions, Kinds, Objects, ObjectsClient, RankedZones, R1;  // RankedZones since 0.2.0-dev.32.16
        public uint ObjectCount, ObjectActive;
        public ulong TransfersSeen, TransfersCanceled, OpsSeen, OpsCanceled, AltarSeen, AltarCanceled, ObjectDenied;
        public fixed byte Reason[256];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Table
    {
        public ServiceHeader Header;
        public delegate* unmanaged[Cdecl]<uint, uint, int> ZoneKinds;
        public delegate* unmanaged[Cdecl]<ulong, Object*, uint*, int> ObjectAdd;
        public delegate* unmanaged[Cdecl]<uint, Object*, int> ObjectUpdate;
        public delegate* unmanaged[Cdecl]<uint, int> ObjectRemove;
        public delegate* unmanaged[Cdecl]<uint, uint, uint, uint, uint*, byte> ObjectDenies;
        public delegate* unmanaged[Cdecl]<uint, uint> ObjectActive;
        public delegate* unmanaged[Cdecl]<uint, uint> KindOf;
        public delegate* unmanaged[Cdecl]<Status*, int> GetStatus;
        // since 0.2.0-dev.32.17 (check the header size: Has)
        public delegate* unmanaged[Cdecl]<uint, uint, uint, uint*, uint*, byte> HostDenies;
        public delegate* unmanaged[Cdecl]<uint, uint> DeniesAny;
    }

    /// <summary>True when the native table is long enough to hold <paramref name="field"/> (a later addition).</summary>
    public static bool Has(Table* t, void* field) => t != null && (byte*)field - (byte*)t + sizeof(nint) <= t->Header.Size;

    static ProtectNative()
    {
        if (sizeof(Object) != 56) throw new InvalidOperationException($"Kiln.Gameplay: protected object struct is {sizeof(Object)} bytes, expected 56");
        if (sizeof(Status) != 336) throw new InvalidOperationException($"Kiln.Gameplay: protect status is {sizeof(Status)} bytes, expected 336");
    }

    private static Table* _t;

    /// <summary>The table, or null when kiln.gameplay.protect is not there (a kiln-gameplay.dll older than 0.2.0-dev.31.33).</summary>
    public static Table* T => _t != null ? _t : _t = Services.Get<Table>(Name, Version);

    public static Status? Read()
    {
        var t = T;
        if (t == null || t->GetStatus == null) return null;
        var s = new Status { Size = (uint)sizeof(Status) };
        return t->GetStatus(&s) == Ok ? s : null;
    }

    public static string Reason(Status s)
    {
        var p = s.Reason;
        var n = 0;
        while (n < 256 && p[n] != 0) n++;
        return System.Text.Encoding.UTF8.GetString(p, n);
    }
}
