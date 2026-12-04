// SPDX-License-Identifier: MIT
// kiln.render v8 in C# (0.2.0-dev.32.17, kiln#184): Render.GpuFrames over a fake kiln.render table, the ABI's layouts,
// IsFinished, the clock's "not available" answers, an older kiln.render (no v8 tail) and the row lowered for it.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using Xunit;
using Kiln;
using FakeUi = Kiln.FakeUi;

namespace GpuFramesTestSuite;

[Collection(FakeUi.UiSerial.Name)]
public sealed unsafe class GpuFramesTests : IDisposable
{
    private readonly IKilnBackend _previous = Backend.Current;
    private static RenderNative.TableV8* _table;
    private static RenderNative.GpuFrames _answer;
    private static int _result, _calls;

    private sealed class ClockBackend(bool claimed) : IKilnBackend
    {
        public string Version => "test";
        public bool IsTickThread => true;
        public bool HasFeature(string name) => claimed && name == Render.GpuFramesCapability;
        public void Log(ulong owner, LogLevel level, string text) { }
        public nint Service(string name, uint minVersion) => name == RenderNative.Service ? (nint)_table : 0;
        public ulong OwnerCreate(string id) => 99;
    }

    public GpuFramesTests()
    {
        _table = (RenderNative.TableV8*)NativeMemory.AllocZeroed((nuint)sizeof(RenderNative.TableV8));
        var t = &_table->Base.Base.Base.Base.Base.Base;
        t->Header = new() { Size = (uint)sizeof(RenderNative.TableV8), Version = 8 };
        t->GetStatus = &Status;
        _table->GetGpuFrames = &Frames;
        (_result, _calls) = (0, 0);
        _answer = new() { Available = 1, Next = 1_000_003, Submitted = 1_000_002, Completed = 1_000_001, FramesInFlight = 2 };
        Use(new ClockBackend(claimed: true));
    }

    private static void Use(IKilnBackend b)
    {
        Backend.Current = b;
        RenderNative.ResetForTests();
        UiNative.ResetForTests();
    }

