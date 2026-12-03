// SPDX-License-Identifier: MIT
namespace Kiln;

/// <summary>The public slot and relay byte are Kiln's stable ids, not the running game's enum numbers.</summary>
internal static class VfxSlots
{
    internal const string Type = "keen::AttachmentSlot";

    internal static bool TryNative(Slot slot, out uint value, out string why)
    {
        value = 0;
        why = "";
        var name = Enum.GetName(slot);
        if (name is null)
        {
            why = $"unknown Kiln VFX slot {(byte)slot}";
            return false;
        }
        // Generic slots are the next literal batch; their existing boundary is unchanged for now.
        if (slot >= Slot.Generic00)
        {
            value = (uint)slot;
            return true;
        }
        var type = GameTypes.Find(Type);
        var values = type?.EnumValues;
        if (type is not null && (type.Kind != GameTypeKind.Enum || type.Size != sizeof(byte) || values!.Count != type.FieldCount))
        {
            why = $"kiln.types has an incomplete or invalid {Type} on this build";
            return false;
        }
        var found = false;
        if (values is not null)
            foreach (var (n, v) in values)
            {
                if (n != name) continue;
                if (found || v < 0 || v > byte.MaxValue)
                {
                    why = $"kiln.types has an ambiguous or out-of-range {Type}.{name} on this build";
                    return false;
                }
                value = (uint)v;
                found = true;
            }
        if (!found) why = $"kiln.types has no {Type}.{name} on this build";
        return found;
    }
}
