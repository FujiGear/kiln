// SPDX-License-Identifier: MIT
using System.Text.Json.Nodes;

namespace Kiln.Admin;

/// <summary>Kiln.Combat's shelter as calm zones use it: while a player is sheltered, no hit from a creature that is not on
/// the players' side lands on them, and enemies neither pick them as a target nor keep them (the shared contract of lane
/// dev32/sheltered: <c>IDisposable Combat.Shelter(EntityId)</c>, per caller and refcounted, ended at the caller's unload,
/// capability row <c>combat.shelter</c>). Tests use a fake.</summary>
internal interface IShelter
{
    /// <summary>The <c>combat.shelter</c> row is available.</summary>
    bool Available { get; }
    /// <summary>Why not, for zones_list's <c>calmReason</c>; null when <see cref="Available"/>.</summary>
    string? Reason { get; }
    /// <summary>Shelters the player until the handle is disposed.</summary>
    IDisposable Shelter(EntityId player);
    /// <summary>The player is sheltered now (any hold): false once kiln.combat.shelter ended the holds on its own (the
    /// entity gone at a scan, the server world closing), whatever handles a caller still has.</summary>
    bool IsSheltered(EntityId player);
}

/// <summary>Kiln.Combat's health reads and heals as heal zones use them (tests use a fake).</summary>
internal interface IZoneHeal
{
    bool Available { get; }
    bool TryGetHealth(EntityId entity, out Health health);
    int Heal(EntityId entity, int amount);
}

/// <summary>Safe-zone effects (Kilnwarden kw-zones K1, AlphaNovaLight): heal zones and calm zones. Heal is Kiln.Admin's own
/// loop like the heal aura (Ops.Powers.cs): every <see cref="HealEverySteps"/> steps each living player below their
/// maximum inside a heal zone regains that zone's percent of it (the highest rate where zones overlap, never the sum),
/// through Combat.Heal, never reviving anyone. Calm shelters each player inside a calm zone (<see cref="IShelter"/>) and
/// lets them go when they step out, leave, or the zone goes; a held player the native side no longer shelters (it ends
/// holds on its own: the entity gone, the server world closing) is sheltered again at the next pass. It runs in the PvP
/// pass every 10 steps, which works out each player's zones (Ops.Pvp.cs PvpStep), and uses the same inside test.</summary>
internal sealed class ZoneEffects(IShelter shelter, IZoneHeal heal, Func<WorldPosition, bool> calmAt, Func<WorldPosition, double?> healAt)
{
    /// <summary>2 s at the server's 24.5 steps a second, as the heal aura.</summary>
    public const int HealEverySteps = Ops.AuraEverySteps;

    private readonly Dictionary<EntityId, (ulong Steam, IDisposable Hold)> _held = [];

    /// <summary>The last shelter call that failed, or null.</summary>
    public string? LastError { get; private set; }
    public bool CalmAvailable => shelter.Available;
    /// <summary>Why calm zones do nothing now (null when they work).</summary>
    public string? CalmReason => shelter.Available ? LastError : shelter.Reason ?? "combat.shelter is not available";
    public int Sheltered => _held.Count;
    public bool IsSheltered(EntityId player) => _held.ContainsKey(player);

