// SPDX-License-Identifier: MIT
// Source-owned buff grants (since 0.2.0-dev.31.35, mod API 0.2.32; Living Legends #31, Marshall): a mod's share of a buff
// on an entity, which it ends without ending anyone else's.
//
// What the game allows (docs/re/abilities.md "Buffs"; applyBuffCore S 0x15e130, 26430253): an entity has at most one buff
// entity per buff id (its BuffContainer slot), with one end time. Applying an id it has renews or replaces that one entity
// (the type's applyType), and removeBuff takes it off whoever applied it. So two sources of one id share one buff, and the
// game keeps no record of who gave it. Kiln cannot split the buff; it counts the shares it knows of:
//  - every grant of every mod on (target, id) is a share with its own end;
//  - a buff that was already on when the first live grant came, or whose end moved past every end Kiln gave it (the game,
//    or a mod with plain ApplyBuff/RenewBuff, renewed it), is a foreign share with the end Kiln saw (permanent when the game
//    gives no time left);
//  - the game's buff gets the latest end of the live shares; when the last share ends, Kiln takes the buff off.
// So ending a grant takes the buff off only when no other grant and no foreign share is left; it shortens the buff to the
// latest remaining share otherwise. Limits: a plain RemoveBuff of the id (any mod's, or the game's own cleanse) still takes
// the one buff off for everyone, and Kiln's grants on it then end; a foreign source that applies the id while Kiln's end is
// the later one is not seen (the game keeps the later end, so nothing is lost while a grant lasts, but its end is Kiln's
// after that). Grants live on the tick thread, are never saved, and end with their mod (unload), their target (gone from the
// world: a player who leaves, a creature that despawns) and the world (stop, a new session).
namespace Kiln;

/// <summary>What source-owned buff grants need of the game. <see cref="GameBuffGrants"/> is the real one.</summary>
internal interface IBuffGrantGame
{
    /// <summary>Milliseconds of game time (the game's 60 Hz tick clock: it stands still while a solo world is paused, as
    /// the game's buff times do).</summary>
    long NowMs { get; }
    long Session { get; }
    bool InWorld(EntityId entity);
    /// <summary>Whether the entity has the buff, and its time left when the game gives one.</summary>
    (bool Has, TimeSpan? Remaining) Buff(EntityId target, uint buffId);
    /// <summary>The game's buff gets <paramref name="duration"/> from now (RenewBuff: applied when it is not on).</summary>
    Task<EntityId> Renew(EntityId target, uint buffId, TimeSpan duration, EntityId source);
    /// <summary>The game's removeBuff (RemoveBuff).</summary>
    Task<BuffRemoveResult> Remove(EntityId target, uint buffId);
    /// <summary>Calls <paramref name="retired"/> once when <paramref name="mod"/> unloads.</summary>
    void WhenRetired(ModContext mod, Action retired);
    void Warn(string text);
    /// <summary>Throws <see cref="InvalidOperationException"/> off the tick thread (Game.AssertTickThread).</summary>
    void AssertTickThread();
    /// <summary>Whether the game's buff table (kiln.gamedata's buffs: the game's buff types and the buff clones registered
    /// in this world) has <paramref name="buffId"/>; null when the table cannot say (kiln.gamedata not loaded or not ready).
    /// Since 0.2.0-dev.32.3.</summary>
    bool? KnownBuff(uint buffId);
}

