// SPDX-License-Identifier: MIT
// dev.32 displayname-reg (owner 11-29): the names of registry entries and view entries. Kiln.Api's resolver table
// (DisplayNames.Entry: the services that know the things register at their start), the name made from a Kiln id when no
// resolver knows it, the lookup guard (a resolver that throws never fails a read and is not remembered), the cache (a known
// name kept, a made one asked again later), the skill tree's built-in names, a registry's one entry and a Kiln name as words;
// Kiln.Spawn's template index (the template registries' id rule).
using Xunit;

namespace Kiln.Api.Tests;

[Collection("display names")]
public sealed class RegistryEntryNamesTests : IDisposable
{
    private long _now = 1_000;

    public RegistryEntryNamesTests()
    {
        DisplayNames.ResetForTests();
        DisplayNames.EnglishOverride = _ => null;
        DisplayNames.EntryProvidersEnabled = false;
        DisplayNames.EntryClock = () => _now;
        TemplateRegistryNames.ResetForTests();
    }

    public void Dispose()
    {
        DisplayNames.ResetForTests();
        TemplateRegistryNames.ResetForTests();
    }

    [Theory]
    [InlineData("game:material_t1_wood_logs", "Wood Logs (T1)")]
    [InlineData("game:enemy_vukah_melee", "Vukah Melee")]
    [InlineData("game:enemy_wildbeast_wolf~1a2b3c4d", "Wolf")]       // a clash suffix is no part of the name
    [InlineData("my-mod:stout_logs", "Stout Logs")]                  // a mod's entry: its name after the namespace
    [InlineData("game:labels_0a1b2c3d", "Labels 0a1b2c3d")]
    [InlineData("game:loot", "Loot")]
    public void An_id_no_resolver_knows_gets_a_name_made_from_it(string id, string expected)
    {
        var (name, source) = DisplayNames.Entry("items", id);
        Assert.Equal(expected, name);
        Assert.Equal(DisplayNameSource.Derived, source);
    }

    [Theory]
    [InlineData(null)]
    [InlineData("")]
    public void No_id_is_unnamed_never_empty(string? id) => Assert.Equal(("Unnamed", DisplayNameSource.Derived), DisplayNames.Entry("items", id));

    [Fact]
    public void A_registered_resolver_answers_first_and_a_blank_answer_is_no_name()
    {
        DisplayNames.RegisterEntries("items", id => id == "game:material_t1_wood_logs" ? ("Wood Logs", DisplayNameSource.Catalog)
            : id == "game:blank" ? ("  <b> </b> ", DisplayNameSource.Game) : null);
        Assert.Equal(("Wood Logs", DisplayNameSource.Catalog), DisplayNames.Entry("items", "game:material_t1_wood_logs"));
        Assert.Equal(("Blank", DisplayNameSource.Derived), DisplayNames.Entry("items", "game:blank"));
        Assert.Equal(("Copper Ore (T2)", DisplayNameSource.Derived), DisplayNames.Entry("items", "game:material_t2_ore_copper"));
        // another registry's resolver is not asked
        Assert.Equal(DisplayNameSource.Derived, DisplayNames.Entry("recipes", "game:material_t1_wood_logs").Source);
    }

    [Fact]
    public void A_resolver_that_throws_never_fails_the_read_and_is_not_remembered()
    {
        var calls = 0;
        DisplayNames.RegisterEntries("creatures", _ => ++calls == 1 ? throw new InvalidOperationException("catalog torn") : ("Wolf", DisplayNameSource.Catalog));
        Assert.Equal(("Wolf", DisplayNameSource.Derived), DisplayNames.Entry("creatures", "game:enemy_wildbeast_wolf"));
        // asked again at once: nothing of the throw was kept
        Assert.Equal(("Wolf", DisplayNameSource.Catalog), DisplayNames.Entry("creatures", "game:enemy_wildbeast_wolf"));
        Assert.Equal(2, calls);
    }

    [Fact]
    public async Task A_replaced_resolver_cannot_put_its_answer_back_into_the_cache()
    {
        using var release = new ManualResetEventSlim();
        var entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        const string id = "game:perk_damage_ice";
        DisplayNames.RegisterEntries("perks", _ =>
        {
            entered.SetResult();
            if (!release.Wait(TimeSpan.FromSeconds(5))) throw new TimeoutException();
            return ("Old Ice Damage", DisplayNameSource.Game);
        });
        var old = Task.Run(() => DisplayNames.Entry("perks", id));
        try
        {
            await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
            DisplayNames.RegisterEntries("perks", _ => ("Ice Damage", DisplayNameSource.Game));
            Assert.Equal("Ice Damage", DisplayNames.Entry("perks", id).Name);
        }
        finally
        {
            release.Set();
            await old;
        }
        Assert.Equal("Ice Damage", DisplayNames.Entry("perks", id).Name);
    }

