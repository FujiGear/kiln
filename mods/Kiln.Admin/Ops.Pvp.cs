// SPDX-License-Identifier: MIT
using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace Kiln.Admin;

/// <summary>Off (the default): nobody's hit reaches another player, as in the game. Everywhere: players of different
/// teams (and players with no team) can hit each other anywhere but in a safe zone. Arenas: only inside an arena zone
/// (and never in a safe zone).</summary>
internal enum PvpMode { Off, Everywhere, Arenas }

/// <summary>The Teams &amp; PvP page's settings (<c>kiln/data/kiln-admin/pvp.json</c>).</summary>
internal sealed record PvpSettings(PvpMode Mode, bool PlayersMayCreateTeams)
{
    public static readonly PvpSettings Default = new(PvpMode.Off, false);

    public JsonObject ToJson() => new()
    {
        ["mode"] = Mode switch { PvpMode.Everywhere => "everywhere", PvpMode.Arenas => "arenas", _ => "off" },
        ["playersMayCreateTeams"] = PlayersMayCreateTeams,
    };

    /// <summary><c>pvp_set</c>: <c>{mode?, playersMayCreateTeams?}</c> over these settings.</summary>
    public PvpSettings With(JsonObject req) => new(
        req["mode"] switch
        {
            null => Mode,
            JsonValue v when v.TryGetValue<string>(out var s) && s == "off" => PvpMode.Off,
            JsonValue v when v.TryGetValue<string>(out var s) && s == "everywhere" => PvpMode.Everywhere,
            JsonValue v when v.TryGetValue<string>(out var s) && s == "arenas" => PvpMode.Arenas,
            _ => throw new AdminError("mode: off, everywhere or arenas"),
        },
        CreatureDataFile.Bool(req, "playersMayCreateTeams", PlayersMayCreateTeams));

    public static PvpSettings Load(string file, Logger log)
    {
        if (!File.Exists(file)) return Default;
        try
        {
            if (JsonNode.Parse(File.ReadAllText(file)) is JsonObject root && root["format"]?.GetValue<int>() == CreatureDataFile.Format &&
                root["pvp"] is JsonObject o)
                return Default.With(o);
            log.Warn($"{file}: not a format {CreatureDataFile.Format} file; PvP stays off");
        }
        catch (Exception e) when (e is JsonException or IOException or AdminError or InvalidOperationException or FormatException)
        {
            log.Warn($"{file}: {e.Message}; PvP stays off");
        }
        return Default;
    }

    public void Save(string file)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        var tmp = file + ".tmp";
        File.WriteAllText(tmp, new JsonObject { ["format"] = CreatureDataFile.Format, ["pvp"] = ToJson() }.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
        File.Move(tmp, file, overwrite: true);
    }
}

/// <summary>Kiln.PlayerHostility as the PvP rules use it (tests use a fake).</summary>
internal interface IHostility
{
    bool Available { get; }
    string? Reason { get; }
    void SetGroup(EntityId player, int group);
    void SetHostile(int a, int b, bool hostile);
    void Clear();
}

/// <summary>A player in the world, as the PvP rules see them.</summary>
internal readonly record struct PvpPlayer(EntityId Entity, ulong SteamId, string Name, WorldPosition? Position);

/// <summary>Where a player stands for PvP: in a safe zone, in an arena zone, elsewhere.</summary>
internal enum PvpWhere { Open, Safe, Arena }

/// <summary>Kiln.Admin's PvP policy over Kiln.PlayerHostility (spec 1.4): each team is a hostility group, a player with no
/// team gets a group of their own, and a player in a safe zone (or outside every arena zone in arena mode) gets none.
/// Every pair of groups in use is hostile while PvP is on; a team with friendly fire is hostile to itself. Run every 10
/// steps from positions (<see cref="Step"/>); only the differences reach Kiln.</summary>
internal sealed class PvpEngine(IHostility hostility, TeamStore teams, Func<WorldPosition, (bool Safe, bool Arena)> zonesAt)
{
    /// <summary>A player with no team: this plus their entity id (players are 1..1023, so 1001..2023).</summary>
    public const int SoloBase = 1000;
    public const int TeamGroupsMax = 64;
    public const int EverySteps = 10;

    private readonly Dictionary<EntityId, (ulong Steam, int Group, PvpWhere Where)> _applied = [];
    private readonly HashSet<(int, int)> _pairs = [];
    private readonly Dictionary<string, int> _teamGroups = new(StringComparer.OrdinalIgnoreCase);
    private bool _warned;