/// <summary>One mod's share of a buff on an entity (<see cref="Abilities.GrantBuff"/>): ending it ends only this share. The
/// game keeps one buff per id on an entity; Kiln gives it the latest end of the shares it knows of and takes it off when the
/// last one ends (<see cref="Remove"/>). A grant ends on <see cref="Remove"/>, when its time runs out, when its mod unloads,
/// when its target leaves the world (a player disconnects, a creature despawns), when the world stops, and when a plain
/// <see cref="Abilities.RemoveBuff(EntityId, uint)"/> or the game takes the buff off; <see cref="Ended"/> completes then,
/// with why (since 0.2.0-dev.32.3). Never saved. Since 0.2.0-dev.31.35 (mod API 0.2.32).</summary>
[ServerOnly]
public sealed class BuffGrant
{
    private readonly BuffGrants _ledger;
    internal long EndMs;
    internal bool Over;  // ended: End set it, and Ended says why
    // its continuations never run inside the ledger's code (a sweep, a Remove, the world's stop): they go to the awaiting
    // context (a mod's scheduler on the tick thread), else to the thread pool
    private readonly TaskCompletionSource<BuffGrantEnd> _ended = new(TaskCreationOptions.RunContinuationsAsynchronously);
    internal readonly long Session;
    internal readonly EntityId Source;
    internal readonly ModContext? Mod;

    internal BuffGrant(BuffGrants ledger, EntityId target, uint buffId, EntityId source, ModContext? mod, long endMs, long session)
    {
        _ledger = ledger;
        Target = target;
        BuffId = buffId;
        Source = source;
        Mod = mod;
        Owner = mod?.Info;
        EndMs = endMs;
        Session = session;
    }

    /// <summary>The entity that has the buff.</summary>
    public EntityId Target { get; }

    /// <summary>The game's buff id (<c>GameBuffs.Ids.X</c>, <see cref="EntityBuff.Id"/>).</summary>
    public uint BuffId { get; }

    /// <summary>The mod whose grant it is (null: Kiln's own or a test's).</summary>
    public ModInfo? Owner { get; }

    /// <summary>The grant still holds: not removed, its time not out, its mod, its target and its world still there.</summary>
    [TickThreadOnly]
    public bool Active => _ledger.IsActive(this);

    /// <summary>This grant's own time left (<see cref="TimeSpan.Zero"/> once it has ended). The buff itself can last longer,
    /// for another share (<see cref="Abilities.BuffsOf"/> says what the entity has).</summary>
    [TickThreadOnly]
    public TimeSpan Remaining => _ledger.RemainingOf(this);

    /// <summary>This grant gets <paramref name="duration"/> from now, with no gap (as <see cref="Abilities.RenewBuff"/>): the
    /// buff's end becomes the latest end of the shares. A grant that has ended is not renewed (the task faults with an
    /// <see cref="InvalidOperationException"/>: grant again). The task gives the short-lived impact entity when Kiln had to
    /// write the buff, <see cref="EntityId.None"/> when a later share already covers it. Off the tick thread the task faults
    /// with an <see cref="InvalidOperationException"/> and nothing changes.</summary>
    [TickThreadOnly]
    public Task<EntityId> Renew(TimeSpan duration)
    {
        try { _ledger.AssertTickThread(); }
        catch (InvalidOperationException e) { return Task.FromException<EntityId>(e); }
        return _ledger.Renew(this, duration);
    }

    /// <summary>Ends this grant. The buff goes only when no other share is left (another grant of any mod, or the buff the
    /// game or a plain ApplyBuff gave); otherwise its end becomes the latest one left. Ok when nothing of this grant is left
    /// on the target (also for a grant that had ended already); not Ok only when the game's removal did not run (the
    /// reason says why). Removing twice is harmless. Off the tick thread the task faults with an
    /// <see cref="InvalidOperationException"/> and nothing changes.</summary>
    [TickThreadOnly]
    public Task<BuffRemoveResult> Remove()
    {
        try { _ledger.AssertTickThread(); }
        catch (InvalidOperationException e) { return Task.FromException<BuffRemoveResult>(e); }
        return _ledger.Remove(this);
    }

