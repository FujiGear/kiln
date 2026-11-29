// SPDX-License-Identifier: MIT
// Creature and template names for players (since 0.2.0-dev.31.35): CreatureTemplate.Label and TemplateInfo.Label are never
// empty (Kiln's catalog name, else one made from the template name) while DisplayName keeps "" for "the catalog has none";
// CreatureInfo, EntityInfo and TrackedEntity name their creature through its template. No game here: no catalog is loaded.
using Kiln;
using Xunit;

namespace Kiln.CreaturesTests;

public sealed class DisplayNameTests
{
    private static readonly Guid Vukah = new("0a1b2c3d-0000-4000-8000-000000000001");

    private static CreatureTemplate Template(string name, string display) =>
        new(Vukah, name, display, CreatureKind.Enemy, CreatureFlags.Catalog, Faction.None, 1, 1, 0, Guid.Empty, Guid.Empty, 0, 0, 1, 1,
            Guid.Empty, Guid.Empty);

    [Fact]
    public void A_template_label_is_the_catalog_name_else_one_made_from_its_name()
    {
        var known = Template("Enemy_Vukah_Melee", "Vukah");
        Assert.Equal("Vukah", known.Label);
        Assert.Equal(DisplayNameSource.Catalog, known.LabelSource);

        var unknown = Template("Enemy_Scavenger_Archer", "");
        Assert.Equal("", unknown.DisplayName);                        // "" still means "Kiln's catalog has no name"
        Assert.Equal("Scavenger Archer", unknown.Label);
        Assert.Equal(DisplayNameSource.Derived, unknown.LabelSource);
        Assert.Equal("Enemy_Scavenger_Archer", unknown.ToString());   // unchanged

        Assert.Equal(Vukah.ToString("D"), Template("", "").Label);   // never empty: the GUID when there is no name at all
    }

    [Fact]
    public void A_spawn_template_label_works_the_same()
    {
        var t = new TemplateInfo(Vukah, "Enemy_Vukah_Melee", "", TemplateKind.Creature, true, true);
        Assert.Equal("", t.DisplayName);
        Assert.Equal("Vukah Melee", t.Label);
        Assert.Equal(DisplayNameSource.Derived, t.LabelSource);
        Assert.Equal("Vukah", (t with { DisplayName = "Vukah" }).Label);
        Assert.Equal(DisplayNameSource.Catalog, (t with { DisplayName = "Vukah" }).LabelSource);
    }

    [Fact]
    public void Entities_are_named_through_their_template_name_or_id()
    {
        var entity = new EntityId(42);
        var seen = new EntityInfo(entity, Vukah, "Animal_Wolf_T2", default, 0, false, 0, null, EntityId.None);
        Assert.Equal("Wolf (T2)", seen.DisplayName);                  // no template list here: made from the template name
        Assert.Equal(DisplayNameSource.Derived, seen.DisplayNameSource);
        Assert.Equal("Entity 0000002a", (seen with { Template = null, TemplateName = null }).DisplayName);

        var tracked = new TrackedEntity(1, entity, Vukah, "NPC_Workshop_Bard01", default, default, DateTimeOffset.UnixEpoch, true,
            SpawnFlags.None, "", "test");
        Assert.Equal("Workshop Bard", tracked.DisplayName);

        var info = new CreatureInfo(entity, Vukah, "Enemy_Vukah_Melee", CreatureKind.Enemy, false, default, 0, 0, Faction.None, 1, 1,
            100, 100, 1, 1, 1, 1, default, default, default, EntityId.None, EntityId.None, default, Guid.Empty, 0, 0, false, false,
            false, false, 0, 0);
        Assert.Equal("Vukah Melee", info.DisplayName);
        Assert.Equal(DisplayNameSource.Derived, info.DisplayNameSource);
        Assert.Equal("Entity 0000002a", (info with { TemplateName = "" }).DisplayName);
    }
}
