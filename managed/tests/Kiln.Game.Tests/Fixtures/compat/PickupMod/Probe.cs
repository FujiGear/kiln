// SPDX-License-Identifier: MIT
// The fixture mod of CompatAliasTests: reads a ground pickup as a mod built against the SDK's Kiln.Game does.
using System.Runtime.InteropServices;
using Kiln;

namespace PickupMod;

public static class Probe
{
    /// <summary>The pickup's item, rarity and amount out of a copy of its component (what Ecs.TryGet hands a mod).</summary>
    public static string Read(byte[] component)
    {
        var p = MemoryMarshal.Read<Ecs.PickupItem>(component);
        uint id = p.itemId;
        return $"itemId={id} rarity={p.rarity} amount={p.pickupAmount}";
    }

    /// <summary>The real typed read, including a per-build alias's template fallback.</summary>
    public static string TryGet(byte[] _)
    {
        var ok = Ecs.TryGet(new EntityId(17), out Ecs.PickupItem p);
        uint id = p.itemId;
        return $"{ok} itemId={id} rarity={p.rarity} amount={p.pickupAmount}";
    }

    /// <summary>The component typed access reads for Ecs.PickupItem (Ecs.TryGet goes to World by this name).</summary>
    public static string Target(byte[] _) => Of<Ecs.PickupItem>();

    static string Of<T>() where T : unmanaged, IGameComponent<T> => $"{T.Name} {T.Size} {T.QualifiedName}";
}
