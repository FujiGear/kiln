// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.Blocks.Tests;

/// <summary>Source-owned buff grants (Kiln.Abilities' BuffGrants, since 0.2.0-dev.31.35; Living Legends #31) over a fake
/// game: the game keeps one buff per id on an entity, so a grant is a share of it, and ending one share never takes the buff
/// from another (another mod's grant, or the buff the game gave). What RenewBuff and RemoveBuff do natively is
/// RenewBuffTests' and the labs'.</summary>
public sealed class BuffGrantTests
{
    private sealed class Game : IBuffGrantGame
    {
        public long Now = 1_000_000, World = 1;
        public readonly HashSet<EntityId> Here = [];
        public readonly Dictionary<(EntityId, uint), long> Ends = [];  // the one buff per id: its end (Forever: no time given)
        public readonly List<string> Calls = [];
        public readonly Dictionary<ModContext, Action> Retired = [];
        public bool Pending;  // Renew's impact has not applied the buff yet
        public bool RefuseRenew;
        public TaskCompletionSource<BuffRemoveResult>? PendingRemoval;
        public bool Tick = true;  // on the tick thread
        public readonly HashSet<uint> Unknown = [];  // ids the game's buff table does not have
        public bool TableReadable = true;            // false: kiln.gamedata cannot say (not loaded, not ready)

        public long NowMs => Now;
        public long Session => World;
        public bool InWorld(EntityId e) => Here.Contains(e);
        public (bool Has, TimeSpan? Remaining) Buff(EntityId t, uint id) =>
            Ends.TryGetValue((t, id), out var end)
                ? (true, end == BuffGrants.Forever ? null : TimeSpan.FromMilliseconds(Math.Max(0, end - Now)))
                : (false, null);
        public Task<EntityId> Renew(EntityId t, uint id, TimeSpan d, EntityId source)
        {
            Calls.Add($"renew {(long)d.TotalMilliseconds / 1000} s");
            if (RefuseRenew) return Task.FromException<EntityId>(new InvalidOperationException("impact refused"));
            if (!Pending) Ends[(t, id)] = Now + (long)d.TotalMilliseconds;
            return Task.FromResult(new EntityId(9000));
        }
        public Task<BuffRemoveResult> Remove(EntityId t, uint id)
        {
            Calls.Add("remove");
            if (PendingRemoval != null) return PendingRemoval.Task;
            var had = Ends.Remove((t, id));
            return Task.FromResult(new BuffRemoveResult(t, id, had, had ? null : Abilities.NotRemovedText));
        }
        public void WhenRetired(ModContext mod, Action retired) => Retired[mod] = retired;
        public void Warn(string text) => Calls.Add("warn " + text);
        public void AssertTickThread()
        {
            if (!Tick) throw new InvalidOperationException("This must run on the tick thread; use Scheduler.Post.");
        }
        public long? EndOf(EntityId t, uint id) => Ends.TryGetValue((t, id), out var e) ? e : null;
        public bool? KnownBuff(uint id) => TableReadable ? !Unknown.Contains(id) : null;
    }

    private static readonly EntityId Player = new(3), Other = new(4);
    private const uint Aura = 0xcdbe9c80u;
    private static ModContext NewMod(string id) => HostAccess.CreateContext(new ModInfo(id, id, "1.0.0", "no-such-folder"), 0, "no-such-folder");
    private static TimeSpan S(double s) => TimeSpan.FromSeconds(s);

    private static (Game G, BuffGrants L, ModContext A, ModContext B) Setup()
    {
        var g = new Game();
        g.Here.Add(Player);
        g.Here.Add(Other);
        return (g, new BuffGrants(g), NewMod("living-legends"), NewMod("other-mod"));
    }

    private static T Done<T>(Task<T> t)
    {
        Assert.True(t.IsCompleted);
        return t.GetAwaiter().GetResult();
    }

