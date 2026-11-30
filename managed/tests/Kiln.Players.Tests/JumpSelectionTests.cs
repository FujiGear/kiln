// SPDX-License-Identifier: MIT
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using Xunit;

namespace Kiln.PlayerTests;

public sealed unsafe class JumpSelectionTests : IDisposable
{
    private readonly IKilnBackend _previousBackend = Backend.Current;
    private readonly ModContext? _previousMod = ModContext.CurrentMod;
    private readonly List<ModContext> _mods = [];
    private static JumpSelectionTests _current = null!;
    private readonly JumpNative.Table* _table;
    private readonly List<(ulong Handle, ulong Owner, nint Fn, nint User)> _listeners = [];
    private ulong _next;
    private int _unlistens;
    private bool _installed = true;
    private string _reason = "";
    private readonly List<(ulong Owner, LogLevel Level, string Text)> _logs = [];

    private sealed class FakeBackend(JumpSelectionTests test) : IKilnBackend
    {
        public string Version => "0.2.0-dev.32.2";
        public bool IsTickThread => false;  // neither registration nor the callback requires the tick thread
        public bool HasFeature(string name) => false;
        public void Log(ulong owner, LogLevel level, string text) => test._logs.Add((owner, level, text));
        public nint Service(string name, uint minVersion) => name == "kiln.jump" ? (nint)test._table : 0;
    }

    public JumpSelectionTests()
    {
        _current = this;
        _table = (JumpNative.Table*)NativeMemory.AllocZeroed((nuint)sizeof(JumpNative.Table));
        _table->Header.Size = (uint)sizeof(JumpNative.Table);
        _table->Header.Version = 1;
        _table->Listen = &Listen;
        _table->Unlisten = &Unlisten;
        _table->GetStatus = &Status;
        Backend.Current = new FakeBackend(this);
        ModContext.CurrentMod = null;
        Capabilities.Reset();
    }

