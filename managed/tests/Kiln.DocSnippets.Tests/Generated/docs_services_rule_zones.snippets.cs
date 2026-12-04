// Made by tools/docs-site/snippets.py from docs/kiln/services/rule-zones.md: do not edit; edit the page or
// tools/docs-site/snippets.json and run python3 -I tools/docs-site/snippets.py
#pragma warning disable CS1591

namespace DocSnippets.docs_services_rule_zones_1
{
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 12 "docs/kiln/services/rule-zones.md"
if (!RuleZones.Available) return;    // Available also starts the service: ask it in OnLoad
var r = RuleZones.Set("spawn-hub", new RuleZone
{
    Name = "Town square", Shape = ZoneShape.Cylinder, Center = new(3800, 835, 1430), Radius = 40, Min = new(0, 800, 0), Max = new(0, 900, 0),
    Rules = ZoneRules.NoBuilding | ZoneRules.NoTerraforming | ZoneRules.NoGlider | ZoneRules.VisitorsOnly,
    Exempt = new RuleExemptions { Groups = ["admin", "builders"] },
});
// a market inside the town: a smaller zone with no rule lifts the town's rules inside it
if (r.Ok) r = RuleZones.Set("market", new RuleZone { Shape = ZoneShape.Box, Min = new(3790, 830, 1420), Max = new(3810, 850, 1440) });
if (!r.Ok) Log.Warn(r.Reason!);    // RuleUnavailable names the row that is off
#line default
        }
    }
}

namespace DocSnippets.docs_services_rule_zones_2
{
    public sealed partial class Snippet : Mod
    {
#line 25 "docs/kiln/services/rule-zones.md"
[Subscribe] void OnRefused(RuleZoneRefusedEvent e) => Log.Info($"{e.Player}: {e.Rule} in {e.Zone.DisplayName} ({e.Action})");
#line default
    }
}