    [Fact]
    public void TwoModsShareOneBuffAndRemovingOneKeepsTheOthers()
    {
        var (g, l, a, b) = Setup();
        var ours = Done(l.Grant(Player, Aura, S(60), Player, a));
        var theirs = Done(l.Grant(Player, Aura, S(120), Player, b));
        Assert.Equal(g.Now + 120_000, g.EndOf(Player, Aura));
        Assert.Equal("living-legends", ours.Owner!.Id);
        Assert.Equal(2, l.Of(Player).Count);
        g.Now += 1000;
        Assert.True(Done(ours.Remove()).Ok);
        Assert.False(ours.Active);
        Assert.DoesNotContain("remove", g.Calls);
        Assert.NotNull(g.EndOf(Player, Aura));  // the other mod's share keeps it
        Assert.True(theirs.Active);
        Assert.True(Done(theirs.Remove()).Ok);
        Assert.Contains("remove", g.Calls);  // the last share: off
        Assert.Null(g.EndOf(Player, Aura));
        Assert.Empty(l.Of(Player));
    }

    [Fact]
    public void EndingTheLatestShareShortensTheBuffToTheNext()
    {
        var (g, l, a, b) = Setup();
        var longer = Done(l.Grant(Player, Aura, S(600), Player, a));
        Done(l.Grant(Player, Aura, S(60), Player, b));
        Assert.Equal(g.Now + 600_000, g.EndOf(Player, Aura));  // the latest end: never cut short by the shorter grant
        g.Calls.Clear();
        Done(longer.Remove());
        Assert.Equal(["renew 60 s"], g.Calls);
        Assert.Equal(g.Now + 60_000, g.EndOf(Player, Aura));
    }

    [Fact]
    public void TheGamesOwnBuffIsNeverTakenOffOrCutShortByAGrant()
    {
        var (g, l, a, _) = Setup();
        g.Ends[(Player, Aura)] = g.Now + 300_000;  // the game (or a plain ApplyBuffById) gave it first
        var ours = Done(l.Grant(Player, Aura, S(60), Player, a));
        Assert.Empty(g.Calls);  // 300 s cover our 60 s
        Assert.Equal(g.Now + 300_000, g.EndOf(Player, Aura));
        Done(ours.Remove());
        Assert.Empty(g.Calls);
        Assert.Equal(g.Now + 300_000, g.EndOf(Player, Aura));
        // a longer grant lengthens it, and its end goes back to the game's when the grant ends
        var longer = Done(l.Grant(Player, Aura, S(900), Player, a));
        Assert.Equal(g.Now + 900_000, g.EndOf(Player, Aura));
        g.Now += 10_000;
        Done(longer.Remove());
        Assert.Equal(g.Now + 290_000, g.EndOf(Player, Aura));
        Assert.DoesNotContain("remove", g.Calls);
    }

    [Fact]
    public void ABuffWithNoTimeLeftGivenIsPermanentForTheGrants()
    {
        var (g, l, a, _) = Setup();
        g.Ends[(Player, Aura)] = BuffGrants.Forever;
        var ours = Done(l.Grant(Player, Aura, S(60), Player, a));
        Done(ours.Remove());
        Assert.Empty(g.Calls);
        Assert.Equal(BuffGrants.Forever, g.EndOf(Player, Aura));
    }

    [Fact]
    public void ARenewalBySomeoneElsePastKilnsEndIsTheirShare()
    {
        var (g, l, a, _) = Setup();
        var ours = Done(l.Grant(Player, Aura, S(60), Player, a));
        g.Now += 5000;
        g.Ends[(Player, Aura)] = g.Now + 600_000;  // the game or a plain RenewBuff moved its end past ours
        Assert.True(Done(ours.Remove()).Ok);
        Assert.DoesNotContain("remove", g.Calls);
        Assert.Equal(g.Now + 600_000, g.EndOf(Player, Aura));
    }

