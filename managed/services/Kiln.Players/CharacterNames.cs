// SPDX-License-Identifier: MIT
using System.Runtime.InteropServices;
using System.Text;

namespace Kiln;

public static unsafe partial class Players
{
    [StructLayout(LayoutKind.Sequential)]
    private struct TableCharacterName
    {
        public Table Base;
        public delegate* unmanaged[Cdecl]<uint, byte*, uint, uint*, int> CharacterName;
    }

    private static bool _characterNameLowered;

    internal static void ReportCharacterNameCapability()
    {
        var t = T;
        if (t == null || t->Header.Size < (uint)sizeof(TableCharacterName) || ((TableCharacterName*)t)->CharacterName == null)
        {
            ServiceCaps.Static("players.character_name", false,
                t == null ? CapabilityReason.ServiceMissing : CapabilityReason.ServiceOlder,
                "character names need a newer native kiln.players", PlayersCaps.Service);
            _characterNameLowered = true;
        }
        else if (_characterNameLowered)
        {
            ServiceCaps.Static("players.character_name", true, CapabilityReason.None, "");
            _characterNameLowered = false;
        }
    }

    /// <summary>The custom character name sent by this player's game, read now from the server's string table,
    /// not their platform name. Null until known, or for invalid display text. Text is UTF-8 validated and contains
    /// no controls or bidi controls. This is display text, never an identity key.</summary>
    [ServerOnly, TickThreadOnly, RequiresCapability("players.character_name")]
    public static string? CharacterName(EntityId player)
    {
        Services.RequireTickThread("Players.CharacterName");
        if (player.IsNone) throw new ArgumentException("player is none", nameof(player));
        var t = Require(nameof(CharacterName));
        if (t->Header.Size < (uint)sizeof(TableCharacterName) || ((TableCharacterName*)t)->CharacterName == null)
            throw PlayersCaps.Off("players.character_name", "Players.CharacterName needs a newer native kiln.players");
        byte* text = stackalloc byte[257];  // the game's custom string record holds at most 256 bytes
        uint length = 0;
        var rc = ((TableCharacterName*)t)->CharacterName(player.Value, text, 257, &length);
        if (rc == NotFound) return null;
        if (rc == Unavailable) throw PlayersCaps.Off("players.character_name", "the game's custom-string reader is unavailable on this build or before the world loads");
        if (rc != Ok || length > 256) throw new InvalidOperationException($"Players.CharacterName: native read returned {rc}, length {length}");
        return Encoding.UTF8.GetString(new ReadOnlySpan<byte>(text, (int)length));
    }
}
