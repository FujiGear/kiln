// SPDX-License-Identifier: MIT
// Kiln.Saves' answers to the Gate's saved records (GateRecords; DESIGN 2.2 and 2.5): the persistent form of a live key and
// back, and the state of a managed mod. The Gate never invents an identity: every persistent key is one kiln.saves already
// matches.
//  - A creature or another world entity: EntityData's positional identity (template and position at the save), through a
//    Kiln service attachment of the strict scope kiln:gate (one value per entity: its key text). So it is saved, matched
//    after a restart, kept 3 sessions when never found and dropped with the entity exactly as Kiln.World's transform scales
//    are, and an uncertain match (two candidates) is refused, never guessed (R4). Text "t:<template>@x,y,z".
//  - A player's entity, or a character: CharacterKey, "c:<account hex>.<character id>". Never a miss while the character is
//    not in game ("away").
//  - The world: "world". A pet: its roster id, "pet:<id>".
//  - An item or an inventory holder: not on this build (InstanceData's record ids need a service key there; G8 brings the
//    item binder): such keys are session only, and saved ones are kept, never applied.
// Tick thread.
using System.Text.Json;

namespace Kiln;

internal sealed class GateKeys
{
    /// <summary>The EntityData service scope that carries creatures' keys.</summary>
    internal const string Scope = "kiln:gate";

    internal const string ValueKey = "key";

    // The Gate's key kinds (KILN_GATE_KEY_* in kiln_gate.h, G1a; provisional values until its header lands).
    internal const uint Entity = 1, Character = 2, Item = 3, Holder = 4, World = 5, Pet = 6;

    // kiln.internal.gate.save's answers (gate_save_abi.h)
    internal const uint Matched = 1, Waiting = 2, Away = 3, Ambiguous = 4, Unmatched = 5, NoMatcher = 6;
    internal const uint OwnerUnknown = 0, OwnerLoaded = 1, OwnerInstalled = 2, OwnerAbsent = 3;

    /// <summary>What the keys are made of: the game's entities and players, and the mod list.</summary>
    internal interface IWorld
    {
        /// <summary>Kiln.Saves' entity attachments (ServiceEntities over the world's table).</summary>
        ServiceEntityData.IStore? Entities { get; }

        /// <summary>The saved world template and position of an entity; null when it has none a save keeps.</summary>
        (Guid Template, WorldPosition Position)? Identity(EntityId entity);

        /// <summary>A player's character; None when the entity is not a player with a known character.</summary>
        CharacterKey CharacterOf(EntityId entity);

        /// <summary>The character's player entity while it is in game; None otherwise.</summary>
        EntityId EntityOf(CharacterKey character);

        /// <summary>The in-game character with this id (None when no player in game has it).</summary>
        CharacterKey CharacterById(Guid id);

        /// <summary>The mod with this id (Mods.Get), null when the managed host never saw it.</summary>
        ModEntry? Mod(string id);

        /// <summary>A native mod's state as kiln-core wrote it (kiln/state/native.json: loaded, failed, disabled, skipped,
        /// policy, unsupported, pending); null when kiln-core lists no native mod of that id.</summary>
        string? NativeModState(string id);
    }

    /// <summary>The live world (production).</summary>
    private sealed class LiveWorld : IWorld
    {
        public ServiceEntityData.IStore? Entities => ServiceEntityData.Store;

        public (Guid Template, WorldPosition Position)? Identity(EntityId entity) =>
            EntityData.IsPersistent(entity) && SpawnLink.Inspect(entity) is { Template: { } t } info ? (t, info.Position) : null;

        public CharacterKey CharacterOf(EntityId entity) => CharacterStore.KeyOf(entity);

        public EntityId EntityOf(CharacterKey character)
        {
            if (character.IsNone || !Players.Available) return EntityId.None;
            foreach (var p in Players.All)
                if (p.InGame && CharacterStore.KeyOf(p) == character) return p.Entity;
            return EntityId.None;
        }

        public CharacterKey CharacterById(Guid id)
        {
            if (id == Guid.Empty || !Players.Available) return default;
            foreach (var p in Players.All)
                if (p.InGame && CharacterStore.KeyOf(p) is { } c && c.Id == id) return c;
            return default;
        }

