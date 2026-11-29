// SPDX-License-Identifier: MIT
// Client and server have to serve the same villager animation graph (since 0.2.0-dev.31.34, villager combat): a fighting villager's
// sequences, run on the server, send state ids every client's copy of the villager graph must enter the same way. Each side's
// kiln.playeranim merges the player's combat machines into the villager graph in a start with villager combat bodies, and hashes
// what it serves (kiln_playeranim.h, villager_graph_hash). HELLO and WELCOME carry that hash; the server refuses a difference, as
// PlayerGraphGate does for the player's graph. A side with no service, an older one, or the game's own villager graph sends sixteen
// zeros, and a peer that sends no key (an older Kiln) counts as that. Reads the table itself, so it needs no reference to Kiln.PlayerAnim.
using System.Runtime.InteropServices;
using System.Text;

namespace Kiln;

internal static unsafe class VillagerGraphGate
{
    public const string KeyHash = "kiln.playeranim.villager";
    public const string GameHash = PlayerGraphGate.GameHash;

    [StructLayout(LayoutKind.Sequential)]
    private struct Str
    {
        public byte* Ptr;
        public nuint Len;
        public readonly string Text() => Ptr == null || Len == 0 ? "" : Encoding.UTF8.GetString(Ptr, (int)Len);
    }

    /// <summary>KilnPlayerAnimApi (v1) up to villager_graph_hash: the twelve functions before it are opaque here.</summary>
    [StructLayout(LayoutKind.Sequential)]
    private struct Table
    {
        public uint Size, Version;
        public fixed ulong Before[12];
        public delegate* unmanaged[Cdecl]<int> VillagerState;
        public delegate* unmanaged[Cdecl]<Str> VillagerGraphHash;
    }

    private static Table* Native => Services.Get<Table>("kiln.playeranim", 1);

    /// <summary>This side's villager graph hash: the game's own (zeros) without the service, on an older one, or unmerged.</summary>
    internal static string OwnHash()
    {
        var t = Native;
        if (t == null || t->Size < (uint)sizeof(Table)) return GameHash;
        return PlayerGraphGate.Hash(t->VillagerGraphHash().Text());
    }

    /// <summary>What goes in HELLO and WELCOME.</summary>
    public static Dictionary<string, string> Properties() => new(StringComparer.Ordinal) { [KeyHash] = OwnHash() };

    /// <summary>Null when a client with these handshake properties serves this server's villager graph; else what a player reads.</summary>
    public static string? Difference(IReadOnlyDictionary<string, string> client) =>
        Describe(OwnHash(), PlayerGraphGate.Hash(client.GetValueOrDefault(KeyHash, GameHash)));

    /// <summary>The difference in words, or null when the two hashes are the same.</summary>
    internal static string? Describe(string server, string client)
    {
        if (server == client) return null;
        var serverPart = server == GameHash ? "the server's villagers have the game's own animations" : "the server's villagers fight with the player's moves";
        var clientPart = client == GameHash ? "yours have the game's own" : server == GameHash ? "yours fight with the player's moves" : "yours have them merged differently";
        return $"This server's villager animations don't match your game's: {serverPart}, {clientPart} (a mod with villager combat, " +
               "or another version of it or of the game). Join with the same mods, and restart if you just changed them.";
    }
}
