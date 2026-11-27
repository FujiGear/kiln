// SPDX-License-Identifier: MIT
using System.Text.Json;
using Xunit;

namespace Kiln.Admin.Tests;

/// <summary>settings_set is the launcher's live operator path: it keeps the game's own range (dev.32, owner 2026-11-27: "no limits
/// for mods" is a mod's Settings.Set only).</summary>
public sealed class SettingsOpTests
{
    private static SettingInfo Info(SettingKind kind, double min, double max, SettingFlags flags = SettingFlags.Live | SettingFlags.DocumentedRange) =>
        new(25, "enemyDamageFactor", "Enemies", kind, flags, "live", 1.0, 1.0, 1.0, min, max, [], 0x64);

    private static JsonElement J(string json) => JsonDocument.Parse(json).RootElement;

    [Fact]
    public void A_value_outside_the_game_s_range_is_refused_for_the_operator()
    {
        var why = Ops.OperatorRefusal(Info(SettingKind.Float, 0.25, 2.5), J("4"));
        Assert.NotNull(why);
        Assert.Contains("allowed 0.25 to 2.5", why);
        Assert.Contains("the game's own range", why);
        Assert.NotNull(Ops.OperatorRefusal(Info(SettingKind.Float, 0.25, 2.5), J("\"0.1\"")));
        Assert.Contains("allowed 2 min to 60 min", Ops.OperatorRefusal(Info(SettingKind.Duration, 2 * 60e9, 60 * 60e9), J("7200000000000")));
    }

    [Fact]
    public void A_duration_as_text_is_checked_as_kiln_settings_reads_it()
    {
        // review of OWNER-CALLS: "90m" went to kiln.settings unchecked (no limit for a mod: Kiln.Admin's), so an operator got past
        // the game's range with text, and the value was kept past a restart through Kiln.Admin's widened bound
        var day = Info(SettingKind.Duration, 2 * 60e9, 60 * 60e9);
        foreach (var text in new[] { "90m", "90 min", "90M", "2h", "1.5h", "5400s", "5400000000000", "5400000000000ns", "1m" })
            Assert.Contains("allowed 2 min to 60 min", Ops.OperatorRefusal(day, J($"\"{text}\"")));
        foreach (var text in new[] { "45m", "45 min", "0.5h", "2700s", "2700000000000", " 45m " })
            Assert.Null(Ops.OperatorRefusal(day, J($"\"{text}\"")));
        // text the range check cannot read is refused here, never let past it
        Assert.Contains("not a value", Ops.OperatorRefusal(day, J("\"soon\"")));
        Assert.Contains("not a value", Ops.OperatorRefusal(Info(SettingKind.Float, 0.25, 2.5), J("\"lots\"")));
    }

    [Fact]
    public void Inside_the_range_or_without_one_it_goes_to_kiln_settings()
    {
        Assert.Null(Ops.OperatorRefusal(Info(SettingKind.Float, 0.25, 2.5), J("2.5")));
        Assert.Null(Ops.OperatorRefusal(Info(SettingKind.Duration, 2 * 60e9, 60 * 60e9), J("\"45m\"")));  // kiln.settings parses it
        Assert.Null(Ops.OperatorRefusal(Info(SettingKind.Bool, 0, 1), J("true")));
        Assert.Null(Ops.OperatorRefusal(Info(SettingKind.Float, 0, 0, SettingFlags.Unknown), J("50")));
    }
}
