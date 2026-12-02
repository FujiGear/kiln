// SPDX-License-Identifier: MIT
using Kiln;

namespace ItemsReceivedTest;

/// <summary>
/// Items received and moves like a pickup (0.2.0-dev.32.11) on a dedicated lab server with one lab bot player (the lane's
/// lab script spawns it through tools/labbot). Waits for the bot, then, with two containers of the lab world:
///   A. the game's own pickup (its loot-all of a container, sent as a LootInteractionEvent the way a player's game or a
///      villager sends it): one ItemsReceivedEvent per item, Inventory from the container, Pickup, not a mod's; the game's
///      PickupEvent (ItemPickupEvent) with the same source;
///   B. Items.Move (default): one event, Inventory from the container, this mod's, no pickup notice, no ItemPickupEvent;
///   C. Items.Move with MoveOptions.AsPickup: the same move, and the game's pickup side effects: Pickup, an ItemPickupEvent
///      with the container as source; gear keeps its item entity, its level and rarity are in the event;
///   D. Items.Give into the player: Created, this mod's; with GiveOptions.Notify the game's notice too;
///   E. moves that do not commit (a dry run, a slot that changed) and a move out of the player: no event, no notice;
///   F. a loose item dropped at the bot's feet (Spawn.Item): the game's walk-over pickup, World (optional: the game only
///      collects it once the bot is in its range).
/// Prints "items-received-test: PASS|FAIL ..." lines and a summary.
/// </summary>
public sealed class ItemsReceivedTestMod : Mod
{
    private const string Me = "items-received-test";
    private int _pass, _fail;
    private readonly List<ItemsReceivedEvent> _got = new();
    private readonly List<ItemPickupEvent> _pickups = new();

    [Subscribe]
    private void OnReceived(ItemsReceivedEvent e)
    {
        _got.Add(e);
        Log.Info($"{Me}: event ItemsReceivedEvent {e}; slot {e.Slot} step {e.Step} level {e.Level} rarity {e.Rarity}");
    }

    [Subscribe(ReceiveCanceled = true)]
    private void OnPickup(ItemPickupEvent e)
    {
        _pickups.Add(e);
        Log.Info($"{Me}: event ItemPickupEvent receiver {e.Receiver} source {e.Source} item {e.ItemId:x8} x{e.Count} slot {e.SlotInventory}:{e.SlotIndex} hidden {e.HiddenInUi}");
    }

    public override void OnLoad()
    {
        Log.Info($"{Me} loaded");
        Gameplay.Enable();
        _ = RunAsync();
    }

    private void Check(bool ok, string what)
    {
        if (ok) _pass++;
        else _fail++;
        Log.Info($"{Me}: {(ok ? "PASS" : "FAIL")} {what}");
    }

    private async Task Steps(int n)
    {
        for (var i = 0; i < n; i++) await Context.Scheduler.NextTick();
    }

    private async Task RunAsync()
    {
        try
        {
            await Run();
        }
        catch (Exception e)
        {
            Check(false, $"unexpected exception: {e}");
        }
        Log.Info($"{Me}: done, {_pass} PASS, {_fail} FAIL");
    }

    private List<ItemsReceivedEvent> For(EntityId player, ItemId item) => _got.Where(e => e.Player == player && e.Item == item).ToList();
    private List<ItemPickupEvent> PickupsFor(EntityId player, ItemId item) =>
        _pickups.Where(p => p.Receiver == player && p.ItemId == item.Value).ToList();

    private static int Count(EntityId holder, ItemId item) => Items.Read(holder)?.Count(item) ?? -1;

