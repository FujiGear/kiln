// SPDX-License-Identifier: MIT
// 0.2.0-dev.32 round 2: offline authoring of the buffs (magnitude, tick interval), abilities (length), impacts and items.launch
// fields: relative edits over seeded values, as mods/samples/SpellRegistry makes them in a game.
#pragma warning disable KILNX031
using Kiln;
using Kiln.Registry;
using DataRegistry = Kiln.Registry.Registries;

namespace TestMods;

public sealed class TkSpellRegistryMod : Mod
{
    public override void OnRegistry(RegistryContext context)
    {
        DataRegistry.For(context).Alter(stage =>
        {
            var burn = stage.Buffs["game:buff_748645cd"];
            burn.Magnitude = burn.Magnitude * 2;
            burn.Tick.Interval = TimeSpan.FromSeconds(burn.Tick.Interval.TotalSeconds / 2);
            // dev.32 R2d: the raw map, one config by its id, typed by its kind on the buff (a Sint32 config no named field names)
            if (burn.Configs[0x33333333] is { Kind: RegistryRawKind.Sint32 } extra) burn.Configs.Set(0x33333333, extra.Number + 1);
            var cast = stage.Abilities["game:attack_player_staff_fixedanim_fireball_fast"];
            cast.Length = cast.Length - TimeSpan.FromSeconds(0.5);
            var bolt = stage.Impacts["game:projectile_player_staff_fireball_1"];
            if (bolt.Kind == ImpactKind.Projectile) bolt.Lifetime = TimeSpan.FromSeconds(8);
            bolt.PushBack = ImpactPushBack.Big;
            var spell = stage.Items["game:ammo_t1_spell_fire_ball_lvl10"];
            spell.Launch.Speed = spell.Launch.Speed + 10;
        });
    }
}