    /// <summary>Completes once, when the grant ends, with why (Living Legends, PR #47 review): a mod awaits it instead of
    /// reading <see cref="Active"/> each tick. Kiln completes it where it sees the end: at once for <see cref="Remove"/> and
    /// for its mod's unload (<see cref="BuffGrantEnd.Removed"/>, <see cref="BuffGrantEnd.OwnerUnloaded"/>); at its next look,
    /// about once a second, for a grant whose time ran out, whose target left the world or whose buff someone else took off
    /// (<see cref="BuffGrantEnd.Expired"/>, <see cref="BuffGrantEnd.TargetGone"/>, <see cref="BuffGrantEnd.TakenOff"/>; a
    /// grant's own <see cref="Renew"/> or <see cref="Remove"/>, or another grant of the same buff, can see it sooner); at the
    /// world's stop or the first look in the next world (<see cref="BuffGrantEnd.WorldEnded"/>). The reason is the first
    /// end Kiln saw. The task never faults and is never canceled, and its continuations never run inside Kiln's step: an
    /// <c>await</c> resumes on the caller's synchronization context (the mod's scheduler on the tick thread); without one, or
    /// with <c>ConfigureAwait(false)</c>, on a thread-pool thread, which is not the tick thread. Any thread. Since
    /// 0.2.0-dev.32.3.</summary>
    /// <example><code>
    /// var aura = await Abilities.GrantBuff(player, AuraId, TimeSpan.FromMinutes(10), player);
    /// var why = await aura.Ended;                              // no look at aura.Active each tick
    /// if (why == BuffGrantEnd.TakenOff) Log.Info("cleansed"); // a cleanse, a plain RemoveBuff, a death
    /// </code></example>
    [AnyThread]
    public Task<BuffGrantEnd> Ended => _ended.Task;

    /// <summary>The grant is over (<paramref name="why"/>, the first time only): <see cref="Ended"/> completes.</summary>
    internal void End(BuffGrantEnd why)
    {
        if (Over) return;
        Over = true;
        _ended.TrySetResult(why);
    }

    /// <summary>"buff 0x… on …, mod …".</summary>
    public override string ToString() => $"buff grant 0x{BuffId:x8} on {Target} ({Owner?.Id ?? "kiln"})";
}

/// <summary>Why a <see cref="BuffGrant"/> ended (<see cref="BuffGrant.Ended"/>). Since 0.2.0-dev.32.3.</summary>
[ServerOnly]
public enum BuffGrantEnd
{
    /// <summary>Its own time ran out.</summary>
    Expired = 0,
    /// <summary>Its own <see cref="BuffGrant.Remove"/> ended it.</summary>
    Removed = 1,
    /// <summary>Someone else took the buff off, or put another in its place: a plain
    /// <see cref="Abilities.RemoveBuff(EntityId, uint)"/> of the id (any mod's), the game's cleanse or a death, another buff
    /// that replaced it in its slot. The game keeps one buff per id, so every grant on it ends; Kiln sees the buff missing at
    /// its look and cannot tell these apart.</summary>
    TakenOff = 2,
    /// <summary>Its mod (<see cref="BuffGrant.Owner"/>) unloaded.</summary>
    OwnerUnloaded = 3,
    /// <summary>Its target left the world: a player who disconnected, a creature that despawned.</summary>
    TargetGone = 4,
    /// <summary>The world stopped, or a new world started (a restart, another world a game hosts).</summary>
    WorldEnded = 5,
}

/// <summary>The grants of the running world, by target and buff id (tick thread).</summary>
internal sealed class BuffGrants
{
    /// <summary>How far apart two ends may be and still be the same end (buff times are read a step late; steps are 41 ms
    /// on a dedicated server).</summary>
    internal const long ToleranceMs = 1000;

    /// <summary>How much earlier than the shares' latest end the game's end may read and still need no write: the end is read
    /// a step late (41 ms on a dedicated server), so a few steps, never the second of <see cref="ToleranceMs"/> (the buff
    /// would end up to a second before the grant, and a short grant renewed often would have a gap).</summary>
    internal const long ShortMs = 250;

    /// <summary>How long after Kiln wrote the buff its absence is not yet read as "taken off" (the impact applies it a step
    /// or two later).</summary>
    internal const long SettleMs = 3000;

