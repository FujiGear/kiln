// SPDX-License-Identifier: MIT
// Lab only. /pt commands, typed by lab bots (tools/labbot: bot.command("pt ...")), drive Kiln.PlayerHostility and
// Kiln.Gameplay's protection on a dedicated lab server, and print "protect-test: PASS|FAIL|INFO ..." lines.
// Input actions are written into the calling bot's PlayerInput in Post (World.WriteRaw), the way a client's input lands
// before the next step, so kiln.gameplay reads them in its Pre exactly as it reads a real client's.
// Offsets: server 26430253 (sigdb gameplay-protect / gameplay, and the reflection of PlayerInput); lab use only.
using System.Runtime.InteropServices;
using Kiln;

namespace ProtectTest;

public sealed unsafe class ProtectTestMod : Mod
{
    // PlayerInput (+0x08 = ClientPlayerInputData) and ServerConsumedPlayerInput
    private const int TrVersion = 0x08, TrSource = 0x0c, TrTarget = 0x10, TrFrom = 0x14, TrTo = 0x1c, TrType = 0x24, TrFlags = 0x25,
        TrAmount = 0x26, ScTr = 0x20;
    private const int SortVersion = 0x70, SortTarget = 0x74, ScSort = 0x24;
    private const int DepTarget = 0x100, DepEnable = 0x104, DepVersion = 0x108, ScDep = 0x48;
    private const int AltBase = 0x214, AltVersion = 0x218, AltType = 0x21c, ScAlt = 0x84;
    private const int BarVersion = 0x68, BarIndex = 0x6c, Digital = 0x3b0;

    private int _pass, _fail;
    private readonly List<Action> _post = [];
    private readonly List<(ulong Due, Action Check)> _checks = [];
    private ulong _step;
    private IDisposable? _cmd;
    private ObjectProtectionHandle? _lock;
    private ZoneHandle? _zone;
    private readonly List<string> _events = [];
    private int _hurtPvp, _hurtAll;
    private (EntityId Bot, EntityId Target, ulong Until, ulong Bits, int Phase)? _mash;

    public override void OnLoad()
    {
        _cmd = Commands.Register("pt", Run, CommandPermission.Admin,
            usage: "status | players | pvp on|off [a b] | ff on|off | census | god <e> on|off | sel <i> | mash <steps> <bitsHex> <target> | chest [n] | take <chest> [type flags] | put <chest> | lock <chest> [admins] [slots..] | unlock | zone <kindsHex> <denyHex> | unzone | sort <chest> | deposit <chest> 0|1 | altar <e> <type> | kind <e> | interact <host> | summary",
            description: "protect-test (lab)");
        Context.Tick.Post += (in TickInfo t) => Post(t.Step);
        Events.On<EntityHurtEvent>(e =>
        {
            _hurtAll++;
            if (e.Attacker.IsPlayer && e.Target.IsPlayer) _hurtPvp++;
            if (e.Attacker.IsPlayer || e.Target.IsPlayer)
                Info($"EntityHurtEvent attacker {e.Attacker} source {e.Source} target {e.Target} part {e.Part} amount {e.Amount} (game {e.OriginalAmount}) health before {e.HealthBefore}");
        });
        Events.On<ContainerTransferEvent>(e => Note($"ContainerTransferEvent player {e.Player} from {e.From} slot {e.FromSlot} to {e.To} slot {e.ToSlot} item {e.ItemId:x8} x{e.Count} {e.How} kind {e.Kind} canceled {e.Canceled} object {e.DeniedByObject} '{e.ObjectName}' zone {e.DeniedByZone}"), receiveCanceled: true);
        Events.On<ContainerActionEvent>(e => Note($"ContainerActionEvent player {e.Player} container {e.Container} {e.Action} enable {e.Enable} canceled {e.Canceled} object {e.DeniedByObject} zone {e.DeniedByZone}"), receiveCanceled: true);
        Events.On<AltarActionEvent>(e => Note($"AltarActionEvent player {e.Player} altar {e.Altar} {e.Action} at {e.Position} canceled {e.Canceled} object {e.DeniedByObject} zone {e.DeniedByZone}"), receiveCanceled: true);
        Events.On<InteractEvent>(e => Note($"InteractEvent guest {e.Guest} host {e.Host} offer {e.OfferId} kind {e.Kind} canceled {e.Canceled} object {e.DeniedByObject} zone {e.DeniedByZone} injected {e.Injected}"), receiveCanceled: true);
        Events.On<InteractionResultEvent>(e => Note($"InteractionResultEvent guest {e.Guest} host {e.Host} accepted {e.Accepted}"));
        Events.On<BuildEvent>(e => Note($"BuildEvent {e.Kind} player {e.Player} target {e.Target} outcome {e.Outcome} zone {e.DeniedByZone}"));
        Info($"loaded; PlayerHostility {PlayerHostility.Status}; gameplay rows {Row("gameplay.transfer")}, {Row("gameplay.container_ops")}, {Row("gameplay.altar_actions")}, {Row("gameplay.kinds")}, {Row("gameplay.objects")}");
    }

