// SPDX-License-Identifier: MIT
// Mirror of native/core/abi/services/kiln_pins.h (kiln.pins v1, published by kiln-markers.dll): the current player's own
// map pins. Sizes and offsets are checked by Kiln.Markers.Tests (PinsAbiTests) against the header's v1 layouts.
using System.Runtime.InteropServices;

namespace Kiln;

internal static unsafe class PinsNative
{
    public const string Service = "kiln.pins";
    public const uint Version = 1;

    // KilnResult (kiln_api.h)
    public const int Ok = 0, InvalidArgument = 1, NotFound = 2, Unavailable = 3, WrongThread = 4, BufferTooSmall = 5, Revoked = 6;

    // KilnPinsStatus.capabilities
    public const uint Read = 1, Events = 2, Create = 4, Remove = 8;

    // KilnPinEvent.kind
    public const uint Added = 1, Changed = 2, Removed = 3, Reset = 4;

    // KilnPinResult.status
    public const uint Accepted = 0, StatusNotFound = 1, Full = 2, NotReady = 3, Cancelled = 4, GameRefused = 5;

    /// <summary>The engine's pool: no snapshot holds more (kiln_pins.h, docs/kiln/services/pins.md).</summary>
    public const int MaxPins = 1024;

    /// <summary>A name's most bytes (KilnPin.name).</summary>
    public const int MaxName = 128;

    /// <summary>2^32: one metre in signed 32.32 fixed point.</summary>
    public const double OneMetre = 4294967296.0;

    [StructLayout(LayoutKind.Sequential)]
    public struct Pin
    {
        public uint Size, Reserved;
        public ulong Id;
        public long X, Y, Z;
        public uint Type;
        public byte Colour, NameLen;
        public ushort Reserved2;
        public fixed byte Name[128];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Event
    {
        public uint Size, Kind;
        public ulong Sequence;
        public Pin Before, After;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Status
    {
        public uint Size, Capabilities, Epoch, Generation, Count, Reserved;
        public ulong Sequence;
        public fixed byte Detail[256];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Result
    {
        public uint Size, Status;
        public ulong Ticket;
        public uint NativeResult, Reserved;
        public Pin Pin;
        public fixed byte Reason[256];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Table
    {
        public ServiceHeader Header;
        public delegate* unmanaged[Cdecl]<Status*, int> Status;
        public delegate* unmanaged[Cdecl]<Pin*, uint, uint*, int> Snapshot;
        public delegate* unmanaged[Cdecl]<ulong, delegate* unmanaged[Cdecl]<Event*, void*, void>, void*, ulong*, int> Subscribe;
        public delegate* unmanaged[Cdecl]<ulong, int> Unsubscribe;
        public delegate* unmanaged[Cdecl]<ulong, Pin*, delegate* unmanaged[Cdecl]<Result*, void*, void>, void*, ulong*, int> Create;
        public delegate* unmanaged[Cdecl]<ulong, ulong, delegate* unmanaged[Cdecl]<Result*, void*, void>, void*, ulong*, int> Remove;
    }

    private static Table* _table;

    /// <summary>The service's table (header.size covers v1), or null. Looked up again while it is missing.</summary>
    public static Table* T => _table != null ? _table : (_table = Services.Get<Table>(Service, Version));

    /// <summary>Tests: look the table up again.</summary>
    internal static void Forget() => _table = null;

    /// <summary>Signed 32.32 fixed-point metres as stored, in metres: the value / 2^32 (exact while |raw| &lt; 2^53, the
    /// nearest double beyond).</summary>
    public static double Metres(long raw) => raw / OneMetre;

    /// <summary>Metres as signed 32.32 fixed point, to the nearest 2^-32 m (ties to even): false for NaN, an infinity or a
    /// value outside [-2^31, 2^31) metres, which int64 32.32 cannot hold.</summary>
    public static bool ToFixed(double metres, out long raw)
    {
        raw = 0;
        if (!double.IsFinite(metres)) return false;
        var scaled = Math.Round(metres * OneMetre, MidpointRounding.ToEven);  // a power of two: the product itself is exact
        if (!(scaled >= -9223372036854775808.0 && scaled < 9223372036854775808.0)) return false;
        raw = (long)scaled;
        return true;
    }

    /// <summary>A copied native record as a <see cref="Kiln.Pin"/>: its name is the UTF-8 of its name_len bytes (at most
    /// 128; an embedded zero byte is kept).</summary>
    public static Kiln.Pin PinOf(Pin* p)
    {
        var n = Math.Min((int)p->NameLen, MaxName);
        var name = n == 0 ? "" : System.Text.Encoding.UTF8.GetString(p->Name, n);
        return new Kiln.Pin(new PinId(p->Id), new WorldPosition(Metres(p->X), Metres(p->Y), Metres(p->Z)), p->Type, (PinColour)p->Colour, name);
    }
}
