// SPDX-License-Identifier: MIT
// A fake kiln.build native table (native/core/abi/services/kiln_build.h) for this test process, so Kiln.Build's own
// managed code runs offline: Build.Read, Build.Write and Build.WriteIfUnchanged with their real BuildEditingEvent and
// BuildEditEvent. The test kit has no fake of kiln.build; this one models only ready, read and write_cells on flat ground
// (stone below y 100, air above) and is published under the kit's backend the first time a test asks for it.
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln;

namespace TerrainTests;

internal static unsafe class FakeBuildTable
{
    public const int GroundY = 100;

    private const int Ok = 0, Unavailable = 3;
    private const uint RChanged = 1u << 0, RVerified = 1u << 1;

    [StructLayout(LayoutKind.Sequential)]
    private struct Table
    {
        public uint Size, Version;
        public delegate* unmanaged[Cdecl]<void*, int> GetStatus;
        public delegate* unmanaged[Cdecl]<void*, int> GetGrid;
        public delegate* unmanaged[Cdecl]<int*, uint*, int> Ready;
        public delegate* unmanaged[Cdecl]<int*, uint*, ushort*, nuint, int> Read;
        public delegate* unmanaged[Cdecl]<WriteArgs*, ResultArgs*, int> WriteCells;
        // shape_box, shape, prop_place, prop_remove, props_in_box, prop_info, bases, item_material, item_template, keep,
        // release: never reached by these tests
        public fixed ulong Rest[23]; // allocate the optional rows through zone_query (232 bytes), normally advertise the original 136-byte prefix
    }

    // KilnBuildWrite (72 bytes)
    [StructLayout(LayoutKind.Sequential)]
    private struct WriteArgs
    {
        public uint Size, Flags;
        public fixed int Origin[3];
        public fixed uint Dims[3];
        public ushort* Cells;
        public byte* Mask;
        public uint Actor, Reserved;
        public byte* OriginMod;
        public nuint OriginModLength;
    }

    // KilnBuildResult (56 bytes)
    [StructLayout(LayoutKind.Sequential)]
    private struct ResultArgs
    {
        public uint Size, Flags;
        public ulong CellsChanged;
        public uint BlocksWritten, Zone;
        public fixed int BoxOrigin[3];
        public fixed uint BoxDims[3];
        public double Milliseconds;
    }

    private static readonly object Lock = new();
    private static readonly Dictionary<(int, int, int), ushort> Cells = new();
    private static bool _loaded = true;
    private static int _commits;
    private static Table* _table;

