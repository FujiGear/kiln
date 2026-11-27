// SPDX-License-Identifier: MIT
// 0.2.0-dev.32 round 2: offline authoring of the buffs (magnitude, tick interval), abilities (length), impacts and items.launch
// fields: relative edits over seeded values, as mods/samples/SpellRegistry makes them in a game; dev.32 J1c: impacts.radius and gravity,
// items.gem, buff, bonus and restore.
#pragma warning disable KILNX031
using Kiln;
using Kiln.Registry;
using DataRegistry = Kiln.Registry.Registry;

namespace TestMods;

public sealed class TkSpellRegistryMod : Mod
{
    public override void OnRegistry(RegistryContext context)
    {
        DataRegistry.For(context).Alter(view =>
        {
            var burn = view.Buffs["game:buff_748645cd"];
            burn.Magnitude = burn.Magnitude * 2;
            burn.Tick.Interval = TimeSpan.FromSeconds(burn.Tick.Interval.TotalSeconds / 2);
            var cast = view.Abilities["game:attack_player_staff_fixedanim_fireball_fast"];
            cast.Length = cast.Length - TimeSpan.FromSeconds(0.5);
            var bolt = view.Impacts["game:projectile_player_staff_fireball_1"];
            if (bolt.Kind == ImpactKind.Projectile) bolt.Lifetime = TimeSpan.FromSeconds(8);
            bolt.PushBack = ImpactPushBack.Big;
            var spell = view.Items["game:ammo_t1_spell_fire_ball_lvl10"];
            spell.Launch.Speed = spell.Launch.Speed + 10;
            // dev.32 J1c: an impact's size and gravity, a gem's numbers, a food's buff and bonus, a potion's heal
            bolt.Radius = bolt.Radius * 2;
            bolt.Gravity = 0;
            var gem = view.Items["game:t1_gem_gemofbleeding"];
            gem.Gem.Damage = gem.Gem.Damage + 6;
            gem.Gem.DebuffDuration = gem.Gem.DebuffDuration * 1.5;
            var coffee = view.Items["game:food_t6_dish_hydration_coffeeblack"];
            coffee.Buff.Duration = TimeSpan.FromMinutes(90);
            coffee.Bonus.Stamina = coffee.Bonus.Stamina + 20;
            coffee.Bonus.MeleeDamage = 0.1;
            var potion = view.Items["game:consumable_potion_health_t4"];
            potion.Restore.Health = potion.Restore.Health * 1.25;
            var bandage = view.Items["game:consumable_bandage_t1"];
            bandage.Restore.HealthShare = 0.1;
        });
    }
}
