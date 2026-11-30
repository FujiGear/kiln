// SPDX-License-Identifier: MIT
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Xunit;
using Kiln;
using FakeUi = Kiln.FakeUi;

namespace CharacterPreviewTestSuite;

[Collection(FakeUi.UiSerial.Name)]
public sealed unsafe class CharacterPreviewTests : IDisposable
{
    private readonly IKilnBackend _previous = Backend.Current;
    private static PreviewNative.Table* _table;
    private static RenderNative.Table* _render;
    private static int _created, _released;
    private static ulong _owner, _uiImage, _renderImage;
    private static bool _installed;
    private static PreviewNative.Info _info;

    public CharacterPreviewTests()
    {
        FakeUi.FakeUiTable.Install();
        Backend.Current = new FakeUi.FakeUiTable.Backend();
        _table = (PreviewNative.Table*)NativeMemory.AllocZeroed((nuint)sizeof(PreviewNative.Table));
        *_table = new() { Header = new() { Size = (uint)sizeof(PreviewNative.Table), Version = 1 },
            Create = &Create, Resize = &Resize, GetInfo = &Info, Release = &Release, Image = &Image, GetStatus = &Status };
        _render = (RenderNative.Table*)NativeMemory.AllocZeroed((nuint)sizeof(RenderNative.Table));
        _render->Header = new() { Size = (uint)sizeof(RenderNative.Table), Version = 1 };
        _render->Image = &RenderImage;
        _render->GetStatus = &RenderStatus;
        FakeUi.FakeUiTable.Other[PreviewNative.Service] = (nint)_table;
        FakeUi.FakeUiTable.Other[RenderNative.Service] = (nint)_render;
        FakeUi.FakeUiTable.Table->Base.Base.Base.Image = &UiImage;
        (_created, _released, _owner, _uiImage, _renderImage, _installed) = (0, 0, 0, 0, 0, false);
        _info = new() { Size = (uint)sizeof(PreviewNative.Info), State = (uint)UiCharacterPreviewState.Unavailable,
            Session = 19, Frame = 23, Reason = 1 };
        UiNative.ResetForTests(); PreviewNative.ResetForTests(); RenderNative.ResetForTests();
    }