        public ModEntry? Mod(string id) => Mods.Get(id);

        private Dictionary<string, string>? _native;

        public string? NativeModState(string id)
        {
            _native ??= ReadNative();
            return _native.GetValueOrDefault(id);
        }

        // kiln-core writes kiln/state/native.json at its start (native mods load then and never later); <kiln>/data/worlds
        // is kiln.saves' data path, so the state folder is two up
        private static Dictionary<string, string> ReadNative()
        {
            var map = new Dictionary<string, string>(StringComparer.Ordinal);
            try
            {
                if (SavesNative.GetPath(SavesNative.PathData) is not { } data || Path.GetDirectoryName(Path.GetDirectoryName(data)) is not { } kiln)
                    return map;
                var file = Path.Combine(kiln, "state", "native.json");
                if (!File.Exists(file) || new FileInfo(file).Length > 4 << 20) return map;
                using var doc = JsonDocument.Parse(File.ReadAllText(file));
                if (!doc.RootElement.TryGetProperty("mods", out var mods) || mods.ValueKind != JsonValueKind.Array) return map;
                foreach (var m in mods.EnumerateArray())
                    if (m.ValueKind == JsonValueKind.Object && m.TryGetProperty("id", out var i) && i.ValueKind == JsonValueKind.String &&
                        m.TryGetProperty("state", out var st) && st.ValueKind == JsonValueKind.String)
                        map[i.GetString()!] = st.GetString()!;
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException)
            {
                SavesRuntime.Log(LogLevel.Warn, $"Kiln.Saves: the native mods' states were not read ({e.Message}); the Gate's records of native mods stay set aside");
            }
            return map;
        }
    }

    internal static GateKeys Shared { get; set; } = new(new LiveWorld());

    private readonly IWorld _world;
    private readonly Dictionary<string, EntityId> _used = new(StringComparer.Ordinal);     // this staging: text -> entity
    private readonly Dictionary<EntityId, string> _textOf = [];                            // this staging: entity -> text
    private HashSet<EntityId> _attached = [];                                              // entities given a key at the last staging
    private readonly HashSet<EntityId> _matched = [];                                      // entities a saved key was matched to at this load
    private readonly Dictionary<Guid, CharacterKey> _characters = [];                      // characters seen (id -> key)
    private Dictionary<string, ServiceEntityData.Replay>? _replays;

    internal GateKeys(IWorld world) => _world = world;

    /// <summary>The key kind of each instance registry (DESIGN 2.2). A registry not listed takes the kind its key text says.</summary>
    internal static uint KindOf(string registry) => registry switch
    {
        "creatureState" => Entity,
        "playerState" => Character,
        "itemState" => Item,
        "inventoryState" => Holder,
        "worldState" => World,
        "petState" => Pet,
        _ => 0,
    };

    // A character id (a GUID) in the key's two words (kiln_gate.h KILN_GATE_KEY_CHARACTER, Kiln.Gate's GateKey.Character); an
    // account-only key (no character id on this build): the account in `a`, 0 in `b`.
    internal static (ulong A, ulong B) Words(CharacterKey c)
    {
        if (c.Id == Guid.Empty) return (c.Account, 0);
        Span<byte> g = stackalloc byte[16];
        c.Id.TryWriteBytes(g);
        return (BitConverter.ToUInt64(g[..8]), BitConverter.ToUInt64(g[8..]));
    }

    private CharacterKey CharacterOf(ulong a, ulong b)
    {
        if (b == 0) return a == 0 ? default : new CharacterKey(a, Guid.Empty);
        Span<byte> g = stackalloc byte[16];
        BitConverter.TryWriteBytes(g[..8], a);
        BitConverter.TryWriteBytes(g[8..], b);
        var id = new Guid(g);
        if (_characters.TryGetValue(id, out var known)) return known;
        var now = _world.CharacterById(id);  // a character this session has not matched yet, in game now
        Remember(now);
        return now;
    }

    private void Remember(CharacterKey c)
    {
        if (!c.IsNone && c.Id != Guid.Empty) _characters[c.Id] = c;
    }

