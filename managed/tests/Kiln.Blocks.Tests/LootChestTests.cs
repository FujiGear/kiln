// SPDX-License-Identifier: MIT
// Loot chests (LootChests, since 0.2.0-dev.32.16) with no game: the policy and what is kept of it, refill timing, the lock's
// payment taken exactly once, the record's round trip through kiln.saves' entity data across a restart, and the rows'
// exact inputs. The game is a fake (LootFakeWorld); persistence runs on Kiln.Saves' real entity table over its tests'
// stand-in for kiln.spawn (TestWorld).
using System.Text.Json;
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln;

[CollectionDefinition("loot chests", DisableParallelization = true)]
public sealed class LootChestCollection;

/// <summary>The game as the rules see it: chests, players' items, transactions that commit when the test says so.</summary>
internal sealed class LootFakeWorld : ILootChestWorld
{
    internal sealed class Chest
    {
        public bool Ready = true;
        public int Capacity = 20;
        public readonly List<(ItemId Item, int Count, int Level, int Rarity)> Stacks = [];
        public bool Empty => Stacks.Count == 0;
    }

    private sealed record Pending(bool Take, EntityId Target, ItemId Item, int Count, LootChestRecord.StackData? Stack, TaskCompletionSource<ItemsResult> Done);

    public long Clock = 1_000_000;
    public readonly Dictionary<uint, Chest> Chests = new();
    public readonly Dictionary<(uint Player, uint Item), int> Held = new();
    public readonly Dictionary<uint, (string Name, bool Gear)> Catalog = new();
    public readonly Dictionary<string, LootPlan> Tables = new(StringComparer.OrdinalIgnoreCase);
    public readonly HashSet<string> Unloaded = new(StringComparer.Ordinal);
    public readonly Dictionary<uint, EntityId> Protections = new();
    public readonly List<(EntityId Player, string Text, bool Ok)> Told = [];
    public readonly List<KilnEvent> Posted = [];
    public readonly List<string> Lines = [];
    public readonly List<(EntityId Player, ItemId Item, int Count)> Takes = [];
    public readonly List<(EntityId Chest, LootChestRecord.StackData Stack)> Gives = [];
    public bool ProtectFails;
    /// <summary>Transactions answer at once (a completed task), else when <see cref="Commit"/> runs.</summary>
    public bool Instant = true;
    /// <summary>The next gives answer this instead of going in (a temporary failure).</summary>
    public ItemsStatus? GiveFails;
    private readonly List<Pending> _pending = [];
    private readonly Dictionary<Task<ItemsResult>, ItemsResult> _committed = new();
    private readonly Dictionary<Task<ItemsResult>, TaskCompletionSource<ItemsResult>> _sources = new();
    private uint _nextProtection = 40;

    public long Now => Clock;
    public bool OwnerLoaded(string mod) => !Unloaded.Contains(mod);

    public LootChestProbe Probe(EntityId chest) =>
        Chests.TryGetValue(chest.Value, out var c) ? new LootChestProbe(true, c.Ready, c.Empty) : LootChestProbe.NotAChest("no container there");

    public string ChestName(EntityId chest) => Chests.ContainsKey(chest.Value) ? "Small Chest" : "";
    public bool ItemKnown(ItemId item) => Catalog.ContainsKey(item.Value);
    public string ItemName(ItemId item) => Catalog.TryGetValue(item.Value, out var i) ? i.Name : $"item {item}";
    public int Count(EntityId player, ItemId item) => Held.GetValueOrDefault((player.Value, item.Value));
    public ulong SteamOf(EntityId player) => 76561190000000000UL + player.Value;

    public Task<ItemsResult> Take(EntityId player, ItemId item, int count)
    {
        Takes.Add((player, item, count));
        return Submit(new Pending(true, player, item, count, null, new TaskCompletionSource<ItemsResult>()));
    }

    public Task<ItemsResult> Give(EntityId chest, LootChestRecord.StackData stack)
    {
        Gives.Add((chest, stack));
        return Submit(new Pending(false, chest, new ItemId(stack.Item), stack.Count, stack, new TaskCompletionSource<ItemsResult>()));
    }

    private Task<ItemsResult> Submit(Pending p)
    {
        if (Instant) return Task.FromResult(Apply(p));
        _pending.Add(p);
        _sources[p.Done.Task] = p.Done;
        return p.Done.Task;
    }

    /// <summary>The game commits what was submitted: the result is visible to a peek (TryResult) before the task completes.</summary>
    public void Commit()
    {
        foreach (var p in _pending) _committed[p.Done.Task] = Apply(p);
        _pending.Clear();
    }

    /// <summary>The next-step callbacks: committed tasks complete.</summary>
    public void Complete()
    {
        foreach (var (task, r) in _committed.ToList())
            _sources[task].TrySetResult(r);
    }

    private ItemsResult Apply(Pending p)
    {
        ItemsResult R(ItemsStatus s, int done) => new(s, p.Target, p.Item, p.Count, done, [], s.ToString(), 0, 1, false);
        if (p.Take)
        {
            var key = (p.Target.Value, p.Item.Value);
            var have = Held.GetValueOrDefault(key);
            if (have < p.Count) return R(ItemsStatus.NotEnough, 0);
            Held[key] = have - p.Count;
            return R(ItemsStatus.Done, p.Count);
        }
        if (GiveFails is { } fail) return R(fail, 0);
        if (!Chests.TryGetValue(p.Target.Value, out var chest)) return R(ItemsStatus.NoInventory, 0);
        if (chest.Stacks.Count >= chest.Capacity) return R(ItemsStatus.NoRoom, 0);
        chest.Stacks.Add((p.Item, p.Count, p.Stack!.Level, p.Stack.Rarity));
        return R(ItemsStatus.Done, p.Count);
    }

    public bool TryResult(Task<ItemsResult> transaction, out ItemsResult result)
    {
        if (transaction.IsCompleted)
        {
            result = transaction.Result;
            return true;
        }
        return _committed.TryGetValue(transaction, out result!);
    }

    public IReadOnlyList<LootChestRolled>? Roll(LootChestRecord.PolicyData policy, Random random, out string? why) =>
        LootChestRolls.Roll(policy, random, Tables.GetValueOrDefault, Info, name => Catalog.Where(c => c.Value.Name == name).Select(c => Info(new ItemId(c.Key))).FirstOrDefault(), out why);

