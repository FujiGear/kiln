// SPDX-License-Identifier: MIT
// DisplayNames.FromDebugName (since 0.2.0-dev.31.35): the readable name every DisplayName falls back to. The names are the
// game's own debug names (Kiln.Items' shipped items.tsv, the creature and roster names the docs use, the catalog's
// buff_/skill_ keys); the corpus test runs the whole items.tsv.
using Xunit;

namespace Kiln.Api.Tests;

public sealed class DisplayNamesTests
{
    [Theory]
    [InlineData("Material_T2_Ore_Copper", "Copper Ore (T2)")]           // the owner's example: a kind noun moves behind its metal
    [InlineData("Material_T1_Wood_Logs", "Wood Logs (T1)")]
    [InlineData("Material_T4_Iron_Bar", "Iron Bar (T4)")]
    [InlineData("Consumable_Potion_Mana_T5", "Mana Potion (T5)")]       // the tier tag at the end
    [InlineData("Weapon_T1_1H_Sword_01", "Sword (T1)")]                 // handedness and the variant number go
    [InlineData("Weapon_T6_2H_HammerEpic_01", "Hammer Epic (T6)")]      // CamelCase is split
    [InlineData("Armor_T1_Warrior_DPS_Arms", "Warrior DPS Arms (T1)")]  // a short acronym stays
    [InlineData("Armor_T4_Mage_BattleWand_Chest_Loot", "Mage Battle Wand Chest (T4)")]
    [InlineData("Ammo_T7_Spell_Fire_Bolt_lvl47", "Spell Fire Bolt (T7)")]
    [InlineData("Block_T3_Metal_Bronze_CRAFTING", "Metal Bronze (T3)")]
    [InlineData("Prop_Decoration_T3_Window_Round_Ornamented_Stone_Frame", "Window Round Ornamented Stone Frame (T3)")]
    [InlineData("Enemy_Vukah_Melee", "Vukah Melee")]
    [InlineData("NPC_Workshop_Bard01", "Workshop Bard")]
    [InlineData("npc:NPC_Workshop_Bard01", "Workshop Bard")]
    [InlineData("NPC_Workshop_Blacksmith_Assistant_01", "Workshop Blacksmith Assistant")]
    [InlineData("T1_Charcoal_Kiln_Factory", "Charcoal Kiln Factory (T1)")]
    [InlineData("grassland_flameshrine_01", "Grassland Flameshrine")]
    [InlineData("buff_1a2b3c4d", "Buff 1a2b3c4d")]                       // the catalog's keys keep their hex id
    [InlineData("skill_81d8b64f", "Skill 81d8b64f")]
    [InlineData("buff_00000099", "Buff 00000099")]                       // an id of digits only is no variant number
    [InlineData("quest:0x8755c335", "Quest 0x8755c335")]
    [InlineData("Ability_Fireball_III", "Fireball III")]                // roman numerals stay
    [InlineData("Material_T2_Ore", "Ore (T2)")]                         // a kind word alone stays
    [InlineData("Material", "Material")]
    [InlineData("  Food_T3_Mushroom_Soup  ", "Mushroom Soup (T3)")]
    // the review's pass over a client catalog's items, perks, templates and Kiln's creature catalog (31.35)
    [InlineData("Base_Enemy_Vukah_Shaman", "Vukah Shaman")]             // base templates: "Base" and the kind word go
    [InlineData("Perk_Resistance_Ice_T1", "Resistance Ice (T1)")]
    [InlineData("Perk_Armor_Cut", "Armor Cut")]                         // after "Perk" the next word is its subject
    [InlineData("Enemy_Wildlife_GiantCrab_NoCombat", "Giant Crab No Combat")]
    [InlineData("Prop_Collection_WeaponStandWall_2Hander", "Weapon Stand Wall")]  // kind words go as whole parts only
    [InlineData("Prop_Collection_WeaponStand_Shield", "Weapon Stand Shield")]
    [InlineData("Prop_Decoration_T6_Boardwalk_2m_01_A", "Boardwalk 2m (T6)")]   // a size stays; a variant "01_A" goes
    [InlineData("BuildTool_Block_Remove_4x4", "Remove 4x4")]
    [InlineData("Base_Enemy_Fogger_Soldier_hook_AG2", "Fogger Soldier")]  // designer markers: hooks, animation graphs
    [InlineData("Base_Enemy_Heavy_Cyclops_Fogger_AG2_hookPtE", "Heavy Cyclops Fogger")]
    [InlineData("enemy_midboss_vukah_bigfoot_bosshealthbar", "Midboss Vukah Bigfoot")]
    [InlineData("Enemy_Scavenger_ColdHeights_HeavySupport_Tyrant_BossHealthBar", "Scavenger Cold Heights Heavy Support Tyrant")]
    [InlineData("Enemy_Wildlife_Plague_Mosquito_Swarm_WIP", "Plague Mosquito Swarm")]
    [InlineData("_DEPRECATED_NPC_Workshop_Alchemist_8k", "Workshop Alchemist")]
    [InlineData("Ammo_Arrow_T6_Magic_Lightning_Eternal", "Magic Lightning Eternal Arrow (T6)")]  // a kind noun moves
    [InlineData("Hair_Long_Braided", "Long Braided Hair")]
    [InlineData("Prop_Decoration_Comfort2_T0_Table_Small", "Comfort 2 T0 Table Small")]  // T1 to T9 only
    [InlineData("Fishing_Hook_T2", "Fishing Hook (T2)")]                // a word that looks like a marker stays
    public void Makes_a_readable_name(string debugName, string expected) =>
        Assert.Equal(expected, DisplayNames.FromDebugName(debugName));