    public PvpSettings Settings { get; set; } = PvpSettings.Default;
    public string? LastError { get; private set; }
    public IReadOnlyCollection<(int, int)> Pairs => _pairs;

    /// <summary>The group a player has now (0 = none).</summary>
    public int GroupOf(EntityId player) => _applied.TryGetValue(player, out var a) ? a.Group : 0;
    public PvpWhere WhereOf(EntityId player) => _applied.TryGetValue(player, out var a) ? a.Where : PvpWhere.Open;

    /// <summary>A player left: Kiln has already dropped their group (entity ids are reused).</summary>
    public void Forget(EntityId player) => _applied.Remove(player);

    /// <summary>The team's group (1..64), the same while the team lives.</summary>
    public int TeamGroup(string teamId)
    {
        if (_teamGroups.TryGetValue(teamId, out var g)) return g;
        for (g = 1; g <= TeamGroupsMax; g++)
            if (!_teamGroups.ContainsValue(g))
            {
                _teamGroups[teamId] = g;
                return g;
            }
        throw new InvalidOperationException("no free team group");
    }

    public void Step(IReadOnlyList<PvpPlayer> players)
    {
        if (Settings.Mode == PvpMode.Off)
        {
            if (_applied.Count > 0 || _pairs.Count > 0)
            {
                Try(hostility.Clear);
                _applied.Clear();
                _pairs.Clear();
            }
            return;
        }
        if (!hostility.Available)
        {
            if (!_warned) LastError = "PvP is on, but Kiln.PlayerHostility is not available here: " + (hostility.Reason ?? "combat.pvp is off");
            _warned = true;
            return;
        }
        foreach (var id in _teamGroups.Keys.Where(k => teams.Get(k) is null).ToList()) _teamGroups.Remove(id);
        var seen = new HashSet<EntityId>();
        var used = new HashSet<int>();
        foreach (var p in players)
        {
            if (!p.Entity.IsPlayer || p.SteamId == 0) continue;
            seen.Add(p.Entity);
            var where = PvpWhere.Open;
            if (p.Position is { } pos)
            {
                var (safe, arena) = zonesAt(pos);
                where = safe ? PvpWhere.Safe : arena ? PvpWhere.Arena : PvpWhere.Open;
            }
            var group = p.Position is null || where == PvpWhere.Safe || (Settings.Mode == PvpMode.Arenas && where != PvpWhere.Arena) ? 0
                : teams.TeamOf(p.SteamId) is { } t ? TeamGroup(t.Id) : SoloBase + (int)p.Entity.Value;
            if (!_applied.TryGetValue(p.Entity, out var old) || old.Steam != p.SteamId || old.Group != group)
                if (!Try(() => hostility.SetGroup(p.Entity, group))) continue;
            _applied[p.Entity] = (p.SteamId, group, where);
            if (group != 0) used.Add(group);
        }
        foreach (var gone in _applied.Keys.Where(e => !seen.Contains(e)).ToList())
        {
            Try(() => hostility.SetGroup(gone, 0));
            _applied.Remove(gone);
        }
        var want = new HashSet<(int, int)>();
        var list = used.Order().ToArray();
        for (var i = 0; i < list.Length; i++)
            for (var j = i + 1; j < list.Length; j++) want.Add((list[i], list[j]));
        foreach (var t in teams.All)
            if (t.FriendlyFire && _teamGroups.TryGetValue(t.Id, out var g) && used.Contains(g)) want.Add((g, g));
        foreach (var p in _pairs.Where(p => !want.Contains(p)).ToList())
            if (Try(() => hostility.SetHostile(p.Item1, p.Item2, false))) _pairs.Remove(p);
        foreach (var p in want.Where(p => !_pairs.Contains(p)).ToList())
            if (Try(() => hostility.SetHostile(p.Item1, p.Item2, true))) _pairs.Add(p);
    }

    private bool Try(Action a)
    {
        try
        {
            a();
            LastError = null;
            return true;
        }
        catch (Exception e) when (e is KilnUnavailableException or ArgumentException or InvalidOperationException)
        {
            LastError = e.Message;
            return false;
        }
    }