    internal const long Forever = long.MaxValue;

    private sealed class Share
    {
        public readonly List<BuffGrant> Grants = [];
        public long ForeignEndMs = -1;  // the end of the buff someone else gave (Forever: no time left given), -1 none
        public long KnownEndMs = -1;    // the game's end as Kiln last set or read it, -1 not on
        public long PriorEndMs = -1;    // latest previous end still visible while a shortening impact is pending
        public Task<BuffRemoveResult>? Removal;
        public long WroteMs = -1;       // when Kiln last wrote the buff
    }

    private readonly Dictionary<(EntityId Target, uint Id), Share> _shares = [];
    private readonly HashSet<ModContext> _hooked = [];
    private readonly IBuffGrantGame _game;
    private long _session = -1;

    internal BuffGrants(IBuffGrantGame game) => _game = game;

    internal int Count => _shares.Values.Sum(s => s.Grants.Count);

    internal static Exception? Refusal(EntityId target, uint buffId, TimeSpan duration) =>
        Abilities.BuffRenewal.Refusal(target, buffId, duration);

    /// <summary>The refusal of a buff id the game's buff table does not have (since 0.2.0-dev.32.3).</summary>
    internal static ArgumentException UnknownBuff(uint buffId) =>
        new($"buff 0x{buffId:x8} is not in the game's buff table: no buff type of the game and no buff clone registered in this world has that id (a typo, or a clone that is not registered yet)", nameof(buffId));

    // ---- reads ----

    internal void AssertTickThread() => _game.AssertTickThread();

    // A read only (Active, Remaining): it changes nothing, so a read in the wrong place cannot touch the ledger
    internal bool IsActive(BuffGrant g) => !g.Over && g.Session == _game.Session && g.EndMs > _game.NowMs;

    internal TimeSpan RemainingOf(BuffGrant g) =>
        IsActive(g) ? TimeSpan.FromMilliseconds(g.EndMs - _game.NowMs) : TimeSpan.Zero;

    internal IReadOnlyList<BuffGrant> Of(EntityId target)
    {
        Sync();
        var now = _game.NowMs;
        return _shares.Where(kv => kv.Key.Target.Equals(target)).SelectMany(kv => kv.Value.Grants)
            .Where(g => !g.Over && g.EndMs > now).ToList();
    }

    // ---- grants ----

    internal async Task<BuffGrant> Grant(EntityId target, uint buffId, TimeSpan duration, EntityId source, ModContext? mod)
    {
        if (Refusal(target, buffId, duration) is { } bad) throw bad;
        Sync();
        // an id the game's buff table lacks: the game would log "Unknown Buff", apply nothing, and the grant would end at the
        // next look (Living Legends, PR #47 review). A table that cannot say refuses nothing.
        if (_game.KnownBuff(buffId) == false) throw UnknownBuff(buffId);
        if (!_game.InWorld(target)) throw new ArgumentException($"entity {target} is not in the world (no position)", nameof(target));
        var key = (target, buffId);
        _shares.TryGetValue(key, out var s);
        if (s?.Removal is { IsCompleted: false })
            throw new InvalidOperationException($"the previous removal of buff 0x{buffId:x8} on {target} is still running; retry after it completes");
        if (s == null || s.Removal != null) _shares[key] = s = new Share();
        var now = _game.NowMs;
        Prune(s, now);
        var game = Observe(key, s, now);
        var g = new BuffGrant(this, target, buffId, source, mod, now + Ms(duration), _session);
        s.Grants.Add(g);
        Watch(mod);
        try
        {
            await Apply(key, s, now, game, source);
        }
        catch
        {
            g.End(BuffGrantEnd.Removed);  // never handed out: nobody awaits it
            s.Grants.Remove(g);
            Drop(key, s);
            throw;
        }
        return g;
    }