    // a character's looks (items.tsv's VC_ entries, which have no text of their own: Jace's creative menu 12-01 listed them as
    // VC_Beard01_full): the part, then the style; run-together style words apart; variant numbers out
    [Theory]
    [InlineData("VC_Beard01_full", "Beard: Full")]
    [InlineData("VC_Beard02_chincurtain", "Beard: Chin Curtain")]
    [InlineData("VC_Beard03_muttonchops", "Beard: Mutton Chops")]
    [InlineData("VC_Beard07_soulpatch", "Beard: Soul Patch")]
    [InlineData("VC_Hair01_longtied", "Hair: Long Tied")]
    [InlineData("VC_Hair_00_00_bald", "Hair: Bald")]
    [InlineData("VC_Hair_01_02_pony_bun", "Hair: Pony Bun")]
    [InlineData("VC_Hair_04_02_frenchcrop", "Hair: French Crop")]
    [InlineData("VC_Hair_04_05_braid_01", "Hair: Braid")]
    [InlineData("VC_Hair_09_sideParting", "Hair: Side Parting")]
    [InlineData("VC_Haircap_02_fade", "Hair Cap: Fade")]
    [InlineData("VC_Body_Head_Female_04_mid_mixed", "Head: Female Mid Mixed")]
    [InlineData("VC_Body_Head_01_old", "Head: Old")]
    [InlineData("VC_Body_LowerArms_Female_05_elder", "Lower Arms: Female Elder")]
    [InlineData("VC_Body_Chest_01", "Body: Chest")]
    [InlineData("VC_Body_Hands_Dummy", "Body: Hands")]
    public void Names_a_characters_looks_by_part_and_style(string debugName, string expected) =>
        Assert.Equal(expected, DisplayNames.FromDebugName(debugName));

    [Fact]
    public void Every_shipped_look_gets_a_part_and_no_debug_word()
    {
        using var s = typeof(Items).Assembly.GetManifestResourceStream("Kiln.Items.items.tsv");
        Assert.NotNull(s);
        using var r = new StreamReader(s);
        var looks = 0;
        while (r.ReadLine() is { } line)
        {
            var f = line.Split('\t');
            if (f.Length < 2 || !f[1].StartsWith("VC_", StringComparison.Ordinal)) continue;
            looks++;
            var shown = DisplayNames.FromDebugName(f[1]);
            Assert.Matches(@"^[A-Z][a-z]+( [A-Z][a-z]+)?(: [A-Z][a-z]+( [A-Z][a-z]+)*)?$", shown);
            Assert.DoesNotContain("VC", shown);
        }
        Assert.True(looks >= 100, $"{looks} looks");
    }

    [Theory]
    [InlineData(null)]
    [InlineData("")]
    [InlineData("   ")]
    public void Nothing_gives_empty(string? debugName) => Assert.Equal("", DisplayNames.FromDebugName(debugName));

    [Fact]
    public void A_guid_stays_as_it_is()
    {
        const string g = "6b696c6e-6275-4666-8000-000000000001";
        Assert.Equal(g, DisplayNames.FromDebugName(g));
    }

    [Fact]
    public void A_very_long_name_is_cut()
    {
        var name = string.Join("_", Enumerable.Repeat("Word", 200));
        var shown = DisplayNames.FromDebugName(name);
        Assert.InRange(shown.Length, 1, 300);
    }

    [Fact]
    public void Every_shipped_item_gets_a_readable_name_close_to_its_real_one()
    {
        using var s = typeof(Items).Assembly.GetManifestResourceStream("Kiln.Items.items.tsv");
        Assert.NotNull(s);
        using var r = new StreamReader(s);
        int rows = 0, shareAWord = 0;
        while (r.ReadLine() is { } line)
        {
            if (line.Length == 0 || line[0] == '#') continue;
            var f = line.Split('\t');
            if (f.Length < 3 || f[1].Length == 0 || f[2].Length == 0) continue;
            rows++;
            var shown = DisplayNames.FromDebugName(f[1]);
            Assert.False(string.IsNullOrWhiteSpace(shown), f[1]);
            Assert.DoesNotContain("_", shown);
            Assert.DoesNotContain("  ", shown);
            Assert.Equal(shown.Trim(), shown);
            var real = f[2].ToLowerInvariant().Split(' ', StringSplitOptions.RemoveEmptyEntries).ToHashSet();
            if (shown.ToLowerInvariant().Split(' ').Any(real.Contains)) shareAWord++;
        }
        Assert.True(rows > 4000, $"{rows} rows");
        // the game's texts are often their own words ("Rusty Sword" for Weapon_T1_1H_Sword_01); 69% share a word (31.35)
        Assert.True(shareAWord * 100 / rows >= 65, $"{shareAWord} of {rows} share a word with the game's name");
    }
}
