// SPDX-License-Identifier: MIT
// The names of state/registry.json's rows (dev.32, owner 11-29 "option A"): kiln.registry's set_names (native/core/abi/services/
// kiln_registry.h, the table's tail since 0.2.0-dev.32) takes OnName, and kiln.content's report writer asks it once per entry of
// each report it writes, so the launcher's Conflicts page shows "Wood Logs" where the row's id is game:material_t1_wood_logs. The
// name is the one the entry's DisplayName gives (RegistryDisplayNames: Kiln.Api's resolver table, a singleton registry's own
// name). Kiln.Host starts it at the start's load order (RegistryHost.Run, by name, as DisplayNames starts its providers), so the
// file has names whichever mods load Kiln.Registry. Never throws into native code: any failure is no name, and the row keeps
// its id.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;

namespace Kiln.Registry;

internal static unsafe class RegistryReportNames
{
    internal const string Service = "kiln.registry";

    /// <summary>KilnRegistryApi up to set_names: the v1 members (88 bytes) as plain slots, then set_names at 88 (96 bytes).</summary>
    [StructLayout(LayoutKind.Sequential)]
    internal struct Table
    {
        public ServiceHeader Header;
        public nint Status, SchemaJson, FieldInfo, SubscribeStage, Submit, Read, Select, ReportJson, SubscribeReady, Unsubscribe;
        public delegate* unmanaged[Cdecl]<ulong, delegate* unmanaged[Cdecl]<NativeStr, NativeStr, byte*, nuint, nuint*, uint*, void*, int>, void*, int> SetNames;
    }

    /// <summary>The longest name in bytes (KILN_REGISTRY_NAME_MAX).</summary>
    internal const int NameMax = 255;
    private const int Ok = 0, ErrInvalidArgument = 1, ErrUnavailable = 3, ErrBufferTooSmall = 5;  // kiln_api.h KilnResult

    private static readonly object Gate = new();
    private static ulong _owner;
    private static bool _set;

    /// <summary>Hands OnName to kiln.registry's set_names once per process (Kiln.Host calls it at the stage's load order). False
    /// when there is nothing to hand it to: no kiln.registry table, an older one without set_names, no owner, or a refusal.</summary>
    internal static bool Register() => Register(Backend.Current);

    internal static bool Register(IKilnBackend backend)
    {
        lock (Gate)
        {
            if (_set) return true;
            try
            {
                var t = (Table*)backend.Service(Service, 1);
                if (t == null || t->Header.Size < (uint)sizeof(Table) || t->SetNames == null) return false;
                if (_owner == 0) _owner = backend.OwnerCreate("kiln.registry.names");
                if (_owner == 0) return false;
                return _set = t->SetNames(_owner, &OnName, null) == Ok;
            }
            catch (Exception e) when (e is not OutOfMemoryException)
            {
                return false;
            }
        }
    }

    /// <summary>Tests: forget the registration (the next Register asks the table again).</summary>
    internal static void ResetForTests()
    {
        lock (Gate)
        {
            _set = false;
            _owner = 0;
        }
    }

    /// <summary>KilnRegistryNameFn: entry <paramref name="id"/>'s name of <paramref name="registry"/> into buf (UTF-8, NUL), its
    /// length in *length and its source (Kiln.DisplayNameSource's number, KILN_REGISTRY_NAME_*) in *source.</summary>
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    internal static int OnName(NativeStr registry, NativeStr id, byte* buf, nuint cap, nuint* length, uint* source, void* user)
    {
        try
        {
            if (buf == null || length == null || source == null) return ErrInvalidArgument;
            return Fill(registry.ToString(), id.ToString(), new Span<byte>(buf, (int)Math.Min(cap, (nuint)(NameMax + 1))), length, source);
        }
        catch (Exception)
        {
            return ErrUnavailable;  // never into native code: no name, the row keeps its id
        }
    }

    // the name as the entry's DisplayName gives it, copied when it fits with its NUL
    internal static int Fill(string registry, string id, Span<byte> buf, nuint* length, uint* source)
    {
        if (registry.Length == 0 || id.Length == 0) return ErrInvalidArgument;
        var (name, from) = RegistryDisplayNames.Of(registry, id);  // the id as the report has it (no RegistryId check)
        if (string.IsNullOrEmpty(name)) return ErrUnavailable;
        var bytes = Encoding.UTF8.GetByteCount(name);
        *length = (nuint)bytes;
        if (bytes > NameMax || bytes + 1 > buf.Length) return ErrBufferTooSmall;
        Encoding.UTF8.GetBytes(name, buf);
        buf[bytes] = 0;
        *source = (uint)from;
        return Ok;
    }
}