    internal async Task<EntityId> Renew(BuffGrant g, TimeSpan duration)
    {
        if (Refusal(g.Target, g.BuffId, duration) is { } bad) throw bad;
        Sync();
        if (!IsActive(g)) throw new InvalidOperationException($"{g}: the grant has ended; grant the buff again");
        var key = (g.Target, g.BuffId);
        var s = _shares[key];
        var now = _game.NowMs;
        Prune(s, now);
        var game = Observe(key, s, now);
        if (g.Over) throw new InvalidOperationException($"{g}: the buff was removed; grant it again");
        var oldEnd = g.EndMs;
        g.EndMs = now + Ms(duration);
        try { return await Apply(key, s, now, game, g.Source); }
        catch
        {
            g.EndMs = oldEnd;
            throw;
        }
    }

    internal Task<BuffRemoveResult> Remove(BuffGrant g, BuffGrantEnd reason = BuffGrantEnd.Removed)
    {
        Sync();
        var key = (g.Target, g.BuffId);
        var ok = Task.FromResult(new BuffRemoveResult(g.Target, g.BuffId, true, null));
        // its time ran out before the look that would have said so: that is its end, not this call
        var over = g.EndMs <= _game.NowMs ? BuffGrantEnd.Expired : reason;
        if (g.Over || g.Session != _session || !_shares.TryGetValue(key, out var s) || !s.Grants.Contains(g))
        {
            g.End(g.Session != _session ? BuffGrantEnd.WorldEnded : over);
            return ok;
        }
        g.End(over);
        s.Grants.Remove(g);
        if (!_game.InWorld(g.Target))
        {
            Drop(key, s, BuffGrantEnd.TargetGone);
            return ok;
        }
        var now = _game.NowMs;
        Prune(s, now);
        var game = Observe(key, s, now);
        var want = Wanted(s, now);
        if (want > now)
        {
            // another share holds it: never off; shorter when this grant was the latest end (a foreign end above every end
            // Kiln gave was taken into the shares by Observe, so it is never cut short)
            if (game is { } end && end != Forever && want != Forever && end > want + ToleranceMs)
            {
                var write = Write(s, g.Target, g.BuffId, want - now, now, g.Source);
                if (!write.IsCompletedSuccessfully)
                {
                    var why = $"the buff could not be shortened to the shares left ({write.Exception?.GetBaseException().Message ?? "renewal canceled"})";
                    _game.Warn($"{g}: {why}");
                    return Task.FromResult(new BuffRemoveResult(g.Target, g.BuffId, false, why));
                }
            }
            return ok;
        }
        var removal = game is null ? ok : _game.Remove(g.Target, g.BuffId);
        s.Removal = removal;
        Drop(key, s);
        return removal;
    }

    // ---- the shares ----

    private static long Ms(TimeSpan t) => (long)Math.Ceiling(t.TotalMilliseconds);

    // The game's end now (null: not on), and a foreign share when the buff is on beyond what Kiln gave it
    private long? Observe((EntityId Target, uint Id) key, Share s, long now)
    {
        var (has, remaining) = _game.Buff(key.Target, key.Id);
        if (!has)
        {
            // Kiln's write of a moment ago is not on yet (its impact applies it a step or two later): as written
            if (s.WroteMs >= 0 && now - s.WroteMs < SettleMs && s.KnownEndMs > now) return s.KnownEndMs;
            foreach (var grant in s.Grants) grant.End(BuffGrantEnd.TakenOff);
            s.Grants.Clear();
            s.ForeignEndMs = -1;
            s.KnownEndMs = -1;
            return null;
        }
        var end = remaining is { } r ? now + Ms(r) : Forever;
        // A renewal is staged now and applied in a later game step. An earlier or later end from before
        // the impact cannot replace its pending deadline. A new end beyond both can still be foreign.
        if (end != Forever && s.WroteMs >= 0 && now - s.WroteMs < SettleMs)
        {
            if (Math.Abs(end - s.KnownEndMs) <= ShortMs) s.PriorEndMs = -1; // the latest write is visible
            else if (end < s.KnownEndMs || (s.PriorEndMs >= 0 && Math.Abs(end - s.PriorEndMs) <= ToleranceMs))
                return s.KnownEndMs;
        }
        if (end == Forever) s.ForeignEndMs = Forever;
        else if (s.KnownEndMs < 0 || end > s.KnownEndMs + ToleranceMs) s.ForeignEndMs = Math.Max(s.ForeignEndMs, end);
        if (s.ForeignEndMs != Forever && s.ForeignEndMs <= now) s.ForeignEndMs = -1;
        s.KnownEndMs = end;
        return end;
    }

