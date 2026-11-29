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
            if (!Pending) Ends[(t, id)] = Now + (long)d.TotalMilliseconds;
            return Task.FromResult(new EntityId(9000));
        }
        public Task<BuffRemoveResult> Remove(EntityId t, uint id)
        {
            Calls.Add("remove");
            var had = Ends.Remove((t, id));
            return Task.FromResult(new BuffRemoveResult(t, id, had, had ? null : Abilities.NotRemovedText));
        }
        public void WhenRetired(ModContext mod, Action retired) => Retired[mod] = retired;
        public void Warn(string text) => Calls.Add("warn " + text);
        public long? EndOf(EntityId t, uint id) => Ends.TryGetValue((t, id), out var e) ? e : null;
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