    private async Task Run()
    {
        for (var i = 0; i < 3000 && !(World.Available && World.EntityCount > 1500 && Items.CanTransact); i++) await Steps(1);
        await Steps(50);
        Check(Items.ReceivedEventsAvailable, $"Items.ReceivedEventsAvailable ({Capabilities.Why("items.received")})");
        Check(Items.PickupMovesAvailable, $"Items.PickupMovesAvailable ({Capabilities.Why("items.move.pickup")})");
        Log.Info($"{Me}: waiting for the lab bot");
        EntityId player = default;
        for (var i = 0; i < 6000 && player.IsNone; i++)
        {
            player = Items.FindInventories(InventoryKinds.Players).FirstOrDefault(p => Items.Read(p) is { Initialized: true, IsPlayer: true });
            if (player.IsNone) await Steps(5);
        }
        Check(!player.IsNone, $"a player is in the world: {player}");
        if (player.IsNone) return;
        await Steps(50);  // the bot's character settles
        var containers = Items.FindInventories(InventoryKinds.Containers)
            .Select(c => Items.Read(c)).Where(c => c is { Initialized: true } && c.FreeSlots() >= 6)
            .OrderBy(c => c!.UsedSlots).Take(2).Select(c => c!.Entity).ToList();
        Check(containers.Count == 2, $"two containers with room: {string.Join(", ", containers)}");
        if (containers.Count < 2) return;
        var (chest, other) = (containers[0], containers[1]);
        var wood = Items.Lookup("Material_T1_Wood_Logs")?.Id ?? new ItemId(0x2b0cf1d5);
        var stone = Items.Lookup("Material_T1_Stone")?.Id ?? wood;
        var sword = Items.Lookup("Weapon_T1_1H_Sword_01")?.Id ?? new ItemId(0x43108313);
        Log.Info($"{Me}: player {player}, chest {chest}, other {other}, wood {wood}, stone {stone}, sword {sword}");

        await GameLootAll(player, chest, wood);
        await KilnMove(player, chest, wood, false);
        await KilnMove(player, chest, stone, true);
        await GearAsPickup(player, chest, sword);
        await Gives(player, wood);
        await NoCommit(player, chest, other, wood);
        await WalkOver(player, wood);
    }

    // A. the game's loot-all of a container into the bot (bypassing the interaction, as villagers' jobs do)
    private async Task GameLootAll(EntityId player, EntityId chest, ItemId wood)
    {
        var before = Items.Read(chest)!;
        var g = await Items.Give(chest, wood, 3);
        Check(g.Succeeded, $"A: 3 wood into the chest {chest}: {g}");
        await Steps(3);
        var expected = Items.Read(chest)!.Slots.Where(s => !s.IsEmpty).GroupBy(s => s.Item).ToDictionary(x => x.Key, x => x.Sum(s => s.Count));
        _got.Clear();
        _pickups.Clear();
        var playerWood = Count(player, wood);
        Gameplay.Inject.Loot(player, chest);
        await Steps(6);
        var chestAfter = Items.Read(chest)!;
        var moved = expected.ToDictionary(kv => kv.Key, kv => kv.Value - chestAfter.Count(kv.Key));
        Log.Info($"{Me}: A: loot-all moved [{string.Join(", ", moved.Select(kv => $"{kv.Key} x{kv.Value}"))}] (player wood {playerWood} -> {Count(player, wood)})");
        Check(moved.TryGetValue(wood, out var w) && w == 3, "A: the game's loot-all moved the 3 wood into the player");
        var mine = _got.Where(e => e.Player == player).ToList();
        Check(mine.Count == moved.Count(kv => kv.Value > 0) && moved.Where(kv => kv.Value > 0).All(kv => mine.Count(e => e.Item == kv.Key) == 1 &&
                  mine.First(e => e.Item == kv.Key).Count == kv.Value),
              $"A: one ItemsReceivedEvent per item the loot-all moved, with its count ({mine.Count} event(s))");
        Check(mine.All(e => e.Kind == ReceivedKind.Inventory && e.Source == chest && e.Pickup && e.Mod is null),
              "A: each from the container (Inventory), with the game's pickup notice, not a mod's");
        Check(PickupsFor(player, wood).Any(p => p.Source == chest), "A: the game's PickupEvent (ItemPickupEvent) for the wood, source = the container");
        Check(!string.IsNullOrEmpty(mine.FirstOrDefault()?.DisplayName), $"A: DisplayName '{mine.FirstOrDefault()?.DisplayName}'");
        // put back what the loot-all took that was the world's
        foreach (var (item, n) in moved.Where(kv => kv.Value > 0 && kv.Key != wood))
        {
            var t = await Items.Take(player, item, n);
            var b = await Items.Give(chest, item, n);
            if (!t.Succeeded || !b.Succeeded) Log.Warn($"{Me}: restoring {item} x{n}: {t}; {b}");
        }
        _ = before;
    }