    [Fact]
    public void A_known_name_is_kept_and_a_made_one_is_asked_again_later()
    {
        var calls = 0;
        string? known = null;
        DisplayNames.RegisterEntries("perks", _ => { calls++; return known is null ? null : (known, DisplayNameSource.Game); });
        Assert.Equal(DisplayNameSource.Derived, DisplayNames.Entry("perks", "game:perk_damage_ice").Source);
        known = "Ice Damage";
        Assert.Equal(DisplayNameSource.Derived, DisplayNames.Entry("perks", "game:perk_damage_ice").Source);  // within the retry time
        Assert.Equal(1, calls);
        _now += DisplayNames.EntryRetryMs;
        Assert.Equal(("Ice Damage", DisplayNameSource.Game), DisplayNames.Entry("perks", "game:perk_damage_ice"));
        _now += 10 * DisplayNames.EntryRetryMs;
        Assert.Equal(("Ice Damage", DisplayNameSource.Game), DisplayNames.Entry("perks", "game:perk_damage_ice"));
        Assert.Equal(2, calls);                                                                              // kept for good
        // a service that registers again (a new start) is asked again
        DisplayNames.RegisterEntries("perks", _ => ("Frost Damage", DisplayNameSource.Game));
        Assert.Equal("Frost Damage", DisplayNames.Entry("perks", "game:perk_damage_ice").Name);
    }

    [Fact]
    public void A_name_not_from_the_game_s_text_is_asked_again_later()
    {
        var calls = 0;
        DisplayNames.RegisterEntries("items", _ => { calls++; return calls == 1 ? ("Wood Logs", DisplayNameSource.Catalog) : ("Holzscheite", DisplayNameSource.Game); });
        Assert.Equal(("Wood Logs", DisplayNameSource.Catalog), DisplayNames.Entry("items", "game:material_t1_wood_logs"));
        Assert.Equal(("Wood Logs", DisplayNameSource.Catalog), DisplayNames.Entry("items", "game:material_t1_wood_logs"));
        Assert.Equal(1, calls);
        _now += DisplayNames.EntryRetryMs;                  // a game client's texts were read meanwhile
        Assert.Equal(("Holzscheite", DisplayNameSource.Game), DisplayNames.Entry("items", "game:material_t1_wood_logs"));
        Assert.Equal(2, calls);
    }

    [Theory]
    [InlineData("Material_T1_Wood_Logs", "material_t1_wood_logs")]
    [InlineData("Spawnpoints_Enemy_Wolf_1-3", "spawnpoints_enemy_wolf_1-3")]
    [InlineData("NPC Bard's Hut", "npc_bard_s_hut")]                   // other characters are '_' (README "Ids")
    [InlineData("Prop_Käse.v2", "prop_k_se.v2")]
    public void A_debug_name_reads_as_the_registries_stable_name(string debugName, string expected) =>
        Assert.Equal(expected, DisplayNames.StableName(debugName));

    [Fact]
    public void Skill_nodes_are_named_by_kiln_api_itself()
    {
        GameNameTags.Skills.UseForTests(new() { [0x4475e8dd] = 77 });
        DisplayNames.EnglishOverride = tag => tag == 77 ? "Airborne Architect" : null;
        Assert.Equal(("Airborne Architect", DisplayNameSource.Game), DisplayNames.Entry("skills", "game:skill_4475e8dd"));
        Assert.Equal(("Skill 81d8b64f", DisplayNameSource.Derived), DisplayNames.Entry("skills", "game:skill_81d8b64f"));
        Assert.Equal(("Node", DisplayNameSource.Derived), DisplayNames.Entry("skills", "my-mod:node"));
    }

    [Theory]
    [InlineData("lootRules", "Loot Rules")]
    [InlineData("balance", "Balance")]
    [InlineData("terrainMaterials", "Terrain Materials")]
    [InlineData("npcDialog", "Npc Dialog")]
    [InlineData("quest_1a2b3c4d", "Quest 1a2b3c4d")]
    [InlineData("localUi", "Local Ui")]
    [InlineData("", "Unnamed")]
    public void A_kiln_name_reads_as_words(string kilnName, string expected) => Assert.Equal(expected, DisplayNames.FromKilnName(kilnName));

    [Fact]
    public void A_registry_of_one_entry_is_named_after_the_registry() =>
        Assert.Equal(("Loot Rules", DisplayNameSource.Derived), DisplayNames.Singleton("lootRules"));

    [Theory]
    [InlineData("game:skill_4475e8dd", "skill_", 0x4475e8ddu)]
    [InlineData("game:skill_4475e8d", "skill_", null)]
    [InlineData("game:skill_4475e8dg", "skill_", null)]
    [InlineData("my-mod:skill_4475e8dd", "skill_", null)]
    [InlineData("game:buff_00000099", "buff_", 0x99u)]
    public void A_hex_id_is_read_from_its_kiln_id(string id, string prefix, uint? expected) => Assert.Equal(expected, DisplayNames.HexId(id, prefix));