    /// <summary>Publishes the table for this process (once). Kiln.Build keeps the first table pointer it was given, so
    /// this must run before anything in the process asked for kiln.build: these tests are the only ones that do.</summary>
    public static void Use()
    {
        lock (Lock)
        {
            // the templates' own scales as game data has them (kiln.gamedata is not in the test kit): TemplateScales, else 1
            Build.TemplateScale = static g => { lock (Lock) return TemplateScales.TryGetValue(g, out var s) ? s : 1f; };
            // no prop holds items unless a test says so (FakeJournalItems.ContainerTemplates)
            JournalItems.IO = new FakeJournalItems();
            if (_table != null) return;
            Assert(sizeof(WriteArgs) == 72 && sizeof(ResultArgs) == 56, "the mirrors of KilnBuildWrite and KilnBuildResult");
            var t = (Table*)NativeMemory.AllocZeroed((nuint)sizeof(Table));
            t->Size = 136;
            t->Version = 1;
            t->GetStatus = &Unavailable1;
            t->GetGrid = &GridFn;
            *((nint*)((byte*)t + 64)) = (nint)(delegate* unmanaged[Cdecl]<byte*, uint*, int>)&PlaceFn;
            *((nint*)((byte*)t + 72)) = (nint)(delegate* unmanaged[Cdecl]<uint, int>)&RemoveFn;
            *((nint*)((byte*)t + 88)) = (nint)(delegate* unmanaged[Cdecl]<uint, byte*, int>)&InfoFn;
            // props_in_box (since 0.2.0-dev.32.18, BuildKeepFilledTests: a paste's ClearProps lists the props in its box)
            *((nint*)((byte*)t + 80)) = (nint)(delegate* unmanaged[Cdecl]<Vec, Vec, uint, byte*, nuint, nuint*, int>)&PropsInBoxFn;
            t->Ready = &ReadyFn;
            t->Read = &ReadFn;
            t->WriteCells = &WriteFn;
            *((nint*)((byte*)t + 96)) = (nint)(delegate* unmanaged[Cdecl]<BuildNative.Base*, nuint, nuint*, int>)&BasesFn;
            var kit = typeof(Kiln.TestKit.KilnHarness).Assembly.GetType("Kiln.TestKit.KitBackend", throwOnError: true)!;
            var backend = kit.GetProperty("Instance", BindingFlags.Public | BindingFlags.Static)!.GetValue(null)!;
            kit.GetMethod("RegisterTable", BindingFlags.Public | BindingFlags.Instance)!.Invoke(backend, ["kiln.build", (nint)t]);
            _table = t;
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Vec { public double X, Y, Z; }
    public static uint BlockRequestSize, BlockFlags, FindFlags;
    /// <summary>KilnBuildWrite.flags of the last write_cells call.</summary>
    public static uint LastWriteFlags;
    /// <summary>Cells the last write_cells call addressed (every cell without a mask, else the mask's true cells).</summary>
    public static long LastWriteAddressed;
    /// <summary>prop_info answers "not found" while set (a prop not queryable right after it was placed).</summary>
    public static bool HidePropInfo;
    internal static IReadOnlyList<PlayerBase> WaterBases = [];
    internal static bool BaseReadsAvailable = true;
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int BasesFn(BuildNative.Base* data, nuint capacity, nuint* count)
    {
        if (!BaseReadsAvailable) return Unavailable;
        *count = (nuint)WaterBases.Count;
        for (var i = 0; i < Math.Min((int)capacity, WaterBases.Count); i++)
        {
            var b = WaterBases[i];
            data[i].Altar = b.Altar.Value; data[i].Center = new(b.Center);
            data[i].Half = new(b.Half.X, b.Half.Y, b.Half.Z);
        }
        return data == null || capacity >= *count ? Ok : BuildNative.BufferTooSmall;
    }
    public static bool FailAfterFirstCell, FailWrites;
    public static double TerrainScale, TerrainExpiry, SphereRadius, SphereMargin, SphereMinimum;
    public static byte SelectionFirst;
    public static uint BreakRefusalCode;
    public static bool BreakWriterVerified = true;
    public static void BlockRows(bool enabled)
    {
        BreakRefusalCode = 0; BreakWriterVerified = true;
        Use(); _table->Size = enabled ? 184u : 136u;
        *((nint*)((byte*)_table + 160)) = (nint)(delegate* unmanaged[Cdecl]<Vec, byte*, int>)&BlockAtFn;
        *((nint*)((byte*)_table + 168)) = (nint)(delegate* unmanaged[Cdecl]<Vec, Vec, uint, byte*, int>)&FindWallFn;
        *((nint*)((byte*)_table + 176)) = (nint)(delegate* unmanaged[Cdecl]<byte*, byte*, int>)&BreakBoxFn;
    }
    /// <summary>Advertises the table through zone_query (since 0.2.0-dev.32.17, 232 bytes) or back the original prefix.</summary>
    public static void ZoneRows(bool enabled)
    {
        ZoneAnswer = 0; ZoneCode = Ok; ZoneCalls = 0;
        Use(); _table->Size = enabled ? 232u : 136u;
        *((nint*)((byte*)_table + 224)) = (nint)(delegate* unmanaged[Cdecl]<byte*, int>)&ZoneQueryFn;
    }
    /// <summary>What zone_query answers (KILN_BUILD_ZONE_* bits) and returns.</summary>
    public static uint ZoneAnswer;
    public static int ZoneCode;
    /// <summary>zone_query's last request: size, then no-build min/max and bounds min/max (x, y, z each).</summary>
    public static uint ZoneSize;
    public static double[] ZoneBoxes = new double[12];
    public static int ZoneCalls;
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ZoneQueryFn(byte* q)
    {
        ZoneCalls++;
        ZoneSize = *(uint*)q;
        for (var i = 0; i < 12; i++) ZoneBoxes[i] = *(double*)(q + 8 + 8 * i);
        *(uint*)(q + 4) = ZoneCode == Ok ? ZoneAnswer : 0;
        return ZoneCode;
    }
    private static int BlockInfoFn(byte* p)
    {
        new Span<byte>(p + 4, 60).Clear();
        *(uint*)(p + 8) = 2; *(uint*)(p + 12) = 143; *(int*)(p + 24) = 2;
        *(int*)(p + 28) = 500; *(int*)(p + 32) = 7; *(double*)(p + 40) = .25;
        return 0;
    }
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int BlockAtFn(Vec _, byte* p) => BlockInfoFn(p);
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FindWallFn(Vec _, Vec __, uint flags, byte* p) { FindFlags = flags; return BlockInfoFn(p); }
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int BreakBoxFn(byte* q, byte* r)
    {
        BlockRequestSize = *(uint*)q; BlockFlags = *(uint*)(q + 4);
        TerrainScale = *(double*)(q + 120); TerrainExpiry = *(double*)(q + 128);
        SphereRadius = *(double*)(q + 160); SphereMargin = *(double*)(q + 168); SphereMinimum = *(double*)(q + 176);
        var selection = *(byte**)(q + 88); SelectionFirst = selection == null ? (byte)0 : selection[0];
        new Span<byte>(r + 4, 132).Clear(); *(uint*)(r + 8) = 3;
        *(ulong*)(r + 16) = 1; *(ulong*)(r + 24) = 1; *(ulong*)(r + 32) = 1;
        *(uint*)(r + 4) = BreakRefusalCode;
        *(uint*)(r + 80) = 56; *(uint*)(r + 84) = BreakWriterVerified ? 67u : 65u; *(uint*)(r + 96) = 1;
        return BreakRefusalCode == 0 ? 0 : 7;
    }

    /// <summary>Flat ground again, tiles loaded, no commits counted.</summary>
    public static void Reset()
    {
        lock (Lock)
        {
            Cells.Clear(); Props.Clear(); TemplateScales.Clear(); WaterBases = []; BaseReadsAvailable = true;
            FailAfterFirstCell = FailWrites = HidePropInfo = false;
            _loaded = true;
            _commits = 0;
            _blockCommits = 0; _writeBoxes.Clear();
        }
    }

    /// <summary>Whether the tiles are there; false: ready and read answer "unavailable".</summary>
    public static bool Loaded
    {
        get { lock (Lock) return _loaded; }
        set { lock (Lock) _loaded = value; }
    }

    /// <summary>Calls of write_cells that changed a cell.</summary>
    public static int Commits { get { lock (Lock) return _commits; } }

    /// <summary>The commit block edge the fake grid reports (KilnBuildGrid.block), as the native writer's.</summary>
    public const int Block = 8;

    /// <summary>Blocks committed: per write_cells call, the <see cref="Block"/>-aligned blocks holding a changed cell, as
    /// the native writer commits only those (native/services/build/voxel.cpp). A block written by two calls counts twice.</summary>
    public static long BlockCommits { get { lock (Lock) return _blockCommits; } }

    /// <summary>The box of each write_cells call since <see cref="Reset"/>, in call order.</summary>
    public static CellBox[] WriteBoxes { get { lock (Lock) return _writeBoxes.ToArray(); } }

    /// <summary>Forgets the counted block commits and write boxes (the world stays).</summary>
    public static void ResetCounts() { lock (Lock) { _blockCommits = 0; _writeBoxes.Clear(); _commits = 0; } }

    private static long _blockCommits;
    private static readonly List<CellBox> _writeBoxes = new();
    private static int Down(int v) => (int)Math.Floor(v / (double)Block);

    public static Voxel Get(CellPos at) { lock (Lock) return new Voxel(At(at.X, at.Y, at.Z)); }

    private static ushort At(int x, int y, int z) => Cells.TryGetValue((x, y, z), out var v) ? v : y < GroundY ? Voxel.Of(1).Raw : (ushort)0;

    private static void Assert(bool ok, string what)
    {
        if (!ok) throw new InvalidOperationException($"FakeBuildTable: {what} do not match kiln_build.h");
    }

    private static readonly Dictionary<uint, byte[]> Props = new();
    private static uint _nextProp = 100000;
    public static void MoveProp(EntityId id) { fixed (byte* p = Props[id.Value]) *(double*)(p + 24) += 1; }
    /// <summary>Gives a prop a uniform non-unit scale (KilnBuildPropInfo.scale at +64), as World.SetTransformScale would.</summary>
    public static void ScaleProp(EntityId id, float s) { fixed (byte* p = Props[id.Value]) *(float*)(p + 64) = *(float*)(p + 68) = *(float*)(p + 72) = s; }
    /// <summary>Gives a prop a non-uniform scale (KilnBuildPropInfo.scale at +64).</summary>
    public static void ScaleProp(EntityId id, float x, float y, float z) { fixed (byte* p = Props[id.Value]) { *(float*)(p + 64) = x; *(float*)(p + 68) = y; *(float*)(p + 72) = z; } }
    /// <summary>The last prop prop_place made, and the KilnBuildProp.size and .scale it was asked with.</summary>
    public static EntityId LastPlaced => new(_nextProp);
    public static uint LastPlaceSize;
    public static float LastPlaceScale;
    /// <summary>Templates with a scale of their own (a ScaleComponent's uniformScale), the scale a prop placed without
    /// one gets. Cleared by <see cref="Reset"/>.</summary>
    public static readonly Dictionary<Guid, float> TemplateScales = new();
    /// <summary>A placed prop's scale (KilnBuildPropInfo.scale), as prop_info reports it.</summary>
    public static System.Numerics.Vector3 ScaleOf(EntityId id)
    {
        fixed (byte* p = Props[id.Value]) return new(*(float*)(p + 64), *(float*)(p + 68), *(float*)(p + 72));
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int GridFn(void* data)
    {
        var p = (byte*)data;
        new Span<byte>(p + 4, 84).Clear();
        *(uint*)(p + 4) = 6; *(double*)(p + 8) = .5;
        *(int*)(p + 52) = 20480; *(int*)(p + 60) = 20480;
        *(uint*)(p + 64) = 256;
        *(uint*)(p + 80) = Block; // KilnBuildGrid.block: the writer's commit block, as the native grid reports it
        return Ok;
    }
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int PlaceFn(byte* p, uint* id)
    {
        *id = ++_nextProp;
        var bytes = new byte[216];
        fixed (byte* q = bytes)
        {
            *(uint*)q = 216; *(uint*)(q + 4) = *id;
            new ReadOnlySpan<byte>(p + 8, 16).CopyTo(new Span<byte>(q + 8, 16));
            new ReadOnlySpan<byte>(p + 40, 40).CopyTo(new Span<byte>(q + 24, 40));
            // since 0.2.0-dev.32.17: KilnBuildProp.scale at +104 (size 112), the absolute uniform scale; 0 or a v1 request
            // (size 104) = the template's own (its ScaleComponent's, TemplateScales; 1 without one)
            LastPlaceSize = *(uint*)p;
            LastPlaceScale = LastPlaceSize >= 108 ? *(float*)(p + 104) : 0;
            var own = TemplateScales.TryGetValue(new Guid(new ReadOnlySpan<byte>(p + 8, 16)), out var t) ? t : 1f;
            var s = LastPlaceScale == 0 ? own : LastPlaceScale;
            *(float*)(q + 64) = *(float*)(q + 68) = *(float*)(q + 72) = s;
            *(uint*)(q + 76) = *(uint*)(p + 80) == uint.MaxValue ? 0 : *(uint*)(p + 80);
        }
        Props[*id] = bytes;
        return Ok;
    }
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int RemoveFn(uint id) => Props.Remove(id) ? Ok : 2;
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int InfoFn(uint id, byte* p)
    {
        if (HidePropInfo || !Props.TryGetValue(id, out var bytes)) return 2;
        bytes.CopyTo(new Span<byte>(p, 216));
        return Ok;
    }

    // props_in_box: the props whose position lies in [lo, hi]; with the Placed filter (1) only those with an item
    // (UsedItem), whose KilnBuildPropInfo.flags (+84) say Placed, as kiln.build's do. Not sorted by distance. A count above
    // the capacity makes Build.Props ask again with room for all.
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int PropsInBoxFn(Vec lo, Vec hi, uint filter, byte* buffer, nuint capacity, nuint* count)
    {
        nuint n = 0;
        foreach (var bytes in Props.Values)
            fixed (byte* q = bytes)
            {
                double x = *(double*)(q + 24), y = *(double*)(q + 32), z = *(double*)(q + 40);
                if (x < lo.X || x > hi.X || y < lo.Y || y > hi.Y || z < lo.Z || z > hi.Z) continue;
                var item = *(uint*)(q + 76);
                if ((filter & 1) != 0 && item == 0) continue;
                if (n < capacity)
                {
                    var at = buffer + (long)n * 216;
                    bytes.CopyTo(new Span<byte>(at, 216));
                    *(uint*)(at + 84) = item != 0 ? 1u : 0u;
                }
                n++;
            }
        *count = n;
        return Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Unavailable1(void* _) => Unavailable;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ReadyFn(int* origin, uint* dims)
    {
        lock (Lock) return _loaded ? Ok : Unavailable;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ReadFn(int* origin, uint* dims, ushort* cells, nuint count)
    {
        lock (Lock)
        {
            if (!_loaded) return Unavailable;
            var box = new CellBox(origin[0], origin[1], origin[2], (int)dims[0], (int)dims[1], (int)dims[2]);
            for (var z = 0; z < box.SizeZ; z++)
            for (var y = 0; y < box.SizeY; y++)
            for (var x = 0; x < box.SizeX; x++)
                cells[box.Index(x, y, z)] = At(box.X + x, box.Y + y, box.Z + z);
            return Ok;
        }
    }

    // write_cells: the masked cells of the box (every cell without a mask); flags CHANGED and VERIFIED as the native
    // writer sets them. Bases, zones and the dry run are not modelled.
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int WriteFn(WriteArgs* w, ResultArgs* r)
    {
        lock (Lock)
        {
            LastWriteFlags = w->Flags;
            LastWriteAddressed = 0;
            for (var k = 0; k < (long)w->Dims[0] * w->Dims[1] * w->Dims[2]; k++)
                if (w->Mask == null || w->Mask[k] != 0) LastWriteAddressed++;
            if (FailWrites) { r->Flags = 0; r->CellsChanged = 0; return 7; }
            if (!_loaded)
            {
                r->Flags = 1u << 4; // KILN_BUILD_R_NOT_LOADED
                return Unavailable;
            }
            var box = new CellBox(w->Origin[0], w->Origin[1], w->Origin[2], (int)w->Dims[0], (int)w->Dims[1], (int)w->Dims[2]);
            _writeBoxes.Add(box);
            ulong changed = 0;
            var blocks = new HashSet<(int, int, int)>();
            for (var z = 0; z < box.SizeZ; z++)
            for (var y = 0; y < box.SizeY; y++)
            for (var x = 0; x < box.SizeX; x++)
            {
                var i = box.Index(x, y, z);
                if (w->Mask != null && w->Mask[i] == 0) continue;
                var at = (box.X + x, box.Y + y, box.Z + z);
                if (At(at.Item1, at.Item2, at.Item3) == w->Cells[i]) continue;
                Cells[at] = w->Cells[i];
                changed++;
                blocks.Add((Down(at.Item1), Down(at.Item2), Down(at.Item3)));
                if (FailAfterFirstCell)
                { FailAfterFirstCell = false; r->Flags = 0; r->CellsChanged = changed; _blockCommits += blocks.Count; return 7; }
            }
            _blockCommits += blocks.Count;
            if (changed > 0) _commits++;
            r->Flags = changed > 0 ? RChanged | RVerified : RVerified;
            r->CellsChanged = changed;
            return Ok;
        }
    }
}