    public void Dispose()
    {
        Backend.Current = _previous;
        UiNative.ResetForTests(); PreviewNative.ResetForTests(); RenderNative.ResetForTests();
        FakeUi.FakeUiTable.Other.Remove(PreviewNative.Service);
        FakeUi.FakeUiTable.Other.Remove(RenderNative.Service);
        FakeUi.FakeUiTable.Free();
        NativeMemory.Free(_table); NativeMemory.Free(_render);
        _table = null; _render = null;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Create(ulong owner, uint width, uint height, ulong* h)
    { _created++; _owner = owner; _info.Width = width; _info.Height = height; *h = 17; return 0; }
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Resize(ulong h, uint width, uint height) { _info.Width = width; _info.Height = height; return 0; }
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Info(ulong h, PreviewNative.Info* i) { *i = _info; return 0; }
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Release(ulong h) { _released++; _info.State = (uint)UiCharacterPreviewState.Ended; return 0; }
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Image(ulong h, ulong* image)
    { *image = _info.State is (uint)UiCharacterPreviewState.Ended or (uint)UiCharacterPreviewState.Failed ? 0ul : 91ul; return 0; }
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Status(PreviewNative.Status* s) { s->Installed = _installed ? 1u : 0; return 0; }
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void UiImage(ulong h, float width, float height) { _uiImage = h; }
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void RenderImage(ulong h, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint tint)
    { _renderImage = h; }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int RenderStatus(RenderNative.Status* status) { status->Camera = 1; return 0; }

    [Fact]
    public void AbiLayoutsMatchTheNativeContract()
    {
        Assert.Equal(168, sizeof(PreviewNative.Info));
        Assert.Equal(140, sizeof(PreviewNative.Status));
        Assert.Equal(56, sizeof(PreviewNative.Table));
        Assert.Equal(48, Marshal.OffsetOf<PreviewNative.Table>(nameof(PreviewNative.Table.GetStatus)).ToInt32());
    }

    [Fact]
    public void CreateReadsStateAndResizeAndDisposeAreIdempotent()
    {
        var p = Ui.CreateCharacterPreview(200, 300);
        Assert.Equal(1, _created);
        Assert.Equal(UiCharacterPreviewState.Unavailable, p.State);
        Assert.Equal(1u, p.Reason);
        Assert.Equal((200, 300), (p.Width, p.Height));
        Assert.Equal(19ul, p.Session); Assert.Equal(23ul, p.Frame);
        p.Resize(400, 500);
        Assert.Equal((400, 500), (p.Width, p.Height));
        p.Dispose(); p.Dispose();
        Assert.Equal(1, _released);
        Assert.Equal(UiCharacterPreviewState.Ended, p.State);
        Assert.Throws<ObjectDisposedException>(() => p.Resize(20, 30));
    }

    [Theory]
    [InlineData(0, 1)] [InlineData(1, -1)] [InlineData(4097, 1)] [InlineData(1, 4097)]
    public void DimensionsAreCheckedBeforeNativeCalls(int w, int h)
    {
        Assert.Throws<ArgumentOutOfRangeException>(() => Ui.CreateCharacterPreview(w, h));
        Assert.Equal(0, _created);
        using var p = Ui.CreateCharacterPreview(1, 4096);
        Assert.Throws<ArgumentOutOfRangeException>(() => p.Resize(w, h));
    }

    [Fact]
    public void CapabilityRequiresACompleteServiceAndAnInstalledBackend()
    {
        Assert.False(PreviewNative.BackendInstalled);
        UiCaps.Rows.Refresh();
        Assert.False(Capabilities.Is(Ui.CharacterPreviewCapability));
        _installed = true;
        Assert.True(PreviewNative.BackendInstalled);
        UiCaps.Rows.Refresh();
        Assert.True(Capabilities.Is(Ui.CharacterPreviewCapability));
        _table->GetStatus = null;
        Assert.False(PreviewNative.BackendInstalled);
        _table->Header.Size = 8;
        Assert.False(PreviewNative.BackendInstalled);
        FakeUi.FakeUiTable.Other.Remove(PreviewNative.Service);
        PreviewNative.ResetForTests();
        Assert.False(PreviewNative.BackendInstalled);
        using var p = Ui.CreateCharacterPreview(10, 20);
        Assert.Equal(UiCharacterPreviewState.Unavailable, p.State);
        Assert.NotEmpty(p.Detail);
        Assert.Equal(0, _created);
    }

    [Fact]
    public void BothDrawOverloadsUseTheUiImageNotThePreviewHandle()
    {
        using var p = Ui.CreateCharacterPreview(20, 30);
        var ui = new UiDraw { Frame = new UiNative.Frame { DpiScale = 1 } };
        ui.Image(p, 40, 50);
        var render = new RenderDraw(); render.Begin();
        render.Image(p, 1, 2, 41, 52);
        Assert.Equal(91ul, _uiImage); Assert.Equal(91ul, _renderImage);
        (_uiImage, _renderImage) = (0, 0);
        p.Dispose();
        ui.Image(p); render.Image(p, 1, 2, 3, 4); render.End();
        Assert.Equal(0ul, _uiImage); Assert.Equal(0ul, _renderImage);
    }

    [Fact]
    public void NativeSessionEndStopsDrawingAndCannotResizeOrRebind()
    {
        using var p = Ui.CreateCharacterPreview(20, 30);
        _info.State = (uint)UiCharacterPreviewState.Ended;
        _info.Reason = 3;
        Assert.Equal(UiCharacterPreviewState.Ended, p.State);
        Assert.Equal(19ul, p.Session);
        Assert.Equal(3u, p.Reason);
        Assert.Equal(0ul, p.ImageHandle);
        Assert.Throws<InvalidOperationException>(() => p.Resize(30, 40));
    }

    [Fact]
    public void CreationRacingUnloadAlwaysReleasesTheAllocatedNativeHandle()
    {
        for (var i = 0; i != 30; ++i)
        {
            var mod = HostAccess.CreateContext(new ModInfo("preview-race-" + i, "Preview race", "1.0.0", Path.GetTempPath()),
                (ulong)(200 + i), Path.GetTempPath());
            var t = PreviewNative.T;
            var p = new UiCharacterPreview(t, 17, 20, 30, mod);
            Parallel.Invoke(() =>
            {
                try { UiEngine.TrackPreview(p); }
                catch (InvalidOperationException) { }
            }, mod.Retire);
            Assert.True(p.Disposed);
            Assert.Equal(UiCharacterPreviewState.Ended, p.State);
        }
        Assert.Equal(30, _released);
    }

    [Fact]
    public void ModUnloadDisposesItsPreviewsAndLateCreationCannotLeak()
    {
        var mod = HostAccess.CreateContext(new ModInfo("preview-test", "Preview test", "1.0.0", Path.GetTempPath()), 123, Path.GetTempPath());
        var old = HostAccess.Current;
        HostAccess.Current = mod;
        try
        {
            var p = Ui.CreateCharacterPreview(10, 20);
            Assert.Equal(123ul, _owner);
            mod.Retire();
            Assert.Equal(1, _released);
            Assert.Equal(UiCharacterPreviewState.Ended, p.State);
            Assert.Throws<InvalidOperationException>(() => Ui.CreateCharacterPreview(10, 20));
            Assert.Equal(1, _created);
        }
        finally { HostAccess.Current = old; mod.Retire(); }
    }
}
