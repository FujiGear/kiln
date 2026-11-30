// SPDX-License-Identifier: MIT
// dev.32 (owner 11-29, option A): Kiln.Host starts Kiln.Registry's names for state/registry.json at the stage's load order
// (RegistryHost.Run -> StartReportNames, by name), so the file names its entries whichever mods load Kiln.Registry; a
// kiln-content.dll whose kiln.registry has no set_names (88 bytes) gets nothing, and nothing throws.
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln;
using Kiln.Host;
using Xunit;

namespace Kiln.Host.Tests;

public sealed unsafe class RegistryReportNamesHostTests
{
    private static int _sets;
    private static ulong _owner;
    private static nint _fn;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int SetNames(ulong owner, nint fn, nint user)
    {
        ++_sets;
        _owner = owner;
        _fn = fn;
        return 0;
    }

    private static void Reset()
    {
        _sets = 0;
        _owner = 0;
        _fn = 0;
        Type.GetType("Kiln.Registry.RegistryReportNames, Kiln.Registry")!
            .GetMethod("ResetForTests", BindingFlags.Static | BindingFlags.NonPublic)!.Invoke(null, null);
    }

    [Fact]
    public void The_host_starts_Kiln_Registry_s_names_for_the_report()
    {
        var host = new FakeHost();
        var t = (byte*)NativeMemory.AllocZeroed(96);
        try
        {
            *(uint*)t = 96;
            *(uint*)(t + 4) = 1;
            *(delegate* unmanaged[Cdecl]<ulong, nint, nint, int>*)(t + 88) = &SetNames;  // kiln_registry.h set_names
            host.Services["kiln.registry"] = (nint)t;
            Reset();
            var lines = new List<string>();
            Assert.True(RegistryHost.StartReportNames((_, line) => lines.Add(line)));
            Assert.Equal(1, _sets);
            Assert.NotEqual(0, _fn);
            Assert.Equal("kiln.registry.names", host.OwnerIds[_owner]);
            Assert.Contains(lines, l => l.Contains("names its entries", StringComparison.Ordinal));
        }
        finally
        {
            Reset();
            NativeMemory.Free(t);
        }
    }

    [Fact]
    public void An_older_kiln_registry_table_gets_no_names_and_nothing_throws()
    {
        var host = new FakeHost();
        var t = (byte*)NativeMemory.AllocZeroed(88);
        try
        {
            *(uint*)t = 88;
            *(uint*)(t + 4) = 1;
            host.Services["kiln.registry"] = (nint)t;
            Reset();
            var lines = new List<string>();
            Assert.False(RegistryHost.StartReportNames((_, line) => lines.Add(line)));
            Assert.Equal(0, _sets);
            Assert.Contains(lines, l => l.Contains("ids only", StringComparison.Ordinal));
        }
        finally
        {
            Reset();
            NativeMemory.Free(t);
        }
    }
}