    public override void OnUnload() => _cmd?.Dispose();

    private static string Row(string name) => $"{name} {(Capabilities.Is(name) ? "on" : Capabilities.Why(name))}";
    private void Info(string s) => Log.Info("protect-test: INFO " + s);
    private void Note(string s)
    {
        lock (_events) _events.Add(s);
        Log.Info("protect-test: EVENT " + s);
    }
    private void Check(bool ok, string what)
    {
        if (ok) _pass++; else _fail++;
        Log.Info($"protect-test: {(ok ? "PASS" : "FAIL")} {what}");
    }
    private void Later(int steps, Action a) => _checks.Add((_step + (ulong)steps, a));

    private void Post(ulong step)
    {
        _step = step;
        Action[] now;
        lock (_post)
        {
            now = [.. _post];
            _post.Clear();
        }
        foreach (var a in now)
            try { a(); } catch (Exception e) { Log.Warn($"protect-test: post action threw {e.Message}"); }
        for (var i = _checks.Count - 1; i >= 0; i--)
            if (_checks[i].Due <= step)
            {
                var c = _checks[i].Check;
                _checks.RemoveAt(i);
                try { c(); } catch (Exception e) { Log.Warn($"protect-test: check threw {e.Message}"); }
            }
        if (_mash is { } m)
        {
            var on = step < m.Until && m.Phase % 2 == 0;  // one step pressed, one released (a tapped button)
            var b = World.ReadBytes(m.Bot, "PlayerInput");
            if (b != null)
            {
                var cur = BitConverter.ToUInt64(b, Digital);
                World.WriteRaw(m.Bot, "PlayerInput", Digital, on ? cur | m.Bits : cur & ~m.Bits);
            }
            _mash = step < m.Until ? m with { Phase = m.Phase + 1 } : null;
            if (_mash == null) Info($"mash ended: health of {m.Target} {Health(m.Target)}");
        }
    }

    private static int? Health(EntityId e)
    {
        var h = Combat.GetHealth(e);
        return h?.Current;
    }

    private static uint NextVersion(EntityId player, int piOffset, int scOffset)
    {
        var pi = World.ReadBytes(player, "PlayerInput")!;
        var sc = World.ReadBytes(player, "ServerConsumedPlayerInput")!;
        return Math.Max(BitConverter.ToUInt32(pi, piOffset), BitConverter.ToUInt32(sc, scOffset)) + 1;
    }

    private static int Stack(EntityId owner) => Items.Read(owner)?.Slots.Where(s => !s.Item.IsNone).Sum(s => s.Count) ?? -1;

    private static InventorySlot? FirstUsed(EntityId owner) => Items.Read(owner)?.Slots.FirstOrDefault(s => !s.Item.IsNone && !s.IsEquipped && s.Category == InventoryCategory.Generic)
                                                              ?? Items.Read(owner)?.Slots.FirstOrDefault(s => !s.Item.IsNone);

    private EntityId[] Bots() => Players.All.Select(p => p.Entity).OrderBy(e => e.Value).ToArray();

