// SPDX-License-Identifier: MIT
// TAME-2: the JSON schema of Kiln.Taming definitions (schema/kiln-taming.schema.json) against the reader it describes
// (TamingJson): the same top-level fields, the same step kinds with the same fields each, the same refund policies and the
// same bounds; its example reads as tamings; and the schema index maps tamings/*.json to it with the reader's dialect.
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Text.Json;
using Kiln;
using Xunit;

namespace Kiln.TamingTests;

public sealed class TamingSchemaTests
{
    private static string Repo([CallerFilePath] string self = "")
    {
        foreach (var start in new[] { AppContext.BaseDirectory, Path.GetDirectoryName(self) ?? "" })
            for (var d = new DirectoryInfo(start); d != null; d = d.Parent)
                if (File.Exists(Path.Combine(d.FullName, "schema/schemas.json"))) return d.FullName;
        throw new DirectoryNotFoundException("schema/schemas.json not found");
    }

    private static readonly string SchemaPath = Path.Combine(Repo(), "schema/kiln-taming.schema.json");

    private static JsonElement Schema() => JsonDocument.Parse(File.ReadAllText(SchemaPath)).RootElement;

    private static JsonElement Def(string name) => Schema().GetProperty("$defs").GetProperty(name);

    private static HashSet<string> Props(JsonElement o) => o.GetProperty("properties").EnumerateObject().Select(p => p.Name).ToHashSet();

    [Fact]
    public void The_schema_has_the_reader_s_fields_and_refuses_others()
    {
        Assert.True(File.Exists(SchemaPath), "schema/kiln-taming.schema.json");
        var top = (string[])typeof(TamingJson).GetField("Top", BindingFlags.NonPublic | BindingFlags.Static)!.GetValue(null)!;
        var taming = Def("taming");
        Assert.Equal(top.ToHashSet(), Props(taming));
        Assert.False(taming.GetProperty("additionalProperties").GetBoolean());
        Assert.Equal(["creatures", "id", "steps"], taming.GetProperty("required").EnumerateArray().Select(e => e.GetString()!).Order());
        Assert.Equal(["escrow", "nonRefundable", "refundOnFail"], taming.GetProperty("properties").GetProperty("refund").GetProperty("enum").EnumerateArray().Select(e => e.GetString()!).Order());
    }

    [Theory]
    [InlineData("feed", new[] { "kind", "item", "count" })]
    [InlineData("weaken", new[] { "kind", "maxHealthFraction" })]
    [InlineData("tool", new[] { "kind", "item", "wear", "allowBreak" })]
    [InlineData("native", new[] { "kind", "steps" })]
    public void Each_step_kind_takes_its_own_fields(string kind, string[] fields)
    {
        var d = Def(kind);
        Assert.Equal(fields.ToHashSet(), Props(d));
        Assert.False(d.GetProperty("additionalProperties").GetBoolean());
        Assert.Equal(kind, d.GetProperty("properties").GetProperty("kind").GetProperty("const").GetString());
        Assert.Contains(Def("step").GetProperty("properties").GetProperty("kind").GetProperty("enum").EnumerateArray(), e => e.GetString() == kind);
    }

    [Theory]
    [InlineData("taming", "rangeMeters", 1, 8)]
    [InlineData("taming", "inactivitySeconds", 1, 300)]
    [InlineData("taming", "maxAttemptSeconds", 1, 3600)]
    [InlineData("taming", "holdRefundsSeconds", 0, 86400)]
    [InlineData("feed", "count", 1, 999)]
    [InlineData("tool", "wear", 0, 32767)]
    [InlineData("native", "steps", 1, 255)]
    public void The_bounds_are_the_engine_s(string def, string field, double min, double max)
    {
        var p = Def(def).GetProperty("properties").GetProperty(field);
        Assert.Equal((min, max), (p.GetProperty("minimum").GetDouble(), p.GetProperty("maximum").GetDouble()));
        Assert.Equal(64, Def("taming").GetProperty("properties").GetProperty("steps").GetProperty("maxItems").GetInt32());
        Assert.Equal(TamingEngine.MaxStepsPerDefinition, 64);
        Assert.Equal(TamingEngine.MaxHoldRefundsSeconds, 86400);
    }

    [Fact]
    public void The_example_reads_as_tamings()
    {
        var text = File.ReadAllText(Path.Combine(Repo(), "schema/examples/kiln-taming.json"));
        var bait = new ItemInfo(new ItemId(0xb59dfc2c), "Food_T2_Dog_Bait", "Dog Bait", 50, default, default, false, 1, 1, 0, 0, Guid.NewGuid());
        var tool = new ItemInfo(new ItemId(0x1234), "Tool_Whistle", "Whistle", 1, default, default, true, 1, 1, 0, 0, Guid.NewGuid());
        var defs = TamingJson.Read(text, (id, path) => TamingJson.ResolveItem(id, path, s => s.ToLowerInvariant() switch
        {
            "food_t2_dog_bait" => bait,
            "0x1234" or "0x00001234" => tool,
            _ => null,
        }));
        Assert.Equal(["my-mod:wolf", "my-mod:dog"], defs.Select(d => d.Id));
        Assert.Equal((TamingRefundPolicy.Escrow, 900.0), (defs[0].Refund, defs[0].HoldRefunds.TotalSeconds));
    }

    [Fact]
    public void The_schema_index_maps_tamings_files_with_the_reader_s_dialect()
    {
        using var index = JsonDocument.Parse(File.ReadAllText(Path.Combine(Repo(), "schema/schemas.json")));
        var row = index.RootElement.GetProperty("schemas").EnumerateArray().Single(r => r.GetProperty("schema").GetString() == "kiln-taming.schema.json");
        Assert.Equal(["**/tamings/*.json"], row.GetProperty("fileMatch").EnumerateArray().Select(e => e.GetString()!));
        Assert.True(row.GetProperty("dialect").GetProperty("comments").GetBoolean());          // DefineJson skips comments
        Assert.True(row.GetProperty("dialect").GetProperty("trailingCommas").GetBoolean());    // and allows trailing commas
    }
}
