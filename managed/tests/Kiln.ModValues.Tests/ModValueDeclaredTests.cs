// SPDX-License-Identifier: MIT
// kiln:modValues (ModValueDeclared.cs; lane G13): every active definition is an entry "<owner>:<id>" of Kiln's own declared
// registry, given again when one is activated or retired (and not when nothing changed).
using System.Text.Json.Nodes;
using Kiln;
using Xunit;

namespace Kiln.ModValuesTests;

[Collection("declared registries")]
public sealed class ModValueDeclaredTests : IDisposable
{
    private readonly List<string> _given = [];
    public ModValueDeclaredTests()
    {
        ModValueDeclared.ResetForTests();
        ModValueDeclared.TestSink = _given.Add;
    }
    public void Dispose()
    {
        ModValueDeclared.TestSink = null;
        ModValueDeclared.ResetForTests();
    }

    [Fact]
    public void ActiveDefinitionsAreTheRegistrysEntries()
    {
        var reg = new ModValueDefinitions();
        Assert.Null(reg.Activate(Def.FromOptions("fishing", "catches", new ModValueOptions(ModValueKind.Counter, "Catches")), new object(), out var on));
        Assert.True(on);
        var e = JsonNode.Parse(_given.Last())!["fishing:catches"]!;
        Assert.Equal("counter", e["kind"]!.GetValue<string>());
        Assert.Equal("world", e["persistence"]!.GetValue<string>());
        Assert.Equal(0, e["scale"]!.GetValue<int>());
        var count = _given.Count;
        Assert.Null(reg.Activate(Def.FromOptions("fishing", "catches", new ModValueOptions(ModValueKind.Counter, "Catches")), null, out on));
        Assert.Equal(count, _given.Count);  // the same definition again: nothing new to give
        Assert.Single(reg.Retire("fishing"));
        Assert.Equal("{}", _given.Last());
    }
}
