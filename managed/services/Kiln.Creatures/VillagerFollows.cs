// SPDX-License-Identifier: MIT
// Villager.Follow and Villager.Stay: the bookkeeping, over the game side (IVillagerGame), so the rules are tested over a
// fake world (managed/tests/Kiln.Creatures.Tests). Pumped once a second per villager from the creature pump.

namespace Kiln;

/// <summary>What Follow and Stay need from the game. <see cref="GameVillagers"/> is the real one.</summary>
internal interface IVillagerGame
{
    /// <summary>Milliseconds of a monotonic clock.</summary>
    long NowMs { get; }

    /// <summary>The server world in this process (Lifecycle.ServerSession): entity ids mean nothing in another one.</summary>
    long Session { get; }

    bool TryGetPosition(EntityId entity, out WorldPosition position);

    /// <summary>The game's NpcCommandEvent GoToPosition.</summary>
    void GoTo(Villager villager, WorldPosition at);

    /// <summary>The game's NpcCommandEvent Reset: teleports it and makes the point its home.</summary>
    void Reset(Villager villager, WorldPosition at);
}

/// <summary>The follows and stays Kiln runs, one per villager.</summary>
internal sealed class VillagerFollows
{
    internal const long PumpMs = 1000;

    internal sealed class Entry
    {
        public required Villager V;
        public EntityId Target;
        public double Distance, CatchUp;
        public long NextMs, Session;
        public object? Owner;
    }

    private readonly Dictionary<EntityId, Entry> _all = [];
    private readonly IVillagerGame _game;

    internal VillagerFollows(IVillagerGame game) => _game = game;

    internal int Count => _all.Count;

    internal bool IsFollowing(EntityId entity) => _all.ContainsKey(entity);

    internal void Follow(Villager v, EntityId target, double distance, double catchUp, object? owner) =>
        _all[v.Entity] = new Entry
        {
            V = v, Target = target, Distance = Math.Max(1, distance), CatchUp = catchUp, Owner = owner, Session = _game.Session,
        };

    /// <summary>Stays where it stands.</summary>
    internal void Stay(Villager v)
    {
        Stop(v.Entity);
        if (_game.TryGetPosition(v.Entity, out var p)) _game.Reset(v, p);
    }

    internal void Stop(EntityId entity) => _all.Remove(entity);

    /// <summary>The owner (a mod) unloads: its follows end.</summary>
    internal void Retire(object owner)
    {
        foreach (var f in _all.Values.Where(f => ReferenceEquals(f.Owner, owner)).ToList()) Stop(f.V.Entity);
    }

    internal void Pump()
    {
        if (_all.Count == 0) return;
        var now = _game.NowMs;
        foreach (var f in _all.Values.ToList())
        {
            if (now < f.NextMs) continue;
            f.NextMs = now + PumpMs;
            if (!_game.TryGetPosition(f.V.Entity, out var me) || !_game.TryGetPosition(f.Target, out var to))
            {
                Stop(f.V.Entity);
                continue;
            }
            var d = me.DistanceTo(to);
            if (f.CatchUp > 0 && d > f.CatchUp) _game.Reset(f.V, to);
            else if (d > f.Distance + 2) _game.GoTo(f.V, to);
        }
    }
}

/// <summary>The real game: kiln.world reads, kiln.creatures' NpcCommandEvent.</summary>
internal sealed class GameVillagers : IVillagerGame
{
    private static readonly System.Diagnostics.Stopwatch Clock = System.Diagnostics.Stopwatch.StartNew();

    public long NowMs => Clock.ElapsedMilliseconds;
    public long Session => Lifecycle.ServerSession;
    public bool TryGetPosition(EntityId entity, out WorldPosition position) => World.TryGetPosition(entity, out position);
    public void GoTo(Villager villager, WorldPosition at) => Villagers.Send(1, villager.NpcId, at, 0);
    public void Reset(Villager villager, WorldPosition at) => Villagers.Send(0, villager.NpcId, at, 0);
}
