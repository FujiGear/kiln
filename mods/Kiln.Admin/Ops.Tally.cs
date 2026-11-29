// SPDX-License-Identifier: MIT
// (0.2.0-dev.31.33, lane B6; AlphaNovaLight and Felup asked for the admin deck-out) The combat tally: per player, the
// damage they dealt to creatures and to players, the damage they took, their kills of creatures and of players, and
// their deaths. Counted from kiln.combat's EntityDamagedEvent and EntityDeathEvent (observe only: nothing is held,
// cancelled or changed), kept in memory, written every 5 minutes to kiln/data/kiln-admin/tally.json (never on the tick
// thread) and read back at the next start. KAP op combat_tally {reset?}, topic "tally".
using System.Globalization;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace Kiln.Admin;

/// <summary>The tally's table (pure: events in, rows out; the op, the topic and the file wrap it). One row per SteamID64
/// that fought; a row is made by the first hit or death that names that player. Tick thread only.</summary>
internal sealed class CombatTally
{
    /// <summary>Rows kept at most (players who ever fought since the last reset); a new player past it is not counted.</summary>
    public const int MaxRows = 1000;

    /// <summary>One player's counts. Damage in health points.</summary>
    public sealed class Row(ulong steamId)
    {
        public ulong SteamId { get; } = steamId;
        public string Name { get; set; } = "";
        public long DealtCreatures, DealtPlayers, Taken, Kills, PlayerKills, Deaths;
    }

    private readonly Dictionary<ulong, Row> _rows = [];

    /// <summary>Unix seconds the counting began (the last reset, or the first start).</summary>
    public long Since { get; private set; }

    /// <summary>Goes up by one at every change of the table (a count, a reset): the file and the topic send only what
    /// changed since the revision they last sent.</summary>
    public long Revision { get; private set; }

    /// <summary>A player past <see cref="MaxRows"/> was left out.</summary>
    public bool Full { get; private set; }

    public CombatTally(long since) => Since = since;

    public int Count => _rows.Count;

    private Row? RowOf(ulong steamId, string? name)
    {
        if (steamId == 0) return null;
        if (!_rows.TryGetValue(steamId, out var r))
        {
            if (_rows.Count >= MaxRows)
            {
                Full = true;
                return null;
            }
            _rows[steamId] = r = new Row(steamId);
        }
        if (!string.IsNullOrEmpty(name)) r.Name = name.Length > 64 ? name[..64] : name;
        return r;
    }

    /// <summary>A hit changed a health. <paramref name="amount"/> is the health lost (healing and no-ops are not counted).
    /// <paramref name="attacker"/> is the root attacker's player (null: a creature, a fall, the game); <paramref name="target"/>
    /// the target's player (null: the target is not a player).</summary>
    public void Damaged(int amount, int healthBefore, (ulong SteamId, string Name)? attacker, (ulong SteamId, string Name)? target)
    {
        if (amount <= 0) return;
        if (healthBefore > 0 && amount > healthBefore) amount = healthBefore;  // what was there to lose
        if (attacker is { } a && target is { } t && a.SteamId == t.SteamId) return;  // a player's own spell or fall is no combat
        if (attacker is { } att && RowOf(att.SteamId, att.Name) is { } ar)
        {
            if (target is null) ar.DealtCreatures += amount;
            else ar.DealtPlayers += amount;
            Revision++;
        }
        if (target is { } tgt && RowOf(tgt.SteamId, tgt.Name) is { } tr)
        {
            tr.Taken += amount;
            Revision++;
        }
    }

    /// <summary>Somebody died. <paramref name="killer"/> is the killing blow's root attacker when a player; <paramref name="victim"/>
    /// the dead player, null when the dead are not a player.</summary>
    public void Died((ulong SteamId, string Name)? killer, (ulong SteamId, string Name)? victim)
    {
        if (victim is { } v && RowOf(v.SteamId, v.Name) is { } vr)
        {
            vr.Deaths++;
            Revision++;
        }
        if (killer is { } k && !(victim is { } vv && vv.SteamId == k.SteamId) && RowOf(k.SteamId, k.Name) is { } kr)
        {
            if (victim is null) kr.Kills++;
            else kr.PlayerKills++;
            Revision++;
        }
    }

    /// <summary>Empties the table; counting starts again at <paramref name="now"/> (unix seconds).</summary>
    public void Reset(long now)
    {
        _rows.Clear();
        Since = now;
        Full = false;
        Revision++;
    }