    [Fact]
    public void RenewMovesOnlyThisGrantsEndAndAnEndedGrantIsNotRenewed()
    {
        var (g, l, a, _) = Setup();
        var ours = Done(l.Grant(Player, Aura, S(10), Player, a));
        g.Now += 8000;
        Assert.Equal(new EntityId(9000), Done(ours.Renew(S(600))));
        Assert.Equal(g.Now + 600_000, g.EndOf(Player, Aura));
        Assert.Equal(S(600), ours.Remaining);
        g.Now += 600_001;
        Assert.False(ours.Active);
        Assert.Equal(TimeSpan.Zero, ours.Remaining);
        var t = ours.Renew(S(60));
        Assert.True(t.IsFaulted);
        Assert.IsType<InvalidOperationException>(t.Exception!.GetBaseException());
        Assert.True(Done(ours.Remove()).Ok);  // harmless
    }

    // A renewal that moves the end by less than a second is written too: the buff never ends before the grant does, and a
    // short grant renewed often has no gap (the buff is read a step late, so only a quarter second is let go)
    [Fact]
    public void ARenewalThatMovesTheEndALittleIsWrittenToo()
    {
        var (g, l, a, _) = Setup();
        var ours = Done(l.Grant(Player, Aura, S(10), Player, a));
        g.Now += 5000;
        g.Calls.Clear();
        Done(ours.Renew(S(5.6)));
        Assert.Equal(["renew 5 s"], g.Calls);
        Assert.Equal(g.Now + 5600, g.EndOf(Player, Aura));
        // the game's end a step later than Kiln's is the same end: nothing is written
        g.Ends[(Player, Aura)] = g.Now + 5600 + 80;
        g.Calls.Clear();
        g.Now += 100;
        Done(ours.Renew(S(5.5)));
        Assert.Empty(g.Calls);
    }

    // [TickThreadOnly]: off the tick thread a grant's Renew and Remove fault and change nothing (the ledger and the game's
    // buff are the tick thread's)
    [Fact]
    public void RenewAndRemoveOffTheTickThreadFaultAndChangeNothing()
    {
        var (g, l, a, _) = Setup();
        var ours = Done(l.Grant(Player, Aura, S(60), Player, a));
        var end = g.EndOf(Player, Aura);
        g.Calls.Clear();
        g.Tick = false;
        var remove = ours.Remove();
        var renew = ours.Renew(S(600));
        Assert.IsType<InvalidOperationException>(remove.Exception!.GetBaseException());
        Assert.IsType<InvalidOperationException>(renew.Exception!.GetBaseException());
        g.Tick = true;
        Assert.True(ours.Active);
        Assert.Empty(g.Calls);
        Assert.Equal(end, g.EndOf(Player, Aura));
        Assert.Single(l.Of(Player));
    }

    [Fact]
    public void AModsUnloadEndsItsGrantsAndOnlyThose()
    {
        var (g, l, a, b) = Setup();
        var ours = Done(l.Grant(Player, Aura, S(60), Player, a));
        var mine2 = Done(l.Grant(Other, Aura, S(60), Other, a));
        var theirs = Done(l.Grant(Other, Aura, S(30), Other, b));
        g.Retired[a]();
        Assert.False(ours.Active);
        Assert.False(mine2.Active);
        Assert.True(theirs.Active);
        Assert.Null(g.EndOf(Player, Aura));  // ours was the only share there
        Assert.Equal(g.Now + 30_000, g.EndOf(Other, Aura));  // shortened to the other mod's share
    }

    [Fact]
    public void AGrantEndsWhenItsTargetLeavesOrSomeoneTakesTheBuffOff()
    {
        var (g, l, a, _) = Setup();
        var ours = Done(l.Grant(Player, Aura, S(60), Player, a));
        var other = Done(l.Grant(Other, Aura, S(60), Other, a));
        g.Here.Remove(Player);  // the player disconnected
        g.Now += BuffGrants.SettleMs;
        g.Ends.Remove((Other, Aura));  // a plain RemoveBuff (any mod's) or the game's cleanse
        l.Sweep();
        Assert.False(ours.Active);
        Assert.False(other.Active);
        Assert.Empty(l.Of(Other));
        Assert.DoesNotContain("remove", g.Calls);
        Assert.Equal(0, l.Count);
    }

