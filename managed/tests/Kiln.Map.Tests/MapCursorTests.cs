// SPDX-License-Identifier: MIT
using System.Runtime.InteropServices;
using Kiln;
using Xunit;

namespace MapTests;

public sealed unsafe class MapCursorTests
{
    [UnmanagedCallersOnly(CallConvs = [typeof(System.Runtime.CompilerServices.CallConvCdecl)])]
    private static int Cursor(double* x, double* z) { *x = 12; *z = 34; return MapNative.Ok; }

    [UnmanagedCallersOnly(CallConvs = [typeof(System.Runtime.CompilerServices.CallConvCdecl)])]
    private static int Missing(double* x, double* z) => MapNative.NotFound;

    [Fact]
    public void Current_pointer_uses_optional_slot_and_old_tables_are_safe()
    {
        Assert.Equal(80, (int)Marshal.OffsetOf<MapNative.Table>(nameof(MapNative.Table.Cursor)));
        MapNative.Table table = default;
        table.Header.Size = (uint)sizeof(MapNative.Table);
        table.Cursor = &Cursor;
        Assert.Equal(new WorldPosition(12, 0, 34), MapNative.ReadCursorFrom(&table));
        table.Cursor = &Missing;
        Assert.Null(MapNative.ReadCursorFrom(&table));
        table.Cursor = &Cursor;
        table.Header.Size = 80;
        Assert.Null(MapNative.ReadCursorFrom(&table));
        Assert.Null(MapNative.ReadCursorFrom(null));
    }
}