    /// <summary>The rows as the op answers: most damage dealt first, then by name.</summary>
    public JsonArray ToJson()
    {
        var list = new JsonArray();
        foreach (var r in _rows.Values.OrderByDescending(r => r.DealtCreatures + r.DealtPlayers).ThenBy(r => r.Name, StringComparer.OrdinalIgnoreCase).ThenBy(r => r.SteamId))
            list.Add(new JsonObject
            {
                ["steamId"] = r.SteamId.ToString(CultureInfo.InvariantCulture), ["name"] = r.Name,
                ["dealtCreatures"] = r.DealtCreatures, ["dealtPlayers"] = r.DealtPlayers, ["taken"] = r.Taken,
                ["kills"] = r.Kills, ["playerKills"] = r.PlayerKills, ["deaths"] = r.Deaths, ["since"] = Since,
            });
        return list;
    }

    /// <summary>The topic's push data: <c>{at (unix ms), since (unix s), rows: [...]}</c> (the op's rows).</summary>
    public JsonObject ToTopic(long atUnixMs) => new() { ["at"] = atUnixMs, ["since"] = Since, ["rows"] = ToJson() };

    // ---------------------------------------------------------------------------------------------- the file

    /// <summary>tally.json's text: <c>{format: 1, since, rows: [...]}</c> (the same rows as the op's answer).</summary>
    public string Serialize() => new JsonObject { ["format"] = 1, ["since"] = Since, ["rows"] = ToJson() }.ToJsonString(new JsonSerializerOptions { WriteIndented = false });

    /// <summary>Reads tally.json's text; a text that is not a tally (another format, a broken file) gives null and nothing
    /// is taken from it. Rows with a bad SteamID64 or a negative count are skipped.</summary>
    public static CombatTally? Parse(string text)
    {
        try
        {
            if (JsonNode.Parse(text) is not JsonObject doc || doc["format"]?.GetValue<int>() != 1) return null;
            var tally = new CombatTally(doc["since"] is JsonValue sv && sv.TryGetValue<long>(out var since) && since >= 0 ? since : 0);
            if (doc["rows"] is not JsonArray rows) return tally;
            foreach (var n in rows)
            {
                if (n is not JsonObject o || o["steamId"] is not JsonValue sid || !sid.TryGetValue<string>(out var s) || !ulong.TryParse(s, NumberStyles.None, CultureInfo.InvariantCulture, out var id) || id == 0) continue;
                if (tally._rows.Count >= MaxRows) break;
                var r = new Row(id) { Name = o["name"] is JsonValue nv && nv.TryGetValue<string>(out var name) ? (name.Length > 64 ? name[..64] : name) : "" };
                r.DealtCreatures = CountOf(o, "dealtCreatures");
                r.DealtPlayers = CountOf(o, "dealtPlayers");
                r.Taken = CountOf(o, "taken");
                r.Kills = CountOf(o, "kills");
                r.PlayerKills = CountOf(o, "playerKills");
                r.Deaths = CountOf(o, "deaths");
                tally._rows[id] = r;
            }
            return tally;
        }
        catch (Exception e) when (e is JsonException or InvalidOperationException or FormatException)
        {
            return null;
        }
    }

    private static long CountOf(JsonObject o, string key) => o[key] is JsonValue v && v.TryGetValue<long>(out var n) && n >= 0 ? n : 0;
}

internal static partial class Ops
{
    /// <summary>The tally's file in Kiln.Admin's data folder.</summary>
    internal const string TallyFile = "tally.json";

    /// <summary>How often the table is written, and how often a "tally" subscriber gets it (when it changed).</summary>
    internal static readonly TimeSpan TallyWriteEvery = TimeSpan.FromMinutes(5), TallyPushEvery = TimeSpan.FromSeconds(2);

    private static CombatTally? _tally;
    private static EventSubscription? _tallyDamaged, _tallyDied;
    private static long _tallyWrittenAt, _tallyPushedAt, _tallyWrittenRev, _tallyPushedRev = -1;
    private static Task? _tallyWriting;

    /// <summary>The live table (tests read it; null before <see cref="RegisterTallySafe"/>).</summary>
    internal static CombatTally? Tally => _tally;

    /// <summary>Unix seconds now (the tally's clock; a test sets it).</summary>
    internal static Func<long> TallyClock { get; set; } = () => DateTimeOffset.UtcNow.ToUnixTimeSeconds();

    /// <summary>Registers combat_tally and starts counting. Without kiln.combat the op still answers (an empty table) and says
    /// so: the page then shows why there is nothing.</summary>
    internal static void RegisterTallySafe(Bridge bridge, Logger log)
    {
        var path = Path.Combine(DataDirectory, TallyFile);
        _tally = LoadTally(path, log) ?? new CombatTally(TallyClock());
        _tallyWrittenAt = _tallyPushedAt = Environment.TickCount64;
        _tallyWrittenRev = _tally.Revision;   // what was read is what the file holds
        _tallyPushedRev = -1;
        // {reset?: true} -> the rows: most damage dealt first. A reset empties the table, starts counting at once and is logged.
        bridge.Register("combat_tally", req =>
        {
            if (req["reset"] is JsonValue rv && rv.TryGetValue<bool>(out var reset) && reset)
            {
                var before = _tally!.Count;
                _tally.Reset(TallyClock());
                log.Info($"kiln-admin: combat tally reset by {By(req)} ({before} player(s) cleared)");
                WriteTallyAsync(path, log);
            }
            return _tally!.ToJson();
        });
        if (!Combat.Available)
        {
            log.Info("kiln-admin: kiln.combat is not here: the combat tally stays empty");
            return;
        }
        _tallyDamaged ??= Events.On<EntityDamagedEvent>(e => OnTallyDamaged(e));
        _tallyDied ??= Events.On<EntityDeathEvent>(e => OnTallyDeath(e));
    }