    private ItemInfo? Info(ItemId id) => Catalog.TryGetValue(id.Value, out var i)
        ? new ItemInfo(id, i.Name, i.Name, 99, default, ItemRarity.Common, i.Gear, 1, 30, 0, 0, Guid.Empty)
        : null;

    public uint Protect(EntityId chest)
    {
        if (ProtectFails) return 0;
        var id = ++_nextProtection;
        Protections[id] = chest;
        return id;
    }

    public void Unprotect(uint protection) => Protections.Remove(protection);
    public bool Holding(uint protection) => Protections.ContainsKey(protection);
    public void Tell(EntityId player, string text, bool ok) => Told.Add((player, text, ok));
    public void Post(KilnEvent e) => Posted.Add(e);
    public void Log(LogLevel level, string text) => Lines.Add($"{level}: {text}");

    public uint ProtectionOf(EntityId chest) => Protections.Where(p => p.Value == chest).Select(p => p.Key).SingleOrDefault();
}

/// <summary>Records kept in memory, as kiln.saves keeps them for a live chest.</summary>
internal sealed class LootMemStore(LootFakeWorld world) : ILootChestStore
{
    public readonly Dictionary<uint, string> Records = new();
    public bool Persistent = true;
    /// <summary>kiln.saves cannot vouch for any live chest now (kiln.spawn cannot tell for a moment).</summary>
    public bool HoldsOff;

    public bool Set(EntityId chest, string? json)
    {
        if (json is null) return Records.Remove(chest.Value) | true;
        if (!Persistent) return false;
        Records[chest.Value] = json;
        return true;
    }

    public string? Get(EntityId chest) => Records.GetValueOrDefault(chest.Value);
    public bool Holds(EntityId chest) => !HoldsOff && Records.ContainsKey(chest.Value) && world.Chests.ContainsKey(chest.Value);
    public IReadOnlyList<EntityId> Entities() => Records.Keys.Select(k => new EntityId(k)).ToList();
    public int Waiting => 0;
}

[Collection("loot chests")]
public sealed class LootChestTests
{
    private static readonly ItemId Scrap = new(0x1001), Lockpick = new(0x1002), Sword = new(0x1003), Gone = new(0x1fff);
    private static readonly EntityId ChestA = new(2001), ChestB = new(2002), Alice = new(5), Bob = new(6);

    private readonly LootFakeWorld world = new();
    private readonly LootMemStore store;
    private readonly LootChestCore core;

    public LootChestTests()
    {
        world.Catalog[Scrap.Value] = ("Material_Scrap", false);
        world.Catalog[Lockpick.Value] = ("Lockpick", false);
        world.Catalog[Sword.Value] = ("Sword_T2", true);
        world.Chests[ChestA.Value] = new LootFakeWorld.Chest();
        world.Chests[ChestB.Value] = new LootFakeWorld.Chest();
        store = new LootMemStore(world);
        core = new LootChestCore(world, store, new Random(7));
    }

    private static LootChestPolicy Loot(int refill = 0, LootChestLock? lk = null, int count = 3) => new()
    {
        Entries = [new LootChestEntry { Item = Scrap, CountMin = count }],
        RefillSeconds = refill,
        Lock = lk,
    };

    private static LootChestLock Pick(int amount = 1, LootChestLockMode mode = LootChestLockMode.OneShot, string? hint = null) =>
        new() { Item = Lockpick, Amount = amount, Mode = mode, Hint = hint };

    private void Check(int times = 1)
    {
        for (var i = 0; i < times; i++) core.Tick(check: true);
    }

    private void Empty(EntityId chest) => world.Chests[chest.Value].Stacks.Clear();

    // ---- the policy and what is kept ----

    [Theory]
    [InlineData(ItemsStatus.UnknownItem)]
    [InlineData(ItemsStatus.NoRoom)]
    public void A_resumed_large_fill_reports_losses_without_wrapping_the_event(ItemsStatus status)
    {
        var record = new LootChestRecord { Owner = "m", Policy = LootChestRecord.FromPolicy(Loot()),
            Fill = new() { Lost = int.MaxValue - 1, Stacks = [new() { Item = Scrap.Value, Name = "Scrap", Count = 3 }] } };
        core.Loaded(ChestA, record.ToJson());
        world.GiveFails = status;
        core.Tick(check: false);
        Assert.Equal(int.MaxValue, Assert.Single(world.Posted.OfType<LootChestFilledEvent>()).Lost);
        Assert.Contains(world.Lines, s => s.Contains("2147483649 did not fit"));
    }

    [Fact]
    public void Large_loot_policies_are_accepted_and_rolled()
    {
        var policy = new LootChestPolicy
        {
            Entries = Enumerable.Range(0, 257).Select(_ => new LootChestEntry { Item = Scrap }).ToArray(),
            Rolls = 65, Slots = 121, RefillSeconds = 30 * 24 * 3600 + 1,
            Lock = Pick(hint: new string('x', 201)),
        };
        Assert.True(core.Set(ChestA, policy, "m").Ok);
        var saved = core.Get(ChestA)!.Policy;
        Assert.Equal(257, saved.Entries!.Count);
        Assert.Equal(121, saved.Slots);
        Assert.Equal(201, saved.Lock!.Hint!.Length);
        Assert.Equal(policy.RefillSeconds, saved.RefillSeconds);
        var rolled = LootChestRolls.EntriesPlan(LootChestRecord.FromPolicy(saved)).Roll(new Random(1));
        Assert.Equal(257 * 65, rolled.Sum(s => s.Count));
    }

    public static TheoryData<string, LootChestPolicy> BadPolicies => new()
    {
        { "Entries[0].CountMin", new LootChestPolicy { Entries = [new LootChestEntry { Item = Scrap, CountMin = 0 }] } },
        { "Entries[0].CountMax", new LootChestPolicy { Entries = [new LootChestEntry { Item = Scrap, CountMin = 5, CountMax = 2 }] } },
        { "Entries[0].Chance", new LootChestPolicy { Entries = [new LootChestEntry { Item = Scrap, Chance = 1.5 }] } },
        { "Entries[0].Weight", new LootChestPolicy { Entries = [new LootChestEntry { Item = Scrap, Weight = -1 }] } },
        { "Entries[0].Item", new LootChestPolicy { Entries = [new LootChestEntry { Item = Gone }] } },
        { "Entries[0].Item", new LootChestPolicy { Entries = [new LootChestEntry { Item = ItemId.None }] } },
        { "Table", new LootChestPolicy { Entries = [new LootChestEntry { Item = Scrap }], Table = "m:t" } },
        { "Table", new LootChestPolicy { Table = "no-colon" } },
        { "Rolls", new LootChestPolicy { Rolls = 0 } },
        { "Slots", new LootChestPolicy { Slots = -1 } },
        { "GearLevel", new LootChestPolicy { GearLevel = 256 } },
        { "MaxRarity", new LootChestPolicy { MaxRarity = (ItemRarity)9 } },
        { "RefillSeconds", new LootChestPolicy { RefillSeconds = -1 } },
        { "Lock.Amount", new LootChestPolicy { Lock = new LootChestLock { Item = Lockpick, Amount = 0 } } },
        { "Lock.Item", new LootChestPolicy { Lock = new LootChestLock { Item = Gone } } },
        { "Lock.Mode", new LootChestPolicy { Lock = new LootChestLock { Item = Lockpick, Mode = (LootChestLockMode)7 } } },
        { "Entries", new LootChestPolicy { Entries = [new LootChestEntry { Item = Scrap, Weight = 0 }], Pick = LootPick.One } },
    };

