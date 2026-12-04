// SPDX-License-Identifier: MIT
// Entity holds (EntityHolds.cs; since 0.2.0-dev.32.16) without a game: what kiln.net.holds is told when mods hold one
// entity (a player sees it only when every holding mod names them), a mod's holds going when it unloads, the bound of
// 1024 entities, a refusal of kiln.net leaving the book as it was, and the arguments refused before any table is read.
using Xunit;

namespace Kiln;

public sealed class EntityHoldsTests
{
    private sealed class Target : INetHoldTarget
    {
        public readonly Dictionary<EntityId, EntityId[]> Held = new();
        public readonly List<string> Calls = [];
        public int Rc;

        public int Hold(EntityId entity, IReadOnlyList<EntityId> seenBy)
        {
            Calls.Add($"hold {entity.Value} [{string.Join(",", seenBy.Select(p => p.Value))}]");
            if (Rc != 0) return Rc;
            Held[entity] = [.. seenBy];
            return 0;
        }

        public int Release(EntityId entity)
        {
            Calls.Add($"release {entity.Value}");
            return Held.Remove(entity) ? 0 : 4;
        }
    }

    private static readonly EntityId Chest = new(700), Altar = new(600), Ann = new(2), Bo = new(3), Cy = new(4);

    [Fact]
    public void AHoldNamesWhoSeesTheEntityAndReleaseLetsItGo()
    {
        var t = new Target();
        var book = new NetHoldBook(t);
        var r = book.Hold("mod-a", Chest, [Bo, Ann]);
        Assert.True(r.Ok);
        Assert.Null(r.Reason);
        Assert.Equal(Chest, r.Entity);
        Assert.Equal(new[] { Ann, Bo }, t.Held[Chest]);   // in id order
        Assert.True(book.IsHeld(Chest));
        Assert.Equal(new[] { Ann, Bo }, book.SeenBy(Chest));
        Assert.True(book.Hold("mod-a", Chest, []).Ok);     // replaces the mod's earlier hold: now nobody sees it
        Assert.Empty(t.Held[Chest]);
        Assert.False(book.Release("mod-b", Chest));        // another mod's release does not touch it
        Assert.True(book.Release("mod-a", Chest));
        Assert.False(t.Held.ContainsKey(Chest));
        Assert.False(book.IsHeld(Chest));
        Assert.Null(book.SeenBy(Chest));
        Assert.False(book.Release("mod-a", Chest));
    }

    [Fact]
    public void APlayerSeesAnEntityOnlyWhenEveryModThatHoldsItNamesThem()
    {
        var t = new Target();
        var book = new NetHoldBook(t);
        book.Hold("mod-a", Altar, [Ann, Bo]);
        book.Hold("mod-b", Altar, [Bo, Cy]);
        Assert.Equal(new[] { Bo }, t.Held[Altar]);
        book.Release("mod-b", Altar);                       // mod-a's hold stands on its own again
        Assert.Equal(new[] { Ann, Bo }, t.Held[Altar]);
        book.Hold("mod-b", Altar, []);
        book.Hold("mod-b", Chest, [Cy]);
        book.ReleaseAll("mod-b");                           // mod-b unloaded
        Assert.Equal(new[] { Ann, Bo }, t.Held[Altar]);
        Assert.False(t.Held.ContainsKey(Chest));
        book.ReleaseAll("mod-a");
        Assert.Empty(t.Held);
        Assert.False(book.IsHeld(Altar));
    }

    [Fact]
    public void AtMost1024EntitiesAreHeldAndARefusalChangesNothing()
    {
        var t = new Target();
        var book = new NetHoldBook(t);
        for (uint i = 1; i <= 1024; i++) Assert.True(book.Hold("mod-a", new EntityId(10_000 + i), []).Ok);
        var full = book.Hold("mod-a", Chest, []);
        Assert.False(full.Ok);
        Assert.Equal("1024 entities are held already", full.Reason);
        Assert.False(book.IsHeld(Chest));
        Assert.True(book.Hold("mod-b", new EntityId(10_001), [Ann]).Ok);  // an entity held already may be held again

        // kiln.net refuses: the book stays as it was
        var t2 = new Target();
        var book2 = new NetHoldBook(t2);
        book2.Hold("mod-a", Altar, [Ann]);
        t2.Rc = 3;
        var off = book2.Hold("mod-a", Altar, [Bo]);
        Assert.False(off.Ok);
        Assert.Contains("net.entity_hold", off.Reason);
        Assert.Equal(new[] { Ann }, book2.SeenBy(Altar));
        var other = book2.Hold("mod-b", Chest, []);
        Assert.False(other.Ok);
        Assert.False(book2.IsHeld(Chest));
        t2.Rc = 5;
        Assert.Equal("1024 entities are held already", book2.Hold("mod-b", Chest, []).Reason);
        t2.Rc = 0;
        book2.Clear();                                      // the world stopped: kiln.net let go of its own
        Assert.False(book2.IsHeld(Altar));
    }

    [Fact]
    public void BadArgumentsAreRefusedBeforeAnyTableIsRead()
    {
        Assert.Throws<ArgumentException>(() => NetEntityHolds.Hold(EntityId.None));
        var many = Enumerable.Range(1, 65).Select(i => new EntityId((uint)(100 + i))).ToList();
        Assert.Throws<ArgumentException>(() => NetEntityHolds.Hold(Chest, many));
        Assert.Equal("net.entity_hold", NetEntityHolds.Capability);
    }
}