    public void Dispose()
    {
        foreach (var mod in _mods) mod.Retire();
        ModContext.CurrentMod = _previousMod;
        Backend.Current = _previousBackend;
        Capabilities.Reset();
        NativeMemory.Free(_table);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Listen(ulong owner, delegate* unmanaged[Cdecl]<JumpNative.Choice*, void*, void> fn, void* user, ulong* handle)
    {
        *handle = ++_current._next;
        _current._listeners.Add((*handle, owner, (nint)fn, (nint)user));
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Unlisten(ulong handle)
    {
        _current._unlistens++;
        return _current._listeners.RemoveAll(l => l.Handle == handle) > 0 ? 0 : 2;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Status(JumpNative.Status* status)
    {
        status->Available = 1;  // available alone must not make the managed capability true
        status->Installed = _current._installed ? (byte)1 : (byte)0;
        var text = Encoding.UTF8.GetBytes(_current._reason);
        for (var i = 0; i < Math.Min(text.Length, 127); i++) status->Reason[i] = text[i];
        return 0;
    }

    private ModContext Mod(ulong owner)
    {
        var mod = HostAccess.CreateContext(new ModInfo("jump-" + owner, "Jump", "1", Path.GetTempPath()), owner, Path.GetTempPath());
        _mods.Add(mod);
        return mod;
    }

    private static IDisposable Subscribe(ModContext mod, JumpSelectingHandler handler)
    {
        var outer = ModContext.CurrentMod;
        try { ModContext.CurrentMod = mod; return Players.OnJumpSelecting(handler); }
        finally { ModContext.CurrentMod = outer; }
    }

    private JumpNative.Choice Fire(byte type = 14, byte world = 0)
    {
        var choice = new JumpNative.Choice { Size = 12, Entity = 42, World = world, Original = type, Chosen = type };
        foreach (var listener in _listeners.ToArray())
            ((delegate* unmanaged[Cdecl]<JumpNative.Choice*, void*, void>)listener.Fn)(&choice, (void*)listener.User);
        return choice;
    }

    [Fact]
    public void AbiAndRawEnumMatchTheGame()
    {
        Assert.Equal(12, sizeof(JumpNative.Choice));
        Assert.Equal(176, sizeof(JumpNative.Status));
        Assert.Equal(32, sizeof(JumpNative.Table));
        Assert.Equal(10, (int)Marshal.OffsetOf<JumpNative.Choice>(nameof(JumpNative.Choice.Chosen)));
        Assert.Equal(48, (int)Marshal.OffsetOf<JumpNative.Status>(nameof(JumpNative.Status.Reason)));
        Assert.Equal(Enumerable.Range(0, 20).Select(i => (byte)i), Enum.GetValues<JumpType>().Select(v => (byte)v));
        Assert.Equal((byte)14, (byte)JumpType.Mountain);
        Assert.Equal((byte)1, (byte)JumpType.Default);
        Assert.Equal(new[] { "Invalid", "Default", "DoubleDefault", "DoubleSprint", "DoubleMountain", "Sprint",
            "DefaultSubmerged", "StruggleSubmerged", "Glider", "HookSwingEnter", "HookSwingDefaultExit", "HookSwingSprintExit",
            "LadderClimbing", "FreeClimbing", "Mountain", "Slide", "Attack", "Airwolf", "NpcMovement", "JumpPad" }, Enum.GetNames<JumpType>());
    }

    [Fact]
    public void ChosenPropagatesAndWorldsRemainDistinct()
    {
        JumpSelection seen = default;
        using var sub = Subscribe(Mod(71), (ref JumpSelection jump) => { seen = jump; jump.Chosen = JumpType.Default; });
        Assert.Equal(71ul, Assert.Single(_listeners).Owner);
        var result = Fire(world: 1);
        Assert.Equal((byte)1, result.Chosen);
        Assert.Equal(new EntityId(42), seen.Entity);
        Assert.Equal(JumpWorld.Prediction, seen.World);
        Assert.Equal(JumpType.Mountain, seen.Original);
        Assert.Equal(JumpType.Mountain, seen.Chosen);
        Assert.Equal((byte)14, result.Original);
        Fire();
        Assert.Equal(JumpWorld.Server, seen.World);
    }

    [Fact]
    public void TwoHandlersRunInNativeRegistrationOrder()
    {
        var seen = new List<JumpType>();
        using var first = Subscribe(Mod(72), (ref JumpSelection jump) => { seen.Add(jump.Chosen); jump.Chosen = JumpType.Sprint; });
        using var second = Subscribe(Mod(73), (ref JumpSelection jump) => { seen.Add(jump.Chosen); jump.Chosen = JumpType.Default; });
        Assert.Equal((byte)1, Fire().Chosen);
        Assert.Equal(new[] { JumpType.Mountain, JumpType.Sprint }, seen);
    }

    [Fact]
    public void ExceptionsPreserveThePreviousChoiceAndLogOncePerMod()
    {
        var mod = Mod(74);
        using var first = Subscribe(mod, (ref JumpSelection jump) => jump.Chosen = JumpType.Sprint);
        using var broken = Subscribe(mod, (ref JumpSelection jump) => { jump.Chosen = JumpType.Default; throw new InvalidOperationException("test fault"); });
        using var anotherBroken = Subscribe(mod, (ref JumpSelection jump) => throw new InvalidOperationException("another fault"));
        Assert.Equal((byte)5, Fire().Chosen);
        Assert.Equal((byte)5, Fire().Chosen);
        var log = Assert.Single(_logs, l => l.Level == LogLevel.Error);
        Assert.Equal(74ul, log.Owner);
        Assert.Contains("test fault", log.Text);
    }

    [Theory]
    [InlineData(20)]
    [InlineData(255)]
    public void InvalidChosenThrowsBeforeNative(int invalid)
    {
        var jump = default(JumpSelection);
        Assert.Throws<ArgumentOutOfRangeException>(() => jump.Chosen = (JumpType)invalid);
        Assert.Equal(JumpType.Invalid, jump.Chosen);
        using var sub = Subscribe(Mod(75), (ref JumpSelection value) => value.Chosen = (JumpType)invalid);
        Assert.Equal((byte)14, Fire().Chosen);  // callback containment also covers the validating setter
    }

    [Fact]
    public void DisposeUnlistensOnceAndAStaleCallbackDoesNothing()
    {
        var calls = 0;
        var sub = Subscribe(Mod(76), (ref JumpSelection jump) => calls++);
        var stale = Assert.Single(_listeners);
        sub.Dispose();
        sub.Dispose();
        Assert.Empty(_listeners);
        Assert.Equal(1, _unlistens);
        var choice = new JumpNative.Choice { Size = 12, Original = 14, Chosen = 14 };
        ((delegate* unmanaged[Cdecl]<JumpNative.Choice*, void*, void>)stale.Fn)(&choice, (void*)stale.User);
        Assert.Equal(0, calls);
        Assert.Equal((byte)14, choice.Chosen);
    }

    [Fact]
    public void UnloadClosesAdmissionAndRemovesEverySubscription()
    {
        var mod = Mod(77);
        using var first = Subscribe(mod, (ref JumpSelection jump) => jump.Chosen = JumpType.Default);
        using var second = Subscribe(mod, (ref JumpSelection jump) => jump.Chosen = JumpType.Sprint);
        Assert.Null(mod.BeginUnload());
        Assert.Equal((byte)14, Fire().Chosen);
        mod.Retire();
        Assert.Empty(_listeners);
        Assert.Equal(2, _unlistens);
        Assert.Throws<InvalidOperationException>(() => Subscribe(mod, (ref JumpSelection jump) => { }));
    }

    [Fact]
    public void JobCallbackRestoresTheCallingModsContext()
    {
        var mod = Mod(78);
        ModContext? inside = null;
        using var sub = Subscribe(mod, (ref JumpSelection jump) => inside = ModContext.CurrentMod);
        var outer = Mod(79);
        ModContext? restored = null;
        var worker = new Thread(() =>
        {
            ModContext.CurrentMod = outer;
            try { Fire(); restored = ModContext.CurrentMod; }
            finally { ModContext.CurrentMod = null; }
        }) { IsBackground = true };
        worker.Start();
        Assert.True(worker.Join(TimeSpan.FromSeconds(5)));
        Assert.Same(mod, inside);
        Assert.Same(outer, restored);
    }

    [Fact]
    public void CapabilityRequiresInstalledAndUnavailableThrowsWithTheReason()
    {
        _installed = false;
        _reason = "jump return site changed on this build";
        JumpNative.ReportCapability();
        Assert.False(Capabilities.Is("players.jump_selection"));
        var error = Assert.Throws<NotSupportedException>(() => Players.OnJumpSelecting((ref JumpSelection jump) => { }));
        Assert.Contains(_reason, error.Message);
        Assert.Empty(_listeners);
        _installed = true;
        JumpNative.ReportCapability();
        Assert.True(Capabilities.Is("players.jump_selection"));
    }

    // Job-thread admission and the first-registration/unload race must keep the host's unload wait accurate.
    [Fact]
    public void InflightJobCallbackDefersUnloadUntilItLeaves()
    {
        var mod = Mod(80);
        using var entered = new ManualResetEventSlim();
        using var release = new ManualResetEventSlim();
        var calls = 0;
        using var sub = Subscribe(mod, (ref JumpSelection jump) =>
        {
            Interlocked.Increment(ref calls);
            entered.Set();
            if (!release.Wait(TimeSpan.FromSeconds(10))) throw new TimeoutException();
            jump.Chosen = JumpType.Default;
        });
        JumpNative.Choice result = default;
        var worker = new Thread(() => result = Fire()) { IsBackground = true };
        worker.Start();
        try
        {
            Assert.True(entered.Wait(TimeSpan.FromSeconds(5), TestContext.Current.CancellationToken));
            Assert.Contains("kiln.jump", mod.BeginUnload());
            Assert.Contains("kiln.jump", mod.UnloadWaitsFor());
            Assert.Equal((byte)14, Fire().Chosen);
            Assert.Equal(1, Volatile.Read(ref calls));
        }
        finally
        {
            release.Set();
            Assert.True(worker.Join(TimeSpan.FromSeconds(5)));
        }
        Assert.Equal((byte)1, result.Chosen);
        Assert.Null(mod.UnloadWaitsFor());
        mod.Retire();
        Assert.Empty(_listeners);
    }

    [Fact]
    public void SuccessfulDispatchDoesNotAllocate()
    {
        using var sub = Subscribe(Mod(81), (ref JumpSelection jump) => jump.Chosen = JumpType.Default);
        var listener = Assert.Single(_listeners);
        var fn = (delegate* unmanaged[Cdecl]<JumpNative.Choice*, void*, void>)listener.Fn;
        var choice = new JumpNative.Choice { Size = 12, Original = 14, Chosen = 14 };
        for (var i = 0; i < 1000; i++) fn(&choice, (void*)listener.User);
        var before = GC.GetAllocatedBytesForCurrentThread();
        for (var i = 0; i < 10000; i++) fn(&choice, (void*)listener.User);
        Assert.Equal(0, GC.GetAllocatedBytesForCurrentThread() - before);
    }

#pragma warning disable xUnit1051 // Both workers must finish every barrier phase, even if the test is cancelled.
    [Fact]
    public void FirstRegistrationRacingUnloadDoesNotAdmitCallsAfterUnload()
    {
        const int iterations = 20000;
        using var barrier = new Barrier(3);
        ModContext mod = null!;
        IDisposable? subscription = null;
        Exception? error = null;
        var calls = 0;
        var lateCalls = 0;
        var register = new Thread(() =>
        {
            for (var i = 0; i < iterations; i++)
            {
                barrier.SignalAndWait();
                try { subscription = Subscribe(mod, (ref JumpSelection jump) => calls++); }
                catch (InvalidOperationException) { }
                catch (Exception e) { error = e; }
                barrier.SignalAndWait();
            }
        }) { IsBackground = true };
        var unload = new Thread(() =>
        {
            for (var i = 0; i < iterations; i++)
            {
                barrier.SignalAndWait();
                try { mod.BeginUnload(); }
                catch (Exception e) { error = e; }
                barrier.SignalAndWait();
            }
        }) { IsBackground = true };
        register.Start();
        unload.Start();
        for (var i = 0; i < iterations; i++)
        {
            mod = Mod((ulong)(1000 + i));
            subscription = null;
            calls = 0;
            barrier.SignalAndWait();
            barrier.SignalAndWait();
            Fire();
            lateCalls += calls;
            mod.Retire();
            subscription?.Dispose();
        }
        Assert.True(register.Join(TimeSpan.FromSeconds(5)));
        Assert.True(unload.Join(TimeSpan.FromSeconds(5)));
        Assert.Null(error);
        Assert.Equal(0, lateCalls);
    }
#pragma warning restore xUnit1051

    [Fact]
    public void NullHandlersAreRejected()
    {
        Assert.Throws<ArgumentNullException>(() => Players.OnJumpSelecting(null!));
        Assert.Empty(_listeners);
    }
}
