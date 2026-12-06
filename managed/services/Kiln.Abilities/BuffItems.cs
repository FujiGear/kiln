// SPDX-License-Identifier: MIT
using System.Runtime.InteropServices;

namespace Kiln;

public static partial class Abilities
{
    [StructLayout(LayoutKind.Sequential)]
    private unsafe struct TableBuffItem
    {
        public AbilitiesNative.TableV2 Base;
        public delegate* unmanaged[Cdecl]<ulong, uint, Guid, uint, long, uint, uint*, int> Apply;
    }

    private static bool _buffItemLowered;

    internal static unsafe void ReportBuffItemCapability()
    {
        var t = AbilitiesNative.T;
        if (t == null || t->Header.Size < (uint)sizeof(TableBuffItem) || ((TableBuffItem*)t)->Apply == null)
        {
            ServiceCaps.Static("abilities.buff_item", false,
                t == null ? CapabilityReason.ServiceMissing : CapabilityReason.ServiceOlder,
                "item-aware buffs need a newer native kiln.abilities", AbilitiesCaps.Service);
            _buffItemLowered = true;
        }
        else if (_buffItemLowered)
        {
            ServiceCaps.Static("abilities.buff_item", true, CapabilityReason.None, "");
            _buffItemLowered = false;
        }
    }

    /// <summary>Requests a buff with a catalog item's stats and default duration, without using or consuming an inventory
    /// item. The source becomes its impact root (target by default). A positive duration overrides the item's/type's
    /// default. Returns the short-lived impact entity, not proof the game's buff/faction/slot checks accepted it.</summary>
    [ServerOnly, TickThreadOnly, RequiresCapability("abilities.buff_item")]
    public static unsafe Task<EntityId> ApplyBuffWithItem(EntityId target, Guid buff, uint itemId, TimeSpan? duration = null, EntityId source = default)
    {
        try
        {
            if (target.IsNone) throw new ArgumentException("no target", nameof(target));
            if (buff == Guid.Empty) throw new ArgumentException("buff is empty", nameof(buff));
            if (itemId == 0) throw new ArgumentException("item id 0", nameof(itemId));
            if (duration < TimeSpan.Zero) throw new ArgumentOutOfRangeException(nameof(duration));
            var ns = checked((duration?.Ticks ?? 0) * 100);
            Game.AssertTickThread();
            var t = AbilitiesNative.T;
            if (t == null || t->Header.Size < (uint)sizeof(TableBuffItem) || ((TableBuffItem*)t)->Apply == null)
                throw ServiceCaps.Unavailable("abilities.buff_item", "ApplyBuffWithItem needs a newer native kiln.abilities");
            var owner = Services.CallerOwner;
            if (owner == 0) throw new InvalidOperationException("ApplyBuffWithItem needs a mod context");
            uint impact = 0;
            var rc = ((TableBuffItem*)t)->Apply(owner, target.Value, buff, itemId, ns, source.Value, &impact);
            if (rc == AbilitiesNative.Unavailable)
                throw ServiceCaps.Unavailable("abilities.buff_item", "the item-aware buff request is unavailable on this build or before the server registry loads");
            if (rc != AbilitiesNative.Ok || impact == 0)
                throw new InvalidOperationException($"ApplyBuffWithItem: {AbilitiesNative.Describe(rc)}");
            return Task.FromResult(new EntityId(impact));
        }
        catch (Exception e) { return Task.FromException<EntityId>(e); }
    }
}
