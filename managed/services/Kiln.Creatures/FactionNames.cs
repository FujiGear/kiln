// SPDX-License-Identifier: MIT
namespace Kiln;

internal static class FactionNames
{
    private static readonly ReflectedEnum<Faction> Map = new("keen::FactionType", sizeof(byte));

    internal static uint Native(Faction faction)
    {
        // kiln.creatures uses this byte for absence, not as a game's enumerator.
        if (faction == Faction.None) return byte.MaxValue;
        if (Map.TryTo(faction, out var raw, out var why)) return raw;
        // A request-local refusal: never lower the whole creatures service for one missing name.
        throw new KilnUnavailableException("kiln.creatures", why);
    }

    internal static Faction From(byte raw)
    {
        if (raw == byte.MaxValue) return Faction.None;
        if (Map.TryFrom(raw, out var faction, out var why)) return faction;
        throw new KilnUnavailableException("kiln.creatures", why);
    }
}
