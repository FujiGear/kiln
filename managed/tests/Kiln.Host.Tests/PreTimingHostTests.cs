// SPDX-License-Identifier: MIT
using Kiln.Host;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Xunit;

namespace Kiln.Host.Tests;

/// <summary>0.2.0-dev.32.17 (freeze-fixes): each mod's Pre is timed like Kiln's service tick handlers. Over 250 ms Kiln's
/// log says "mod &lt;id&gt; took N ms in Pre" once per session; the step's slowest call is what tick-stats' worst step
/// gets. A fake clock in Stopwatch ticks: the mod's Pre "takes" what it adds to it.</summary>
public sealed class PreTimingHostTests : ModsFixture
{
    private long _now = 1_000_000;

    public PreTimingHostTests()
    {
        PreTiming.ResetForTests();
        PreTiming.Clock = () => _now;
    }

    public override void Dispose()
    {
        PreTiming.ResetForTests();
        base.Dispose();
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe void* NoTimingTable(KilnStr name, uint version) => null;

    [Fact]
    public unsafe void The_first_slow_step_resolves_its_native_table_without_allocating()
    {
        var api = new KilnApi { Service = &NoTimingTable };
        _ = api.Service(default, 1); // warm the reverse P/Invoke thunk, outside the measurement
        var runtime = (HostRuntime)RuntimeHelpers.GetUninitializedObject(typeof(HostRuntime));
        typeof(HostRuntime).GetField("_api", BindingFlags.Instance | BindingFlags.NonPublic)!
            .SetValue(runtime, Pointer.Box(&api, typeof(KilnApi*)));
        var note = typeof(HostRuntime).GetMethod("NoteSlowest", BindingFlags.Instance | BindingFlags.NonPublic)!
            .CreateDelegate<Action>(runtime);
        var label = new PreTiming.Label("kiln first note");
        _ = label.Utf8;
        PreTiming.Account(label, PreTiming.TicksOf(60));
        var before = GC.GetAllocatedBytesForCurrentThread();
        note();
        var allocated = GC.GetAllocatedBytesForCurrentThread() - before;
        Assert.Equal(0, allocated);
    }

    [Fact]
    public void A_mods_timing_label_is_ready_before_its_first_Pre()
    {
        InstallHello();
        var host = new FakeHost();
        using var mods = NewManager(host);
        mods.LoadAll();
        var mod = mods.Find("hello")!;
        var before = GC.GetAllocatedBytesForCurrentThread();
        _ = mod.PreLabel.Utf8;
        var allocated = GC.GetAllocatedBytesForCurrentThread() - before;
        Assert.Equal(0, allocated);
    }

    [Fact]
    public void A_slow_mod_Pre_is_named_once_per_session_in_kilns_log()
    {
        InstallHello();
        var host = new FakeHost();
        using var mods = NewManager(host);
        mods.LoadAll();
        var mod = mods.Find("hello")!;
        mod.ModContext.Tick.Pre += (in TickInfo t) => { if (t.Step >= 2) _now += PreTiming.TicksOf(320); };
        PreTiming.BeginStep();
        mods.Pre(Tick(1), []);
        Assert.Null(PreTiming.Worst(out _));
        Assert.False(host.Has("took"));
        for (ulong s = 2; s <= 4; s++)
        {
            PreTiming.BeginStep();
            mods.Pre(Tick(s), []);
        }
        Assert.Equal("mod hello", PreTiming.Worst(out var ms)?.Name);
        Assert.Equal(320, ms, 3);
        Assert.Single(host.Lines, l => l == "Warn: mod hello took 320 ms in Pre");
        PreTiming.NewSession();
        mods.Pre(Tick(5), []);
        Assert.Equal(2, host.Lines.Count(l => l == "Warn: mod hello took 320 ms in Pre"));
        // the mod's own stats see the same time
        var line = Assert.Single(mods.TakeStats(1), l => l.StartsWith("hello: ", StringComparison.Ordinal));
        Assert.Contains("(pre 320.000", line);
    }
}
