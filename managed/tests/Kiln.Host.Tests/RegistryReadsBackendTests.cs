// SPDX-License-Identifier: MIT
// INT3: Kiln.Api's registry reads (RegistryReads) use the kiln.registry table of the backend that is current, never one an
// earlier backend handed out. Kiln.Host.Tests' full run crashed the test host (exit 139, about 60 s in): a FakeRegistry's
// table, freed at its Dispose, stayed cached for the process, and a retry on a worker called its status member through the
// freed memory. These tables stay allocated (a late call from a worker must never touch freed memory).
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Xunit;

namespace Kiln.Host.Tests;

public sealed unsafe class RegistryReadsBackendTests : IDisposable
{
    private static int _a, _b;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int StatusA(byte* row)
    {
        Interlocked.Increment(ref _a);
        return KilnAbi.ErrUnavailable;  // before the registry's report: nothing more is asked
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int StatusB(byte* row)
    {
        Interlocked.Increment(ref _b);
        return KilnAbi.ErrUnavailable;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ReportJson(byte* output, nuint capacity, nuint* length) => KilnAbi.ErrUnavailable;

    // KilnRegistryApi v1 (kiln_registry.h, 88 bytes): status at 8, report_json at 64
    private static nint Table(delegate* unmanaged[Cdecl]<byte*, int> status)
    {
        var t = (byte*)NativeMemory.AllocZeroed(88);
        *(uint*)t = 88;
        *(uint*)(t + 4) = 1;
        *(delegate* unmanaged[Cdecl]<byte*, int>*)(t + 8) = status;
        *(delegate* unmanaged[Cdecl]<byte*, nuint, nuint*, int>*)(t + 64) = &ReportJson;
        return (nint)t;
    }

    private static readonly nint TableA = Table(&StatusA), TableB = Table(&StatusB);  // never freed (see above)

    public RegistryReadsBackendTests() => RegistryReads.Reset();

    public void Dispose()
    {
        _ = new FakeHost();  // the next test's backend: nothing of this one's stays in use
        RegistryReads.Reset();
    }

    [Fact]
    public void A_new_backend_gets_its_own_registry_table_not_an_earlier_one()
    {
        var first = new FakeHost();
        first.Services["kiln.registry"] = TableA;
        var a0 = Volatile.Read(ref _a);
        RegistryReads.Kick();  // asks the registry's status now
        Assert.True(Volatile.Read(ref _a) > a0, "the first backend's kiln.registry was asked");

        var second = new FakeHost();  // Kiln.Backend.Current is this one now (a test's next host, a harness's next scenario)
        second.Services["kiln.registry"] = TableB;
        var a1 = Volatile.Read(ref _a);
        var b0 = Volatile.Read(ref _b);
        RegistryReads.Kick();
        Assert.True(Volatile.Read(ref _b) > b0, "the current backend's kiln.registry was asked");
        Assert.Equal(a1, Volatile.Read(ref _a));  // the earlier backend's table is never called again
    }

    [Fact]
    public void A_backend_without_a_registry_reads_nothing_after_one_with_a_registry()
    {
        var first = new FakeHost();
        first.Services["kiln.registry"] = TableA;
        RegistryReads.Kick();
        _ = new FakeHost();  // no kiln.registry here
        var a1 = Volatile.Read(ref _a);
        RegistryReads.Kick();
        Assert.Null(RegistryReads.Backend());
        Assert.Equal(a1, Volatile.Read(ref _a));
    }
}
