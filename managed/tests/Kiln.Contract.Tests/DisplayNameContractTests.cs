// SPDX-License-Identifier: MIT
using System.Reflection;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Xunit;

namespace Kiln.Contract.Tests;

/// <summary>Display names (since 0.2.0-dev.31.35, docs/kiln/modding/display-names.md) are additive: the eight
/// <c>DisplayName</c> members that were released keep their type and their meaning ("null or "": Kiln's catalog has no
/// name", which mods check), code written against them still compiles, and every new name member is a non-null string with
/// its <see cref="DisplayNameSource"/> beside it.</summary>
public sealed class DisplayNameContractTests
{
    private const string WrittenFor3134 = """
        using System;
        using System.Collections.Generic;
        using Kiln;

        static class WrittenFor3134
        {
            static string Shapes(ItemInfo item, CreatureTemplate creature, TemplateInfo template, GemInfo gem, StationInfo station,
                ClientStationInfo client, StationRecipe recipe, SelectedEntity selected, Dictionary<uint, string> names)
            {
                // the catalog's name or nothing: a mod's own names take over (Busy Hands, Kiln Auto Loot, the gem catalog)
                if (item.DisplayName is { Length: > 0 } d) names[item.Id.Value] = d;
                string? maybe = item.DisplayName;
                var shown = item.DisplayName ?? item.Name;
                string label = item.Label;
                if (creature.DisplayName.Length > 0) shown = creature.DisplayName;
                if (template.DisplayName.Length == 0) shown = template.Name;
                shown = gem.DisplayName ?? station.DisplayName ?? client.DisplayName ?? recipe.DisplayName ?? selected.DisplayName ?? shown;
                var copy = item with { DisplayName = null };
                var (id, name, display, _, _, _, _, _, _, _, _, _) = item;
                return shown + label + maybe + copy + id + name + display;
            }
        }
        """;

    private static readonly Lazy<MetadataReference[]> References = new(() =>
        [.. ((string)AppContext.GetData("TRUSTED_PLATFORM_ASSEMBLIES")!).Split(Path.PathSeparator)
            .Where(p => p.Length > 0 && File.Exists(p)).Select(p => MetadataReference.CreateFromFile(p))]);

    [Fact]
    public void Code_written_against_the_old_display_names_still_compiles_without_warnings()
    {
        var compilation = CSharpCompilation.Create("WrittenFor3134",
            [CSharpSyntaxTree.ParseText(WrittenFor3134, new CSharpParseOptions(LanguageVersion.Latest))], References.Value,
            new CSharpCompilationOptions(OutputKind.DynamicallyLinkedLibrary, nullableContextOptions: NullableContextOptions.Enable));
        var problems = compilation.GetDiagnostics().Where(d => d.Severity >= DiagnosticSeverity.Warning).Select(d => d.ToString()).ToList();
        Assert.True(problems.Count == 0, string.Join(Environment.NewLine, problems));
    }

    private static NullabilityState Read(Type type, string property)
    {
        var p = type.GetProperty(property, BindingFlags.Public | BindingFlags.Instance) ?? throw new MissingMemberException(type.Name, property);
        Assert.Equal(typeof(string), p.PropertyType);
        return new NullabilityInfoContext().Create(p).ReadState;
    }

    [Theory]
    [InlineData(typeof(ItemInfo))]
    [InlineData(typeof(GemInfo))]
    [InlineData(typeof(StationInfo))]
    [InlineData(typeof(ClientStationInfo))]
    [InlineData(typeof(StationRecipe))]
    [InlineData(typeof(SelectedEntity))]
    public void A_released_nullable_DisplayName_stays_nullable_and_Label_is_the_never_null_name(Type type)
    {
        Assert.Equal(NullabilityState.Nullable, Read(type, "DisplayName"));
        Assert.Equal(NullabilityState.NotNull, Read(type, "Label"));
        Assert.Equal(typeof(DisplayNameSource), type.GetProperty("LabelSource")!.PropertyType);
    }

    [Theory]
    [InlineData(typeof(CreatureTemplate))]
    [InlineData(typeof(TemplateInfo))]
    public void A_released_empty_when_unknown_DisplayName_stays_and_Label_is_never_empty(Type type)
    {
        Assert.Equal(NullabilityState.NotNull, Read(type, "DisplayName"));
        Assert.Equal(NullabilityState.NotNull, Read(type, "Label"));
        Assert.Equal(typeof(DisplayNameSource), type.GetProperty("LabelSource")!.PropertyType);
    }

    [Theory]
    [InlineData(typeof(InventorySlot))]
    [InlineData(typeof(PlayerItem))]
    [InlineData(typeof(StationStack))]
    [InlineData(typeof(CreatureInfo))]
    [InlineData(typeof(EntityInfo))]
    [InlineData(typeof(TrackedEntity))]
    [InlineData(typeof(EntityBuff))]
    [InlineData(typeof(PlayerBuff))]
    [InlineData(typeof(SkillNode))]
    [InlineData(typeof(UnlockedSkillNode))]
    [InlineData(typeof(ClientSkillNode))]
    [InlineData(typeof(GameNodeInfo))]
    [InlineData(typeof(KnowledgeNpc))]
    [InlineData(typeof(QuestEntry))]
    [InlineData(typeof(JournalQuest))]
    [InlineData(typeof(Spire))]
    [InlineData(typeof(FlameShrine))]
    [InlineData(typeof(Boss))]
    [InlineData(typeof(Survivor))]
    [InlineData(typeof(SurvivorInfo))]
    [InlineData(typeof(ContentEntry))]
    [InlineData(typeof(GameDataEntry))]
    [InlineData(typeof(VoxelMaterial))]
    [InlineData(typeof(PlacedProp))]
    [InlineData(typeof(SchematicProp))]
    public void A_new_DisplayName_is_a_non_null_string_with_its_source(Type type)
    {
        Assert.Equal(NullabilityState.NotNull, Read(type, "DisplayName"));
        Assert.Equal(typeof(DisplayNameSource), type.GetProperty("DisplayNameSource")!.PropertyType);
    }
}
