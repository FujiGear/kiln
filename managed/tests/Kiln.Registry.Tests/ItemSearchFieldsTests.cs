// SPDX-License-Identifier: MIT
// GreeneyeDS ports, gap row 7 (0.2.0-dev.32.12): the item data Find and Quick Deposit read from the game's ItemInfo by offset
// (perkIds, uiBuffValues' amounts, ammunitionType, equipment.placedEntity, category, rarity, the equipment slot) is already typed
// on the items registry: a read through the stage gives each as a Kiln value, by the regmap rows that name those very members
// (regmap/common/items.json: perks -> perkReferences / perkIds, ammunition -> ammunitionType, placedTemplate ->
// equipment.placedEntity, proven against each build's reflection by tools/registrygen/regmap_check.py). Reading records no edit.
using System.Runtime.CompilerServices;
using System.Text.Json.Nodes;
using Kiln;
using Kiln.Registry;
using DataRegistry = Kiln.Registry.Registries;
using Xunit;

namespace Kiln.RegistryTests;

public sealed class ItemSearchFieldsTests
{
    private static RegistryContext Frame(Func<string, string, string> field) =>
        new(HostAccess.CreateContext(new ModInfo("find", "Find", "1", "."), 77, "."), RegistryEntryPoint.WorldLoad, RegistryPhase.Alter, null,
            "entries", (_, id, f) => field(id, f), (_, _) => ["game:weapon_t3_1h_sword_02", "game:ammo_t1_spell_fire_ball_lvl10", "game:prop_production_t3_oven"]);

    // What the registry's reader answers per field, as the game data holds it (made-up perks and amounts).
    private static string Field(string id, string field) => (id, field) switch
    {
        ("game:weapon_t3_1h_sword_02", "perks") => """["game:perk_backstab_damage","game:perk_damage_ice"]""",
        ("game:weapon_t3_1h_sword_02", "category") => "\"weapons\"",
        ("game:weapon_t3_1h_sword_02", "rarity") => "\"legendary\"",
        ("game:weapon_t3_1h_sword_02", "equipSlot") => "\"meleeWeapon\"",
        ("game:ammo_t1_spell_fire_ball_lvl10", "ammunition") => "\"spell\"",
        ("game:ammo_t1_spell_fire_ball_lvl10", "placedTemplate") => "\"game:projectile_player_spell_fireball_1\"",
        ("game:prop_production_t3_oven", "placedTemplate") => "\"game:prop_production_t3_oven\"",
        ("game:prop_production_t3_oven", "category") => "\"buildTools\"",
        (_, "perks") => "[]",
        (_, "ammunition") => "\"none\"",
        (_, "placedTemplate") => "null",
        (_, "category") => "\"consumables\"",
        (_, "rarity") => "\"common\"",
        (_, "equipSlot") => "\"none\"",
        (_, "buff.duration") => "600.0",
        (_, "bonus.health") => "25",
        (_, "restore.mana") => "40",
        _ => "0",
    };

    [Fact]
    public void A_search_mod_reads_perks_ammunition_placed_template_and_buff_amounts_as_typed_registry_fields()
    {
        var context = Frame(Field);
        using var scope = context.Enter();
        DataRegistry.For(context).Alter(stage =>
        {
            var sword = stage.Items["game:weapon_t3_1h_sword_02"];
            Assert.Equal(["game:perk_backstab_damage", "game:perk_damage_ice"],
                sword.Perks.Select(p => p.Value));                                     // perkReferences / perkIds: a perk per rarity slot
            Assert.Equal(RegistryItemCategory.Weapons, sword.Category);
            Assert.Equal(RegistryRarity.Legendary, sword.Rarity);
            Assert.Equal(RegistryEquipSlot.MeleeWeapon, sword.EquipSlot);
            Assert.Equal(RegistryAmmunition.None, sword.Ammunition);
            Assert.Null(sword.PlacedTemplate);

            var spell = stage.Items["game:ammo_t1_spell_fire_ball_lvl10"];
            Assert.Equal(RegistryAmmunition.Spell, spell.Ammunition);                   // ammunitionType
            Assert.Equal("game:projectile_player_spell_fireball_1", spell.PlacedTemplate!.Value.Value);  // equipment.placedEntity
            Assert.Equal(TimeSpan.FromMinutes(10), spell.Buff.Duration);                // a food's or potion's buff, as uiBuffValues shows it
            Assert.Equal(25, spell.Bonus.Health);
            Assert.Equal(40, spell.Restore.Mana);

            var oven = stage.Items["game:prop_production_t3_oven"];
            Assert.Equal("game:prop_production_t3_oven", oven.PlacedTemplate!.Value.Value);  // "placed here": the template an item places
        });
        Assert.Null(context.CaptureIr());                                                 // reading is no edit
        context.Close();
    }

    [Fact]
    public void The_fields_are_mapped_onto_the_game_members_the_originals_read() => CheckRegmap();

    private static void CheckRegmap([CallerFilePath] string here = "")
    {
        // the regmap rows behind the typed fields: the same ItemInfo members Find and Quick Deposit read by offset
        var dir = Path.GetDirectoryName(here);
        while (dir is not null && !File.Exists(Path.Combine(dir, "regmap", "common", "items.json"))) dir = Path.GetDirectoryName(dir);
        Assert.NotNull(dir);
        var rows = JsonNode.Parse(File.ReadAllText(Path.Combine(dir!, "regmap", "common", "items.json")))!["rows"]!;
        string[] Paths(string row) => rows[row]!["paths"]!.AsArray().Select(p => p!.GetValue<string>()).ToArray();
        Assert.Equal(["perkReferences", "perkIds"], Paths("perks"));
        Assert.Equal(["ammunitionType"], Paths("ammunition"));
        Assert.Equal(["equipment.placedEntity"], Paths("placedTemplate"));
        Assert.Equal(["category"], Paths("category"));
        Assert.Equal(["rarity"], Paths("rarity"));
    }
}
