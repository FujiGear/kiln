// SPDX-License-Identifier: MIT
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Xunit;

namespace Kiln.Contract.Tests;

public sealed unsafe class SettingsSaveTests : FakeTableTest
{
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Status(void* status) => 0; // The zeroed status has Ready = false on a joined game.

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Save(uint flags, byte* message, nuint capacity, nuint* len) => 3; // unavailable

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int LastError(byte* buffer, nuint capacity, nuint* len)
    {
        var reason = "joined game: the world runs on its host"u8;
        reason.CopyTo(new Span<byte>(buffer, (int)capacity));
        *len = (nuint)reason.Length;
        return 0;
    }

    [Fact]
    public void Joined_game_reports_the_host_refusal_even_without_live_server_settings()
    {
        // KilnSettingsApi v1: header, status, eight catalog/live functions, save, last_error.
        nint* table = stackalloc nint[12];
        *(ServiceHeader*)table = new ServiceHeader { Size = (uint)(12 * sizeof(nint)), Version = 1 };
        table[1] = (nint)(delegate* unmanaged[Cdecl]<void*, int>)&Status;
        table[10] = (nint)(delegate* unmanaged[Cdecl]<uint, byte*, nuint, nuint*, int>)&Save;
        table[11] = (nint)(delegate* unmanaged[Cdecl]<byte*, nuint, nuint*, int>)&LastError;
        var field = typeof(Settings).GetField("_table", BindingFlags.Static | BindingFlags.NonPublic)!;
        Swap(typeof(Settings), "_table", Pointer.Box(null, field.FieldType));
        Backend.Tables["kiln.settings"] = (nint)table;
        try
        {
            Assert.False(Settings.Ready);
            var error = Assert.Throws<InvalidOperationException>(() => Settings.Save());
            Assert.Equal("joined game: the world runs on its host", error.Message);
        }
        finally
        {
            Backend.Tables.Remove("kiln.settings");
            field.SetValue(null, Pointer.Box(null, field.FieldType));
        }
    }
}