    [Theory]
    [MemberData(nameof(BadPolicies))]
    public void A_policy_value_out_of_range_is_an_argument_exception_naming_the_field(string field, LootChestPolicy policy)
    {
        var e = Assert.Throws<ArgumentException>(() => core.Set(ChestA, policy, "m"));
        Assert.Contains($"LootChestPolicy.{field}:", e.Message);
        Assert.Empty(store.Records);
    }

    [Fact]
    public void Only_a_saved_container_takes_a_policy()
    {
        var notChest = core.Set(new EntityId(3000), Loot(), "m");
        Assert.Equal(LootChestStatus.NotAChest, notChest.Status);
        Assert.Equal("no container there", notChest.Reason);
        Assert.Equal(LootChestStatus.NotAChest, core.Set(Alice, Loot(), "m").Status);
        store.Persistent = false;
        var session = core.Set(ChestA, Loot(), "m");
        Assert.Equal(LootChestStatus.NotPersistent, session.Status);
        Assert.False(session.Ok);
        Assert.NotNull(session.Reason);
        Assert.Null(core.Get(ChestA));
    }

    [Fact]
    public void A_policy_set_is_kept_with_the_chest_and_read_back()
    {
        var policy = new LootChestPolicy
        {
            Entries = [new LootChestEntry { Item = Scrap, CountMin = 2, CountMax = 6, Chance = 0.5, Weight = 3 }, new LootChestEntry { Item = Sword }],
            Rolls = 2, Pick = LootPick.One, Slots = 4, MaxRarity = ItemRarity.Epic, GearLevel = 12, RefillSeconds = 600,
            Lock = Pick(2, LootChestLockMode.Repeating, "Bring two lockpicks"),
        };
        var r = core.Set(ChestA, policy, "treasure-mod");
        Assert.True(r.Ok, r.ToString());
        Assert.Null(r.Reason);
        Assert.True(store.Records.ContainsKey(ChestA.Value));
        var info = core.Get(ChestA)!;
        Assert.Equal("treasure-mod", info.Owner);
        Assert.Equal("Small Chest", info.DisplayName);
        Assert.Equal("Lockpick", info.LockItemDisplayName);
        Assert.True(info.Active);
        Assert.True(info.Locked);
        var back = info.Policy;
        Assert.Equal(2, back.Entries!.Count);
        Assert.Equal(policy.Entries[0], back.Entries[0]);
        Assert.Equal(policy.Entries[1], back.Entries[1]);
        Assert.Equal(policy with { Entries = back.Entries }, back);
        // a fresh core reads the same from the record alone (what a restart hands over)
        var again = new LootChestCore(world, store);
        Assert.Equal(policy with { Entries = back.Entries }, again.Get(ChestA)!.Policy with { Entries = back.Entries });
    }

    [Fact]
    public void The_record_reads_back_and_a_newer_format_is_refused()
    {
        var data = LootChestRecord.FromPolicy(Loot(60, Pick()));
        var json = new LootChestRecord { Owner = "m", Policy = data, Fills = 3, Unlocked = true, Unlocks = 2 }.ToJson();
        var back = LootChestRecord.Parse(json, out var why)!;
        Assert.Null(why);
        Assert.Equal(3, back.Fills);
        Assert.Equal(2, back.Unlocks);
        Assert.True(back.Unlocked);
        Assert.Equal(Loot(60, Pick()) with { Entries = null }, LootChestRecord.ToPolicy(back.Policy) with { Entries = null });
        var newer = JsonNode.Parse(json)!.AsObject();
        newer["v"] = 2;
        Assert.Null(LootChestRecord.Parse(newer.ToJsonString(), out why));
        Assert.Contains("format 2", why);
        Assert.Null(LootChestRecord.Parse("{", out why));
        Assert.NotNull(why);
    }

    [Fact]
    public void Clear_takes_the_policy_and_its_lock_off()
    {
        Assert.True(core.Set(ChestA, Loot(lk: Pick()), "m").Ok);
        Assert.Single(world.Protections);
        Assert.True(core.Clear(ChestA).Ok);
        Assert.Empty(world.Protections);
        Assert.Empty(store.Records);
        Assert.Null(core.Get(ChestA));
        Assert.Equal(LootChestStatus.NoPolicy, core.Clear(ChestA).Status);
        Assert.Equal(LootChestStatus.NoPolicy, core.RefillNow(ChestA).Status);
        Assert.Equal(LootChestStatus.NoPolicy, core.SetLocked(ChestA, false).Status);
    }

    // ---- fills and refills ----

    [Fact]
    public void An_empty_chest_fills_at_the_next_check_and_a_refill_of_zero_never_comes_again()
    {
        Assert.True(core.Set(ChestA, Loot(), "m").Ok);
        Assert.Equal(DateTimeOffset.FromUnixTimeSeconds(world.Clock), core.Get(ChestA)!.RefillDue);
        Check();
        Assert.Equal([(Scrap, 3, 0, -1)], world.Chests[ChestA.Value].Stacks);
        var info = core.Get(ChestA)!;
        Assert.Equal(1, info.Fills);
        Assert.Null(info.RefillDue);
        var filled = Assert.IsType<LootChestFilledEvent>(Assert.Single(world.Posted));
        Assert.Equal([new LootStack("Material_Scrap", 3)], filled.Stacks);
        Empty(ChestA);
        world.Clock += 10 * 24 * 3600;
        Check(3);
        Assert.True(world.Chests[ChestA.Value].Empty);
        Assert.Equal(1, core.Get(ChestA)!.Fills);
    }

