// Made by tools/docs-site/snippets.py from docs/kiln/modding/registries/difficultyPresets.md: do not edit; edit the page or
// tools/docs-site/snippets.json and run python3 -I tools/docs-site/snippets.py
#pragma warning disable CS1591

namespace DocSnippets.docs_modding_registries_difficultyPresets_1
{
#line 93 "docs/kiln/modding/registries/difficultyPresets.md"
[RegistryEntryPoints(RegistryEntryPoint.GameStart)]
public sealed class HardPresetEditor : Mod
{
    public override void OnRegistry(RegistryContext context)
    {
        if (!Kiln.Registry.Registries.Available) return;
        Kiln.Registry.Registries.For(context).Alter(stage =>
        {
            var hard = stage.DifficultyPresets["game:hard"];
            hard.PlayerHealthFactor = 2.5;
            hard.TombstoneMode = DifficultyPresetTombstoneMode.NoTombstone;
            hard.DayTimeDuration = TimeSpan.FromSeconds(1234.5);
        });
    }
}
#line default
}
