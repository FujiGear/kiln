// SPDX-License-Identifier: MIT
// Villagers.AppearedOrPresent (Living Legends #30): the villagers already there, then each arrival, once per handler and
// world. Over VillagerArrivals' seams (a fake roster, clock and world session).
using Xunit;

namespace Kiln.CreaturesTests;

public sealed class VillagerArrivalTests
{
    private sealed class Fake
    {
        public long Now = 10_000, World = 1;
        public readonly List<Villager> Here = [];
        public int Scans;
        public bool Unreadable;  // the next look fails (World.Find while a world loads: "the entity count kept growing")

        public VillagerArrivals Arrivals() => new()
        {
            NowMs = () => Now,
            Session = () => World,
            Scan = () =>
            {
                Scans++;
                if (!Unreadable) return Here.ToList();
                Unreadable = false;
                return null;
            },
        };

        public Villager Add(uint entity, uint npc = 0)
        {
            var v = new Villager(new EntityId(entity), npc == 0 ? 0xabc00000u + entity : npc);
            Here.Add(v);
            return v;
        }
    }

    private static (VillagerArrivals.Handler H, List<uint> Got) Handler()
    {
        var got = new List<uint>();
        return (new VillagerArrivals.Handler(v => got.Add(v.Entity.Value)), got);
    }

    [Fact]
    public void Those_already_there_first_then_each_arrival_once()
    {
        var w = new Fake();
        var a = w.Arrivals();
        w.Add(11);
        w.Add(12);
        var (h, got) = Handler();
        a.Pump([h], _ => true);
        Assert.Equal([11u, 12u], got);
        a.Pump([h], _ => true);
        Assert.Equal([11u, 12u], got);  // nothing new
        w.Add(13);                       // a spawn, or a villager streamed in
        w.Now += VillagerArrivals.ScanMs;
        a.Pump([h], _ => true);
        Assert.Equal([11u, 12u, 13u], got);
    }

    [Fact]
    public void A_villager_that_goes_and_comes_back_is_raised_again()
    {
        var w = new Fake();
        var a = w.Arrivals();
        var v = w.Add(21);
        var (h, got) = Handler();
        a.Pump([h], _ => true);
        w.Here.Remove(v);  // streamed out as the player left
        w.Now += VillagerArrivals.ScanMs;
        a.Pump([h], _ => true);
        w.Here.Add(v);     // and in again
        w.Now += VillagerArrivals.ScanMs;
        a.Pump([h], _ => true);
        Assert.Equal([21u, 21u], got);
    }

    [Fact]
    public void A_handler_subscribed_later_gets_its_own_pass_at_once()
    {
        var w = new Fake();
        var a = w.Arrivals();
        w.Add(31);
        var (first, got1) = Handler();
        a.Pump([first], _ => true);
        w.Add(32);  // not scanned yet for the first handler
        var (late, got2) = Handler();
        a.Pump([first, late], _ => true);
        Assert.Equal([31u, 32u], got2);  // a fresh look for the new handler's pass
        Assert.Equal([31u, 32u], got1);  // the same look gives the first handler the new one
    }

    // Review of ll-api3: a look that fails is not a world without villagers. Read as one, every villager seemed to go, and
    // the next look raised them all again.
    [Fact]
    public void A_look_that_fails_raises_nobody_again()
    {
        var w = new Fake();
        var a = w.Arrivals();
        w.Add(71);
        w.Add(72);
        var (h, got) = Handler();
        a.Pump([h], _ => true);
        w.Unreadable = true;
        w.Now += VillagerArrivals.ScanMs;
        a.Pump([h], _ => true);
        Assert.Equal([71u, 72u], got);
        w.Add(73);
        w.Now += VillagerArrivals.ScanMs;  // the next look, a second later
        a.Pump([h], _ => true);
        Assert.Equal([71u, 72u, 73u], got);  // the new one, and nobody twice
    }

    [Fact]
    public void The_next_world_starts_over()
    {
        var w = new Fake();
        var a = w.Arrivals();
        w.Add(41);
        var (h, got) = Handler();
        a.Pump([h], _ => true);
        w.Here.Clear();
        w.World++;  // a hosted world loaded again: the same entity id may name a villager again
        w.Add(41);
        a.Pump([h], _ => true);
        Assert.Equal([41u, 41u], got);
    }

    [Fact]
    public void Another_villager_on_a_reused_entity_id_is_a_new_one()
    {
        var w = new Fake();
        var a = w.Arrivals();
        var v = w.Add(51, npc: 0x1111);
        var (h, got) = Handler();
        a.Pump([h], _ => true);
        w.Here.Remove(v);
        w.Add(51, npc: 0x2222);
        w.Now += VillagerArrivals.ScanMs;
        a.Pump([h], _ => true);
        Assert.Equal([51u, 51u], got);
    }

    [Fact]
    public void The_world_is_looked_at_about_once_a_second_and_a_removed_handler_gets_nothing_more()
    {
        var w = new Fake();
        var a = w.Arrivals();
        w.Add(61);
        var (h, got) = Handler();
        a.Pump([h], _ => true);
        var scans = w.Scans;
        for (var i = 0; i < 10; i++)
        {
            w.Now += 50;
            a.Pump([h], _ => true);
        }
        Assert.Equal(scans, w.Scans);
        w.Add(62);
        w.Now += VillagerArrivals.ScanMs;
        a.Pump([h], _ => false);  // taken off by an earlier handler of this pump
        Assert.Equal([61u], got);
    }
}