    [Fact]
    public void A_chest_that_holds_something_fills_when_it_is_next_seen_empty()
    {
        world.Chests[ChestA.Value].Stacks.Add((Sword, 1, 1, 0));
        Assert.True(core.Set(ChestA, Loot(60), "m").Ok);
        Check();
        Assert.Equal(0, core.Get(ChestA)!.Fills);
        Empty(ChestA);
        Check();
        Assert.Equal(1, core.Get(ChestA)!.Fills);  // the first fill waits for no timer
    }

    [Fact]
    public void The_refill_timer_runs_from_the_check_that_sees_the_chest_empty()
    {
        Assert.True(core.Set(ChestA, Loot(60), "m").Ok);
        Check();
        Empty(ChestA);
        var seen = world.Clock;
        Check();
        var info = core.Get(ChestA)!;
        Assert.Equal(DateTimeOffset.FromUnixTimeSeconds(seen), info.EmptySince);
        Assert.Equal(DateTimeOffset.FromUnixTimeSeconds(seen + 60), info.RefillDue);
        world.Clock = seen + 59;
        Check();
        Assert.Equal(1, core.Get(ChestA)!.Fills);
        Assert.True(world.Chests[ChestA.Value].Empty);
        world.Clock = seen + 60;
        Check();
        info = core.Get(ChestA)!;
        Assert.Equal(2, info.Fills);
        Assert.Null(info.EmptySince);
        Assert.Equal(DateTimeOffset.FromUnixTimeSeconds(seen + 60), info.LastFill);
        Assert.False(world.Chests[ChestA.Value].Empty);
    }

    [Fact]
    public void Something_put_back_before_the_timer_ends_starts_it_again_at_the_next_empty()
    {
        Assert.True(core.Set(ChestA, Loot(60), "m").Ok);
        Check();
        Empty(ChestA);
        Check();  // seen empty at t
        world.Clock += 30;
        world.Chests[ChestA.Value].Stacks.Add((Sword, 1, 1, 0));
        Check();
        Assert.Null(core.Get(ChestA)!.EmptySince);
        world.Clock += 10;
        Empty(ChestA);
        var seen = world.Clock;
        Check();
        world.Clock = seen + 59;
        Check();
        Assert.Equal(1, core.Get(ChestA)!.Fills);
        world.Clock = seen + 60;
        Check();
        Assert.Equal(2, core.Get(ChestA)!.Fills);
    }

    [Fact]
    public void The_timer_counts_while_the_server_is_off()
    {
        Assert.True(core.Set(ChestA, Loot(600), "m").Ok);
        Check();
        Empty(ChestA);
        Check();
        world.Clock += 3600;  // a restart much later: the same record, a new core
        var later = new LootChestCore(world, store, new Random(1));
        later.Tick(check: true);
        Assert.Equal(2, later.Get(ChestA)!.Fills);
    }

    [Fact]
    public void A_policy_waits_while_its_mod_is_not_loaded()
    {
        world.Unloaded.Add("m");
        Assert.True(core.Set(ChestA, Loot(lk: Pick()), "m").Ok);
        Check(2);
        Assert.True(world.Chests[ChestA.Value].Empty);
        Assert.Empty(world.Protections);
        Assert.False(core.Get(ChestA)!.Active);
        world.Unloaded.Clear();
        Check();
        Assert.Single(world.Protections);
        Assert.False(world.Chests[ChestA.Value].Empty);
    }

    [Fact]
    public void RefillNow_fills_at_the_next_check_whatever_the_timer_and_adds_to_what_is_there()
    {
        Assert.True(core.Set(ChestA, Loot(3600), "m").Ok);
        Check();
        Assert.True(core.RefillNow(ChestA).Ok);
        Assert.NotNull(core.Get(ChestA)!.RefillDue);
        Check();
        Assert.Equal(2, world.Chests[ChestA.Value].Stacks.Count);
        Assert.Equal(2, core.Get(ChestA)!.Fills);
        Assert.True(core.Set(ChestB, new LootChestPolicy { Lock = Pick() }, "m").Ok);
        Assert.Equal(LootChestStatus.NoPolicy, core.RefillNow(ChestB).Status);
    }

    [Fact]
    public void Slots_cap_the_stacks_and_gear_gets_the_level_and_a_rarity_up_to_the_rarest()
    {
        var p = new LootChestRecord.PolicyData { Slots = 2, GearLevel = 15, MaxRarity = (int)ItemRarity.Rare };
        var rolled = new List<LootChestRolled>
        {
            new(Scrap, "Material_Scrap", 4, false), new(Sword, "Sword_T2", 1, true), new(Lockpick, "Lockpick", 2, false),
            new(Sword, "Sword_T2", 1, true), new(Scrap, "Material_Scrap", 9, false),
        };
        for (var seed = 0; seed < 50; seed++)
        {
            var chosen = LootChestCore.Choose(p, rolled, new Random(seed));
            Assert.Equal(2, chosen.Count);
            foreach (var s in chosen)
                if (s.Gear)
                {
                    Assert.Equal(15, s.Level);
                    Assert.InRange(s.Rarity, 0, (int)ItemRarity.Rare);
                }
                else
                {
                    Assert.Equal(0, s.Level);
                    Assert.Equal(-1, s.Rarity);
                }
        }
        var all = LootChestCore.Choose(new LootChestRecord.PolicyData { GearLevel = 15 }, rolled, new Random(1));
        Assert.Equal(5, all.Count);
        Assert.All(all, s => Assert.Equal(-1, s.Rarity));
    }

    [Fact]
    public void A_failed_give_keeps_the_same_roll_and_an_item_that_left_the_game_is_skipped()
    {
        world.Instant = false;
        Assert.True(core.Set(ChestA, new LootChestPolicy
        {
            Entries = [new LootChestEntry { Item = Scrap, CountMin = 1, CountMax = 1000 }, new LootChestEntry { Item = Lockpick }],
        }, "m").Ok);
        Check();
        Assert.Single(world.Gives);
        var first = world.Gives[0].Stack.Count;
        world.GiveFails = ItemsStatus.NoInventory;
        world.Commit();
        core.Tick(check: false);
        core.Tick(check: false);
        Assert.Single(world.Gives);  // held until the next check
        world.GiveFails = null;
        Check();
        Assert.Equal(2, world.Gives.Count);
        Assert.Equal(first, world.Gives[1].Stack.Count);  // the same stack, not a new roll
        world.GiveFails = ItemsStatus.UnknownItem;
        world.Commit();
        core.Tick(check: false);
        Assert.Equal(3, world.Gives.Count);  // skipped: on to the lockpick
        world.GiveFails = null;
        world.Commit();
        core.Tick(check: false);
        var info = core.Get(ChestA)!;
        Assert.Equal(1, info.Fills);
        Assert.False(info.Filling);
        Assert.Equal(first, Assert.IsType<LootChestFilledEvent>(Assert.Single(world.Posted)).Lost);
    }