    /// <summary>The calm pass: shelters the players inside a calm zone, lets go of everyone else, and shelters again a
    /// held player inside whom Kiln no longer shelters. With no calm zone, or no shelter here, nobody is held.</summary>
    public void CalmStep(IReadOnlyList<PvpPlayer> players, bool anyCalm)
    {
        if (!anyCalm || !shelter.Available)
        {
            ReleaseAll();
            if (!anyCalm) LastError = null;  // a failed call of an earlier calm zone says nothing about the next one
            return;
        }
        var seen = new HashSet<EntityId>();
        foreach (var p in players)
        {
            if (!p.Entity.IsPlayer || p.SteamId == 0) continue;
            seen.Add(p.Entity);
            if (_held.TryGetValue(p.Entity, out var h) && h.Steam != p.SteamId) Release(p.Entity);  // the entity id is someone else's now
            var inside = p.Position is { } pos && calmAt(pos);
            // kiln.combat.shelter ended the hold on its own (the entity gone at a scan, the server world closing and a new
            // one running with the player at the same id): the handle is dead, so it goes and the player is held again
            if (inside && _held.ContainsKey(p.Entity) && !shelter.IsSheltered(p.Entity)) Release(p.Entity);
            if (inside == _held.ContainsKey(p.Entity)) continue;
            if (!inside)
            {
                Release(p.Entity);
                continue;
            }
            try
            {
                _held[p.Entity] = (p.SteamId, shelter.Shelter(p.Entity));
                LastError = null;
            }
            catch (Exception e) when (e is KilnUnavailableException or ArgumentException or InvalidOperationException or NotSupportedException)
            {
                LastError = e.Message;
            }
        }
        foreach (var gone in _held.Keys.Where(e => !seen.Contains(e)).ToList()) Release(gone);
    }

    /// <summary>The heal pass (every <see cref="HealEverySteps"/>). Returns how many players it healed.</summary>
    public int HealStep(IReadOnlyList<PvpPlayer> players)
    {
        if (!heal.Available) return 0;
        var healed = 0;
        foreach (var p in players)
        {
            if (!p.Entity.IsPlayer || p.Position is not { } pos || healAt(pos) is not { } rate) continue;
            if (!heal.TryGetHealth(p.Entity, out var h) || h.Dead || h.Current <= 0 || h.Max <= 0 || h.Current >= h.Max) continue;
            try
            {
                if (heal.Heal(p.Entity, Math.Max(1, (int)Math.Ceiling(h.Max * rate / 100))) > 0) healed++;
            }
            catch (Exception e) when (e is KilnUnavailableException or ArgumentException or InvalidOperationException)
            {
                // the entity went between the read and the heal: the next pass sees who is there
            }
        }
        return healed;
    }

    /// <summary>A player left: their shelter ends now, not at the next pass (entity ids are reused).</summary>
    public void Forget(EntityId player) => Release(player);

    public void ReleaseAll()
    {
        foreach (var e in _held.Keys.ToList()) Release(e);
    }

    private void Release(EntityId player)
    {
        if (!_held.Remove(player, out var h)) return;
        try
        {
            h.Hold.Dispose();
        }
        catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException)
        {
            LastError = e.Message;
        }
    }
}

internal static partial class Ops
{
    internal static ZoneEffects? Effects { get; private set; }

    /// <summary>The effects a zone may have (gameplay_status.zoneEffects): the Kilnwarden host shows the heal and calm
    /// switches only when this Kiln.Admin lists them.</summary>
    internal static readonly string[] ZoneEffectNames = ["heal", "calm"];

    /// <summary>Heal zones heal 1 to 25 percent of the maximum health every 2 s.</summary>
    internal const double ZoneHealMin = 1, ZoneHealMax = 25;

    private sealed class GameZoneHeal : IZoneHeal
    {
        public bool Available => Combat.Available;
        public bool TryGetHealth(EntityId entity, out Health health) => Combat.TryGetHealth(entity, out health);
        public int Heal(EntityId entity, int amount) => Combat.Heal(entity, amount);
    }

    /// <summary>Makes the zone effects (RegisterGameplay); one made by an earlier load lets go of everyone first.</summary>
    internal static ZoneEffects StartZoneEffects(IShelter? shelter = null, IZoneHeal? heal = null)
    {
        Effects?.ReleaseAll();
        var fx = Effects = new ZoneEffects(shelter ?? new GameShelter(), heal ?? new GameZoneHeal(), CalmAt, HealAt);
        if (Players.Available)
        {
            Players.Left -= ZoneEffectsLeft;
            Players.Left += ZoneEffectsLeft;
        }
        return fx;
    }