    // The latest end of the shares left (Forever for a foreign buff with no time; <= now: none)
    private static long Wanted(Share s, long now)
    {
        var want = s.ForeignEndMs > now ? s.ForeignEndMs : -1;
        foreach (var g in s.Grants)
            if (!g.Over && g.EndMs > now) want = Math.Max(want, g.EndMs);
        return want;
    }

    // The game's buff gets the latest end of the shares, when it has less
    private Task<EntityId> Apply((EntityId Target, uint Id) key, Share s, long now, long? game, EntityId source)
    {
        var want = Wanted(s, now);
        if (want <= now || want == Forever) return Task.FromResult(EntityId.None);
        if (game is { } end && (end == Forever || (end >= want - ShortMs && end <= want + ToleranceMs))) return Task.FromResult(EntityId.None);
        // a foreign end above every share is in Wanted already: a write never cuts it short
        return Write(s, key.Target, key.Id, want - now, now, source);
    }

    private Task<EntityId> Write(Share s, EntityId target, uint id, long ms, long now, EntityId source)
    {
        var t = _game.Renew(target, id, TimeSpan.FromMilliseconds(ms), source);
        if (!t.IsCompletedSuccessfully) return t;
        s.PriorEndMs = s.WroteMs >= 0 && now - s.WroteMs < SettleMs ? Math.Max(s.PriorEndMs, s.KnownEndMs) : s.KnownEndMs;
        s.KnownEndMs = now + ms;
        s.WroteMs = now;
        return t;
    }

    // grants whose time ran out go (the game's buff ran out with the last of them)
    private static void Prune(Share s, long now)
    {
        foreach (var g in s.Grants.Where(g => g.EndMs <= now).ToList())
        {
            g.End(BuffGrantEnd.Expired);
            s.Grants.Remove(g);
        }
    }

    // all (a reason): every grant left on it ends with that reason, and the share goes
    private void Drop((EntityId, uint) key, Share s, BuffGrantEnd? all = null)
    {
        if (all is { } why)
            foreach (var g in s.Grants) g.End(why);
        if (all is not null || (s.Grants.Count == 0 && s.Removal is not { IsCompleted: false })) _shares.Remove(key);
    }

    private void Watch(ModContext? mod)
    {
        if (mod != null && _hooked.Add(mod))
            _game.WhenRetired(mod, () =>
            {
                _hooked.Remove(mod);
                if (_session != _game.Session) return;
                foreach (var g in _shares.Values.SelectMany(s => s.Grants).Where(g => ReferenceEquals(g.Mod, mod)).ToList())
                    _ = Remove(g, BuffGrantEnd.OwnerUnloaded);
            });
    }

    // ---- the world ----

    // A new server world: the last one's grants are gone with it (entity ids repeat across worlds)
    private void Sync()
    {
        var s = _game.Session;
        if (s == _session) return;
        EndAll();
        _session = s;
    }

    /// <summary>The world stops: every grant ends (the world's buffs go with it).</summary>
    internal void EndAll()
    {
        foreach (var g in _shares.Values.SelectMany(s => s.Grants)) g.End(BuffGrantEnd.WorldEnded);
        _shares.Clear();
    }