    [Fact]
    public void A_fill_waits_while_its_table_is_not_loaded()
    {
        Assert.True(core.Set(ChestA, new LootChestPolicy { Table = "loot-mod:ruins" }, "m").Ok);
        Check(2);
        Assert.True(world.Chests[ChestA.Value].Empty);
        Assert.Single(world.Lines, l => l.Contains("no loaded mod has the loot table loot-mod:ruins"));
        world.Tables["loot-mod:ruins"] = new LootPlan
        {
            Label = "ruins", Entries = [new LootPlan.Entry("Sword_T2", 1, 1, 1, 1)],
        };
        Check();
        Assert.Equal(Sword, Assert.Single(world.Chests[ChestA.Value].Stacks).Item);
    }

    [Fact]
    public void Rolls_resolve_entries_by_id_and_tables_by_name()
    {
        var entries = LootChestRecord.FromPolicy(new LootChestPolicy { Entries = [new LootChestEntry { Item = Scrap, CountMin = 2 }], Rolls = 3 });
        var r = LootChestRolls.Roll(entries, new Random(1), _ => null, id => id == Scrap ? Info(Scrap, "Material_Scrap", false) : null, _ => null, out var why);
        Assert.Null(why);
        Assert.Equal([new LootChestRolled(Scrap, "Material_Scrap", 6, false)], r);
        var missing = LootChestRolls.Roll(entries, new Random(1), _ => null, _ => null, _ => null, out why);
        Assert.Null(missing);
        Assert.Contains("no item", why);
        var table = new LootChestRecord.PolicyData { Table = "a:b" };
        var plan = new LootPlan { Label = "b", Entries = [new LootPlan.Entry("Sword_T2", 1, 1, 1, 1)] };
        r = LootChestRolls.Roll(table, new Random(1), id => id == "a:b" ? plan : null, _ => null, n => n == "Sword_T2" ? Info(Sword, n, true) : null, out why);
        Assert.Equal([new LootChestRolled(Sword, "Sword_T2", 1, true)], r);
    }

    private static ItemInfo Info(ItemId id, string name, bool gear) => new(id, name, name, 99, default, ItemRarity.Common, gear, 1, 30, 0, 0, Guid.Empty);

    // ---- the lock: no item, no open; paid exactly once ----

    [Fact]
    public void A_locked_chest_is_held_shut_and_never_filled_while_its_lock_cannot_be_held()
    {
        world.ProtectFails = true;
        Assert.True(core.Set(ChestA, Loot(lk: Pick()), "m").Ok);
        Check(3);
        Assert.True(world.Chests[ChestA.Value].Empty);
        Assert.Single(world.Lines, l => l.Contains("its lock cannot be held"));
        world.ProtectFails = false;
        Check();
        Assert.Single(world.Protections);
        Assert.False(world.Chests[ChestA.Value].Empty);
    }

    [Fact]
    public void A_press_without_the_item_is_refused_with_the_hint_and_takes_nothing()
    {
        Assert.True(core.Set(ChestA, Loot(lk: Pick(2)), "m").Ok);
        world.Held[(Alice.Value, Lockpick.Value)] = 1;
        Assert.True(core.Press(ChestA, Alice, world.ProtectionOf(ChestA)));
        Assert.Empty(world.Takes);
        Assert.Equal((Alice, "Locked: needs 2 x Lockpick (you have 1)", false), Assert.Single(world.Told));
        var refused = Assert.IsType<LootChestRefusedEvent>(Assert.Single(world.Posted));
        Assert.Equal((2, 1), (refused.Need, refused.Have));
        Assert.True(core.Get(ChestA)!.Locked);
        // a mod's own hint; an empty one says nothing
        Assert.True(core.Set(ChestB, Loot(lk: Pick(2, hint: "")), "m").Ok);
        core.Press(ChestB, Alice, world.ProtectionOf(ChestB));
        core.Press(ChestB, Bob, world.ProtectionOf(ChestB));
        Assert.Single(world.Told);
        Assert.Equal(3, world.Posted.Count);
    }

    [Fact]
    public void A_press_with_the_item_pays_exactly_once_and_the_next_press_opens()
    {
        world.Instant = false;
        Assert.True(core.Set(ChestA, Loot(lk: Pick(2)), "m").Ok);
        var lockId = world.ProtectionOf(ChestA);
        world.Held[(Alice.Value, Lockpick.Value)] = 5;
        Assert.True(core.Press(ChestA, Alice, lockId));
        Assert.True(core.Press(ChestA, Alice, lockId));  // pressed again before the game committed: nothing more
        Assert.True(core.Get(ChestA)!.Unlocking);
        Assert.Equal(LootChestStatus.Busy, core.Set(ChestA, Loot(), "m").Status);
        Assert.Equal(LootChestStatus.Busy, core.Clear(ChestA).Status);
        Assert.Equal(LootChestStatus.Busy, core.SetLocked(ChestA, true).Status);
        world.Commit();
        core.Tick(check: false);
        world.Complete();
        core.Tick(check: false);
        core.Tick(check: true);
        Assert.Equal([(Alice, Lockpick, 2)], world.Takes);
        Assert.Equal(3, world.Held[(Alice.Value, Lockpick.Value)]);
        var info = core.Get(ChestA)!;
        Assert.False(info.Locked);
        Assert.Equal(1, info.Unlocks);
        Assert.Equal(76561190000000005UL, info.UnlockedBy);
        Assert.Empty(world.Protections);  // the next press opens it
        Assert.Single(world.Posted.OfType<LootChestUnlockedEvent>());
        Assert.Contains((Alice, "Unlocked: 2 x Lockpick used", true), world.Told);
        Assert.False(core.Press(ChestA, Alice, lockId));  // a late refusal of the old lock pays nothing
        Assert.Single(world.Takes);
        Assert.Equal(1, core.Payments);
    }

