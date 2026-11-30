// Made by tools/docs-site/snippets.py from docs/kiln/modding/registries/intro.md: do not edit; edit the page or
// tools/docs-site/snippets.json and run python3 -I tools/docs-site/snippets.py
#pragma warning disable CS1591

namespace DocSnippets.docs_modding_registries_intro_1
{
#line 51 "docs/kiln/modding/registries/intro.md"
[RegistryEntryPoints(RegistryEntryPoint.GameStart)]
public sealed class QuickStart : Mod
{
    public override void OnRegistry(RegistryContext context)
    {
        if (!Kiln.Registry.Registries.Available) return;
        Kiln.Registry.Registries.For(context).Alter(stage =>
        {
            var intro = stage.Intro;
            intro.LogoFade = TimeSpan.FromSeconds(0.25);
            intro.LogoHold = TimeSpan.FromSeconds(0.2);
            intro.AfterLogos = TimeSpan.Zero;
            intro.MenuFade = TimeSpan.FromSeconds(0.5);
        });
    }
}
#line default
}