    public JsonArray PlayersJson(IReadOnlyList<PvpPlayer> players) => [.. players.Where(p => _applied.ContainsKey(p.Entity)).Select(p => (JsonNode)new JsonObject
    {
        ["entity"] = p.Entity.Value, ["steamId"] = p.SteamId.ToString(CultureInfo.InvariantCulture), ["name"] = p.Name,
        ["team"] = teams.TeamOf(p.SteamId)?.Id, ["group"] = GroupOf(p.Entity),
        ["where"] = WhereOf(p.Entity) switch { PvpWhere.Safe => "safe", PvpWhere.Arena => "arena", _ => "open" },
    })];
}

internal static partial class Ops
{
    internal static PvpEngine? Pvp { get; private set; }

    /// <summary>Set when zones or teams change: the PvP groups are worked out again at the next step.</summary>
    internal static bool PvpDirty { get; set; }

    private sealed class GameHostility : IHostility
    {
        public bool Available => PlayerHostility.Available;
        public string? Reason => PlayerHostility.Status.Reason;
        public void SetGroup(EntityId player, int group) => PlayerHostility.SetGroup(player, group);
        public void SetHostile(int a, int b, bool hostile) => PlayerHostility.SetHostile(a, b, hostile);
        public void Clear() => PlayerHostility.Clear();
    }

    internal static PvpEngine RegisterPvp(Bridge bridge, Logger log, TeamStore teams, IHostility? hostility = null,
        Func<IReadOnlyList<PvpPlayer>>? players = null)
    {
        var file = Path.Combine(DataDirectory, "pvp.json");
        hostility ??= new GameHostility();
        players ??= GamePvpPlayers;
        var engine = new PvpEngine(hostility, teams, PvpZonesAt) { Settings = PvpSettings.Load(file, log) };
        Pvp = engine;
        teams.Changed += () => PvpDirty = true;
        JsonObject State()
        {
            var o = engine.Settings.ToJson();
            o["available"] = hostility.Available;
            o["reason"] = engine.LastError ?? (hostility.Available ? null : hostility.Reason);
            o["hostilePairs"] = engine.Pairs.Count;
            o["players"] = engine.PlayersJson(players());
            try
            {
                if (hostility is GameHostility) o["status"] = HostilityJson(PlayerHostility.Status);
            }
            catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException) { }
            return o;
        }
        bridge.Register("pvp_get", _ => State());
        // {mode?: off | everywhere | arenas, playersMayCreateTeams?}
        bridge.Register("pvp_set", req =>
        {
            var next = engine.Settings.With(req);
            if (next.Mode != PvpMode.Off && !hostility.Available)
                throw new AdminError("PvP needs Kiln.PlayerHostility, which is not available on this server: " + (hostility.Reason ?? "combat.pvp is off"));
            next.Save(file);
            engine.Settings = next;
            PvpDirty = true;
            log.Info($"kiln-admin: PvP {next.ToJson()["mode"]}, players {(next.PlayersMayCreateTeams ? "may" : "may not")} make teams");
            engine.Step(players());
            return State();
        });
        log.Info($"PvP: {engine.Settings.ToJson()["mode"]} ({(hostility.Available ? "Kiln.PlayerHostility ready" : "Kiln.PlayerHostility not available: " + hostility.Reason)})");
        return engine;
    }

    private static JsonObject HostilityJson(PlayerHostilityStatus s) => new()
    {
        ["natives"] = s.Natives, ["masks"] = s.Masks, ["areaQueries"] = s.AreaQueries, ["hostilePairs"] = s.HostilePairs,
        ["hitsMade"] = s.HitsMade, ["reason"] = s.Reason,
    };

    private static IReadOnlyList<PvpPlayer> GamePvpPlayers()
    {
        if (!Players.Available) return [];
        WorldPosition? Pos(Player p)
        {
            if (p.Position is { } pos) return pos;
            try { return Players.PositionOf(p.Entity); }
            catch (NotSupportedException) { return null; }
        }
        return [.. Players.All.Where(p => p.InGame).Select(p => new PvpPlayer(p.Entity, PlayerKey(p), p.Name, Pos(p)))];
    }

    /// <summary>The PvP groups, every <see cref="PvpEngine.EverySteps"/> steps or at once after a change; then the calm
    /// zones' shelters from the same players (Ops.ZoneEffects.cs), whether PvP is on or not.</summary>
    internal static void PvpStep(ulong step)
    {
        if (!PvpDirty && step % PvpEngine.EverySteps != 0) return;
        PvpDirty = false;
        IReadOnlyList<PvpPlayer>? players = null;
        if (Pvp is { } engine) engine.Step(players = GamePvpPlayers());
        CalmStep(players);
    }
}
