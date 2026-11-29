// SPDX-License-Identifier: MIT
// The typed form of a mod's declared registries (KilnDeclaredRegistriesTask.cs; lane G13): a class per registries/<name>.json
// with one property per field, and the files it has no typed form for (another mod's name, an unknown type) named.
using Kiln.Sdk;
using Xunit;

namespace Kiln.Sdk.Tests;

public sealed class DeclaredRegistriesTaskTests
{
    private const string Workshops = """
        {"registrySchema": 1, "registry": "workshop-sample:workshops", "declaredBy": "workshop-sample", "typeName": "Workshop", "version": "0.1.0",
         "doc": "The sample's <workshops>.", "applies": "now",
         "fields": {"speed": {"type": "float", "min": 0.1, "max": 100, "ops": "number", "doc": "Work speed."},
                    "slots": {"type": "int", "min": 1, "max": 16, "ops": "number"},
                    "kind": {"type": "enum", "values": ["saw", "forge"], "ops": "set"},
                    "cost": {"type": "struct", "fields": {"fuel": {"type": "float", "min": 0, "max": 9, "ops": "number"}}},
                    "station": {"type": "ref", "registry": "items", "ops": "set"},
                    "inputs": {"type": "list", "ops": "list", "of": {"type": "int", "min": 0, "max": 9}}}}
        """;

    [Fact]
    public void EveryFieldIsATypedPropertyOfTheEntry()
    {
        var cs = KilnDeclaredRegistries.Render(Workshops, "workshops", "workshop-sample", out var why);
        Assert.NotNull(cs);
        Assert.Contains("public sealed partial class WorkshopRegistry", cs);
        Assert.Contains("public const string Name = \"workshop-sample:workshops\";", cs);
        Assert.Contains("public double Speed => _values.Get<double>(Id, \"speed\");", cs);
        Assert.Contains("public long Slots => _values.Get<long>(Id, \"slots\");", cs);
        Assert.Contains("public string? Kind => _values.Get<string>(Id, \"kind\");", cs);
        Assert.Contains("public double CostFuel => _values.Get<double>(Id, \"cost.fuel\");", cs);
        Assert.Contains("public global::Kiln.Registry.RegistryId Station", cs);
        Assert.Contains("public global::System.Text.Json.Nodes.JsonNode? Inputs => _values.Value(Id, \"inputs\");", cs);
        Assert.Contains("The sample's &lt;workshops&gt;.", cs);
        Assert.Contains("global::Kiln.Registry.Registries.Declared(Name)", cs);
    }

    [Fact]
    public void AFileOfAnotherModOrAnUnknownTypeHasNoTypedForm()
    {
        Assert.Null(KilnDeclaredRegistries.Render(Workshops, "workshops", "other-mod", out var why));
        Assert.Contains("other-mod:workshops", why);
        Assert.Null(KilnDeclaredRegistries.Render(Workshops.Replace("\"type\": \"enum\"", "\"type\": \"text\""), "workshops", "workshop-sample", out why));
        Assert.Contains("\"kind\" has type \"text\"", why);
        Assert.Null(KilnDeclaredRegistries.Render("[]", "workshops", "workshop-sample", out why));
    }

    // review-gate-g13 R12: a doc of several lines (Kiln takes it: a doc is any text up to 4,096 bytes) stays inside the
    // generated XML comment; its second line was a line of code and broke the mod's build (CS errors in Kiln.DeclaredRegistries.g.cs).
    [Fact]
    public void ADocOfSeveralLinesStaysAComment()
    {
        var json = Workshops.Replace("\"doc\": \"The sample's <workshops>.\"", "\"doc\": \"The sample's workshops.\\nSecond line; not code.\"")
                            .Replace("\"doc\": \"Work speed.\"", "\"doc\": \"Work speed.\\r\\nThird line.\"");
        var cs = KilnDeclaredRegistries.Render(json, "workshops", "workshop-sample", out var why);
        Assert.NotNull(cs);
        Assert.Contains("Second line", cs);
        Assert.Contains("Third line", cs);
        foreach (var line in cs!.Split('\n'))
            if (line.Contains("Second line", StringComparison.Ordinal) || line.Contains("Third line", StringComparison.Ordinal))
                Assert.StartsWith("///", line.TrimStart());
    }
}
