// SPDX-License-Identifier: MIT
// Kiln.Rules in the capability registry (Kiln.Capabilities; docs/kiln/services/caps.md). Reported at the service's
// start (RulesStartup, the first service tick, on both sides). kiln.rules has only the core's row; its sigdb features
// are lowered when the table is missing. Nothing in Kiln.Rules throws for a missing table (a rule set is kept and
// applied where the hooks are), so it has no row of its own.
namespace Kiln;

internal static unsafe class RulesCaps
{
    /// <summary>kiln.rules' table is here (the core's row).</summary>
    public const string Service = RulesNative.Service;

    /// <summary>The sigdb features kiln.rules serves.</summary>
    public static readonly string[] Features =
    [
        "rules.consume", "rules.consume_buff", "rules.costs", "rules.craft", "rules.cursor", "rules.dig", "rules.flight",
        "rules.fly", "rules.glide", "rules.glide_steer", "rules.glide_stick", "rules.glide_view", "rules.noclip",
        "rules.shroud", "rules.storage", "rules.zone",
        "rules.player_compass", "rules.player_nameplate", "rules.player_near", "rules.player_near_extra",
        "rules.no_glider", "rules.fall_speed",  // since 0.2.0-dev.32.12
        "rules.active_altar_placement", "rules.active_altar_removal",
    ];

    internal static readonly ServiceCapRows Rows = new(Service, Report);

    private static void Report()
    {
        if (RulesNative.T == null) ServiceCaps.LowerFeatures(Service, Features);
        ReportSkillCost();
        // rule zones and altar classes (since 0.2.0-dev.32.16): their rows from their inputs; their runtime reports again
        // about once a second
        RuleZoneRuntime.Report();
        AltarClassRuntime.Report();
        var hooks = RulesNative.Hooks;
        ReportAltarHook(hooks, RulesNative.HookActiveAltarPlacement, "rules.active_altar_placement");
        ReportAltarHook(hooks, RulesNative.HookActiveAltarRemoval, "rules.active_altar_removal");
        ServiceCaps.Report("rules.view_ranges", ViewRangesAvailable(hooks) ? CapabilityState.Available : CapabilityState.Unavailable,
            ViewRangesAvailable(hooks) ? CapabilityReason.None : RulesNative.T == null ? CapabilityReason.ServiceOlder : CapabilityReason.SymbolMissing,
            ViewRangesDetail(hooks));
    }

    private static void ReportAltarHook(uint hooks, uint bit, string id)
    {
        if (RulesNative.T != null && (hooks & bit) == 0)
            ServiceCaps.LowerOff(id, CapabilityReason.Faulted,
                "the native rules hook or its item layout is unavailable");
    }

    internal static bool ViewRangesAvailable(uint hooks) =>
        (hooks & (RulesNative.HookPlayerCompass | RulesNative.HookPlayerNameplate)) != 0;

    internal static string ViewRangesDetail(uint hooks)
    {
        string State(uint bit) => (hooks & bit) != 0 ? "on" : "OFF";
        return $"player view distances: compass {State(RulesNative.HookPlayerCompass)}, nameplate {State(RulesNative.HookPlayerNameplate)}, " +
               $"near primary {State(RulesNative.HookPlayerNear)}, near additional {State(RulesNative.HookPlayerNearExtra)}";
    }

    // PlayerRules.SkillCost (mod API 0.2.30): kiln.skills' cost members and its shadow hooks (PointsSpent among them).
    // Level 2 is a game client with the skill screen's hook too.
    private static void ReportSkillCost()
    {
        var t = RulesSkillCost.T;
        var level = t == null ? 0u : t->ShadowOn();
        if (t == null)
        {
            ServiceCaps.Report(RulesSkillCost.Capability, CapabilityState.Unavailable, CapabilityReason.ServiceOlder,
                "kiln.skills has no skill cost members (older than 0.2.0-dev.31.33, or not loaded)");
            ServiceCaps.Report(RulesSkillCost.ClientCapability, CapabilityState.Unavailable, CapabilityReason.ServiceOlder,
                "kiln.skills has no skill cost members (older than 0.2.0-dev.31.33, or not loaded)");
            return;
        }
        if (level == 0)
        {
            ServiceCaps.Report(RulesSkillCost.Capability, CapabilityState.Unavailable, CapabilityReason.SymbolMissing,
                "kiln.skills' PointsSpent, Reachable and NodeSet hooks are off on this build (feature skills.shadow)");
            ServiceCaps.Report(RulesSkillCost.ClientCapability, CapabilityState.Unavailable, CapabilityReason.SymbolMissing,
                "kiln.skills' hooks are off on this build (feature skills.shadow)");
            return;
        }
        ServiceCaps.Report(RulesSkillCost.Capability, CapabilityState.Available);
        if (level >= 2) ServiceCaps.Report(RulesSkillCost.ClientCapability, CapabilityState.Available);
        else
            ServiceCaps.Report(RulesSkillCost.ClientCapability, CapabilityState.Unavailable, CapabilityReason.NeedsKilnClient,
                "a player's own game counts the factor only with Kiln 0.2.0-dev.31.33 or later and its skill screen hook; a game without Kiln may show \"not enough points\"");
    }
}
