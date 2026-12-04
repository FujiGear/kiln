// SPDX-License-Identifier: MIT
// Loot chest policy edits in Build's history (LootChests.SetPolicy/ClearPolicy, since 0.2.0-dev.32.17).
namespace Kiln;

internal static class LootChestHistory
{
    internal static LootChestResult Set(LootChestCore core, Func<LootChestCore?> later, EntityId chest, LootChestPolicy policy,
        string owner, BuildOptions options) => throw new NotImplementedException();

    internal static LootChestResult Clear(LootChestCore core, Func<LootChestCore?> later, EntityId chest, BuildOptions options) =>
        throw new NotImplementedException();
}
