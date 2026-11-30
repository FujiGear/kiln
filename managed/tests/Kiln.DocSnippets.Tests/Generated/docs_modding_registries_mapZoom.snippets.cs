// Made by tools/docs-site/snippets.py from docs/kiln/modding/registries/mapZoom.md: do not edit; edit the page or
// tools/docs-site/snippets.json and run python3 -I tools/docs-site/snippets.py
#pragma warning disable CS1591

namespace DocSnippets.docs_modding_registries_mapZoom_1
{
#line 51 "docs/kiln/modding/registries/mapZoom.md"
[RegistryEntryPoints(RegistryEntryPoint.GameStart)]
public sealed class WiderMap : Mod
{
    public override void OnRegistry(RegistryContext context)
    {
        if (!Kiln.Registry.Registries.Available) return;
        Kiln.Registry.Registries.For(context).Alter(stage =>
        {
            var levels = stage.MapZoom.Levels;
            for (var i = 0; i < levels.Count; i++)
                levels[i].Scale = levels[i].Scale * 2;  // the value below this mod
        });
    }
}
#line default
}