    [Fact]
    public void ABuffKilnJustWroteIsNotTakenForGoneBeforeItIsOn()
    {
        var (g, l, a, _) = Setup();
        g.Pending = true;
        var ours = Done(l.Grant(Player, Aura, S(60), Player, a));
        l.Sweep();
        Assert.True(ours.Active);  // the impact applies it a step or two later
        Done(ours.Remove());
        Assert.Contains("remove", g.Calls);  // asked to go although not seen yet: never left on
    }

    [Fact]
    public void ANewWorldEndsTheLastOnesGrants()
    {
        var (g, l, a, _) = Setup();
        var ours = Done(l.Grant(Player, Aura, S(60), Player, a));
        g.World = 2;
        Assert.False(ours.Active);
        Assert.Empty(l.Of(Player));
        Assert.True(Done(ours.Remove()).Ok);
        Assert.Empty(g.Calls.Where(c => c == "remove"));
        var again = Done(l.Grant(Player, Aura, S(60), Player, a));
        l.EndAll();  // the world stops
        Assert.False(again.Active);
    }

    [Fact]
    public void ARefusedShorteningReturnsTheGameFailure()
    {
        var (game, ledger, a, b) = Setup();
        var first = Done(ledger.Grant(Player, Aura, S(120), Player, a));
        var second = Done(ledger.Grant(Player, Aura, S(60), Player, b));
        game.RefuseRenew = true;
        var result = Done(first.Remove());
        Assert.False(result.Ok);
        Assert.Contains("impact refused", result.Reason);
        Assert.True(second.Active);
    }

    [Fact]
    public void AFaultedRenewalKeepsTheOriginalGrantDeadline()
    {
        var (game, ledger, mod, _) = Setup();
        var grant = Done(ledger.Grant(Player, Aura, S(60), Player, mod));
        game.RefuseRenew = true;
        Assert.True(grant.Renew(S(600)).IsFaulted);
        Assert.Equal(S(60), grant.Remaining);
    }

    [Fact]
    public void DelayedReadbackOfAShorteningDoesNotInventAForeignShare()
    {
        var (game, ledger, a, b) = Setup();
        var first = Done(ledger.Grant(Player, Aura, S(120), Player, a));
        var second = Done(ledger.Grant(Player, Aura, S(60), Player, b));
        game.Pending = true; // the old 120 s is still visible until the shortening impact runs
        Assert.True(Done(first.Remove()).Ok);
        Assert.True(Done(second.Remove()).Ok);
        Assert.Contains("remove", game.Calls);
    }

    [Fact]
    public void AForeignRenewalAfterShorteningIsStillProtected()
    {
        var (game, ledger, a, b) = Setup();
        var longGrant = Done(ledger.Grant(Player, Aura, S(600), Player, a));
        var shortGrant = Done(ledger.Grant(Player, Aura, S(60), Player, b));
        Done(longGrant.Remove());
        game.Ends[(Player, Aura)] = game.Now + 300_000; // neither the prior 600 s nor the requested 60 s
        Done(shortGrant.Remove());
        Assert.Equal(game.Now + 300_000, game.EndOf(Player, Aura));
    }

    [Fact]
    public void ReadingBeforeAnExtensionAppliesKeepsItsPendingDeadline()
    {
        var (game, ledger, a, b) = Setup();
        var first = Done(ledger.Grant(Player, Aura, S(60), Player, a));
        game.Pending = true;
        Done(first.Renew(S(600)));
        var second = Done(ledger.Grant(Player, Aura, S(120), Player, b));
        Assert.Equal(["renew 60 s", "renew 600 s"], game.Calls);
        game.Ends[(Player, Aura)] = game.Now + 600_000;
        Done(second.Remove());
        Done(first.Remove());
        Assert.Contains("remove", game.Calls);
    }

