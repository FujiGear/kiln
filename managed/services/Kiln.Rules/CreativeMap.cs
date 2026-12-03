// SPDX-License-Identifier: MIT
// Map reveal (game client): how much of the map the fog of war uncovers around the player, through kiln.rules'
// map_reveal (a hook on the fog's per-frame discover call; docs/re/creative-mode-146.md Part 3, section 1).
// Like Creative Mode's (docs/re/creative-mode-146.md section 8): the choice is the player's own setting, kept per world
// and per character in the game client's config folder (creative-map.json, CreativeMapBook; never in a save), and used
// again each time that world and character load, whether creative mode is on or not. The server says which world and
// character this is (CreativePlaceMsg); an older server says nothing, and the choice then lasts for the session.
// Who may use it: the creative menu's rule, checked again with every state the server sends (at each world load too):
// the creative permission (an admin, a hosted world's host) or creative mode on. Without it a kept choice is not used, and
// the player is told why. Before the first reveal ever, a one-time warning (global, as Creative Mode's "don't show
// again"): what is uncovered stays uncovered for the character (the game saves it).
using System.Text.Json;
using System.Text.Json.Nodes;

namespace Kiln;

/// <summary>Which world and character a game client plays, as its server says (the world's id, the game's CharacterId).
/// An empty part: not known (yet).</summary>
internal readonly record struct CreativePlace(string World, Guid Character)
{
    public const int MaxWorld = 128;

    public bool Known => World.Length is > 0 and <= MaxWorld && Character != Guid.Empty;

    public string CharacterKey => Character.ToString("N");
}

/// <summary>creative-map.json in the game client's config folder: the map reveal per world and character, and whether
/// the one-time warning was confirmed. Any thread.</summary>
internal sealed class CreativeMapBook(Func<string?> pathOf)
{
    public const string FileName = "creative-map.json";

    private static readonly JsonSerializerOptions Indented = new() { WriteIndented = true };
    private readonly object _lock = new();
    private bool _loaded;
    private string? _path;
    private bool _warned;
    private readonly Dictionary<string, Dictionary<string, string>> _worlds = new(StringComparer.Ordinal);

    /// <summary>The player confirmed the warning (once, for every world and character).</summary>
    public bool Warned
    {
        get
        {
            lock (_lock)
            {
                Load();
                return _warned;
            }
        }
    }

    /// <summary>Records the confirmed warning; null when written, else why not (it still counts for this session).</summary>
    public string? MarkWarned()
    {
        lock (_lock)
        {
            Load();
            if (_warned) return null;
            _warned = true;
            return Save();
        }
    }

    /// <summary>The kept choice of <paramref name="place"/> (an index into <see cref="CreativeMap.Choices"/>; 0: none).</summary>
    public int Get(CreativePlace place)
    {
        if (!place.Known) return 0;
        lock (_lock)
        {
            Load();
            return _worlds.TryGetValue(place.World, out var chars) && chars.TryGetValue(place.CharacterKey, out var id)
                ? Math.Max(0, Array.IndexOf(CreativeMap.Ids, id))
                : 0;
        }
    }

    /// <summary>Keeps <paramref name="choice"/> for <paramref name="place"/> (0 removes it); null when written, else why not.</summary>
    public string? Put(CreativePlace place, int choice)
    {
        if (!place.Known || choice < 0 || choice >= CreativeMap.Ids.Length) return "unknown world, character or choice";
        lock (_lock)
        {
            Load();
            var key = place.CharacterKey;
            if (choice == 0)
            {
                if (!_worlds.TryGetValue(place.World, out var chars) || !chars.Remove(key)) return null;
                if (chars.Count == 0) _worlds.Remove(place.World);
            }
            else
            {
                if (!_worlds.TryGetValue(place.World, out var chars)) _worlds[place.World] = chars = new(StringComparer.Ordinal);
                if (chars.TryGetValue(key, out var was) && was == CreativeMap.Ids[choice]) return null;
                chars[key] = CreativeMap.Ids[choice];
            }
            return Save();
        }
    }

    // (Re)reads the file when it was not read yet or the config folder moved (another profile).
    private void Load()
    {
        string? path;
        try
        {
            path = pathOf();
        }
        catch (Exception)
        {
            path = null;
        }
        if (_loaded && path == _path) return;
        _loaded = true;
        _path = path;
        _warned = false;
        _worlds.Clear();
        if (path is null || !File.Exists(path)) return;
        try
        {
            var root = JsonNode.Parse(File.ReadAllText(path), documentOptions: new JsonDocumentOptions
            {
                CommentHandling = JsonCommentHandling.Skip,
                AllowTrailingCommas = true,
            });
            _warned = root?["warned"] is JsonValue w && w.TryGetValue<bool>(out var b) && b;
            if (root?["worlds"] is not JsonObject worlds) return;
            foreach (var (world, node) in worlds)
            {
                if (node is not JsonObject chars || world.Length is 0 or > CreativePlace.MaxWorld) continue;
                var into = new Dictionary<string, string>(StringComparer.Ordinal);
                foreach (var (character, v) in chars)
                    if (Guid.TryParseExact(character, "N", out _) && v is JsonValue jv && jv.TryGetValue<string>(out var id) &&
                        Array.IndexOf(CreativeMap.Ids, id) > 0)
                        into[character] = id;
                if (into.Count > 0) _worlds[world] = into;
            }
        }
        catch (Exception e)
        {
            CreativeMap.Log(LogLevel.Warn, $"{path}: {e.Message} (map reveal starts from nothing kept)");
        }
    }

