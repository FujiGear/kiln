// SPDX-License-Identifier: MIT
// dev.32 displayname-reg (owner 11-29: "DisplayName on every API type"): every registry entry (each generated entry type,
// the generic RegistryEntry, IRegistryEntry) and every view (RegistryView, RegistryViewEntry, RegistryViewSnapshot, an
// entry's Template) has a DisplayName that is never null or empty and its DisplayNameSource, from Kiln.Api's resolver table:
// what the registry's service registered, else a name made from the id; a registry's one entry is named after the registry.
using System.Reflection;
using Kiln;
using Kiln.Registry;
using DataRegistry = Kiln.Registry.Registries;
using Xunit;

namespace Kiln.RegistryTests;

[Collection("registry views")]
public sealed class RegistryDisplayNameTests : IDisposable
{
    public RegistryDisplayNameTests()
    {
        DisplayNames.ResetForTests();
        DisplayNames.EnglishOverride = _ => null;
        DisplayNames.EntryProvidersEnabled = false;   // no service here: only what a test registers
        RegistryViews.Override = new FakeViews();
    }

    public void Dispose()
    {
        DisplayNames.ResetForTests();
        RegistryViews.Override = null;
    }

    private static RegistryContext Frame() =>
        new(HostAccess.CreateContext(new ModInfo("test", "Test", "1", "."), 77, "."), RegistryEntryPoint.GameStart, RegistryPhase.Alter, null, "names",
            (_, _, _) => "10", (_, _) => ["game:material_t1_wood_logs"]) { ReadOnly = true };

    [Fact]
    public void Every_entry_type_has_a_display_name_and_its_source()
    {
        var types = typeof(IRegistryEntry).Assembly.GetExportedTypes().Where(t => !t.IsInterface && typeof(IRegistryEntry).IsAssignableFrom(t)).ToList();
        Assert.True(types.Count >= 23, $"{types.Count} entry types");
        Assert.Contains(typeof(RegistryEntry), types);
        foreach (var t in types)
        {
            var name = t.GetProperty("DisplayName", BindingFlags.Public | BindingFlags.Instance | BindingFlags.DeclaredOnly);
            var source = t.GetProperty("DisplayNameSource", BindingFlags.Public | BindingFlags.Instance | BindingFlags.DeclaredOnly);
            Assert.True(name?.PropertyType == typeof(string), $"{t.Name}.DisplayName");
            Assert.True(source?.PropertyType == typeof(DisplayNameSource), $"{t.Name}.DisplayNameSource");
        }
        foreach (var t in new[] { typeof(RegistryView), typeof(RegistryViewEntry), typeof(RegistryViewSnapshot) })
        {
            Assert.Equal(typeof(string), t.GetProperty("DisplayName")?.PropertyType);
            Assert.Equal(typeof(DisplayNameSource), t.GetProperty("DisplayNameSource")?.PropertyType);
        }
    }

    [Fact]
    public void A_typed_entry_the_generic_entry_and_the_interface_give_the_registry_s_name()
    {
        DisplayNames.RegisterEntries("items", id => id == "game:material_t1_wood_logs" ? ("Wood Logs", DisplayNameSource.Catalog) : null);
        var context = Frame();
        using var scope = context.Enter();
        var stage = DataRegistry.For(context);
        var typed = stage.Items["game:material_t1_wood_logs"];
        Assert.Equal(("Wood Logs", DisplayNameSource.Catalog), (typed.DisplayName, typed.DisplayNameSource));
        var generic = stage.Entries("items")["game:material_t1_wood_logs"];
        Assert.Equal(("Wood Logs", DisplayNameSource.Catalog), (generic.DisplayName, generic.DisplayNameSource));
        IRegistryEntry any = typed;
        Assert.Equal(("Wood Logs", DisplayNameSource.Catalog), (any.DisplayName, any.DisplayNameSource));
        // an id the resolver does not know: a name made from the id, never empty
        var other = stage.Items["game:material_t2_ore_copper"];
        Assert.Equal(("Copper Ore (T2)", DisplayNameSource.Derived), (other.DisplayName, other.DisplayNameSource));
        Assert.Equal("Stout Logs", stage.Items["test:stout_logs"].DisplayName);
        context.Close();
    }