    internal static string F1(double v) => v.ToString("F1", System.Globalization.CultureInfo.InvariantCulture);

    /// <summary>A world load is about to be decided: what was matched before means nothing now.</summary>
    internal void BeginLoad()
    {
        _replays = null;
        _matched.Clear();
    }

    /// <summary>The pump: EntityData may have found entities since.</summary>
    internal void Refresh() => _replays = null;

    internal void Clear()
    {
        _used.Clear();
        _textOf.Clear();
        _attached = [];
        _replays = null;
        _matched.Clear();
    }

    internal void BeginStage()
    {
        _used.Clear();
        _textOf.Clear();
    }

    /// <summary>The staging is over: entities that had a key at the last staging and have no live record now lose it, but
    /// not one a saved record was matched to at this load: a record the Gate carries (set aside: its mod failed to load, Q2)
    /// still names it, and the saves keep that record.</summary>
    internal void EndStage()
    {
        var now = new HashSet<EntityId>(_textOf.Keys);
        if (_world.Entities is { } store)
            foreach (var e in _attached)
                if (!now.Contains(e) && !_matched.Contains(e)) store.Set(e, Scope, ValueKey, null);
        _attached = now;
    }

    /// <summary>The key an entity carries already (loaded with it, or given at an earlier staging); null when none.</summary>
    private static string? CarriedText(ServiceEntityData.IStore store, EntityId e)
    {
        if (store.Get(e, Scope, ValueKey) is not { } json) return null;
        try
        {
            return JsonSerializer.Deserialize<string>(json) is { } t && t.StartsWith("t:", StringComparison.Ordinal) ? t : null;
        }
        catch (JsonException)
        {
            return null;
        }
    }

    /// <summary>Another entity carries this key text (an attachment loaded with the world).</summary>
    private bool TakenElsewhere(string text, EntityId e)
    {
        _replays ??= Replays();
        return _replays.TryGetValue(text, out var r) && r.Entity != e;
    }

    /// <summary>The persistent key of a live key; null: it has no saved identity (the record is session only).</summary>
    internal string? Persist(string registry, uint kind, ulong a, ulong b)
    {
        switch (kind)
        {
            case World:
                return "world";
            case Pet:
                return a == 0 ? null : $"pet:{a}";
            case Character:
            {
                var c = CharacterOf(a, b);
                if (c.IsNone) return null;
                return "c:" + c.Text;
            }
            case Entity:
            {
                var e = new EntityId((uint)a);
                if (e.IsNone) return null;
                var c = _world.CharacterOf(e);
                if (!c.IsNone)
                {
                    Remember(c);
                    return "c:" + c.Text;
                }
                if (_textOf.TryGetValue(e, out var have)) return have;
                if (_world.Identity(e) is not { } id || _world.Entities is not { } store) return null;
                // the key the entity carries already stays its key (review of G1b): every record that names it, a set-aside
                // one in the saves included, still does after the creature moved. A new key: its place, made unique
                var text = CarriedText(store, e);
                if (text is null || _used.ContainsKey(text))
                {
                    var place = $"t:{id.Template:D}@{F1(id.Position.X)},{F1(id.Position.Y)},{F1(id.Position.Z)}";
                    text = place;
                    for (var n = 2; _used.ContainsKey(text) || TakenElsewhere(text, e); n++) text = $"{place}#{n}";
                }
                if (!store.Set(e, Scope, ValueKey, JsonSerializer.Serialize(text))) return null;
                _used[text] = e;
                _textOf[e] = text;
                return text;
            }
            default:
                return null;  // items and holders: G8 (see the file's head)
        }
    }

