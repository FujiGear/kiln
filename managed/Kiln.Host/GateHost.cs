// SPDX-License-Identifier: MIT
// The Gate's owner table (review of G5a): Kiln.Host introduces each mod's native owner to the Gate when it makes it, through
// the core's kiln.internal.gate (native/core/src/gate_internal.h, owner_info), which the managed host's KilnApi resolves since
// G5a. The Gate otherwise learns of an owner only when that owner first calls it, so a hot reload's new instance that had not
// called it yet (a mod that wrote memory at world start or on a command) counted as gone one turn after the reload ended:
// the old instance's one-time writes and raw writes (Memory.Write) were reverted as an unload's. Introduced, the new
// instance is the same mod come back: its old values stay, and its later real removal reverts them (owner decision D11).
using System.Runtime.InteropServices;

namespace Kiln.Host;

internal static unsafe class GateHost
{
    public const string Name = "kiln.internal.gate";
    public const uint Version1 = 1;  // KILN_GATE_INTERNAL_VERSION: an exact version (the core's own table)

    /// <summary>kiln.internal.gate v1 (112 bytes) up to owner_info at offset 48, the one member Kiln.Host calls; field order
    /// is the table's.</summary>
    [StructLayout(LayoutKind.Sequential)]
    internal struct Table
    {
        public uint Size, Version;
        public uint KindDescSize, BindWriteSize;
        public void* RegisterKind, UnregisterKind, Note, Foreign;
        public delegate* unmanaged[Cdecl]<ulong, OwnerInfo*, int> OwnerInfoFn;
    }

    /// <summary>KilnGateOwnerInfo (312 bytes): size in; generation, kind, side, host, mod[128], label[160] out.</summary>
    [StructLayout(LayoutKind.Sequential, Size = 312)]
    internal struct OwnerInfo
    {
        public uint Size, Generation, Kind, Side;
        public ulong Host;
    }

    /// <summary>Tells the Gate about a mod's new native owner (owner_info makes its row). Never throws: without the core's
    /// table (no core, a core without the Gate, another build) nothing is told and the Gate learns of the owner at its
    /// first call, as before.</summary>
    public static void Introduce(IHostServices host, ulong owner, string modId)
    {
        if (owner == 0) return;
        try
        {
            var t = (Table*)host.Service(Name, Version1);
            if (t == null || t->Version != Version1 || t->Size < (uint)sizeof(Table) || t->OwnerInfoFn == null) return;
            var info = new OwnerInfo { Size = (uint)sizeof(OwnerInfo) };
            var rc = t->OwnerInfoFn(owner, &info);
            if (rc != KilnAbi.Ok)
                host.Log(LogLevel.Warn, $"mod {modId}: the Gate did not take its owner ({rc}): a hot reload may revert its live values");
        }
        catch (Exception e)
        {
            host.Log(LogLevel.Warn, $"mod {modId}: the Gate was not told of its owner: {e.GetType().Name}: {e.Message}");
        }
    }
}