    // B / C. Items.Move from the container into the player, default or like a pickup
    private async Task KilnMove(EntityId player, EntityId chest, ItemId item, bool asPickup)
    {
        var tag = asPickup ? "C" : "B";
        var g = await Items.Give(chest, item, 5, options: GiveOptions.NoMerge);
        Check(g.Succeeded && g.Changes.Count > 0, $"{tag}: 5 x {item} into the chest: {g}");
        if (!g.Succeeded || g.Changes.Count == 0) return;
        var slot = g.Changes[0].Slot;
        await Steps(3);
        _got.Clear();
        _pickups.Clear();
        var r = await Items.Move(chest, slot, player, 0, asPickup ? MoveOptions.AsPickup : MoveOptions.None);
        await Steps(3);
        Check(r.Status == ItemsStatus.Done && r.Done == 5 && r.Changes.Count >= 1,
              $"{tag}: the move itself: {r} (ledger {string.Join(", ", r.Changes.Select(c => $"{c.From}->{c.To} x{c.Amount}"))})");
        var mine = For(player, item);
        Check(mine.Count == 1 && mine[0].Count == 5 && mine[0].Kind == ReceivedKind.Inventory && mine[0].Source == chest,
              $"{tag}: one ItemsReceivedEvent of 5 from the container ({mine.Count} event(s): {string.Join("; ", mine)})");
        Check(mine.Count == 1 && mine[0].Mod == Me, $"{tag}: the event names this mod ({mine.FirstOrDefault()?.Mod})");
        var notices = PickupsFor(player, item);
        if (asPickup)
        {
            Check(mine.Count == 1 && mine[0].Pickup, "C: the event says the game's pickup notice was sent");
            Check(notices.Count >= 1 && notices.All(p => p.Source == chest) && notices.Sum(p => p.Count) == 5,
                  $"C: the game's PickupEvent: {notices.Count} ItemPickupEvent(s), source the container, 5 in all");
        }
        else
        {
            Check(mine.Count == 1 && !mine[0].Pickup, "B: a default move sends no pickup notice");
            Check(notices.Count == 0, $"B: no ItemPickupEvent for a default move ({notices.Count})");
        }
        var back = await Items.Take(player, item, 5);
        if (!back.Succeeded) Log.Warn($"{Me}: {tag}: taking the 5 back: {back}");
    }

    // C (gear). A piece of gear moved like a pickup keeps its item entity; the event carries its level and rarity
    private async Task GearAsPickup(EntityId player, EntityId chest, ItemId sword)
    {
        var g = await Items.Give(chest, sword, 1, new Gear(Level: 5, Rarity: ItemRarity.Rare));
        Check(g.Succeeded && g.Changes.Count == 1, $"C gear: a level 5 Rare sword into the chest: {g}");
        if (!g.Succeeded || g.Changes.Count == 0) return;
        var entity = g.Changes[0].ItemEntity;
        await Steps(3);
        _got.Clear();
        _pickups.Clear();
        var r = await Items.Move(chest, g.Changes[0].Slot, player, 0, MoveOptions.AsPickup);
        await Steps(3);
        Check(r.Status == ItemsStatus.Done && r.Changes.Count == 1 && r.Changes[0].ItemEntity == entity, $"C gear: moved with its item entity: {r}");
        var mine = For(player, sword);
        Check(mine.Count == 1 && mine[0].ItemEntity == entity && mine[0].Pickup && mine[0].Source == chest,
              $"C gear: one event with the same item entity {entity}, Pickup, from the container ({string.Join("; ", mine)})");
        Check(mine.Count == 1 && mine[0].Level == 5 && mine[0].Rarity == ItemRarity.Rare, $"C gear: level {mine.FirstOrDefault()?.Level}, rarity {mine.FirstOrDefault()?.Rarity}");
        Check(PickupsFor(player, sword).Any(p => p.Source == chest), "C gear: the game's PickupEvent for the sword, source = the container");
        var back = await Items.Take(player, sword, 1);
        if (!back.Succeeded) Log.Warn($"{Me}: gear: taking it back: {back}");
    }