    /// <summary>About once a second: grants whose target left the world end, and so do grants whose buff someone took off.</summary>
    internal void Sweep()
    {
        Sync();
        if (_shares.Count == 0) return;
        var now = _game.NowMs;
        foreach (var (key, s) in _shares.ToList())
        {
            Prune(s, now);
            if (!_game.InWorld(key.Target))
            {
                Drop(key, s, BuffGrantEnd.TargetGone);
                continue;
            }
            if (s.Grants.Count > 0 && (s.WroteMs < 0 || now - s.WroteMs >= SettleMs) && !_game.Buff(key.Target, key.Id).Has)
            {
                Drop(key, s, BuffGrantEnd.TakenOff);  // a plain RemoveBuff or the game took the one buff off: Kiln's grants on it are over
                continue;
            }
            Drop(key, s);
        }
    }
}

/// <summary>The game's buff table as kiln.gamedata reads it (Content.Buffs: the game's BuffTypeCollectionResource records and the
/// buff clones registered in the running world, by <c>0x</c> id). Tick thread. Since 0.2.0-dev.32.3.</summary>
internal static class GameBuffTypes
{
    /// <summary>Whether the table has <paramref name="buffId"/>; null when it cannot say: kiln.gamedata is not loaded, its
    /// world data is not ready (a buffs section that is not ready or off counts no entry), or this is not the tick thread.</summary>
    internal static bool? Known(uint buffId)
    {
        if (buffId == 0) return null;
        try
        {
            if (!Content.GameDataAvailable) return null;
            if (Content.Buffs.Get(buffId) is not null) return true;
            return Content.Buffs.Count > 0 ? false : null;
        }
        catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException or NotSupportedException)
        {
            return null;
        }
    }
}

/// <summary>The game side of <see cref="BuffGrants"/>.</summary>
internal sealed class GameBuffGrants : IBuffGrantGame
{
    private long _ticks;  // 60 Hz game ticks seen
    private long _sweepAt;
    private IDisposable? _tick;
    private int _hooked;

    public long NowMs => _ticks * 1000 / 60;
    public long Session => Lifecycle.ServerSession;
    public bool InWorld(EntityId e) => World.Position(e) is not null;

    public (bool Has, TimeSpan? Remaining) Buff(EntityId target, uint id)
    {
        foreach (var b in Abilities.BuffsOf(target))
            if (b.Id == id) return (true, b.Remaining);
        return (false, null);
    }

    public Task<EntityId> Renew(EntityId target, uint id, TimeSpan duration, EntityId source) =>
        Abilities.Renewal.Renew(target, id, duration, source);

    public Task<BuffRemoveResult> Remove(EntityId target, uint id)
    {
        try { return Abilities.RemoveBuff(target, id); }
        catch (Exception e) when (e is ArgumentException or InvalidOperationException or NotSupportedException)
        {
            return Task.FromResult(new BuffRemoveResult(target, id, false, e.Message));
        }
    }

    public void WhenRetired(ModContext mod, Action retired) => mod.Retiring += retired;

    public void Warn(string text) => Backend.Current.Log(0, LogLevel.Warn, "Kiln.Abilities: buff grants: " + text);

    public void AssertTickThread() => Game.AssertTickThread();

    public bool? KnownBuff(uint buffId) => GameBuffTypes.Known(buffId);

    /// <summary>Kiln's own tick and stop handler (not the calling mod's, which would end with it), at the first grant.</summary>
    internal void Start(BuffGrants ledger)
    {
        if (Interlocked.Exchange(ref _hooked, 1) == 1) return;
        var outer = ModContext.CurrentMod;
        ModContext.CurrentMod = null;
        try
        {
            Events.On<ServerStoppingEvent>(_ => ledger.EndAll());
            _tick = ServiceTick.Add("kiln.abilities buff grants", (in TickInfo t) =>
            {
                _ticks += t.ClockDelta;
                if (_ticks < _sweepAt) return;
                _sweepAt = _ticks + 60;
                try { ledger.Sweep(); }
                catch (Exception e) { Warn(e.Message); }
            });
        }
        finally
        {
            ModContext.CurrentMod = outer;
        }
    }
}