    [Fact]
    public void ACleanseEndsOldGrantsBeforeTheNextSweep()
    {
        var (game, ledger, a, b) = Setup();
        var old = Done(ledger.Grant(Player, Aura, S(600), Player, a));
        game.Now += BuffGrants.SettleMs;
        game.Ends.Remove((Player, Aura));
        Assert.True(old.Renew(S(600)).IsFaulted);
        Assert.False(old.Active);
        var again = Done(ledger.Grant(Player, Aura, S(60), Player, b));
        Assert.True(again.Active);
        Assert.Equal(game.Now + 60_000, game.EndOf(Player, Aura));
    }

    [Fact]
    public void ANewGrantCannotBeAcceptedWhileTheLastRemovalIsInFlight()
    {
        var (game, ledger, a, b) = Setup();
        var last = Done(ledger.Grant(Player, Aura, S(120), Player, a));
        game.PendingRemoval = new();
        var removing = last.Remove();
        ledger.Sweep();
        Assert.False(removing.IsCompleted);
        Assert.True(ledger.Grant(Player, Aura, S(60), Player, b).IsFaulted);
        game.Ends.Remove((Player, Aura));
        game.PendingRemoval.SetResult(new BuffRemoveResult(Player, Aura, true, null));
        var again = Done(ledger.Grant(Player, Aura, S(60), Player, b));
        Assert.True(again.Active);
        Assert.Equal(game.Now + 60_000, game.EndOf(Player, Aura));
    }

    // Living Legends' ask (PR #47 review): a grant's end as a Task, so a mod needs no look at Active each tick. It completes
    // once, with why, where Kiln notices the end; its continuations never run inside Kiln's code (the sweep, a Remove).
    private static BuffGrantEnd? EndOf(BuffGrant g) => g.Ended.IsCompletedSuccessfully ? g.Ended.Result : null;

    [Fact]
    public void EndedSaysWhyAGrantEnded()
    {
        var (g, l, a, b) = Setup();
        var removed = Done(l.Grant(Player, Aura, S(60), Player, a));
        var expired = Done(l.Grant(Player, 0x0e0e0001u, S(5), Player, a));
        var gone = Done(l.Grant(Other, Aura, S(60), Other, a));
        var unloaded = Done(l.Grant(Player, 0x0e0e0002u, S(60), Player, b));
        Assert.All(new[] { removed, expired, gone, unloaded }, x => Assert.False(x.Ended.IsCompleted));
        Done(removed.Remove());
        Assert.Equal(BuffGrantEnd.Removed, EndOf(removed));
        g.Retired[b]();
        Assert.Equal(BuffGrantEnd.OwnerUnloaded, EndOf(unloaded));
        g.Here.Remove(Other);  // the player disconnected
        g.Now += 6000;
        g.Ends.Remove((Player, 0x0e0e0001u));  // the game's buff ran out with the grant
        l.Sweep();
        Assert.Equal(BuffGrantEnd.Expired, EndOf(expired));
        Assert.Equal(BuffGrantEnd.TargetGone, EndOf(gone));
        // once: a later Remove does not change it
        Done(removed.Remove());
        Done(expired.Remove());
        Assert.Equal(BuffGrantEnd.Removed, EndOf(removed));
        Assert.Equal(BuffGrantEnd.Expired, EndOf(expired));
    }

