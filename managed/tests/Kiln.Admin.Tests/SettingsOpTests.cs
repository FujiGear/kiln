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
    public void Inside_the_range_or_without_one_it_goes_to_kiln_settings()
    {
        Assert.Null(Ops.OperatorRefusal(Info(SettingKind.Float, 0.25, 2.5), J("2.5")));
        Assert.Null(Ops.OperatorRefusal(Info(SettingKind.Duration, 2 * 60e9, 60 * 60e9), J("\"45m\"")));  // kiln.settings parses it
        Assert.Null(Ops.OperatorRefusal(Info(SettingKind.Bool, 0, 1), J("true")));
        Assert.Null(Ops.OperatorRefusal(Info(SettingKind.Float, 0, 0, SettingFlags.Unknown), J("50")));
    }
}
