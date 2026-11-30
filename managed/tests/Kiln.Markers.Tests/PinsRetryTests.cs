// SPDX-License-Identifier: MIT
// review-pins4: failed subscription retries must keep bounded process state.
using Kiln;
using Xunit;

namespace MarkersTests;

public sealed class PinsRetryTests : MarkersFixture
{
    public PinsRetryTests() => FakePins.Install();

    private sealed class CountingBackend(FakeBackend inner) : IKilnBackend
    {
        public int PinOwners;
        public string Version => inner.Version;
        public bool IsTickThread => true;
        public bool HasFeature(string name) => false;
        public void Log(ulong owner, LogLevel level, string text) => inner.Log(owner, level, text);
        public nint Service(string name, uint minVersion) => inner.Service(name, minVersion);
        public ulong OwnerCreate(string id)
        {
            if (id == "kiln.pins") PinOwners++;
            return 4242;
        }
    }

    [Fact]
    public void Unavailable_subscription_retries_reuse_one_process_owner_and_can_recover()
    {
        var backend = new CountingBackend(Backend);
        Kiln.Backend.Current = backend;
        var mod = Mod("retry.pins", 77);
        FakePins.SubscribeRc = PinsNative.Unavailable;
        for (var i = 0; i < 32; i++)
        {
            using var sub = As(mod, () => Markers.Pins.Subscribe(_ => { }));
        }
        Assert.Equal(32, FakePins.Subscribes);  // one attempt per explicit call, no retry loop or background timer
        Assert.Equal(1, backend.PinOwners);
        FakePins.SubscribeRc = PinsNative.Ok;
        var calls = 0;
        using var recovered = As(mod, () => Markers.Pins.Subscribe(_ => calls++));
        using var another = As(mod, () => Markers.Pins.Subscribe(_ => { }));
        FakePins.Raise(PinsNative.Reset, 1);
        Assert.Equal(1, calls);
        Assert.Equal(33, FakePins.Subscribes);  // success stops further attempts
        Assert.Equal(1, backend.PinOwners);
    }

}