    [Fact]
    public void Two_players_pressing_at_once_pay_once()
    {
        world.Instant = false;
        Assert.True(core.Set(ChestA, Loot(lk: Pick()), "m").Ok);
        var lockId = world.ProtectionOf(ChestA);
        world.Held[(Alice.Value, Lockpick.Value)] = 1;
        world.Held[(Bob.Value, Lockpick.Value)] = 1;
        core.Press(ChestA, Alice, lockId);
        core.Press(ChestA, Bob, lockId);
        world.Commit();
        core.Tick(check: true);
        Assert.Equal([(Alice, Lockpick, 1)], world.Takes);
        Assert.Equal(1, world.Held[(Bob.Value, Lockpick.Value)]);
        Assert.Equal(1, core.Get(ChestA)!.Unlocks);
    }

    [Fact]
    public void A_take_that_finds_too_few_leaves_it_locked_and_the_player_can_pay_later()
    {
        world.Instant = false;
        Assert.True(core.Set(ChestA, Loot(lk: Pick()), "m").Ok);
        var lockId = world.ProtectionOf(ChestA);
        world.Held[(Alice.Value, Lockpick.Value)] = 1;
        core.Press(ChestA, Alice, lockId);
        world.Held[(Alice.Value, Lockpick.Value)] = 0;  // dropped it before the game ran the take
        world.Commit();
        core.Tick(check: false);
        Assert.True(core.Get(ChestA)!.Locked);
        Assert.Single(world.Posted.OfType<LootChestRefusedEvent>());
        world.Held[(Alice.Value, Lockpick.Value)] = 1;
        core.Press(ChestA, Alice, lockId);
        world.Commit();
        core.Tick(check: false);
        Assert.False(core.Get(ChestA)!.Locked);
        Assert.Equal(2, world.Takes.Count);
        Assert.Equal(1, core.Payments);
    }

    [Fact]
    public void A_repeating_lock_locks_again_with_every_refill_and_a_one_shot_lock_stays_open()
    {
        Assert.True(core.Set(ChestA, Loot(60, Pick(mode: LootChestLockMode.Repeating)), "m").Ok);
        Assert.True(core.Set(ChestB, Loot(60, Pick()), "m").Ok);
        Check();
        world.Held[(Alice.Value, Lockpick.Value)] = 10;
        core.Press(ChestA, Alice, world.ProtectionOf(ChestA));
        core.Press(ChestB, Alice, world.ProtectionOf(ChestB));
        Assert.Empty(world.Protections);
        Empty(ChestA);
        Empty(ChestB);
        Check();
        world.Clock += 60;
        Check();
        Assert.True(core.Get(ChestA)!.Locked);
        Assert.False(core.Get(ChestB)!.Locked);
        Assert.Equal(world.ProtectionOf(ChestA), Assert.Single(world.Protections).Key);
        core.Press(ChestA, Alice, world.ProtectionOf(ChestA));
        Assert.Equal(2, core.Get(ChestA)!.Unlocks);
        Assert.Equal(7, world.Held[(Alice.Value, Lockpick.Value)]);
    }

    [Fact]
    public void A_press_refused_by_another_protection_is_not_the_locks()
    {
        Assert.True(core.Set(ChestA, Loot(lk: Pick()), "m").Ok);
        world.Held[(Alice.Value, Lockpick.Value)] = 1;
        Assert.False(core.Press(ChestA, Alice, 999));
        Assert.False(core.Press(ChestB, Alice, world.ProtectionOf(ChestA)));
        Assert.Empty(world.Takes);
    }

    [Fact]
    public void SetLocked_opens_or_shuts_the_lock_without_a_payment()
    {
        Assert.True(core.Set(ChestA, Loot(lk: Pick()), "m").Ok);
        Assert.True(core.SetLocked(ChestA, false).Ok);
        Assert.Empty(world.Protections);
        Assert.Equal(0UL, core.Get(ChestA)!.UnlockedBy);
        Assert.NotNull(core.Get(ChestA)!.UnlockedAt);
        Assert.True(core.SetLocked(ChestA, true).Ok);
        Assert.Single(world.Protections);
        Assert.True(core.Set(ChestB, Loot(), "m").Ok);
        Assert.Equal(LootChestStatus.NoLock, core.SetLocked(ChestB, false).Status);
    }

    [Fact]
    public void A_protection_removed_elsewhere_is_made_again_at_the_next_check()
    {
        Assert.True(core.Set(ChestA, Loot(lk: Pick()), "m").Ok);
        world.Protections.Clear();  // the mod whose call made it unloaded
        Check();
        Assert.Single(world.Protections);
    }

    [Fact]
    public void A_payment_the_game_committed_is_recorded_at_the_save_and_applied_once()
    {
        world.Instant = false;
        Assert.True(core.Set(ChestA, Loot(lk: Pick()), "m").Ok);
        world.Held[(Alice.Value, Lockpick.Value)] = 1;
        core.Press(ChestA, Alice, world.ProtectionOf(ChestA));
        world.Commit();  // committed in the step; its callback has not run
        core.Staging();
        var saved = LootChestRecord.Parse(store.Records[ChestA.Value], out _)!;
        Assert.True(saved.Unlocked);
        Assert.Equal(1, saved.Unlocks);
        Assert.Empty(world.Posted);  // nothing runs inside the save's staging
        world.Complete();
        core.Tick(check: false);
        core.Tick(check: true);
        Assert.Equal(1, core.Get(ChestA)!.Unlocks);
        Assert.Single(world.Posted.OfType<LootChestUnlockedEvent>());
    }

    [Fact]
    public void A_fill_given_before_the_save_is_recorded_with_it()
    {
        world.Instant = false;
        Assert.True(core.Set(ChestA, new LootChestPolicy { Entries = [new LootChestEntry { Item = Scrap }, new LootChestEntry { Item = Lockpick }] }, "m").Ok);
        Check();
        world.Commit();
        core.Staging();
        var saved = LootChestRecord.Parse(store.Records[ChestA.Value], out _)!;
        Assert.Equal(1, saved.Fill!.Next);
        Assert.Single(world.Gives);  // a staging submits nothing
    }

    [Fact]
    public void A_chest_that_is_gone_is_dropped_with_its_lock()
    {
        Assert.True(core.Set(ChestA, Loot(lk: Pick()), "m").Ok);
        world.Chests.Remove(ChestA.Value);
        Check();
        Assert.Equal(0, core.LiveCount);
        Assert.Empty(world.Protections);
    }