    private string? Save()
    {
        if (_path is not { } file) return "no config folder";
        try
        {
            var worlds = new JsonObject();
            foreach (var (world, chars) in _worlds.OrderBy(w => w.Key, StringComparer.Ordinal))
            {
                var o = new JsonObject();
                foreach (var (c, id) in chars.OrderBy(c => c.Key, StringComparer.Ordinal)) o[c] = id;
                worlds[world] = o;
            }
            var root = new JsonObject { ["warned"] = _warned, ["worlds"] = worlds };
            Directory.CreateDirectory(Path.GetDirectoryName(file)!);
            File.WriteAllText(file + ".tmp", root.ToJsonString(Indented) + "\n");
            File.Move(file + ".tmp", file, overwrite: true);
            return null;
        }
        catch (Exception e)
        {
            CreativeMap.Log(LogLevel.Warn, $"{file}: {e.Message} (map reveal not kept)");
            return e.Message;
        }
    }
}

internal static unsafe class CreativeMap
{
    public static readonly (string Name, uint Mode, float Radius)[] Choices =
    [
        ("The game's", RulesNative.MapDefault, 0f), ("200 m", RulesNative.MapRadius, 200f), ("400 m", RulesNative.MapRadius, 400f),
        ("Whole map", RulesNative.MapWhole, 0f),
    ];
    public static readonly string[] Names = Choices.Select(c => c.Name).ToArray();

    /// <summary>The choices as creative-map.json keeps them (stable words, not indexes).</summary>
    public static readonly string[] Ids = ["game", "r200", "r400", "whole"];

    /// <summary>Why a kept choice is not in use.</summary>
    internal enum HeldReason
    {
        None,
        /// <summary>No creative permission in this world (and creative mode off).</summary>
        Permission,
        /// <summary>Creative Mode (the Flame mod) runs in this game.</summary>
        Flame,
        /// <summary>This game build has no map reveal hook.</summary>
        Unavailable,
        /// <summary>The one-time warning was not confirmed (creative-map.json edited by hand).</summary>
        Warning,
    }

    private static readonly object Lock = new();
    private static int _choice;            // in effect (an index into Choices)
    private static int _want;              // the player's setting for this world and character (or this session)
    private static CreativePlace? _place;  // where the server says this game is (null: not known)
    private static bool? _allowed;         // the creative menu's rule from the last state (null: no state: not in a world)
    private static HeldReason _held;
    private static (int Kept, int Applied) _reported;
    private static string? _toldFor;       // the place whose "not used" note was shown

    // seams (tests): the book, the hook, the player's note
    internal static CreativeMapBook Book = new(() => Path.Combine(KilnPaths.Config, CreativeMapBook.FileName));
    internal static Func<bool>? HookProbe;
    internal static Func<uint, float, int>? HookCall;
    internal static Action<string>? NoteSink;
    internal static Action<int, int>? ReportSink;

    /// <summary>The choice in effect (an index into <see cref="Choices"/>).</summary>
    public static int Choice => Volatile.Read(ref _choice);

    /// <summary>The player's choice for this world and character (in effect or not).</summary>
    public static int Kept
    {
        get
        {
            lock (Lock) return _want;
        }
    }

    /// <summary>Whether the choice is kept for this world and character (false: for this session only, the server did not
    /// say where this game is).</summary>
    public static bool KeptHere
    {
        get
        {
            lock (Lock) return _place is not null;
        }
    }

    /// <summary>Why <see cref="Kept"/> is not in effect (<see cref="HeldReason.None"/>: it is, or nothing is kept).</summary>
    public static HeldReason Held
    {
        get
        {
            lock (Lock) return _held;
        }
    }

    /// <summary>The player may use map reveal here (the last state said so).</summary>
    public static bool Allowed
    {
        get
        {
            lock (Lock) return _allowed == true;
        }
    }

    /// <summary>This game client has the hook (kiln.rules from 0.2.0-dev.16 on, a known build).</summary>
    public static bool Available
    {
        get
        {
            if (HookProbe is { } p) return p();
            try
            {
                return RulesNative.HasCreative && (RulesNative.Hooks & RulesNative.HookMap) != 0;
            }
            catch (Exception)
            {
                return false;
            }
        }
    }

    /// <summary>True when picking <paramref name="choice"/> must first show the one-time warning.</summary>
    public static bool NeedsWarning(int choice) => choice > 0 && choice < Choices.Length && !Book.Warned;

    /// <summary>The player confirmed the warning (once for every world and character).</summary>
    public static void ConfirmWarning()
    {
        Book.MarkWarned();
        Sync();
    }

