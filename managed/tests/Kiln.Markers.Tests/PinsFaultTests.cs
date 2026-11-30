// SPDX-License-Identifier: MIT
// review-pins4: handler faults are removed and logged only once per mod.
using Kiln;
using Xunit;

namespace MarkersTests;

public sealed class PinsFaultTests : MarkersFixture
{
    public PinsFaultTests() => FakePins.Install();

    [Fact]
    public void Several_faulting_pin_handlers_of_one_mod_are_removed_but_logged_only_once()
    {
        var noisy = Mod("many.faults", 77);
        var quiet = Mod("quiet.pins", 78);
        var faults = 0;
        var calls = 0;
        for (var i = 0; i < 2; i++)
            As(noisy, () => Markers.Pins.Subscribe(_ =>
            {
                faults++;
                throw new InvalidOperationException("boom");
            }));
        using var good = As(quiet, () => Markers.Pins.Subscribe(_ => calls++));
        FakePins.Raise(PinsNative.Reset, 1);
        FakePins.Raise(PinsNative.Reset, 2);
        Assert.Equal((2, 2, 1), (faults, calls, PinEvents.Handlers.Count));
        Assert.Single(Backend.Lines, line => line.Contains("Markers.Pins handler threw and was removed", StringComparison.Ordinal));
    }

    [Fact]
    public void A_logging_failure_does_not_keep_a_faulting_handler_or_skip_other_mods()
    {
        var noisy = Mod("broken.log", 77);
        var quiet = Mod("good.watch", 78);
        var faults = 0;
        var calls = 0;
        Backend.DuringLog = () => throw new InvalidOperationException("logger unavailable");
        using var bad = As(noisy, () => Markers.Pins.Subscribe(_ =>
        {
            faults++;
            throw new InvalidOperationException("boom");
        }));
        using var good = As(quiet, () => Markers.Pins.Subscribe(_ => calls++));
        for (ulong sequence = 1; sequence <= 3; sequence++) FakePins.Raise(PinsNative.Reset, sequence);
        Assert.Equal((1, 3, 1), (faults, calls, PinEvents.Handlers.Count));
    }
}