    // D. Items.Give into the player: Created, this mod's; Notify adds the game's notice
    private async Task Gives(EntityId player, ItemId wood)
    {
        _got.Clear();
        _pickups.Clear();
        var g = await Items.Give(player, wood, 2);
        await Steps(3);
        var plain = For(player, wood);
        Check(g.Succeeded && plain.Count == 1 && plain[0].Count == 2 && plain[0].Kind == ReceivedKind.Created && plain[0].Mod == Me && !plain[0].Pickup,
              $"D: Items.Give: one event, Created, this mod's, no notice ({string.Join("; ", plain)})");
        _got.Clear();
        _pickups.Clear();
        var n = await Items.Give(player, wood, 2, options: GiveOptions.Notify);
        await Steps(3);
        var notified = For(player, wood);
        Check(n.Succeeded && notified.Count == 1 && notified[0].Pickup && notified[0].Kind == ReceivedKind.Created,
              $"D: Items.Give with Notify: Pickup ({string.Join("; ", notified)})");
        Check(PickupsFor(player, wood).Count >= 1, "D: Notify: the game's PickupEvent");
        var back = await Items.Take(player, wood, 4);
        if (!back.Succeeded) Log.Warn($"{Me}: D: taking the 4 back: {back}");
    }

    // E. what does not commit, and a move out of the player: no event, no notice
    private async Task NoCommit(EntityId player, EntityId chest, EntityId other, ItemId wood)
    {
        var g = await Items.Give(chest, wood, 4, options: GiveOptions.NoMerge);
        if (!g.Succeeded || g.Changes.Count == 0)
        {
            Check(false, $"E: 4 wood into the chest: {g}");
            return;
        }
        var slot = g.Changes[0].Slot;
        await Steps(3);
        _got.Clear();
        _pickups.Clear();
        var dry = await Items.Move(chest, slot, player, 0, MoveOptions.AsPickup | MoveOptions.DryRun);
        var empty = Items.Read(chest)!.Slots.FirstOrDefault(s => s.IsEmpty && s.Slot != slot)?.Slot ?? slot;
        var changed = await Items.Move(chest, empty, player, 0, MoveOptions.AsPickup);
        await Steps(3);
        Check(dry.Status == ItemsStatus.Done && dry.DryRun && Count(chest, wood) >= 4, $"E: a dry run like a pickup says it would move ({dry})");
        Check(changed.Status is ItemsStatus.SlotChanged or ItemsStatus.Invalid, $"E: an empty slot like a pickup: {changed.Status}");
        Check(For(player, wood).Count == 0 && PickupsFor(player, wood).Count == 0, "E: neither sent an event or a pickup notice");
        // into the player, then out of it again into another container: only the first is received by the player
        var into = await Items.Move(chest, slot, player);
        var inv = Items.Read(player)!.Slots.FirstOrDefault(s => s.Item == wood && !s.IsEmpty);
        _got.Clear();
        var out_ = inv is null ? null : await Items.Move(player, inv.Slot, other);
        await Steps(3);
        Check(into.Succeeded && out_ is { Succeeded: true } && _got.All(e => e.Player != player),
              $"E: a move out of the player into another container: no event for the player ({out_})");
        if (out_ is { Succeeded: true }) await Items.Take(other, wood, out_.Done);
    }

    // F. the game's walk-over pickup of a loose item at the bot's feet: World (optional: only when the game collects it)
    private async Task WalkOver(EntityId player, ItemId wood)
    {
        if (World.Position(player) is not { } at)
        {
            Log.Info($"{Me}: F: SKIP no position for the player");
            return;
        }
        _got.Clear();
        _pickups.Clear();
        EntityId drop;
        try
        {
            drop = await Spawn.Item(wood.Value, 2, at);
        }
        catch (Exception e)
        {
            Log.Info($"{Me}: F: SKIP Spawn.Item refused: {e.Message}");
            return;
        }
        for (var i = 0; i < 250 && For(player, wood).Count == 0; i++) await Steps(1);
        var mine = For(player, wood);
        if (mine.Count == 0)
        {
            Log.Info($"{Me}: F: SKIP the game did not collect the loose item {drop} within 250 steps (the walk-over range needs a moving player?)");
            return;
        }
        Check(mine.Count == 1 && mine[0].Kind == ReceivedKind.World && mine[0].Source == drop && mine[0].Pickup && mine[0].Mod is null,
              $"F: the game's walk-over pickup: World from the loose item {drop}, Pickup, not a mod's ({string.Join("; ", mine)})");
        await Items.Take(player, wood, mine.Sum(e => e.Count));
    }
}
