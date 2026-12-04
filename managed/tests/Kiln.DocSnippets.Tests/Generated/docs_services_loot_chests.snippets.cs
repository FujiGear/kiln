// Made by tools/docs-site/snippets.py from docs/kiln/services/loot-chests.md: do not edit; edit the page or
// tools/docs-site/snippets.json and run python3 -I tools/docs-site/snippets.py
#pragma warning disable CS1591

namespace DocSnippets.docs_services_loot_chests_1
{
    using static DocSnippets.docs_services_loot_chests_1.Stubs;
    internal static class Stubs
    {
        public static WorldPosition at => default!;
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 10 "docs/kiln/services/loot-chests.md"
if (!LootChests.Available || !Build.Available) return;    // Available also starts the service: ask it in OnLoad
var chest = Build.PlaceProp("Prop_Decoration_T1_Storage_24", at);   // a new chest, or one that is already there
var r = LootChests.Set(chest, new LootChestPolicy
{
    Entries = [new LootChestEntry { Item = Items.Lookup("Material_T1_Metal_Scraps")!.Id, CountMin = 2, CountMax = 6 },
               new LootChestEntry { Item = Items.Lookup("Lockpick_Scrapy_T0-T4")!.Id, Chance = 0.25 }],
    Slots = 4, RefillSeconds = 3600,
    Lock = LootChests.LocksAvailable
        ? new LootChestLock { Item = Items.Lookup("Lockpick_Scrapy_T0-T4")!.Id, Amount = 1, Mode = LootChestLockMode.Repeating }
        : null,
});
if (!r.Ok) Log.Warn(r.Reason!);
#line default
        }
    }
}

namespace DocSnippets.docs_services_loot_chests_2
{
    public sealed partial class Snippet : Mod
    {
#line 25 "docs/kiln/services/loot-chests.md"
[Subscribe] void OnUnlock(LootChestUnlockedEvent e) => Log.Info($"{e.Player} paid and opened {e.Chest}");
#line default
    }
}

namespace DocSnippets.docs_services_loot_chests_3
{
    using static DocSnippets.docs_services_loot_chests_3.Stubs;
    internal static class Stubs
    {
        public static WorldPosition at => default!;
        public static EntityId player => default!;
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 104 "docs/kiln/services/loot-chests.md"
if (!LootChests.Available || !Build.TransactionsAvailable) return;
using var edit = Build.BeginTransaction(new BuildOptions { Actor = player, Label = "loot chest" });
var chest = Build.PlaceProp("Prop_Decoration_T1_Storage_24", at, options: edit.Options);
var r = LootChests.SetPolicy(chest, new LootChestPolicy { Table = "mymod:vault", RefillSeconds = 3600 }, edit.Options);
if (!r.Ok) Build.RemoveProp(chest, new BuildOptions { Actor = player, Journal = false });  // nothing is left in history
#line default
        }
    }
}
