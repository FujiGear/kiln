// SPDX-License-Identifier: MIT
// The review of lane MAP (dev.32, issue 154): a mod's entry data never breaks the menu.
using System.Collections;
using System.Numerics;
using Kiln;
using Xunit;

namespace MapTests;

/// <summary>A mod's entry is mod data: a submenu list that throws when it is read, or that got a null after it was added,
/// must fail only that mod's registration, never the whole menu (the lane guarded the provider call only).</summary>
public sealed class MenuBuildGuardTests : MapTestBase
{
    private sealed class Exploding : IReadOnlyList<MapMenuEntry>
    {
        public int Count => 2;
        public MapMenuEntry this[int index] => throw new InvalidOperationException("children boom");
        public IEnumerator<MapMenuEntry> GetEnumerator() => throw new InvalidOperationException("children boom");
        IEnumerator IEnumerable.GetEnumerator() => GetEnumerator();
    }

    [Fact]
    public void AProvidersEntryWhoseChildrenThrowBreaksNoOtherMod()
    {
        MapMenuModel.TestCaller = ("modA", "Mod A");
        MapMenu.AddProvider(MapScope.Anywhere, _ => [new MapMenuEntry("Sub") { Children = new Exploding() }]);
        MapMenuModel.TestCaller = ("modB", "Mod B");
        MapMenu.Add(new MapMenuEntry("Still here"));
        var items = MapMenuModel.Build(Click());
        Assert.Equal(new[] { "Mod B", "Still here" }, items.Select(i => i.Label));
        Assert.Contains(Logs, l => l.Contains("children boom"));
    }

    [Fact]
    public void AStaticSubmenuThatGotANullLaterBreaksNoOtherMod()
    {
        var kids = new List<MapMenuEntry> { new("One") };
        MapMenuModel.TestCaller = ("modA", "Mod A");
        MapMenu.Add(new MapMenuEntry("Sub") { Children = kids });
        kids.Add(null!);  // the mod's own list, changed after Add validated it
        MapMenuModel.TestCaller = ("modB", "Mod B");
        MapMenu.Add(new MapMenuEntry("Still here"));
        var items = MapMenuModel.Build(Click());
        Assert.Contains(items, i => i.Label == "Still here");
    }

    [Fact]
    public void ANullInAProvidersListSkipsOnlyThatEntry()
    {
        MapMenu.AddProvider(MapScope.Anywhere, _ => [new MapMenuEntry("First"), null!, new MapMenuEntry("Third")]);
        Assert.Equal(new[] { "Mod A", "First", "Third" }, MapMenuModel.Build(Click()).Select(i => i.Label));
    }
}