    [Fact]
    public void A_chest_that_is_gone_is_not_taken_up_again_while_its_record_is_still_listed()
    {
        Assert.True(core.Set(ChestA, Loot(lk: Pick()), "m").Ok);
        world.Chests.Remove(ChestA.Value);  // kiln.saves has not let go of its record yet
        Check(3);
        Assert.Equal(0, core.LiveCount);
        Assert.Single(world.Lines, l => l.Contains("the chest is gone"));
        Assert.Null(core.Get(ChestA));
        Assert.Empty(world.Protections);
    }

    [Fact]
    public void A_payment_in_flight_is_applied_once_even_when_a_check_cannot_see_the_chest()
    {
        world.Instant = false;
        Assert.True(core.Set(ChestA, Loot(lk: Pick()), "m").Ok);
        world.Held[(Alice.Value, Lockpick.Value)] = 1;
        core.Press(ChestA, Alice, world.ProtectionOf(ChestA));
        store.HoldsOff = true;  // for a moment kiln.saves cannot say the record is the chest's
        Check();
        Assert.Single(world.Protections);  // still held shut: the payment is not answered yet
        world.Commit();
        core.Tick(check: false);
        store.HoldsOff = false;
        Check();
        var info = core.Get(ChestA)!;
        Assert.False(info.Locked);
        Assert.Equal(1, info.Unlocks);
        Assert.Equal(0, world.Held[(Alice.Value, Lockpick.Value)]);
        Assert.Single(world.Takes);
        Assert.Single(world.Posted.OfType<LootChestUnlockedEvent>());
    }

    // ---- the rows: exactly these inputs ----

    private static Func<string, Capability> Rows(Dictionary<string, CapabilityState> states, List<string> asked) => name =>
    {
        asked.Add(name);
        return new Capability(name, states.GetValueOrDefault(name, CapabilityState.Available), CapabilityReason.SymbolMissing, $"{name} is off", "test");
    };

    [Fact]
    public void The_rows_rest_on_their_inputs_and_nothing_else()
    {
        var asked = new List<string>();
        var all = Rows(new(), asked);
        var loot = LootChestRows.Base(LootChestSide.Server, true, all);
        Assert.Equal(CapabilityState.Available, loot.State);
        Assert.Equal(CapabilityState.Available, LootChestRows.Locks(loot, all).State);
        Assert.Equal(["kiln.items", "items.result_peek", "kiln.saves", "kiln.spawn", "gameplay.objects", "gameplay.intercept"], asked.Distinct());
        Assert.Equal(LootChestRows.Inputs.Concat(LootChestRows.LockInputs), asked.Distinct());
        foreach (var input in LootChestRows.Inputs)
        {
            var off = LootChestRows.Base(LootChestSide.Server, true, Rows(new() { [input] = CapabilityState.Unavailable }, []));
            Assert.Equal((CapabilityState.Unavailable, CapabilityReason.ServiceMissing), (off.State, off.Reason));
            Assert.Contains($"needs {input} ({input} is off)", off.Text);
            Assert.Equal(CapabilityState.Unavailable, LootChestRows.Locks(off, all).State);
        }
        foreach (var input in LootChestRows.LockInputs)
        {
            var row = Rows(new() { [input] = CapabilityState.Unavailable }, []);
            Assert.Equal(CapabilityState.Available, LootChestRows.Base(LootChestSide.Server, true, row).State);
            var locks = LootChestRows.Locks(LootChestRows.Base(LootChestSide.Server, true, row), row);
            Assert.Equal(CapabilityState.Unavailable, locks.State);
            Assert.Contains($"needs {input}", locks.Text);
        }
        var pending = LootChestRows.Base(LootChestSide.Server, true, Rows(new() { ["kiln.spawn"] = CapabilityState.Pending }, []));
        Assert.Equal((CapabilityState.Pending, CapabilityReason.Session), (pending.State, pending.Reason));
    }

    [Fact]
    public void The_rows_follow_the_side_and_kiln_saves_staging()
    {
        var all = Rows(new(), []);
        var joined = LootChestRows.Base(LootChestSide.Joined, true, all);
        Assert.Equal((CapabilityState.Unavailable, CapabilityReason.WrongSide), (joined.State, joined.Reason));
        var menu = LootChestRows.Base(LootChestSide.NoWorld, null, all);
        Assert.Equal((CapabilityState.Pending, CapabilityReason.Session), (menu.State, menu.Reason));
        Assert.Equal(CapabilityState.Available, LootChestRows.Base(LootChestSide.Server, null, all).State);  // kiln.saves not started yet
        var old = LootChestRows.Base(LootChestSide.Server, false, all);
        Assert.Equal((CapabilityState.Unavailable, CapabilityReason.ServiceOlder), (old.State, old.Reason));
        Assert.StartsWith($"needs {LootChests.Capability}:", LootChestRows.Locks(joined, all).Text);
    }

    [Fact]
    public void Results_say_why()
    {
        var ok = new LootChestResult(ChestA, LootChestStatus.Ok, "ignored");
        Assert.True(ok.Ok);
        Assert.Null(ok.Reason);
        var busy = new LootChestResult(ChestA, LootChestStatus.Busy, null);
        Assert.False(busy.Ok);
        Assert.Equal("Busy", busy.Reason);
        Assert.Contains("Busy", busy.ToString());
    }
}

/// <summary>The record's round trip through Kiln.Saves' entity table: staged with the save, matched to the chest after a
/// restart (a new entity id at the same place), dropped when the chest is destroyed.</summary>
[Collection("loot chests")]
public sealed class LootChestPersistenceTests : IDisposable
{
    private static readonly Guid ChestTemplate = Guid.Parse("00000007-0000-0000-0000-00000000c4e5");
    private static readonly ItemId Scrap = new(0x1001), Lockpick = new(0x1002);
    private static readonly EntityId Alice = new(5);

    private readonly ServiceEntityData.IStore? _previous = ServiceEntityData.Store;
    private readonly IKilnBackend _backend = Backend.Current;
    private readonly Capture _log = new();

    private sealed class Capture : IKilnBackend
    {
        public readonly List<string> Lines = [];
        public string Version => "test";
        public bool IsTickThread => true;
        public bool HasFeature(string name) => false;
        public void Log(ulong owner, LogLevel level, string text) => Lines.Add(text);
        public nint Service(string name, uint version) => 0;
    }

    public LootChestPersistenceTests()
    {
        TestWorld.Reset();
        TestWorld.Templates[ChestTemplate] = new(3, 9, "Chest");
        Backend.Current = _log;
    }

    public void Dispose()
    {
        LootChestRuntime.ResetForTests();
        ServiceEntityData.Store = _previous;
        Backend.Current = _backend;
        TestWorld.Reset();
        TestWorld.Available = false;
    }

