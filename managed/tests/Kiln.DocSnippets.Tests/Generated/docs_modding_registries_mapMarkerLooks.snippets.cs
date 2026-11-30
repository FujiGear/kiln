// Made by tools/docs-site/snippets.py from docs/kiln/modding/registries/mapMarkerLooks.md: do not edit; edit the page or
// tools/docs-site/snippets.json and run python3 -I tools/docs-site/snippets.py
#pragma warning disable CS1591

namespace DocSnippets.docs_modding_registries_mapMarkerLooks_1
{
#line 52 "docs/kiln/modding/registries/mapMarkerLooks.md"
[RegistryEntryPoints(RegistryEntryPoint.GameStart)]
public sealed class QuietMap : Mod
{
    public override void OnRegistry(RegistryContext context)
    {
        if (!Kiln.Registry.Registries.Available) return;
        Kiln.Registry.Registries.For(context).Alter(stage =>
        {
            var spire = stage.MapMarkerLooks["game:marker_a17072be"];
            spire.FastTravelAction = false;
        });
    }
}
#line default
}
