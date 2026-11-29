// SPDX-License-Identifier: MIT
// Review of G5a: Kiln.Host introduces each mod's native owner to the Gate (kiln.internal.gate owner_info) when it makes it.
// The Gate otherwise learns of an owner at its first call, so a hot reload's new instance that had not called it yet counted
// as gone one turn after the reload ended, and the old instance's one-time writes and Memory.Write raw writes were reverted.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln.Host;
using Xunit;

namespace Kiln.Host.Tests;

public sealed unsafe class GateOwnerTests : ModsFixture
{
    private static readonly List<string> Events = [];
    private static FakeHost? _host;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int OwnerInfo(ulong owner, byte* info)
    {
        var id = _host != null && _host.OwnerIds.TryGetValue(owner, out var name) ? name : "?";
        var size = info == null ? 0u : *(uint*)info;
        lock (Events) Events.Add(size == 312 ? $"owner {id}" : $"owner {id} size {size}");
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int GateReload(KilnStr mod, uint phase)
    {
        lock (Events) Events.Add($"{(phase == 1 ? "begin" : "end")} {mod}");
        return 0;
    }

    // kiln.internal.gate v1 (112 bytes) as the core publishes it, written by offset: owner_info at 48
    private static nint GateTable(uint version = 1, uint size = 112)
    {
        var t = (byte*)NativeMemory.AllocZeroed(112);
        *(uint*)t = size;
        *(uint*)(t + 4) = version;
        *(delegate* unmanaged[Cdecl]<ulong, byte*, int>*)(t + 48) = &OwnerInfo;
        return (nint)t;
    }

    // kiln.internal.registry v4 (88 bytes): gate_reload at 80 (GateReloadTests)
    private static nint RegistryV4()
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
        lock (Events) Events.Clear();
        base.Dispose();
    }

    private static List<string> Seen()
    {
        lock (Events) return [.. Events];
    }

    [Fact]
    public void Each_mod_owner_is_introduced_to_the_gate_when_it_is_made()
    {
        InstallLibSet();
        var host = new FakeHost();
        _host = host;
        var gate = GateTable();
        host.Services[GateHost.Name] = gate;
        try
        {
            using var mods = NewManager(host);
            mods.LoadAll();
            var seen = Seen();
            Assert.True(new[] { "owner mod:sample-lib", "owner mod:sample-consumer", "owner mod:sample-tests" }.All(seen.Contains),
                string.Join(", ", seen));
            Assert.DoesNotContain(seen, e => e.Contains(" size ", StringComparison.Ordinal));
        }
        finally
        {
            NativeMemory.Free((void*)gate);
        }
    }

    [Fact]
    public void A_reload_introduces_the_new_owners_before_the_gate_hears_the_reload_ended()
    {
        InstallLibSet();
        var host = new FakeHost();
        _host = host;
        var gate = GateTable();
        var registry = RegistryV4();
        host.Services[GateHost.Name] = gate;
        host.Services["kiln.internal.registry"] = registry;
        try
        {
            using var mods = NewManager(host);
            mods.LoadAll();
            mods.Pre(Tick(1), []);
            lock (Events) Events.Clear();
            Assert.True(mods.Reload("sample-lib", out var error), error);
            var seen = Seen();
            var begin = seen.IndexOf("begin sample-lib");
            var owner = seen.FindIndex(begin + 1, e => e == "owner mod:sample-lib");
            var end = seen.IndexOf("end sample-lib");
            Assert.True(begin >= 0 && owner > begin && end > owner, string.Join(", ", seen));
        }
        finally
        {
            NativeMemory.Free((void*)gate);
            NativeMemory.Free((void*)registry);
        }
    }

    [Theory]
    [InlineData(2u, 112u)]  // another version: the table is exact
    [InlineData(1u, 48u)]   // too short for owner_info
    public void Another_builds_gate_table_is_left_alone(uint version, uint size)
    {
        InstallHello();
        var host = new FakeHost();
        _host = host;
        var gate = GateTable(version, size);
        host.Services[GateHost.Name] = gate;
        try
        {
            using var mods = NewManager(host);
            mods.LoadAll();
            Assert.Contains(mods.Mods, m => m.Id == "hello");
            Assert.Empty(Seen());
        }
        finally
        {
            NativeMemory.Free((void*)gate);
        }
    }
}
