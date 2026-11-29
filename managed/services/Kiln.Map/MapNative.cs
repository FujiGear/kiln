// SPDX-License-Identifier: MIT
// Mirrors of native/core/abi/services/kiln_map.h (kiln.map v1, the core) and kiln_markers_map.h (kiln.markers.map v1,
// kiln-markers.dll). Sizes are checked by Kiln.Map.Tests (AbiTests) against the headers' v1 layouts.
using System.Runtime.InteropServices;

namespace Kiln;

internal static unsafe class MapNative
{
    public const string Service = "kiln.map";
    public const string MarkersService = "kiln.markers.map";
    public const uint Version = 1, MarkersVersion = 1;
    public const int Ok = 0, InvalidArgument = 1, Unavailable = 3;

    // KilnMapView.flags
    public const uint FlagOpen = 1, FlagClip = 2, FlagPixels = 4, FlagCursor = 8;

    [StructLayout(LayoutKind.Sequential)]
    public struct View
    {
        public uint Size, Flags;
        public ulong Frame, Session, CaptureMs, AgeMs;
        public float MapX, MapY, MapWidth, MapHeight;
        public float ClipX, ClipY, ClipWidth, ClipHeight;
        public float WorldWidth, WorldDepth, Zoom, CursorX, CursorZ;
        public float ViewportX, ViewportY, ViewportWidth, ViewportHeight, PixelsPerUnit, CanvasWidth, CanvasHeight;
        public uint HudScreen, Reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Table
    {
        public ServiceHeader Header;
        public delegate* unmanaged[Cdecl]<View*, int> ReadView;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct MarkerRow
    {
        public uint Size, Source, IconType, Reserved;
        public double X, Y, Z;
        public fixed byte Owner[65];
        public fixed byte Key[65];
        public fixed byte Pad[6];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct MarkersTable
    {
        public ServiceHeader Header;
        public delegate* unmanaged[Cdecl]<MarkerRow*, uint, uint*, ulong*, int> Rows;
    }

    private static Table* _table;
    private static MarkersTable* _markers;

    /// <summary>kiln.map's table (header.size covers v1), or null. Looked up again while it is missing.</summary>
    public static Table* T => _table != null ? _table : (_table = Services.Get<Table>(Service, Version));

    /// <summary>kiln.markers.map's table, or null (no kiln-markers.dll, a dedicated server).</summary>
    public static MarkersTable* Markers => _markers != null ? _markers : (_markers = Services.Get<MarkersTable>(MarkersService, MarkersVersion));

    /// <summary>Tests: the view and marker rows to answer with instead of the native tables (null = native).</summary>
    internal static Func<MapViewData?>? ViewOverride;
    internal static Func<IReadOnlyList<MapMarkerRow>>? MarkersOverride;

    /// <summary>The native view of the last completed UI frame; null when kiln.map is not here or answers unavailable.</summary>
    public static MapViewData? ReadView()
    {
        if (ViewOverride is { } o) return o();
        var t = T;
        if (t == null || t->ReadView == null) return null;
        View v = default;
        v.Size = (uint)sizeof(View);
        if (t->ReadView(&v) != Ok) return null;
        return new MapViewData(v.Flags, v.Frame, v.Session, v.AgeMs,
            new MapRect(v.MapX, v.MapY, v.MapWidth, v.MapHeight), new MapRect(v.ClipX, v.ClipY, v.ClipWidth, v.ClipHeight),
            v.WorldWidth, v.WorldDepth, v.Zoom, v.CursorX, v.CursorZ,
            new MapRect(v.ViewportX, v.ViewportY, v.ViewportWidth, v.ViewportHeight), v.PixelsPerUnit, v.HudScreen);
    }

    /// <summary>The Kiln markers on the map at the last client step (empty without kiln.markers.map).</summary>
    public static IReadOnlyList<MapMarkerRow> ReadMarkers()
    {
        if (MarkersOverride is { } o) return o();
        var t = Markers;
        if (t == null || t->Rows == null) return [];
        uint count = 0;
        ulong step = 0;
        if (t->Rows(null, 0, &count, &step) != Ok || count == 0) return [];
        var rows = new MarkerRow[Math.Min(count, 1024u)];
        rows[0].Size = (uint)sizeof(MarkerRow);
        fixed (MarkerRow* p = rows)
            if (t->Rows(p, (uint)rows.Length, &count, &step) != Ok) return [];
        var n = (int)Math.Min(count, (uint)rows.Length);
        var list = new List<MapMarkerRow>(n);
        for (var i = 0; i < n; i++)
        {
            ref var r = ref rows[i];
            fixed (byte* owner = r.Owner, key = r.Key)
                list.Add(new MapMarkerRow((MarkerSource)r.Source, r.IconType, new WorldPosition(r.X, r.Y, r.Z),
                    Text(owner, 64), Text(key, 64)));
        }
        return list;
    }

    /// <summary>A NUL-terminated UTF-8 field of at most <paramref name="max"/> bytes.</summary>
    private static string Text(byte* p, int max)
    {
        var n = 0;
        while (n < max && p[n] != 0) n++;
        return n == 0 ? "" : System.Text.Encoding.UTF8.GetString(p, n);
    }

    internal static void Forget()
    {
        _table = null;
        _markers = null;
    }
}

/// <summary>kiln.map's numbers for one UI frame, in the game's UI units (the native view, before the client's
/// pixels).</summary>
internal sealed record MapViewData(uint Flags, ulong Frame, ulong Session, ulong AgeMs, MapRect Map, MapRect Clip,
    float WorldWidth, float WorldDepth, float Zoom, float CursorX, float CursorZ, MapRect Viewport, float PixelsPerUnit,
    uint HudScreen)
{
    public bool Open => (Flags & MapNative.FlagOpen) != 0;
    public bool HasClip => (Flags & MapNative.FlagClip) != 0;
    public bool HasPixels => (Flags & MapNative.FlagPixels) != 0;
    public bool HasCursor => (Flags & MapNative.FlagCursor) != 0;
}

/// <summary>One Kiln marker on the map at the last client step (kiln.markers.map).</summary>
internal sealed record MapMarkerRow(MarkerSource Source, uint Icon, WorldPosition Position, string Owner, string Key);
