// SPDX-License-Identifier: MIT
namespace Kiln;

/// <summary>Maps the running game's screen numbers to stable Kiln ids before managed code interprets them.</summary>
internal static class HudScreenNames
{
    internal const string Type = "keen::HudScreenType";
    private static int _warned;

    internal static void Warn(string why)
    {
        if (Interlocked.Exchange(ref _warned, 1) == 0)
            UiEngine.Log(LogLevel.Warn, $"UI screen mapping unavailable: {why}");
    }

    internal static bool TryFrom(uint raw, out HudScreen hud, out string why)
    {
        hud = HudScreen.Invalid;
        why = "";
        var type = GameTypes.Find(Type);
        if (raw <= byte.MaxValue && type is { Kind: GameTypeKind.Enum, Size: sizeof(byte) } && type.EnumValues.Count == type.FieldCount)
        {
            string? name = null;
            foreach (var (n, value) in type.EnumValues)
            {
                if (value != raw) continue;
                if (name is not null)
                {
                    why = $"kiln.types has an ambiguous {Type} value {raw} on this build";
                    return false;
                }
                name = n;
            }
            // Numeric strings must not parse as names, and a new name is not an old screen with the same number.
            if (name is not null && Enum.TryParse<HudScreen>(name, out var mapped) && Enum.GetName(mapped) == name)
            {
                hud = mapped;
                return true;
            }
        }
        why = $"kiln.types cannot name {Type} value {raw} on this build";
        return false;
    }
}