    public void Dispose()
    {
        Backend.Current = _previous;
        RenderNative.ResetForTests();
        UiNative.ResetForTests();
        NativeMemory.Free(_table);
        _table = null;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Status(RenderNative.Status* s) { s->Camera = 1; return 0; }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Frames(RenderNative.GpuFrames* g)
    {
        _calls++;
        if (g->Size < (uint)sizeof(RenderNative.GpuFrames)) return 1;
        if (_result != 0) return _result;
        *g = _answer;
        g->Size = (uint)sizeof(RenderNative.GpuFrames);
        return 0;
    }

    private static void SetDetail(string text)
    {
        var bytes = Encoding.UTF8.GetBytes(text);
        fixed (RenderNative.GpuFrames* a = &_answer)
        {
            for (var i = 0; i < 128; ++i) a->Detail[i] = i < bytes.Length ? bytes[i] : (byte)0;
        }
    }

    [Fact]
    public void TheLayoutsMatchKilnRenderH()
    {
        // kiln_render.h: KilnRenderGpuFrames is 168 bytes; gpu_frames is appended at 304 (the table is 312 bytes)
        Assert.Equal(168, sizeof(RenderNative.GpuFrames));
        Assert.Equal(8, (int)Marshal.OffsetOf<RenderNative.GpuFrames>(nameof(RenderNative.GpuFrames.Next)));
        Assert.Equal(24, (int)Marshal.OffsetOf<RenderNative.GpuFrames>(nameof(RenderNative.GpuFrames.Completed)));
        Assert.Equal(32, (int)Marshal.OffsetOf<RenderNative.GpuFrames>(nameof(RenderNative.GpuFrames.FramesInFlight)));
        Assert.Equal(40, (int)Marshal.OffsetOf<RenderNative.GpuFrames>(nameof(RenderNative.GpuFrames.Detail)));
        Assert.Equal(304, sizeof(RenderNative.TableV7));
        Assert.Equal(312, sizeof(RenderNative.TableV8));
        Assert.Equal(304, (int)((byte*)&_table->GetGpuFrames - (byte*)_table));
    }

    [Fact]
    public void TheClockIsTheGamesNumbers()
    {
        Assert.True(RenderNative.HasGpuFrames);
        var c = Render.GpuFrames;
        Assert.Equal(1, _calls);
        Assert.True(c.Available);
        Assert.Equal((1_000_003L, 1_000_002L, 1_000_001L, 2), (c.Next, c.Submitted, c.Completed, c.FramesInFlight));
        Assert.Equal("", c.Detail);
        // a mod stamps an image with Next in each frame that draws it; it may refill it once that frame finished
        Assert.True(c.IsFinished(1_000_001));
        Assert.True(c.IsFinished(5));
        Assert.False(c.IsFinished(1_000_002));  // submitted, not finished
        Assert.False(c.IsFinished(c.Next));
        Assert.False(default(GpuFrameClock).IsFinished(0));  // not available: never finished
    }

    [Fact]
    public void NotAvailableGivesTheReasonAndNoNumbers()
    {
        _answer = new() { Available = 0 };
        SetDetail("no frame recorded yet: the game has not drawn a frame since Kiln started");
        var c = Render.GpuFrames;
        Assert.False(c.Available);
        Assert.Equal((0L, 0L, 0L, 0), (c.Next, c.Submitted, c.Completed, c.FramesInFlight));
        Assert.StartsWith("no frame recorded yet", c.Detail);
        Assert.False(c.IsFinished(0));
        // a failing call
        _result = 1;
        c = Render.GpuFrames;
        Assert.False(c.Available);
        Assert.Equal("kiln.render's gpu_frames failed", c.Detail);
    }

    [Fact]
    public void AnOlderKilnRenderHasNoClockAndLowersTheRow()
    {
        var h = &_table->Base.Base.Base.Base.Base.Base.Header;
        (h->Size, h->Version) = (304, 7);  // v7: world faces, no GPU frame clock
        Use(new ClockBackend(claimed: true));
        Assert.False(RenderNative.HasGpuFrames);
        Assert.Null(RenderNative.T8);
        var c = Render.GpuFrames;
        Assert.False(c.Available);
        Assert.Contains("older than 0.2.0-dev.32.17", c.Detail);
        Assert.Equal(0, _calls);
        UiCaps.Rows.Ensure();
        Assert.False(Render.GpuFramesAvailable);
        Assert.Equal(CapabilityReason.ServiceOlder, Capabilities.Get(Render.GpuFramesCapability).Reason);
    }

    [Fact]
    public void AV8TableWithoutItsMemberIsNoClock()
    {
        _table->GetGpuFrames = null;
        RenderNative.ResetForTests();
        Assert.False(RenderNative.HasGpuFrames);
        Assert.False(Render.GpuFrames.Available);
    }

    [Fact]
    public void WithoutKilnRenderTheClockSaysSo()
    {
        Use(new FakeUi.FakeUiTable.Backend());
        var c = Render.GpuFrames;
        Assert.False(c.Available);
        Assert.Equal("kiln.render is not here", c.Detail);
    }

    [Fact]
    public void OnADedicatedServerTheRowIsWrongSide()
    {
        // a dedicated server has no kiln.render and no sigdb row of this client feature: Kiln.Ui says wrong-side, not missing
        UiCaps.ServerForTests = true;
        try
        {
            Use(new FakeUi.FakeUiTable.Backend());
            UiCaps.Rows.Ensure();
            var row = Capabilities.Get(Render.GpuFramesCapability);
            Assert.Equal(CapabilityState.Unavailable, row.State);
            Assert.Equal(CapabilityReason.WrongSide, row.Reason);
            Assert.False(Render.GpuFramesAvailable);
            var c = Render.GpuFrames;
            Assert.False(c.Available);
            Assert.Contains("game client", c.Detail);
        }
        finally
        {
            UiCaps.ServerForTests = null;
        }
    }

    [Fact]
    public void InTheGameClientTheRowIsNotWrongSide()
    {
        UiCaps.ServerForTests = false;
        try
        {
            UiCaps.Rows.Ensure();
            Assert.NotEqual(CapabilityReason.WrongSide, Capabilities.Get(Render.GpuFramesCapability).Reason);
            Assert.True(Render.GpuFrames.Available);
        }
        finally
        {
            UiCaps.ServerForTests = null;
        }
    }
}
