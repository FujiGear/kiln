// SPDX-License-Identifier: MIT
namespace Kiln;

/// <summary>Maps the running game's screen numbers to stable Kiln ids before managed code interprets them.</summary>
internal static class HudScreenNames
{
    internal const string Type = "keen::HudScreenType";
    private static int _warned;

    // The Kiln id of every byte the game can report (or why there is none), read once per kiln.types type: screens are
    // mapped on every UI frame. GameTypes.Find is a dictionary lookup after its first hit; another type (a test's table)
    // builds a new map. A map never changes once published, so any thread reads it without a lock; two threads that build
    // at once build the same map.
    private sealed class Map(GameType? source)
    {
        public readonly GameType? Source = source;
        public readonly HudScreen[] Hud = new HudScreen[byte.MaxValue + 1];
        public readonly string?[] Why = new string?[byte.MaxValue + 1];  // null: named
    }

    private static Map? _map;

    internal static void Warn(string why)
    {
        if (Interlocked.Exchange(ref _warned, 1) == 0)
            UiEngine.Log(LogLevel.Warn, $"UI screen mapping unavailable: {why}");
    }

    internal static bool TryFrom(uint raw, out HudScreen hud, out string why)
    {
        hud = HudScreen.Invalid;
        if (raw > byte.MaxValue)
        {
            why = $"kiln.types cannot name {Type} value {raw} on this build";
            return false;
        }
        var map = Current();
        why = map.Why[raw] ?? "";
        if (map.Why[raw] is not null) return false;
        hud = map.Hud[raw];
        return true;
    }

    private static Map Current()
    {
        var type = GameTypes.Find(Type);
        var map = Volatile.Read(ref _map);
        if (map is null || !ReferenceEquals(map.Source, type)) Volatile.Write(ref _map, map = Build(type));
        return map;
    }

    private static Map Build(GameType? type)
    {
        var map = new Map(type);
        var valid = type is { Kind: GameTypeKind.Enum, Size: sizeof(byte) } && type.EnumValues.Count == type.FieldCount;
        for (var raw = 0; raw <= byte.MaxValue; raw++)
        {
            map.Why[raw] = $"kiln.types cannot name {Type} value {raw} on this build";
            if (!valid) continue;
            string? name = null;
            var ambiguous = false;
            foreach (var (n, value) in type!.EnumValues)
            {
                if (value != raw) continue;
                if (name is not null)
                {
                    ambiguous = true;
                    break;
                }
                name = n;
            }
            if (ambiguous) map.Why[raw] = $"kiln.types has an ambiguous {Type} value {raw} on this build";
            // Numeric strings must not parse as names, and a new name is not an old screen with the same number.
            else if (name is not null && Enum.TryParse<HudScreen>(name, out var mapped) && Enum.GetName(mapped) == name)
            {
                map.Hud[raw] = mapped;
                map.Why[raw] = null;
            }
        }
        return map;
    }
}
