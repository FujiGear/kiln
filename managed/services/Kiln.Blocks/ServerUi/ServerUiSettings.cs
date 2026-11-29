// SPDX-License-Identifier: MIT
// The player's switch for server windows (docs/kiln/services/server-ui.md "Players are protected from a hostile server
// too"): on (the default) or off for every server, and off for one server (by the id its Kiln advertises). Kept in
// kiln/data/kiln-ui/server-windows.json on the player's game; read once, written when it changes. Off means this game never
// answers a server's hello on kiln:server-ui (the server's ServerUi.CanShow is false and it lists nothing), and a window
// open when it is turned off closes.
using System.Text.Json;
using System.Text.Json.Serialization;

namespace Kiln;

internal static class ServerUiSettings
{
    private sealed record FileForm(
        [property: JsonPropertyName("format")] int Format,
        [property: JsonPropertyName("enabled")] bool Enabled,
        [property: JsonPropertyName("offServers")] string[]? OffServers);

    private static readonly object Lock = new();
    private static bool _loaded;
    private static volatile bool _enabled = true;
    private static HashSet<string> _off = new(StringComparer.Ordinal);

    internal static string? PathOverride;
    internal static string FilePath => PathOverride ?? Path.Combine(KilnPaths.Root, "data", "kiln-ui", "server-windows.json");

    /// <summary>The id of the server this game is on (its Kiln's advertised id), or null when it has none.</summary>
    internal static Func<string?> CurrentServer = static () =>
    {
        try { return Network.ServerAdvert?.ServerId; }
        catch (Exception e) when (e is InvalidOperationException or KilnUnavailableException) { return null; }
    };

    public static bool Enabled
    {
        get
        {
            Load();
            return _enabled;
        }
        set
        {
            Load();
            if (_enabled == value) return;
            _enabled = value;
            Save();
        }
    }

    /// <summary>Whether the player turned server windows off for <paramref name="serverId"/>.</summary>
    public static bool OffFor(string serverId)
    {
        Load();
        lock (Lock) return _off.Contains(serverId);
    }

    public static void SetOffFor(string serverId, bool off)
    {
        Load();
        lock (Lock)
        {
            if (off ? !_off.Add(serverId) : !_off.Remove(serverId)) return;
        }
        Save();
    }

    /// <summary>Server windows may show for the server this game is on now.</summary>
    public static bool AllowedHere()
    {
        if (!Enabled) return false;
        return CurrentServer() is not { } id || !OffFor(id);
    }

    private static void Load()
    {
        if (Volatile.Read(ref _loaded)) return;
        lock (Lock)
        {
            if (_loaded) return;
            _loaded = true;
            try
            {
                if (!File.Exists(FilePath)) return;
                var f = JsonSerializer.Deserialize<FileForm>(File.ReadAllText(FilePath));
                if (f is null) return;
                _enabled = f.Enabled;
                _off = new HashSet<string>((f.OffServers ?? []).Where(s => s is { Length: > 0 and <= 128 }).Take(256), StringComparer.Ordinal);
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException)
            {
                BlocksBridge.Log(LogLevel.Warn, $"server-ui: {FilePath} could not be read ({e.Message}): server windows are on");
            }
        }
    }

    private static void Save()
    {
        string text;
        lock (Lock) text = JsonSerializer.Serialize(new FileForm(1, _enabled, [.. _off.Order(StringComparer.Ordinal)]), new JsonSerializerOptions { WriteIndented = true });
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(FilePath)!);
            var tmp = FilePath + ".tmp";
            File.WriteAllText(tmp, text + "\n");
            File.Move(tmp, FilePath, overwrite: true);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            BlocksBridge.Log(LogLevel.Warn, $"server-ui: {FilePath} could not be written ({e.Message}): the setting holds until the game closes");
        }
    }

    internal static void ResetForTests()
    {
        lock (Lock)
        {
            _loaded = false;
            _enabled = true;
            _off = new HashSet<string>(StringComparer.Ordinal);
        }
    }
}