    private static (ulong SteamId, string Name)? TallyPlayer(EntityId entity)
    {
        if (entity.IsNone || !Players.Available) return null;
        return Players.Find(entity) is { SteamId: not 0 } p ? (p.SteamId, p.Name) : null;
    }

    private static void OnTallyDamaged(EntityDamagedEvent e)
    {
        var tally = _tally;
        if (tally is null || e.Amount <= 0) return;
        var attacker = TallyPlayer(e.Attacker);
        var target = e.IsPlayer ? TallyPlayer(e.Target) : null;
        if (attacker is null && target is null) return;
        tally.Damaged(e.Amount, e.HealthBefore, attacker, target);
    }

    private static void OnTallyDeath(EntityDeathEvent e)
    {
        var tally = _tally;
        if (tally is null) return;
        var victim = e.IsPlayer ? TallyPlayer(e.Victim) : null;
        var killer = TallyPlayer(e.Killer);
        if (victim is null && killer is null) return;
        tally.Died(killer, victim);
    }

    /// <summary>Once a step: the 5-minute write (a pool thread) and the 2-second push to "tally" subscribers (only while the
    /// table changed and somebody listens). <paramref name="nowMs"/> is a monotonic clock (Environment.TickCount64).</summary>
    internal static void TallyStep(long nowMs, Logger log)
    {
        var tally = _tally;
        if (tally is null) return;
        if (nowMs - _tallyPushedAt >= (long)TallyPushEvery.TotalMilliseconds)
        {
            _tallyPushedAt = nowMs;
            if (Tcp is { } tcp && tcp.Wants("tally") && tally.Revision != _tallyPushedRev)
            {
                _tallyPushedRev = tally.Revision;
                tcp.PushTopic("tally", Bridge.Serialize(tally.ToTopic(DateTimeOffset.UtcNow.ToUnixTimeMilliseconds())));
            }
        }
        if (nowMs - _tallyWrittenAt >= (long)TallyWriteEvery.TotalMilliseconds)
        {
            _tallyWrittenAt = nowMs;
            if (tally.Revision != _tallyWrittenRev) WriteTallyAsync(Path.Combine(DataDirectory, TallyFile), log);
        }
    }

    /// <summary>Unload: stop counting and write what is there (a short wait: a disk that does not answer never holds the unload).</summary>
    internal static void TallyUnload(Logger log)
    {
        _tallyDamaged?.Dispose();
        _tallyDamaged = null;
        _tallyDied?.Dispose();
        _tallyDied = null;
        if (_tally is { } t && t.Revision != _tallyWrittenRev) WriteTallyAsync(Path.Combine(DataDirectory, TallyFile), log);
        try
        {
            _tallyWriting?.Wait(2000);
        }
        catch (Exception)
        {
        }
        _tally = null;
    }

    private static void WriteTallyAsync(string path, Logger log)
    {
        var tally = _tally;
        if (tally is null) return;
        var text = tally.Serialize();  // on the tick thread (the table is theirs); the disk work is not
        _tallyWrittenRev = tally.Revision;
        var previous = _tallyWriting;
        _tallyWriting = Task.Run(() =>
        {
            try
            {
                previous?.Wait(5000);
            }
            catch (Exception)
            {
            }
            WriteTallyFile(path, text, log);
        });
    }

    /// <summary>Atomic: a temporary file beside it, then renamed over it.</summary>
    internal static void WriteTallyFile(string path, string text, Logger log)
    {
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            var tmp = path + ".tmp";
            File.WriteAllText(tmp, text, new UTF8Encoding(false));
            File.Move(tmp, path, overwrite: true);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            log.Warn($"kiln-admin: could not write {path}: {e.Message} (the tally is kept in memory)");
        }
    }

    private static CombatTally? LoadTally(string path, Logger log)
    {
        try
        {
            if (!File.Exists(path) || new FileInfo(path).Length > 4 << 20) return null;
            var t = CombatTally.Parse(File.ReadAllText(path));
            if (t is null) log.Warn($"kiln-admin: {path} is not a combat tally (format 1): starting a new one");
            return t;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            log.Warn($"kiln-admin: could not read {path}: {e.Message} (starting a new tally)");
            return null;
        }
    }
}
