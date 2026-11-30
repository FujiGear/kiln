// Made by tools/docs-site/snippets.py from docs/kiln/modding/registries/impacts.md: do not edit; edit the page or
// tools/docs-site/snippets.json and run python3 -I tools/docs-site/snippets.py
#pragma warning disable CS1591

namespace DocSnippets.docs_modding_registries_impacts_1
{
    [RegistryEntryPoints(RegistryEntryPoint.GameStart | RegistryEntryPoint.WorldLoad)]
    public sealed partial class Snippet : Mod
    {
        public override void OnRegistry(RegistryContext context)
        {
            if (!Kiln.Registry.Registries.Available) return;
#line 75 "docs/kiln/modding/registries/impacts.md"
Kiln.Registry.Registries.For(context).Alter(stage =>
{
    var bolt = stage.Impacts["game:projectile_player_staff_fireball_1"];
    bolt.Lifetime = TimeSpan.FromSeconds(bolt.Lifetime.TotalSeconds * 0.6667);   // with a 1.5x launch speed: the same reach
    stage.Impacts["game:explosion_player_spell_lightburst_explosion1"].PushBack = ImpactPushBack.VeryBig;
    stage.Items["game:ammo_t1_spell_fire_ball_lvl10"].Launch.Speed *= 1.5;
});
#line default
        }
    }
}
