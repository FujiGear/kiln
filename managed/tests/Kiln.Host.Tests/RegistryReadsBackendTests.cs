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

    // fix-views-perf: kiln.registry.view's batch (read_many_json, the 64-byte table's tail): the request as the header describes it,
    // the answer parsed as the UTF-8 it is copied in, a long answer asked again with a larger buffer; an older table (56 bytes)
    // refuses batches while its other members answer
    private static int _manyCalls;
    private static string _manyRequest = "";
    private static readonly byte[] ManyAnswer = System.Text.Encoding.UTF8.GetBytes(
        "{\"view\":\"template\",\"fields\":[\"name\"],\"entries\":[{\"id\":\"game:a\",\"guid\":\"0000000a-0000-0000-0000-000000000077\"," +
        "\"values\":[\"" + new string('x', 100_000) + "\"]},{\"id\":\"game:b\",\"missing\":\"template has no entry game:b\"}]}");

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ViewRead(NativeStr view, NativeStr id, NativeStr field, byte* output, nuint capacity, nuint* length) => KilnAbi.ErrUnavailable;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ViewSelect(NativeStr view, NativeStr selector, byte* output, nuint capacity, nuint* length) => KilnAbi.ErrUnavailable;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ReadMany(NativeStr view, NativeStr request, byte* output, nuint capacity, nuint* length)
    {
        Interlocked.Increment(ref _manyCalls);
        _manyRequest = request.ToString();
        *length = (nuint)ManyAnswer.Length;
        if (capacity < (nuint)ManyAnswer.Length + 1) return KilnAbi.ErrBufferTooSmall;
        ManyAnswer.CopyTo(new Span<byte>(output, ManyAnswer.Length));
        output[ManyAnswer.Length] = 0;
        return KilnAbi.Ok;
    }

    // KilnRegistryViewApi v1 (kiln_registry_view.h): read at 24, select at 32, read_many_json at 56 (64 bytes; 56 without it)
    private static nint ViewTable(uint size)
    {
        var t = (byte*)NativeMemory.AllocZeroed(64);
        *(uint*)t = size;
        *(uint*)(t + 4) = 1;
        *(delegate* unmanaged[Cdecl]<NativeStr, NativeStr, NativeStr, byte*, nuint, nuint*, int>*)(t + 24) = &ViewRead;
        *(delegate* unmanaged[Cdecl]<NativeStr, NativeStr, byte*, nuint, nuint*, int>*)(t + 32) = &ViewSelect;
        if (size >= 64) *(delegate* unmanaged[Cdecl]<NativeStr, NativeStr, byte*, nuint, nuint*, int>*)(t + 56) = &ReadMany;
        return (nint)t;
    }

    private static readonly nint Views64 = ViewTable(64), Views56 = ViewTable(56);  // never freed (see above)

    [Fact]
    public void A_batch_reads_through_the_views_tail_member_and_an_older_table_refuses_it()
    {
        var host = new FakeHost();
        host.Services["kiln.registry"] = TableA;
        host.Services["kiln.registry.view"] = Views64;
        var calls = Volatile.Read(ref _manyCalls);
        var batch = RegistryReads.AdvancedMany("template", ["game:a", "game:b"], ["name"], out var why);
        Assert.True(batch is not null, why);
        Assert.Equal(2, Volatile.Read(ref _manyCalls) - calls);   // 64 KiB first, then the answer's size
        Assert.Equal("""{"ids":["game:a","game:b"],"fields":["name"],"reasons":false}""", _manyRequest);
        Assert.Equal(2, batch.Rows.Count);
        Assert.Equal("game:a", batch.Rows[0].Id);
        Assert.Equal("0000000a-0000-0000-0000-000000000077", batch.Rows[0].Guid);
        Assert.True(batch.Rows[0].TryGet(0, out var name) && name.GetString()!.Length == 100_000);
        Assert.Equal("template has no entry game:b", batch.Rows[1].Missing);
        Assert.False(batch.Rows[1].TryGet(0, out _));
        Assert.NotNull(RegistryReads.AdvancedMany("template", ["game:a"], ["name"], out _));
        Assert.Equal(1, Volatile.Read(ref _manyCalls) - calls - 2);   // the next batch starts with a buffer that fits

        var older = new FakeHost();
        older.Services["kiln.registry"] = TableA;
        older.Services["kiln.registry.view"] = Views56;
        calls = Volatile.Read(ref _manyCalls);
        Assert.Null(RegistryReads.AdvancedMany("template", null, ["name"], out why));
        Assert.Contains("older than 0.2.0-dev.32", why);
        Assert.Equal(calls, Volatile.Read(ref _manyCalls));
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