    [Fact]
    public void EndedSaysWhenSomeoneElseTookTheBuffOffOrTheWorldEnded()
    {
        var (g, l, a, b) = Setup();
        var ours = Done(l.Grant(Player, Aura, S(60), Player, a));
        var theirs = Done(l.Grant(Player, Aura, S(90), Player, b));
        g.Now += BuffGrants.SettleMs;
        g.Ends.Remove((Player, Aura));  // a plain RemoveBuff or the game's cleanse: the one buff is gone for both
        l.Sweep();
        Assert.Equal(BuffGrantEnd.TakenOff, EndOf(ours));
        Assert.Equal(BuffGrantEnd.TakenOff, EndOf(theirs));
        var stop = Done(l.Grant(Player, Aura, S(60), Player, a));
        l.EndAll();  // the world stops
        Assert.Equal(BuffGrantEnd.WorldEnded, EndOf(stop));
        var next = Done(l.Grant(Player, Aura, S(60), Player, a));
        g.World = 2;  // a new world
        l.Sweep();
        Assert.Equal(BuffGrantEnd.WorldEnded, EndOf(next));
    }

    [Fact]
    public void EndedRunsNoContinuationInsideKilnsCode()
    {
        var (g, l, a, _) = Setup();
        var ours = Done(l.Grant(Player, Aura, S(60), Player, a));
        var thread = Environment.CurrentManagedThreadId;
        var inline = false;
        var ran = new ManualResetEventSlim();
        ours.Ended.ContinueWith(_ =>
        {
            inline = Environment.CurrentManagedThreadId == thread && !ran.IsSet;
            ran.Set();
        }, TaskContinuationOptions.ExecuteSynchronously);
        Done(ours.Remove());
        Assert.True(ran.Wait(TimeSpan.FromSeconds(5)));
        Assert.False(inline);
    }

    // Living Legends' ask (PR #47 review): a typo in a chapter's buff id used to be granted, the game logged "Unknown Buff"
    // and the sweep ended the grant about 3 s later, so the mod granted it again and again. The game's buff table says
    // which ids exist: an id it does not have is a bad argument, refused before anything is written.
    [Fact]
    public void ABuffIdTheGameDoesNotKnowIsRefusedBeforeAnythingIsWritten()
    {
        var (g, l, a, _) = Setup();
        const uint Typo = 0x12345678u;
        g.Unknown.Add(Typo);
        var t = l.Grant(Player, Typo, S(60), Player, a);
        var e = Assert.IsType<ArgumentException>(t.Exception!.GetBaseException());
        Assert.Equal("buffId", e.ParamName);
        Assert.Contains("0x12345678", e.Message);
        Assert.Contains("buff table", e.Message);
        Assert.Empty(g.Calls);
        Assert.Equal(0, l.Count);
        Assert.Null(g.EndOf(Player, Typo));
        // a known id on the same target is granted as before
        Assert.True(Done(l.Grant(Player, Aura, S(60), Player, a)).Active);
    }

    // kiln.gamedata not loaded or not ready: the table says nothing, so nothing is refused (the game's own answer stays:
    // it logs "Unknown Buff" and Kiln's look ends the grant)
    [Fact]
    public void ABuffTableKilnCannotReadRefusesNothing()
    {
        var (g, l, a, _) = Setup();
        g.Unknown.Add(0x12345678u);
        g.TableReadable = false;
        Assert.True(Done(l.Grant(Player, 0x12345678u, S(60), Player, a)).Active);
    }

    [Fact]
    public void BadArgumentsFaultTheGrant()
    {
        var (_, l, a, _) = Setup();
        Assert.IsType<ArgumentException>(l.Grant(Player, 0, S(60), Player, a).Exception!.GetBaseException());
        Assert.IsType<ArgumentException>(l.Grant(EntityId.None, Aura, S(60), Player, a).Exception!.GetBaseException());
        Assert.IsType<ArgumentOutOfRangeException>(l.Grant(Player, Aura, TimeSpan.Zero, Player, a).Exception!.GetBaseException());
        Assert.IsType<ArgumentOutOfRangeException>(l.Grant(Player, Aura, TimeSpan.FromDays(8), Player, a).Exception!.GetBaseException());
        Assert.IsType<ArgumentException>(l.Grant(new EntityId(77), Aura, S(60), Player, a).Exception!.GetBaseException());  // not in the world
        Assert.Equal(0, l.Count);
    }
}
