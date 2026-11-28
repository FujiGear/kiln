// SPDX-License-Identifier: MIT
// Kiln.Settings' value conversion (what Settings.Set hands kiln.settings): since 0.2.0-dev.32 no range limits a mod's value
// ("no limits for mods"), so the conversion is the check a duration or whole number gets for its storage, the game's 64-bit
// count. Review of OWNER-CALLS: TimeSpan.MaxValue, "1e12h" and a double past 2^63 wrapped to a negative count (unchecked
// casts) that kiln.settings then wrote; a whole double above 9e15 was refused as "needs a whole number".
using Kiln;
using Xunit;

namespace Kiln.Api.Tests;

public sealed class SettingsValuesTests
{
    private static (bool Ok, long Integer, double Number, string Error) Convert(SettingKind kind, object? value)
    {
        var ok = Settings.ConvertValue(kind, value, out var integer, out var number, out var error);
        return (ok, integer, number, error);
    }

    [Fact]
    public void A_duration_the_64_bit_nanosecond_count_cannot_hold_is_refused_never_wrapped()
    {
        foreach (var value in new object[] { TimeSpan.MaxValue, TimeSpan.MinValue, TimeSpan.FromDays(200_000), "1e12h", "1e300 min", 1e19, -1e19, 9.3e18 })
        {
            var r = Convert(SettingKind.Duration, value);
            Assert.False(r.Ok, $"{value}: accepted as {r.Integer}");
            Assert.Contains("64-bit", r.Error);
        }
        foreach (var value in new object[] { "NaNm", "Infinityh", double.NaN })
            Assert.False(Convert(SettingKind.Duration, value).Ok, $"{value}");
    }

    [Fact]
    public void A_duration_the_count_holds_is_kept_exactly()
    {
        Assert.Equal(7_200_000_000_000, Convert(SettingKind.Duration, TimeSpan.FromHours(2)).Integer);
        Assert.Equal(2_700_000_000_000, Convert(SettingKind.Duration, "45m").Integer);
        Assert.Equal(17_280_000_000_000_000, Convert(SettingKind.Duration, TimeSpan.FromDays(200)).Integer);
        var big = Convert(SettingKind.Duration, 1e16);  // 115 days as a double count: a whole number, past 2^53
        Assert.True(big.Ok, big.Error);
        Assert.Equal(10_000_000_000_000_000, big.Integer);
        Assert.True(Convert(SettingKind.Duration, -5).Ok);  // no range: a negative count is the mod's to set
        var half = Convert(SettingKind.Duration, 1.5);
        Assert.False(half.Ok);
        Assert.Contains("whole number", half.Error);
    }

    [Fact]
    public void A_whole_number_past_the_64_bit_count_is_refused_and_a_factor_is_left_to_kiln_settings()
    {
        var r = Convert(SettingKind.Int, 1e30);
        Assert.False(r.Ok);
        Assert.Contains("64-bit", r.Error);
        Assert.True(Convert(SettingKind.Int, 300).Ok);    // kiln.settings says it does not fit the byte
        var f = Convert(SettingKind.Float, 1e30);          // kiln.settings: a float32 holds it (1e39 does not)
        Assert.True(f.Ok);
        Assert.Equal(1e30, f.Number);
    }
}