    // Kiln.Spawn's resolver of the template registries (creatures, impacts, storage, spawns, arsenals, drops, the template view)
    [Fact]
    public void Templates_are_found_by_the_registries_id_rule()
    {
        var wolf = new TemplateInfo(Guid.Parse("1a2b3c4d-0000-4000-8000-000000000001"), "Enemy_Wildbeast_Wolf", "Wolf", TemplateKind.Creature, true, true);
        var wolf2 = new TemplateInfo(Guid.Parse("5e6f7a8b-0000-4000-8000-000000000002"), "enemy_wildbeast_WOLF", "", TemplateKind.Creature, false, true);
        var unnamed = new TemplateInfo(Guid.Parse("99887766-0000-4000-8000-000000000003"), "", "", TemplateKind.Prop, false, true);
        var chest = new TemplateInfo(Guid.Parse("01020304-0000-4000-8000-000000000004"), "Prop_Decoration_T1_Storage_24_Magic", "", TemplateKind.Prop, false, true);
        var index = TemplateRegistryNames.Index([wolf, wolf2, unnamed, chest]);
        Assert.Same(wolf, index["game:enemy_wildbeast_wolf"]);                // the first holder keeps the name
        Assert.Same(wolf, index["game:enemy_wildbeast_wolf~1a2b3c4d"]);
        Assert.Same(wolf2, index["game:enemy_wildbeast_wolf~5e6f7a8b"]);
        Assert.Same(unnamed, index["game:template_99887766"]);
        Assert.Same(chest, index["game:prop_decoration_t1_storage_24_magic"]);

        TemplateRegistryNames.ListOverride = () => [wolf, chest];
        TemplateRegistryNames.Register();
        Assert.Equal(("Wolf", DisplayNameSource.Catalog), DisplayNames.Entry("creatures", "game:enemy_wildbeast_wolf"));
        Assert.Equal(("Wolf", DisplayNameSource.Catalog), DisplayNames.Entry("arsenals", "game:enemy_wildbeast_wolf"));  // named after its creature
        Assert.Equal(("Storage 24 Magic (T1)", DisplayNameSource.Derived), DisplayNames.Entry("storage", "game:prop_decoration_t1_storage_24_magic"));
        Assert.Equal(("Wolf", DisplayNameSource.Catalog), DisplayNames.Entry("template", "game:enemy_wildbeast_wolf"));
        Assert.Equal(("Arsenal 1a2b3c4d", DisplayNameSource.Derived), DisplayNames.Entry("arsenals", "game:arsenal_1a2b3c4d"));
    }

    // 0.2.0-dev.32.1: the movement registry's entries are the player templates, named as every template registry's
    [Fact]
    public void Movement_entries_are_named_after_their_player_template()
    {
        var player = new TemplateInfo(Guid.Parse("c3db66d6-89a5-4a6c-a8e3-d9a1f6009812"), "1_Player", "Player", TemplateKind.Other, true, true);
        TemplateRegistryNames.ListOverride = () => [player];
        TemplateRegistryNames.Register();
        Assert.Contains("movement", TemplateRegistryNames.Registries);
        Assert.Equal(("Player", DisplayNameSource.Catalog), DisplayNames.Entry("movement", "game:1_player"));
    }

    // review-movement: a name read before Kiln.Spawn's start makes Kiln.Api start Kiln.Spawn's resolvers itself, for every
    // registry Kiln.Spawn names (movement was missing from that table: its entries were named from the id until some other
    // template registry's name was read)
    [Fact]
    public void Every_template_registry_starts_Kiln_Spawn_s_names_when_one_is_read_first()
    {
        var player = new TemplateInfo(Guid.Parse("c3db66d6-89a5-4a6c-a8e3-d9a1f6009812"), "1_Player", "Player", TemplateKind.Other, true, true);
        foreach (var registry in TemplateRegistryNames.Registries)
        {
            DisplayNames.ResetForTests();  // no resolver registered yet, and the providers enabled
            DisplayNames.EnglishOverride = _ => null;
            DisplayNames.EntryClock = () => _now;
            TemplateRegistryNames.ResetForTests();
            TemplateRegistryNames.ListOverride = () => [player];
            var (name, source) = DisplayNames.Entry(registry, "game:1_player");
            Assert.Equal((registry, "Player", DisplayNameSource.Catalog), (registry, name, source));
        }
    }

    [Fact]
    public void A_template_id_not_in_the_index_reads_the_templates_again_at_most_once_a_minute()
    {
        long clock = 0;
        var reads = 0;
        TemplateRegistryNames.Clock = () => clock;
        TemplateRegistryNames.ListOverride = () => { reads++; return []; };
        Assert.Null(TemplateRegistryNames.Template("game:enemy_wildbeast_wolf"));
        Assert.Null(TemplateRegistryNames.Template("game:enemy_wildbeast_wolf"));
        Assert.Equal(1, reads);
        clock += TemplateRegistryNames.RereadMs;
        Assert.Null(TemplateRegistryNames.Template("game:enemy_wildbeast_wolf"));
        Assert.Equal(2, reads);
    }
}
