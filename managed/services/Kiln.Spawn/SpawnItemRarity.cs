// SPDX-License-Identifier: MIT
using System.Runtime.InteropServices;

namespace Kiln;

public static unsafe partial class Spawn
{
    [StructLayout(LayoutKind.Sequential)]
    private struct TableItemEx
    {
        public TableBy Base;
        public nint Origin;
        public delegate* unmanaged[Cdecl]<ulong, uint, uint, Vec3, int, uint, uint, NativeStr, NativeStr, uint*, int> SpawnItemEx;
    }

    /// <summary>Drops an item with an explicit rarity byte and level through the game's reflected pickup component.
    /// Unlike <see cref="Item"/>, this call keeps the requested rarity instead of using the pickup's default.
    /// Amount is 1..65535 (the pickup's count field). Requires a mod context and a newer native kiln.spawn.</summary>
    /// <exception cref="KilnUnavailableException">The server world or the reflected rarity field is unavailable.</exception>
    [TickThreadOnly]
    [RequiresCapability(Caps.World)]
    public static Task<EntityId> ItemWithRarity(uint itemId, int amount, WorldPosition position, byte rarity, int level = 0, SpawnOptions? options = null)
    {
        if (itemId == 0) throw new ArgumentException("item id 0", nameof(itemId));
        ArgumentOutOfRangeException.ThrowIfLessThan(amount, 1);
        ArgumentOutOfRangeException.ThrowIfGreaterThan(amount, 65535);
        return Run(() =>
        {
            var t = Require("Spawn.ItemWithRarity");
            if (t->Header.Size < (uint)sizeof(TableItemEx) || ((TableItemEx*)t)->SpawnItemEx == null)
                throw ServiceCaps.Unavailable(Caps.Service, "Spawn.ItemWithRarity needs a native kiln.spawn with spawn_item_ex");
            var owner = Services.CallerOwner;
            if (owner == 0) throw new InvalidOperationException("Spawn.ItemWithRarity needs a mod context");
            var tagBytes = Utf8(options?.Tag ?? "item");
            var originBytes = Utf8(Origin);
            uint id = 0;
            int rc;
            fixed (byte* tag = tagBytes)
            fixed (byte* origin = originBytes)
                rc = ((TableItemEx*)t)->SpawnItemEx(owner, itemId, (uint)amount, new Vec3(position), Math.Max(level, options?.Level ?? 0),
                    rarity, (uint)(options?.Flags ?? SpawnFlags.None), new NativeStr { Ptr = tag, Len = (nuint)tagBytes.Length },
                    new NativeStr { Ptr = origin, Len = (nuint)originBytes.Length }, &id);
            Check(rc, $"item {itemId} x{amount} rarity {rarity}");
            if (Events.HasSubscribers<EntitySpawnedEvent>())
                Events.Post(new EntitySpawnedEvent(new EntityId(id), SpawnedKind.Item, null, null, position, itemId, amount, options?.Tag, Origin));
            return new EntityId(id);
        });
    }
}