public static partial class Abilities
{
    private static readonly GameBuffGrants GrantGame = new();
    internal static BuffGrants Grants = new(GrantGame);

    /// <summary>Gives <paramref name="target"/> the buff <paramref name="buffId"/> for <paramref name="duration"/> as a share
    /// of the calling mod's own (Living Legends #31): the task gives a <see cref="BuffGrant"/>, whose
    /// <see cref="BuffGrant.Remove"/> ends this share only. The game keeps one buff per id on an entity, so Kiln gives that
    /// buff the latest end of the shares it knows of (every mod's grants, and the buff as the game or a plain
    /// <see cref="ApplyBuffById"/> gave it) and takes it off when the last one ends; a grant never cuts another share's
    /// time short. The buff is written as <see cref="RenewBuff"/> writes it (no gap: applied when it is not on, its end moved
    /// when it is). <paramref name="source"/> becomes the impact's root. Grants end with their mod (unload), their target
    /// (a player who disconnects, a creature that despawns) and the world; they are never saved. A buff type the game saves
    /// with a character (45 of its 274) can come back with the player at the next join with the time it had left: Kiln does
    /// not take that one off. A plain <see cref="RemoveBuff(EntityId, uint)"/> of the id still takes the one buff off for
    /// everyone. A bad argument faults the task with an <see cref="ArgumentException"/>: buff id 0, no target, a target not
    /// in the world, a duration of zero or less or over 7 days, and (since 0.2.0-dev.32.3) a buff id the game's buff table
    /// does not have (no buff type of the game and no buff clone registered in this world: the message names the id; while
    /// kiln.gamedata cannot say, not loaded or not ready, the grant is made as before). Tick thread, server: a dedicated
    /// server, and a game that hosts its world (a solo world too).
    /// If the last grant's <see cref="BuffGrant.Remove"/> is still running, the task faults with an
    /// <see cref="InvalidOperationException"/>. Retry after the game has finished that removal.
    /// Since 0.2.0-dev.31.35 (mod API 0.2.32).</summary>
    /// <example><code>
    /// var aura = await Abilities.GrantBuff(player.Entity, AuraId, TimeSpan.FromMinutes(10), player.Entity);
    /// await aura.Renew(TimeSpan.FromMinutes(10));   // later: no gap
    /// await aura.Remove();                          // ours ends; another mod's or the game's own share stays
    /// </code></example>
    [ServerOnly]
    [TickThreadOnly]
    [RequiresCapability(AbilitiesCaps.Buffs)]
    [RequiresCapability(AbilitiesCaps.BuffList)]
    public static Task<BuffGrant> GrantBuff(EntityId target, uint buffId, TimeSpan duration, EntityId source = default)
    {
        if (BuffGrants.Refusal(target, buffId, duration) is { } bad) return Task.FromException<BuffGrant>(bad);
        try
        {
            Game.AssertTickThread();
            AbilitiesCaps.Require(AbilitiesCaps.Buffs);
            AbilitiesCaps.Require(AbilitiesCaps.BuffList);
            GrantGame.Start(Grants);
            return Grants.Grant(target, buffId, duration, source, ModContext.CurrentMod);
        }
        catch (Exception e)
        {
            return Task.FromException<BuffGrant>(e);
        }
    }

    /// <summary>The grants on an entity that still hold (every mod's; <see cref="GrantBuff"/>). Tick thread. Since
    /// 0.2.0-dev.31.35 (mod API 0.2.32).</summary>
    [ServerOnly]
    [TickThreadOnly]
    public static IReadOnlyList<BuffGrant> GrantsOf(EntityId target)
    {
        Game.AssertTickThread();
        return Grants.Of(target);
    }
}