    [Fact]
    public void Every_registry_s_entries_have_a_name_and_one_entry_registries_are_named_after_the_registry()
    {
        var context = Frame();
        using var scope = context.Enter();
        var stage = DataRegistry.For(context);
        foreach (var registry in RegistrySchema.Versions.Keys)
        {
            var e = stage.Entries(registry)["game:some_entry_t3"];
            Assert.False(string.IsNullOrWhiteSpace(e.DisplayName), registry);
        }
        Assert.Equal(("Loot Rules", DisplayNameSource.Derived), (stage.LootRules.DisplayName, stage.LootRules.DisplayNameSource));
        Assert.Equal("Balance", stage.Balance.DisplayName);
        Assert.Equal("World", stage.World.DisplayName);
        Assert.Equal("Difficulty", stage.Difficulty.DisplayName);
        Assert.Equal("Limits", stage.Limits.DisplayName);
        Assert.Equal("Loot Rules", stage.Entries("lootRules")["game:loot"].DisplayName);  // the generic entry: the same name
        context.Close();
    }

    [Fact]
    public void A_resolver_that_throws_never_fails_an_entry_s_name()
    {
        DisplayNames.RegisterEntries("creatures", _ => throw new KilnUnavailableException("kiln.spawn", "not loaded"));
        var context = Frame();
        using var scope = context.Enter();
        Assert.Equal(("Wolf", DisplayNameSource.Derived), (DataRegistry.For(context).Creatures["game:enemy_wildbeast_wolf"].DisplayName,
            DataRegistry.For(context).Creatures["game:enemy_wildbeast_wolf"].DisplayNameSource));
        context.Close();
    }

    [Fact]
    public void A_map_marker_look_is_named_by_its_kind()
    {
        // moved from RegistryTests.MapMarkerLooksRegistryIsTyped, outside this collection, whose ResetForTests and registration
        // raced the tests here on the process-wide table (check.sh: "Wood Logs (T1)", Derived here; "Flame Shrine", Derived there)
        var altar = new MapMarkerLookEntry(RegistryId.Game("marker_1095684e"), new FakeCells());
        // a kind no service names yet: a name made from the id, never empty
        Assert.Equal(("Marker 1095684e", DisplayNameSource.Derived), (altar.DisplayName, altar.DisplayNameSource));
        DisplayNames.RegisterEntries("mapMarkerLooks", id => id == "game:marker_1095684e" ? ("Flame Shrine", DisplayNameSource.Game) : null);
        Assert.Equal(("Flame Shrine", DisplayNameSource.Game), (altar.DisplayName, altar.DisplayNameSource));
    }

    [Fact]
    public void Views_their_entries_snapshots_and_templates_have_names()
    {
        DisplayNames.RegisterEntries("template", id => id == "game:projectile_player_staff_fireball_1" ? ("Fireball", DisplayNameSource.Catalog) : null);
        DisplayNames.RegisterEntries("items", id => id == "game:material_t1_wood_logs" ? ("Wood Logs", DisplayNameSource.Game) : null);
        var quest = RegistryViews.Find("quest")!;
        Assert.Equal(("Quest", DisplayNameSource.Derived), (quest.DisplayName, quest.DisplayNameSource));
        Assert.Equal("Items", RegistryViews.Find("items")!.DisplayName);
        // a stable view's entry: its registry entry's name; an advanced one's: made from its id
        Assert.Equal(("Wood Logs", DisplayNameSource.Game), (RegistryViews.Find("items")!["game:material_t1_wood_logs"].DisplayName,
            RegistryViews.Find("items")!["game:material_t1_wood_logs"].DisplayNameSource));
        Assert.Equal(("Quest Side", DisplayNameSource.Derived), (quest["game:quest_side"].DisplayName, quest["game:quest_side"].DisplayNameSource));
        // an entry's Template is the templates view's entry: the template's name
        var template = RegistryViews.EntryOf("impacts", new RegistryId("game:projectile_player_staff_fireball_1"));
        Assert.Equal(("Fireball", DisplayNameSource.Catalog), (template.DisplayName, template.DisplayNameSource));
        var snap = quest["game:quest_side"].Snapshot();
        Assert.Equal(("Quest Side", DisplayNameSource.Derived), (snap.DisplayName, snap.DisplayNameSource));
        // worked out when read: no field of the record (equality as before)
        Assert.Equal(snap, snap with { });
    }
}
