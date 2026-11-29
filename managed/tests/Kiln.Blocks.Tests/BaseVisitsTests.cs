// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.Blocks.Tests;

/// <summary>BaseEnteredEvent and BaseLeftEvent (since mod API 0.2.30) without a game: the changes the watch posts between
/// two looks at where the players stand.</summary>
public sealed class BaseVisitsTests
{
    private static readonly EntityId Ada = new(11), Bo = new(12);
    private static readonly BaseId Home = new(new Guid("11111111-0000-0000-0000-000000000001")),
        Farm = new(new Guid("11111111-0000-0000-0000-000000000002"));
    private static readonly WorldPosition P = new(10, 20, 30);

    private static BaseVisits.Seen At(EntityId p, BaseId b) => new(p, b, P);

    [Fact]
    public void TheFirstLookOnlyLearns()
    {
        var last = new Dictionary<EntityId, BaseId>();
        Assert.Empty(BaseVisits.Diff(last, [At(Ada, Home), At(Bo, BaseId.None)], first: true));
        Assert.Equal(Home, last[Ada]);
    }

    [Fact]
    public void WalkingInAndOutAndFromOneBaseIntoTheNext()
    {
        var last = new Dictionary<EntityId, BaseId>();
        BaseVisits.Diff(last, [At(Ada, BaseId.None)], first: true);
        Assert.Empty(BaseVisits.Diff(last, [At(Ada, BaseId.None)], false));
        var c = BaseVisits.Diff(last, [At(Ada, Home)], false);
        Assert.Equal<BaseVisits.Change>([new BaseVisits.Entered(Ada, Home, BaseId.None, P)], c);
        Assert.Empty(BaseVisits.Diff(last, [At(Ada, Home)], false));  // still there: nothing
        c = BaseVisits.Diff(last, [At(Ada, Farm)], false, exists: _ => true);
        Assert.Equal<BaseVisits.Change>([new BaseVisits.Left(Ada, Home, Farm, BaseLeaveReason.Moved), new BaseVisits.Entered(Ada, Farm, Home, P)], c);
        c = BaseVisits.Diff(last, [At(Ada, BaseId.None)], false, exists: _ => true);
        Assert.Equal<BaseVisits.Change>([new BaseVisits.Left(Ada, Farm, BaseId.None, BaseLeaveReason.Moved)], c);
    }

    [Fact]
    public void ALeaveFromTheWorldAndAJoinInsideABase()
    {
        var last = new Dictionary<EntityId, BaseId>();
        BaseVisits.Diff(last, [At(Ada, Home)], first: true);
        var c = BaseVisits.Diff(last, [At(Bo, Home)], false);
        Assert.Contains(new BaseVisits.Left(Ada, Home, BaseId.None, BaseLeaveReason.PlayerLeft), c);
        Assert.Contains(new BaseVisits.Entered(Bo, Home, BaseId.None, P), c);  // joined in the base
        Assert.False(last.ContainsKey(Ada));
        // someone who left the world outside a base: nothing
        Assert.Empty(BaseVisits.Diff(last, [At(Bo, Home), At(Ada, BaseId.None)], false).Where(x => x is BaseVisits.Left));
        Assert.Empty(BaseVisits.Diff(last, [At(Bo, Home)], false));
    }

    [Fact]
    public void ABaseThatGotAnotherIdIsAChangeOfTheBase()
    {
        var last = new Dictionary<EntityId, BaseId>();
        BaseVisits.Diff(last, [At(Ada, Home)], first: true);
        // an altar placed next to Home merged it into a base with another id: Ada did not move
        var c = BaseVisits.Diff(last, [At(Ada, Farm)], false, exists: b => b != Home);
        Assert.Equal<BaseVisits.Change>([new BaseVisits.Left(Ada, Home, Farm, BaseLeaveReason.BaseChanged), new BaseVisits.Entered(Ada, Farm, Home, P)], c);
        // the base removed under her (its altar taken away): she stands in no base, and the base is gone
        c = BaseVisits.Diff(last, [At(Ada, BaseId.None)], false, exists: _ => false);
        Assert.Equal<BaseVisits.Change>([new BaseVisits.Left(Ada, Farm, BaseId.None, BaseLeaveReason.BaseChanged)], c);
    }

    [Fact]
    public void APlayerInGameWithoutAPositionThisLookHasNotLeft()
    {
        // review (0.2.0-dev.31.33): loading or a fast travel can leave a player without a position for a look
        var last = new Dictionary<EntityId, BaseId>();
        BaseVisits.Diff(last, [At(Ada, Home)], first: true);
        Assert.Empty(BaseVisits.Diff(last, [], false, unseen: [Ada]));
        Assert.Equal(Home, last[Ada]);
        Assert.Empty(BaseVisits.Diff(last, [At(Ada, Home)], false));  // back, in the same base: nothing
    }
}