    private static void ZoneEffectsLeft(Player player) => Effects?.Forget(player.Entity);

    /// <summary>Kiln.Admin unloads: nobody stays sheltered (Kiln also ends a caller's shelters at its unload).</summary>
    internal static void ZoneEffectsUnload()
    {
        Effects?.ReleaseAll();
        Effects = null;
        if (Players.Available) Players.Left -= ZoneEffectsLeft;
    }

    /// <summary>The calm pass, from the PvP pass (<see cref="PvpStep"/>) with the players it read, if it read them.</summary>
    internal static void CalmStep(IReadOnlyList<PvpPlayer>? players)
    {
        if (Effects is not { } fx) return;
        var any = AnyCalmZone();
        if (!any && fx.Sheltered == 0 && fx.LastError is null) return;
        fx.CalmStep(any ? players ?? GamePvpPlayers() : [], any);
    }

    /// <summary>The heal pass, every <see cref="ZoneEffects.HealEverySteps"/> steps while a heal zone exists.</summary>
    internal static void ZoneHealStep(ulong step)
    {
        if (Effects is not { } fx || step % ZoneEffects.HealEverySteps != 0 || !AdminZones.Values.Any(z => z.Saved.Heal is not null)) return;
        fx.HealStep(GamePvpPlayers());
    }

    private static bool AnyCalmZone() => AdminZones.Values.Any(z => z.Saved.Calm);

    /// <summary>Whether a position lies in a calm zone (the PvP zones' inside test).</summary>
    internal static bool CalmAt(WorldPosition p) => AdminZones.Values.Any(z => z.Saved.Calm && Inside(z.Saved, p));

    /// <summary>The heal rate (percent every 2 s) at a position: the highest of the heal zones it lies in, or null.</summary>
    internal static double? HealAt(WorldPosition p)
    {
        double? best = null;
        foreach (var (saved, _) in AdminZones.Values)
            if (saved.Heal is { } r && (best is null || r > best) && Inside(saved, p)) best = r;
        return best;
    }

    /// <summary>A calm zone's state for zones_list: whether calm works here, and why not.</summary>
    private static (bool Active, string? Reason) CalmState(bool calm)
    {
        if (!calm) return (false, null);
        if (Effects is not { } fx) return (false, "Kiln.Admin's zone effects are not running");
        return fx.CalmAvailable && fx.LastError is null ? (true, null) : (false, fx.CalmReason);
    }

    /// <summary>zones_add's <c>heal</c>: a number 1-25, null (none); left out on a zone that is there: what it had.</summary>
    private static double? ZoneHealArg(JsonObject req, double? had, bool exists) =>
        !req.ContainsKey("heal") && exists ? had : req["heal"] switch
        {
            null => null,
            JsonValue v when v.TryGetValue<double>(out var d) && double.IsFinite(d) && d >= ZoneHealMin && d <= ZoneHealMax => d,
            _ => throw new AdminError($"heal must be a number from {ZoneHealMin} to {ZoneHealMax} (percent of the maximum health every 2 s), or null"),
        };

    /// <summary>zones_add's <c>calm</c>: true or false (null: false); left out on a zone that is there: what it had.</summary>
    private static bool ZoneCalmArg(JsonObject req, bool had, bool exists) =>
        !req.ContainsKey("calm") && exists ? had : req["calm"] switch
        {
            null => false,
            JsonValue v when v.TryGetValue<bool>(out var b) => b,
            _ => throw new AdminError("calm must be true or false"),
        };

    /// <summary>raids_set's warning when the raid's zone is a calm zone (a warning, not a refusal).</summary>
    internal static string? CalmRaidWarning(string? zone) =>
        zone is not null && AdminZones.TryGetValue(zone, out var z) && z.Saved.Calm
            ? $"zone '{z.Saved.Name}' is a calm zone: the raid's creatures leave the players inside it alone" : null;
}