    private static LootFakeWorld Game(params uint[] chests)
    {
        var w = new LootFakeWorld();
        w.Catalog[Scrap.Value] = ("Material_Scrap", false);
        w.Catalog[Lockpick.Value] = ("Lockpick", false);
        foreach (var c in chests) w.Chests[c] = new LootFakeWorld.Chest();
        return w;
    }

    private static EntityId Place(uint id, double x = 120.5, double z = -40.25)
    {
        var e = new EntityId(id);
        TestWorld.World[id] = new SpawnLink.Ent(e, ChestTemplate, null, new WorldPosition(x, 31, z), 90);
        return e;
    }

    private static JsonObject Saved(EntityTable table) =>
        JsonNode.Parse(table.Stage(new Dictionary<string, JsonSerializerOptions>()).Single(b => b.mod == LootChestCore.Scope).data)!.AsObject();

    [Fact]
    public void A_policy_and_its_state_come_back_with_the_chest_after_a_restart()
    {
        var before = new EntityTable();
        ServiceEntityData.Store = new ServiceEntities(before);
        var chest = Place(2100);
        var game = Game(2100);
        var core = LootChestRuntime.StartForTests(game, new Random(3));
        Assert.True(core.Set(chest, new LootChestPolicy
        {
            Entries = [new LootChestEntry { Item = Scrap, CountMin = 4 }], RefillSeconds = 900,
            Lock = new LootChestLock { Item = Lockpick, Amount = 1 },
        }, "treasure-mod").Ok);
        core.Tick(check: true);
        game.Held[(Alice.Value, Lockpick.Value)] = 1;
        core.Press(chest, Alice, game.ProtectionOf(chest));
        Assert.False(core.Get(chest)!.Locked);
        var bundle = Saved(before);
        Assert.True(bundle["strict"]!.GetValue<bool>());
        Assert.Single(bundle["entities"]!.AsArray());

        // the restart: a new process, the chest loads with another id at the same place
        TestWorld.World.Clear();
        var after = new EntityTable();
        ServiceEntityData.Store = new ServiceEntities(after);
        var game2 = Game(2207);
        var core2 = LootChestRuntime.StartForTests(game2, new Random(3));
        after.Absorb(LootChestCore.Scope, bundle);
        after.StartMatching();
        after.Tick();
        after.HandOverServiceValues();
        Assert.Equal(1, core2.Waiting);  // the world has not loaded the chest yet
        Assert.Equal(0, core2.LiveCount);
        var again = Place(2207);
        var info = core2.Get(again)!;  // a lookup matches the chest that loaded at the recorded place
        Assert.Equal(0, core2.Waiting);
        core2.Tick(check: true);
        Assert.Equal("treasure-mod", info.Owner);
        Assert.Equal(900, info.Policy.RefillSeconds);
        Assert.Equal(Lockpick, info.Policy.Lock!.Item);
        Assert.False(info.Locked);  // paid before the restart: still open
        Assert.Equal(1, info.Unlocks);
        Assert.Equal(1, info.Fills);  // filled before: no second first fill
        Assert.Empty(game2.Gives);
    }

    [Fact]
    public void A_locked_chest_is_locked_again_after_a_restart_and_a_fill_in_progress_goes_on_where_it_was()
    {
        var before = new EntityTable();
        ServiceEntityData.Store = new ServiceEntities(before);
        var chest = Place(2100);
        var game = Game(2100);
        game.Instant = false;
        var core = LootChestRuntime.StartForTests(game, new Random(3));
        Assert.True(core.Set(chest, new LootChestPolicy
        {
            Entries = [new LootChestEntry { Item = Scrap, CountMin = 2 }, new LootChestEntry { Item = Lockpick, CountMin = 5 }],
            Lock = new LootChestLock { Item = Lockpick },
        }, "m").Ok);
        core.Tick(check: true);
        game.Commit();
        core.Staging();  // the save: the first stack is in, the second not yet
        var bundle = Saved(before);

        TestWorld.World.Clear();
        var after = new EntityTable();
        ServiceEntityData.Store = new ServiceEntities(after);
        var game2 = Game(2300);
        var core2 = LootChestRuntime.StartForTests(game2, new Random(99));
        Place(2300);
        after.Absorb(LootChestCore.Scope, bundle);
        after.StartMatching();
        after.Tick();
        after.HandOverServiceValues();
        var chest2 = new EntityId(2300);
        Assert.True(core2.Get(chest2)!.Locked);
        Assert.Single(game2.Protections);  // held shut from the moment it is matched
        core2.Tick(check: true);
        var give = Assert.Single(game2.Gives);
        Assert.Equal((Lockpick.Value, 5), (give.Stack.Item, give.Stack.Count));  // the rest of the same roll
        Assert.Equal(1, core2.Get(chest2)!.Fills);
    }

    [Fact]
    public void A_destroyed_chest_takes_its_record_with_it()
    {
        var table = new EntityTable();
        ServiceEntityData.Store = new ServiceEntities(table);
        var chest = Place(2100);
        var game = Game(2100);
        var core = LootChestRuntime.StartForTests(game);
        Assert.True(core.Set(chest, new LootChestPolicy { Lock = new LootChestLock { Item = Lockpick } }, "m").Ok);
        Assert.Single(game.Protections);
        TestWorld.World.Remove(2100);
        game.Chests.Remove(2100);
        core.Tick(check: true);
        Assert.Equal(0, core.LiveCount);
        Assert.Empty(game.Protections);
        Assert.DoesNotContain(table.Stage(new Dictionary<string, JsonSerializerOptions>()),
            b => b.mod == LootChestCore.Scope && JsonNode.Parse(b.data)!["entities"]!.AsArray().Count > 0);
    }

    [Fact]
    public void A_chest_the_save_does_not_keep_takes_no_policy()
    {
        ServiceEntityData.Store = new ServiceEntities(new EntityTable());
        var session = Guid.Parse("00000007-0000-0000-0000-0000000005e5");
        TestWorld.Templates[session] = new(3, 1, "Session");  // known, kept by no save (no place of its own)
        TestWorld.World[2400] = new SpawnLink.Ent(new EntityId(2400), session, null, new WorldPosition(1, 2, 3), 0);
        var core = LootChestRuntime.StartForTests(Game(2400));
        Assert.Equal(LootChestStatus.NotPersistent, core.Set(new EntityId(2400), new LootChestPolicy { Entries = [new LootChestEntry { Item = Scrap }] }, "m").Status);
    }
}
