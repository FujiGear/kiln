// SPDX-License-Identifier: MIT
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln;
using Xunit;

namespace MapTests;

// The real unmanaged function-pointer path, without a game or a native DLL. The native suite checks old callers of
// the new writer; these check the new managed caller of a 128-byte old writer (and the extension-size guard).
public sealed unsafe class MapViewCompatibilityTests
{
    private static uint _size, _flags;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Write(MapNative.View* output)
    {
        if (output->Size < MapNative.ViewV1Size) return MapNative.InvalidArgument;
        MapNative.View v = default;
        v.Size = _size;
        v.Flags = _flags;
        v.Frame = 41;
        v.MapWidth = 2560;
        v.HoverX = 100;
        v.HoverY = 50;
        v.HoverZ = 200;
        v.HoverType = 7;
        Buffer.MemoryCopy(&v, output, (long)output->Size, (long)_size);
        return MapNative.Ok;
    }

    [Theory]
    [InlineData(128u, false)]
    [InlineData(160u, false)]
    [InlineData(168u, true)]
    public void New_managed_reader_accepts_old_and_new_native_views(uint size, bool hover)
    {
        _size = size;
        // An old writer normally has no hover flag; even a short writer setting it must not expose the absent tail.
        _flags = MapNative.FlagOpen | MapNative.FlagHover;
        MapNative.Table table = default;
        table.ReadView = &Write;
        var v = MapNative.ReadViewFrom(&table);
        Assert.NotNull(v);
        Assert.Equal(41ul, v.Frame);
        Assert.Equal(2560, v.Map.Width);
        Assert.Equal(hover, v.Hover is not null);
        if (hover) Assert.Equal(new MapHoverData(100, 50, 200, 7, 0, 0), v.Hover);
    }
}