    /// <summary>A saved key now: one of the Matched .. NoMatcher answers, with the live key.</summary>
    internal uint Match(string registry, string text, out uint kind, out ulong a, out ulong b)
    {
        kind = 0;
        a = b = 0;
        if (text == "world")
        {
            kind = World;
            return Matched;
        }
        if (text.StartsWith("pet:", StringComparison.Ordinal))
        {
            if (!ulong.TryParse(text.AsSpan(4), out a) || a == 0) return Unmatched;
            kind = Pet;
            return Matched;
        }
        if (text.StartsWith("c:", StringComparison.Ordinal))
        {
            if (!CharacterKey.TryParse(text[2..], out var c) || c.IsNone) return Unmatched;
            Remember(c);
            if (KindOf(registry) == Entity)
            {
                var e = _world.EntityOf(c);
                if (e.IsNone) return Away;
                kind = Entity;
                a = e.Value;
                return Matched;
            }
            kind = Character;
            (a, b) = Words(c);
            return Matched;
        }
        if (text.StartsWith("t:", StringComparison.Ordinal))
        {
            _replays ??= Replays();
            if (!_replays.TryGetValue(text, out var r)) return Unmatched;
            if (r.Refused) return Ambiguous;
            if (r.Reason is not null || r.Entity.IsNone) return Waiting;
            kind = Entity;
            a = r.Entity.Value;
            _matched.Add(r.Entity);  // a record the Gate may carry names it: its key stays on it (EndStage)
            return Matched;
        }
        return NoMatcher;
    }

    private Dictionary<string, ServiceEntityData.Replay> Replays()
    {
        var map = new Dictionary<string, ServiceEntityData.Replay>(StringComparer.Ordinal);
        if (_world.Entities is not { } store) return map;
        foreach (var r in store.Replays(Scope, ValueKey))
        {
            string? text;
            try
            {
                text = JsonSerializer.Deserialize<string>(r.Json);
            }
            catch (JsonException)
            {
                continue;
            }
            if (text is null) continue;
            // two attachments with one text (cannot be written by this class): never a guess
            map[text] = map.ContainsKey(text) ? r with { Refused = true } : r;
        }
        return map;
    }

    /// <summary>A managed mod's state for the Gate's load rules (DESIGN 2.5; Q2: installed but not loaded is set aside).</summary>
    internal uint OwnerState(string mod)
    {
        if (_world.Mod(mod) is not { } m)
            return _world.NativeModState(mod) switch
            {
                null => OwnerUnknown,  // in no list of this side: the core's order rows, or nobody (uninstalled)
                "loaded" => OwnerLoaded,
                "disabled" or "skipped" => OwnerAbsent,  // switched off, or not for this side
                _ => OwnerInstalled,  // failed, pending, refused by policy, unsupported: installed, set aside (Q2)
            };
        return m.State switch
        {
            ModState.Loaded => OwnerLoaded,
            ModState.Failed or ModState.Pending or ModState.Disabled or ModState.Unloaded => OwnerInstalled,
            // side "server" on a client: off by kiln.json or waiting for a hosted world: installed, not removed
            ModState.Skipped when m.Error == HostedReasons.Waiting || m.Error == HostedReasons.Off => OwnerInstalled,
            ModState.Skipped => OwnerAbsent,  // a .disabled file (or not for this side): not in the order
            _ => OwnerUnknown,
        };
    }
}

/// <summary>kiln:gate's view of who and where (GateNet.Identity, set when Kiln.Saves starts): any saved entity's position
/// (kiln.spawn's inspection), not only players', and players' characters, for the interest sets of the Gate's views and
/// <see cref="GateRequestEvent.TargetsSender"/>.</summary>
internal sealed class GateIdentity : IGateIdentity
{
    public WorldPosition? PositionOf(EntityId entity)
    {
        if (entity.IsNone) return null;
        try
        {
            if (Players.Available && Players.IsPlayer(entity)) return Players.PositionOf(entity);
            return SpawnLink.Available ? SpawnLink.Inspect(entity)?.Position : null;
        }
        catch (KilnUnavailableException)
        {
            return null;
        }
    }

    public (ulong A, ulong B)? CharacterWordsOf(EntityId player) =>
        CharacterStore.KeyOf(player) is { IsNone: false } c ? GateKeys.Words(c) : null;

    public string? CharacterTextOf(EntityId player) => CharacterStore.KeyOf(player) is { IsNone: false } c ? c.Text : null;

    public ulong SteamIdOf(EntityId player) => Players.Available && Players.Find(player) is { } p ? p.SteamId : 0;
}