    private void Run(CommandContext c)
    {
        var a = c.Args;
        var me = c.Source.Player;
        EntityId E(int i) => new(uint.Parse(a[i]));
        switch (a.FirstOrDefault())
        {
            case "status":
            {
                var s = PlayerHostility.Status;
                var t = HostilityTable();
                var line = $"hostility {s} table {(t != null ? "yes" : "no")}";
                if (t != null)
                {
                    HStatus st = default;
                    st.Size = (uint)sizeof(HStatus);
                    t->GetStatus(&st);
                    line += $" attached {st.Attached} calls {st.Calls} hits {st.HitsMade} enemyMask 0x{st.EnemyMask:x4} attach [{st.AttachState[0]},{st.AttachState[1]},{st.AttachState[2]},{st.AttachState[3]},{st.AttachState[4]}]";
                }
                Info(line);
                Info($"gameplay rows {Row("gameplay.transfer")}, {Row("gameplay.container_ops")}, {Row("gameplay.altar_actions")}, {Row("gameplay.kinds")}, {Row("gameplay.objects")}, {Row("gameplay.objects.client")}, {Row("combat.pvp")}, {Row("combat.pvp.masks")}");
                c.Reply(line);
                return;
            }
            case "players":
                foreach (var p in Players.All) Info($"player {p.Entity} '{p.Name}' steam {p.SteamId} admin {p.IsAdmin} (known {p.IsAdminKnown}) health {Health(p.Entity)}");
                c.Reply(string.Join("; ", Players.All.Select(p => $"{p.Entity} {p.SteamId} {p.IsAdmin}")));
                return;
            case "pvp":
            {
                var bots = Bots();
                var x = a.Count > 3 ? E(2) : bots[0];
                var y = a.Count > 3 ? E(3) : bots[1];
                var on = a[1] == "on";
                PlayerHostility.SetGroup(x, on ? 1 : 0);
                PlayerHostility.SetGroup(y, on ? 2 : 0);
                if (on) PlayerHostility.SetHostile(1, 2);
                else PlayerHostility.Clear();
                var t = HostilityTable();
                if (t != null) t->Census(on ? 1u : 0u);
                Info($"pvp {a[1]}: {x} group {PlayerHostility.GroupOf(x)}, {y} group {PlayerHostility.GroupOf(y)}; hostile {PlayerHostility.IsHostile(x, y)}/{PlayerHostility.IsHostile(y, x)}; self {PlayerHostility.IsHostile(x, x)}");
                Check(PlayerHostility.IsHostile(x, y) == on && PlayerHostility.IsHostile(y, x) == on && !PlayerHostility.IsHostile(x, x),
                    $"IsHostile follows pvp {a[1]}");
                c.Reply($"pvp {a[1]}");
                return;
            }
            case "ff":
            {
                var bots = Bots();
                PlayerHostility.SetGroup(bots[0], 1);
                PlayerHostility.SetGroup(bots[1], 1);
                PlayerHostility.SetHostile(1, 1, a[1] == "on");
                Info($"friendly fire {a[1]}: hostile {PlayerHostility.IsHostile(bots[0], bots[1])}");
                c.Reply($"ff {a[1]}");
                return;
            }
            case "census":
            {
                var t = HostilityTable();
                if (t == null) { c.Reply("no table"); return; }
                var rows = new HRow[512];
                uint n = 0;
                fixed (HRow* p = rows) t->CensusRows(p, 512, &n);
                string[] names = ["isEnemy", "isFriend", "filterFriends", "filterFaction", "hasFaction"];
                for (var i = 0; i < n && i < 512; i++)
                {
                    var r = rows[i];
                    var info = Abilities.Programs.Info(r.Program);
                    Info($"census {names[Math.Min(r.Native, 4u)]} program 0x{r.Program:x8} ({info?.Guid}) site 0x{r.Site:x8}: {r.Calls} call(s), {r.Players} with a player among the tested entities");
                }
                Info($"census: {n} row(s); hurt events player-on-player {_hurtPvp}, all {_hurtAll}");
                c.Reply($"census {n}");
                return;
            }
            case "god":
                Combat.SetInvulnerable(E(1), a[2] == "on");
                Info($"god {a[1]} {a[2]}");
                c.Reply("god");
                return;
            case "hurt":
                c.Reply($"pvp {_hurtPvp} all {_hurtAll}");
                Info($"hurt events: player-on-player {_hurtPvp}, all {_hurtAll}");
                return;
            case "health":
                c.Reply($"{Health(E(1))}");
                return;
            case "sel":
            {
                var idx = byte.Parse(a[1]);
                _post.Add(() =>
                {
                    var b = World.ReadBytes(me, "PlayerInput")!;
                    var ver = BitConverter.ToUInt32(b, BarVersion) + 1;
                    World.WriteRaw(me, "PlayerInput", BarIndex, idx);
                    World.WriteRaw(me, "PlayerInput", BarVersion, ver);
                });
                c.Reply($"sel {idx}");
                return;
            }
            case "mash":
            {
                var steps = ulong.Parse(a[1]);
                var bits = Convert.ToUInt64(a[2], 16);
                var target = E(3);
                _mash = (me, target, _step + steps, bits, 0);
                Info($"mash {me} -> {target} for {steps} steps bits {bits:x}: target health {Health(target)}, pvp events so far {_hurtPvp}");
                c.Reply("mash");
                return;
            }
            case "chest":
            {
                var n = a.Count > 1 ? int.Parse(a[1]) : 50;
                var at = World.Position(me) ?? throw new CommandException("no position");
                var pos = new WorldPosition(at.X + 2, at.Y, at.Z);
                _ = SpawnChest(pos, n);
                c.Reply("chest");
                return;
            }
            case "take":
            case "put":
            {
                var chest = E(1);
                var take = a[0] == "take";
                var type = a.Count > 2 ? byte.Parse(a[2]) : (byte)2;  // All
                var flags = a.Count > 3 ? byte.Parse(a[3]) : (byte)0;
                var expect = a.Count > 4 ? a[4] : "";
                var from = take ? chest : me;
                var slot = FirstUsed(from) ?? throw new CommandException($"{from} holds nothing");
                var before = (Chest: Stack(chest), Me: Stack(me));
                _post.Add(() =>
                {
                    var v = NextVersion(me, TrVersion, ScTr);
                    World.WriteRaw(me, "PlayerInput", TrSource, 0u);
                    World.WriteRaw(me, "PlayerInput", TrTarget, take ? me.Value : chest.Value);
                    World.WriteRaw(me, "PlayerInput", TrFrom, slot.Slot.Value);
                    World.WriteRaw(me, "PlayerInput", TrTo, 0ul);
                    World.WriteRaw(me, "PlayerInput", TrType, type);
                    World.WriteRaw(me, "PlayerInput", TrFlags, flags);
                    World.WriteRaw(me, "PlayerInput", TrAmount, (ushort)1);
                    World.WriteRaw(me, "PlayerInput", TrVersion, v);
                    Info($"{a[0]}: wrote transfer v{v} slot {slot.Slot.Inventory}:{slot.Slot.Index} ({slot.Count}) type {type} flags {flags}; chest {before.Chest}, player {before.Me}");
                });
                Later(4, () =>
                {
                    var after = (Chest: Stack(chest), Me: Stack(me));
                    var moved = after.Chest != before.Chest;
                    var sc = World.ReadBytes(me, "ServerConsumedPlayerInput")!;
                    Info($"{a[0]} result: chest {before.Chest} -> {after.Chest}, player {before.Me} -> {after.Me}; consumed v{BitConverter.ToUInt32(sc, ScTr)}");
                    if (expect == "moved") Check(moved, $"{a[0]} {chest}: the items moved");
                    if (expect == "stayed") Check(!moved && after.Me == before.Me, $"{a[0]} {chest}: the items stayed (refused)");
                });
                c.Reply(a[0]);
                return;
            }
            case "lock":
            {
                var chest = E(1);
                var admins = a.Count > 2 && a[2] == "1";
                IReadOnlyCollection<int>? slots = a.Count > 3 ? a.Skip(3).Select(int.Parse).ToArray() : null;
                _lock?.Dispose();
                _lock = Gameplay.ProtectObject(new ProtectedObject
                {
                    Entity = chest, Name = "protect-test chest", AllowAdmins = admins, Slots = slots,
                    Deny = GameplayActions.Interact | GameplayActions.Loot | GameplayActions.Transfer | GameplayActions.Break | GameplayActions.Altar,
                });
                Info($"lock {chest}: id {_lock.Id} active {_lock.Active} admins {admins} slots {(slots == null ? "all" : string.Join(",", slots))}; protections {Gameplay.ProtectedObjects.Count}");
                c.Reply($"lock {_lock.Id}");
                return;
            }
            case "unlock":
                _lock?.Dispose();
                Info($"unlock: active {_lock?.Active}");
                _lock = null;
                c.Reply("unlock");
                return;
            case "zone":
            {
                var at = World.Position(me) ?? throw new CommandException("no position");
                _zone?.Dispose();
                _zone = Gameplay.Protect(new ProtectionZone
                {
                    Name = "protect-test zone", Center = at, Radius = 12, AllowAdmins = false,
                    Kinds = (InteractionKinds)Convert.ToUInt32(a[1], 16), Deny = (GameplayActions)Convert.ToUInt32(a[2], 16),
                });
                Info($"zone {_zone.Id}: kinds {_zone.Zone.Kinds} deny {_zone.Zone.Deny} at {at}");
                c.Reply($"zone {_zone.Id}");
                return;
            }
            case "unzone":
                _zone?.Dispose();
                _zone = null;
                c.Reply("unzone");
                return;
            case "sort":
            case "deposit":
            {
                var chest = E(1);
                var sort = a[0] == "sort";
                var enable = !sort && a.Count > 2 && a[2] == "1";
                _post.Add(() =>
                {
                    if (sort)
                    {
                        var v = NextVersion(me, SortVersion, ScSort);
                        World.WriteRaw(me, "PlayerInput", SortTarget, chest.Value);
                        World.WriteRaw(me, "PlayerInput", SortVersion, v);
                        Info($"sort: wrote v{v} for {chest}");
                    }
                    else
                    {
                        var v = NextVersion(me, DepVersion, ScDep);
                        World.WriteRaw(me, "PlayerInput", DepTarget, chest.Value);
                        World.WriteRaw(me, "PlayerInput", DepEnable, enable ? (byte)1 : (byte)0);
                        World.WriteRaw(me, "PlayerInput", DepVersion, v);
                        Info($"deposit: wrote v{v} for {chest} enable {enable}");
                    }
                });
                c.Reply(a[0]);
                return;
            }
            case "altar":
            {
                var target = E(1);
                var type = byte.Parse(a[2]);
                _post.Add(() =>
                {
                    var v = NextVersion(me, AltVersion, ScAlt);
                    World.WriteRaw(me, "PlayerInput", AltBase, target.Value);
                    World.WriteRaw(me, "PlayerInput", AltType, type);
                    World.WriteRaw(me, "PlayerInput", AltVersion, v);
                    Info($"altar: wrote v{v} base {target} type {type}");
                });
                Later(4, () =>
                {
                    var sc = World.ReadBytes(me, "ServerConsumedPlayerInput")!;
                    Info($"altar result: consumed v{BitConverter.ToUInt32(sc, ScAlt)}");
                });
                c.Reply("altar");
                return;
            }
            case "kind":
                Info($"kind of {a[1]}: {Gameplay.KindOf(E(1))}");
                c.Reply($"{Gameplay.KindOf(E(1))}");
                return;
            case "interact":
            {
                var host = E(1);
                var rt = World.ReadBytes(host, "InteractionOfferRuntime");
                var offer = rt is { Length: >= 44 } ? BitConverter.ToUInt32(rt, 40) : 0u;
                Gameplay.Inject.Interact(me, host, offer);
                Info($"interact: injected guest {me} host {host} offer {offer}");
                c.Reply("interact");
                return;
            }
            case "summary":
                Log.Info($"protect-test: SUMMARY {_pass} passed, {_fail} failed; hurt player-on-player {_hurtPvp}, all {_hurtAll}");
                c.Reply($"{_pass} {_fail}");
                return;
            default:
                throw new CommandException("pt: unknown subcommand (see usage)");
        }
    }