    /// <summary>The player picks a reveal; null on success, else why not.</summary>
    public static string? Set(int choice)
    {
        if (choice < 0 || choice >= Choices.Length) return "unknown choice";
        if (choice != 0 && CreativeFlame.Running) return CreativeFlame.Note;
        if (!Available) return "this game build has no map reveal hook";
        CreativePlace? place;
        lock (Lock)
        {
            if (_allowed != true) return KilnText.T("creative.map.needs_permission");
            if (NeedsWarning(choice)) return KilnText.T("creative.map.warning");
            _want = choice;
            place = _place;
        }
        if (place is { } p) Book.Put(p, choice);
        return Sync();
    }

    /// <summary>The server said where this game is (the world, the character).</summary>
    public static void OnPlace(CreativePlace place)
    {
        if (!place.Known) return;
        lock (Lock)
        {
            if (_place == place) return;
            var session = _place is null ? _want : 0;
            _place = place;
            _toldFor = null;
            var kept = Book.Get(place);
            // a pick made before the server said where this is (it comes with the first state) is kept for here
            if (kept == 0 && session != 0) Book.Put(place, kept = session);
            _want = kept;
        }
        Sync();
    }

    /// <summary>A state from the server: <paramref name="allowed"/> is the creative menu's rule (the creative permission,
    /// or creative mode on). Checked again with every state, so a world load where the player lost it uses nothing.</summary>
    public static void OnAccess(bool allowed)
    {
        lock (Lock) _allowed = allowed;
        Sync();
    }

    /// <summary>Back to the game's range for now (the world left): what is kept stays kept for the next load.</summary>
    public static void Reset()
    {
        lock (Lock)
        {
            _place = null;
            _allowed = null;
            _want = 0;
            _held = HeldReason.None;
            _toldFor = null;
            _reported = (0, 0);
            if (Interlocked.Exchange(ref _choice, 0) == 0) return;
            try
            {
                if (Available) Call(RulesNative.MapDefault, 0);
            }
            catch (Exception)
            {
                // the world closed under it
            }
        }
    }

    // Puts what should be in effect into effect; null, or why the hook refused.
    private static string? Sync()
    {
        string? error = null, note = null;
        (int Kept, int Applied)? report = null;
        lock (Lock)
        {
            var available = Available;
            var held = _want == 0 ? HeldReason.None
                : _allowed is null ? HeldReason.None  // not in a world: nothing to say yet
                : _allowed != true ? HeldReason.Permission
                : CreativeFlame.Running ? HeldReason.Flame
                : !available ? HeldReason.Unavailable
                : !Book.Warned ? HeldReason.Warning
                : HeldReason.None;
            var desired = _allowed == true && held == HeldReason.None ? _want : 0;
            if (desired != _choice && (available || desired != 0))
            {
                var c = Choices[desired];
                var r = available ? Call(c.Mode, c.Radius) : 0;
                if (r != 0) error = $"kiln.rules refused ({r})";
                else
                {
                    Volatile.Write(ref _choice, desired);
                    Log(LogLevel.Info, $"creative map reveal: {c.Name}" + (_place is { } pl ? $" (kept for world {pl.World}, character {pl.CharacterKey})" : ""));
                }
            }
            _held = held;
            if (held == HeldReason.Permission && _place is { } p && _toldFor != p.World + "/" + p.CharacterKey)
            {
                _toldFor = p.World + "/" + p.CharacterKey;
                note = KilnText.T("creative.map.held_permission", ("choice", ChoiceName(_want)));
                Log(LogLevel.Info, $"creative map reveal: {Choices[_want].Name} kept for world {p.World}, character {p.CharacterKey}, " +
                                   "not used: no creative permission there");
            }
            if (_allowed is not null && (_want, _choice) != _reported)
            {
                _reported = (_want, _choice);
                report = _reported;
            }
        }
        if (note is not null) Note(note);
        if (report is { } rep) Report(rep.Kept, rep.Applied);
        return error;
    }

    internal static string ChoiceName(int choice)
    {
        var keys = new[] { "creative.map.game", "creative.map.r200", "creative.map.r400", "creative.map.whole" };
        return choice >= 0 && choice < keys.Length ? KilnText.T(keys[choice]) : "?";
    }

    private static int Call(uint mode, float radius) => HookCall is { } h ? h(mode, radius) : RulesNative.C->MapReveal(mode, radius);

    private static void Note(string text)
    {
        if (NoteSink is { } s)
        {
            s(text);
            return;
        }
        try
        {
            Hud.Toast(text, ToastKind.Warning, 8);
        }
        catch (Exception)
        {
            // no UI: the log line says it
        }
    }

    // Tells the server (for /creative status): what is kept, what is in effect. An older server drops the request.
    private static void Report(int kept, int applied)
    {
        if (ReportSink is { } s)
        {
            s(kept, applied);
            return;
        }
        try
        {
            CreativeNet.Ask(new CreativeRequest(CreativeAsk.Map, Item: (uint)kept, Count: applied));
        }
        catch (Exception)
        {
            // no channel
        }
    }

    internal static void Log(LogLevel level, string text)
    {
        try
        {
            RulesRuntime.Log(level, text);
        }
        catch (Exception)
        {
            // no host (unit tests)
        }
    }
}
