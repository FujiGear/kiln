// SPDX-License-Identifier: MIT
using System.Runtime.CompilerServices;

namespace Kiln;

/// <summary>Stable Kiln ids at a service boundary; the running game's numbers are resolved once per backend.</summary>
internal sealed class ReflectedEnum<T>(string typeName, int nativeSize, Func<T, string>? nativeName = null) where T : struct, Enum
{
    private sealed class Map
    {
        internal readonly Dictionary<T, uint> To = [];
        internal readonly Dictionary<uint, T> From = [];
        internal string Why = "";
    }

    private readonly ConditionalWeakTable<IKilnBackend, Lazy<Map>> _maps = new();
    // Kept: a lambda over Load captures this, so writing it inline would allocate a delegate at every lookup.
    private ConditionalWeakTable<IKilnBackend, Lazy<Map>>.CreateValueCallback? _create;
    private Map Current => _maps.GetValue(Backend.Current, _create ??= _ => new Lazy<Map>(Load)).Value;

    private Map Load()
    {
        var map = new Map();
        var type = GameTypes.Find(typeName);
        if (type is null || type.Kind != GameTypeKind.Enum || type.Size != nativeSize || type.EnumValues.Count != type.FieldCount)
        {
            map.Why = $"kiln.types has no complete {typeName} enum of {nativeSize} bytes on this build";
            return map;
        }
        var byName = type.EnumValues.GroupBy(v => v.Name, StringComparer.Ordinal).ToDictionary(g => g.Key, g => g.ToArray(), StringComparer.Ordinal);
        var byValue = type.EnumValues.GroupBy(v => v.Value).ToDictionary(g => g.Key, g => g.Count());
        var max = nativeSize == sizeof(byte) ? byte.MaxValue : nativeSize == sizeof(ushort) ? ushort.MaxValue : (long)uint.MaxValue;
        foreach (var value in Enum.GetValues<T>())
        {
            var name = nativeName?.Invoke(value) ?? value.ToString();
            if (!byName.TryGetValue(name, out var entries) || entries.Length != 1) continue;
            var raw = entries[0].Value;
            if (raw < 0 || raw > max || byValue[raw] != 1) continue;
            map.To[value] = (uint)raw;
            map.From[(uint)raw] = value;
        }
        return map;
    }

    internal bool TryTo(T value, out uint raw, out string why)
    {
        var map = Current;
        if (map.To.TryGetValue(value, out raw)) { why = ""; return true; }
        why = map.Why.Length != 0 ? map.Why : $"kiln.types cannot uniquely map {typeName}.{nativeName?.Invoke(value) ?? value.ToString()} on this build";
        return false;
    }

    internal bool TryFrom(uint raw, out T value, out string why)
    {
        var map = Current;
        if (map.From.TryGetValue(raw, out value)) { why = ""; return true; }
        why = map.Why.Length != 0 ? map.Why : $"kiln.types cannot uniquely name {typeName} value {raw} on this build";
        return false;
    }
}