    private async Task SpawnChest(WorldPosition pos, int n)
    {
        try
        {
            var chest = await Spawn.Entity("Prop_Decoration_T1_Storage_24", pos, 0, new SpawnOptions { Tag = "protect-test", Flags = SpawnFlags.Transient });
            await Context.Scheduler.NextTick();
            await Context.Scheduler.NextTick();
            var r = await Items.Give(chest, "Ammo_T1_Arrow_Scrap_lvl10", n);
            await Context.Scheduler.NextTick();
            Info($"chest {chest} at {pos}: give {r}; kind {Gameplay.KindOf(chest)}; holds {Stack(chest)}; slots {string.Join(",", Items.Read(chest)?.Slots.Where(s => !s.Item.IsNone).Select(s => $"{s.Slot.Inventory}:{s.Slot.Index}x{s.Count}") ?? [])}");
        }
        catch (Exception e)
        {
            Log.Warn($"protect-test: chest failed: {e}");
        }
    }

    // ---- kiln.combat.hostility's table (lab: the census and the attach states are not in the mod API) ----
    [StructLayout(LayoutKind.Sequential)]
    private struct HStatus
    {
        public uint Size;
        public byte Natives, Masks, AreaQueries, Attached;
        public uint HostilePairs, Grouped, Owners, Reserved;
        public ulong HitsMade, Calls;
        public fixed uint AttachState[5];
        public uint EnemyMask;
        public fixed byte Reason[256];
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct HRow
    {
        public uint Native, Program, Site, Calls, Players, Reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct HTable
    {
        public uint HeaderSize, HeaderVersion;
        public nint SetGroup, SetHostile, ClearOwner, IsHostile;
        public delegate* unmanaged[Cdecl]<HStatus*, int> GetStatus;
        public nint GroupOf;
        public delegate* unmanaged[Cdecl]<uint, int> Census;
        public delegate* unmanaged[Cdecl]<HRow*, uint, uint*, int> CensusRows;
    }

    private static HTable* HostilityTable() => Services.Get<HTable>("kiln.combat.hostility", 1);
}
