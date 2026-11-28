// SPDX-License-Identifier: MIT
// Review of G2 (the review of G1a, "What G2 must change"): Kiln.Host tells the Gate where a hot reload begins and ends, so a
// reload slower than one Gate turn is not taken for an unload (the old owner's values reverted, its holds released). The call
// goes through kiln.internal.registry v4's gate_reload, which kiln-content.dll relays to kiln.internal.gate mod_reload.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln.Host;
using Xunit;

namespace Kiln.Host.Tests;

public sealed unsafe class GateReloadTests : ModsFixture
{
    private static readonly List<(string Mod, uint Phase, int Revoked)> Calls = [];
    private static FakeHost? _host;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int GateReload(KilnStr mod, uint phase)
    {
        lock (Calls) Calls.Add((mod.ToString(), phase, _host?.Revoked.Count ?? -1));
        return 0;
    }

    // kiln.internal.registry v4 (88 bytes): v3's members, then gate_reload at offset 80. Written by offset, so this test reads
    // the table as kiln-content.dll publishes it.
    private static nint TableV4()
    {
        var t = (byte*)NativeMemory.AllocZeroed(88);
        *(uint*)t = 88;
        *(uint*)(t + 4) = 4;
        *(delegate* unmanaged[Cdecl]<KilnStr, uint, int>*)(t + 80) = &GateReload;
        return (nint)t;
    }

    public override void Dispose()
    {
        _host = null;
        lock (Calls) Calls.Clear();
        base.Dispose();
    }

    [Fact]
    public void A_reload_tells_the_gate_where_it_begins_and_ends_for_the_mod_and_its_dependents()
    {
        InstallLibSet();
        var host = new FakeHost();
        _host = host;
        var table = TableV4();
        host.Services["kiln.internal.registry"] = table;
        try
        {
            using var mods = NewManager(host);
            mods.LoadAll();
            Assert.Equal(["sample-lib", "sample-consumer", "sample-tests"], mods.Mods.Select(m => m.Id));
            var revokedBefore = host.Revoked.Count;
            mods.Pre(Tick(1), []);
            Assert.True(mods.Reload("sample-lib", out var error), error);
            List<(string Mod, uint Phase, int Revoked)> calls;
            lock (Calls) calls = [.. Calls];
            var begins = calls.Where(c => c.Phase == 1).ToList();
            var ends = calls.Where(c => c.Phase == 2).ToList();
            Assert.True(begins.Select(c => c.Mod).Order().SequenceEqual(["sample-consumer", "sample-lib", "sample-tests"]), string.Join(", ", calls));
            Assert.True(ends.Select(c => c.Mod).Order().SequenceEqual(["sample-consumer", "sample-lib", "sample-tests"]), string.Join(", ", calls));
            // BEGIN before any of the old owners retired, END after the new ones loaded
            Assert.All(begins, b => Assert.Equal(revokedBefore, b.Revoked));
            Assert.All(ends, e => Assert.Equal(revokedBefore + 3, e.Revoked));
            Assert.True(calls.FindLastIndex(c => c.Phase == 1) < calls.FindIndex(c => c.Phase == 2), string.Join(", ", calls));
            Assert.Equal(["sample-lib", "sample-consumer", "sample-tests"], mods.Mods.Select(m => m.Id));
        }
        finally
        {
            NativeMemory.Free((void*)table);
        }
    }

    [Fact]
    public void A_refused_reload_tells_the_gate_nothing_and_a_plain_unload_is_no_reload()
    {
        InstallHello();
        var host = new FakeHost();
        _host = host;
        var table = TableV4();
        host.Services["kiln.internal.registry"] = table;
        try
        {
            using var mods = NewManager(host);
            mods.LoadAll();
            Assert.False(mods.Reload("no-such-mod", out _));
            Assert.True(mods.Unload("hello", out _));
            lock (Calls) Assert.Empty(Calls);
        }
        finally
        {
            NativeMemory.Free((void*)table);
        }
    }
}
