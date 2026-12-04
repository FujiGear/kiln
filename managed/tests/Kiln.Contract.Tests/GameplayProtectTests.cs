// SPDX-License-Identifier: MIT
// Kiln.Gameplay's protection additions (kiln.gameplay.protect, mod API 0.2.30) on fake native tables: the enums' values,
// ProtectObject's checks and the struct it sends, handles, a mod's unload, KindOf, zone kinds, and the new events read
// from the native event (and an older DLL's shorter one); with no kiln.gameplay.protect at all, or a client action filter
// that throws, player-state events still come.
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln;
using Xunit;

namespace Kiln.Contract.Tests;

public sealed class ProtectionEnumTests
{
    [Fact]
    public void The_values_are_the_native_ones()
    {
        Assert.Equal(0x80u, (uint)GameplayActions.Transfer);
        Assert.Equal(0x100u, (uint)GameplayActions.Altar);
        Assert.Equal(0x200u, (uint)GameplayActions.Station);  // since 0.2.0-dev.32.17: KILN_GAMEPLAY_DENY_STATION
        Assert.Equal(0x7Fu, (uint)GameplayActions.All);  // unchanged: mods compiled against it keep its meaning
        Assert.Equal(3, (int)BuildOutcome.DeniedByObject);
        Assert.Equal([0u, 1u, 2u, 4u, 8u, 0x10u, 0x20u, 0x40u, 0x80u, 0x100u, 0x8000_0000u, 0xFFFF_FFFFu],
            Enum.GetValues<InteractionKinds>().Select(k => (uint)k).Order());
        Assert.Equal(["One", "Half", "All", "Amount"], Enum.GetNames<ContainerTransferHow>());
        Assert.Equal(["Sort", "AreaDeposit", "Upgrade"], Enum.GetNames<ContainerActionKind>());
        Assert.Equal(["Abandon", "Reclaim", "RemoveWater", "SetAsSpawn"], Enum.GetNames<AltarAction>());
        Assert.Equal(InteractionKinds.All, new ProtectionZone().Kinds);
        var o = new ProtectedObject { Entity = new EntityId(4000) };
        Assert.Equal(GameplayActions.Interact | GameplayActions.Loot | GameplayActions.Transfer | GameplayActions.Break, o.Deny);
        Assert.True(o.AllowAdmins);
        Assert.Null(o.Slots);
    }
}

[Collection("gameplay protect")]
public sealed unsafe class GameplayProtectTests : FakeTableTest
{
    private static readonly List<string> Calls = [];
    private static int _addRc;
    private static uint _nextId = 40, _kind = 4, _active = 1;
    private static byte _parts = 1;
    private static nint _listener;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeObjectAdd(ulong owner, ProtectNative.Object* o, uint* id)
    {
        var slots = string.Join(",", Enumerable.Range(0, (int)o->SlotCount).Select(i => o->Slots[i]));
        var allowed = string.Join(",", Enumerable.Range(0, (int)o->AllowedCount).Select(i => o->Allowed[i]));
        Calls.Add($"add {owner} {o->Entity} 0x{o->Deny:x} {o->Flags} [{allowed}] [{slots}] {o->Name}");
        if (_addRc != 0) return _addRc;
        *id = _nextId++;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeObjectUpdate(uint id, ProtectNative.Object* o)
    {
        Calls.Add($"update {id} 0x{o->Deny:x}");
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeObjectRemove(uint id)
    {
        Calls.Add($"remove {id}");
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static uint FakeObjectActive(uint id) => _active;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static uint FakeKindOf(uint e) => _kind;

    // since 0.2.0-dev.32.17: an object 41 protects entity 4000's station buttons; zone 5 denies them at entity 4001
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static byte FakeHostDenies(uint player, uint host, uint action, uint* obj, uint* zone)
    {
        *obj = host == 4000 && action == 0x200 ? 41u : 0u;
        *zone = host == 4001 && action == 0x200 ? 5u : 0u;
        return (byte)(*obj != 0 || *zone != 0 ? 1 : 0);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static uint FakeDeniesAny(uint actions) => actions & 0x208u;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeZoneKinds(uint id, uint kinds)
    {
        Calls.Add($"kinds {id} 0x{kinds:x}");
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeProtectStatus(ProtectNative.Status* s)
    {
        s->Transfer = s->ContainerOps = s->AltarActions = s->Kinds = _parts;
        s->Objects = 1;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeSubscribe(ulong owner, uint mask, delegate* unmanaged[Cdecl]<GameplayNative.Event*, void*, uint> fn,
        void* user, ulong* handle)
    {
        _listener = (nint)fn;
        *handle = 1;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeZoneAdd(ulong owner, GameplayNative.Zone* z, uint* id)
    {
        Calls.Add($"zone 0x{z->Deny:x}");
        *id = 9;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeZoneUpdate(uint id, GameplayNative.Zone* z) => 0;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeZoneRemove(uint id) => 0;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeGameplayStatus(GameplayNative.Status* s) => 3;

    private readonly ModContext _other;

    public GameplayProtectTests()
    {
        Calls.Clear();
        _nextId = 40;  // INT3: each test numbers its objects from 40 (the ids came from the earlier tests' run order)
        _addRc = 0;
        _nextId = 40;  // since 0.2.0-dev.31.34: the handle ids start over (the other tests' objects came first: 43, not 40)
        _kind = 4;
        _active = 1;
        _parts = 1;
        var g = Alloc<GameplayNative.Table>();
        g->Header = new ServiceHeader { Size = (uint)sizeof(GameplayNative.Table), Version = 1 };
        g->Subscribe = &FakeSubscribe;
        g->ZoneAdd = &FakeZoneAdd;
        g->ZoneUpdate = &FakeZoneUpdate;
        g->ZoneRemove = &FakeZoneRemove;
        g->Status = &FakeGameplayStatus;
        Serve("kiln.gameplay", g, typeof(GameplayNative), "_table");
        var p = Alloc<ProtectNative.Table>();
        p->Header = new ServiceHeader { Size = (uint)sizeof(ProtectNative.Table), Version = 1 };
        p->ZoneKinds = &FakeZoneKinds;
        p->ObjectAdd = &FakeObjectAdd;
        p->ObjectUpdate = &FakeObjectUpdate;
        p->ObjectRemove = &FakeObjectRemove;
        p->ObjectActive = &FakeObjectActive;
        p->KindOf = &FakeKindOf;
        p->GetStatus = &FakeProtectStatus;
        p->HostDenies = &FakeHostDenies;
        p->DeniesAny = &FakeDeniesAny;
        Serve("kiln.gameplay.protect", p, typeof(ProtectNative), "_t");
        Swap(typeof(Gameplay), "_listening", 0);
        // the rows the new events are produced under (no game here: the backend claims them)
        foreach (var f in new[] { "gameplay.transfer", "gameplay.container_ops", "gameplay.altar_actions", "gameplay.kinds" })
            Backend.Features.Add(f);
        _other = HostAccess.CreateContext(new ModInfo("other", "Other", "1.0.0", "."), 78, ".");
    }

    public override void Dispose()
    {
        foreach (var h in Gameplay.ProtectedObjects) h.Dispose();
        base.Dispose();
    }

    private static readonly EntityId Chest = new(4000);

    [Fact]
    public void ProtectObject_sends_the_protection_and_returns_its_handle()
    {
        var h = Gameplay.ProtectObject(new ProtectedObject
        {
            Entity = Chest, AllowedSteamIds = [76561198000000001ul], Slots = [3, 1], Name = "Lena's chest",
            Deny = GameplayActions.Transfer | GameplayActions.Interact, AllowAdmins = false,
        });
        Assert.Equal(40u, h.Id);
        Assert.Equal(["add 77 4000 0x88 0 [76561198000000001] [3,1] Lena's chest"], Calls);
        Assert.True(h.Active);
        Assert.Same(h, Assert.Single(Gameplay.ProtectedObjects));
        _active = 0;
        Assert.False(h.Active);  // the entity is gone: the handle stays until disposed
        h.Update(h.Object with { Deny = GameplayActions.Altar });
        Assert.Equal(GameplayActions.Altar, h.Object.Deny);
        h.Dispose();
        h.Dispose();
        Assert.Equal(["add 77 4000 0x88 0 [76561198000000001] [3,1] Lena's chest", "update 40 0x100", "remove 40"], Calls);
        Assert.False(h.Active);
        Assert.Empty(Gameplay.ProtectedObjects);
        Assert.Throws<ObjectDisposedException>(() => h.Update(h.Object));
    }

    [Fact]
    public void Station_buttons_are_an_object_action_and_the_host_check_reads_the_native_answer()
    {
        var h = Gameplay.ProtectObject(new ProtectedObject { Entity = Chest, Deny = GameplayActions.Station });
        Assert.Equal("add 77 4000 0x200 1 [] [] ", Calls[0]);
        h.Dispose();
        Assert.True(Gameplay.HostDenied(new EntityId(2), Chest, GameplayActions.Station, out var obj, out var zone));
        Assert.Equal((41u, 0u), (obj, zone));
        Assert.True(Gameplay.HostDenied(new EntityId(2), new EntityId(4001), GameplayActions.Station, out obj, out zone));
        Assert.Equal((0u, 5u), (obj, zone));
        Assert.False(Gameplay.HostDenied(new EntityId(2), new EntityId(4002), GameplayActions.Station, out obj, out zone));
        Assert.Equal(GameplayActions.Station, Gameplay.ProtectionDenies(GameplayActions.Station | GameplayActions.Altar));
        // an older kiln-gameplay.dll: its table ends at status, so nothing can be asked and nothing is denied (the last
        // four entries: host_denies, denies_any, and since 0.2.0-dev.32.18 held_input, held_decide)
        var t = ProtectNative.T;
        t->Header.Size = (uint)(sizeof(ProtectNative.Table) - 4 * sizeof(nint));
        try
        {
            Assert.False(Gameplay.HostDenied(new EntityId(2), Chest, GameplayActions.Station, out obj, out zone));
            Assert.Equal(GameplayActions.None, Gameplay.ProtectionDenies(GameplayActions.Station));
        }
        finally
        {
            t->Header.Size = (uint)sizeof(ProtectNative.Table);
        }
    }

    [Fact]
    public void Without_kiln_gameplay_protect_the_host_check_and_denies_any_answer_nothing()
    {
        Swap(typeof(ProtectNative), "_t", Box<ProtectNative.Table>(null));
        Backend.Tables.Remove("kiln.gameplay.protect");
        Assert.True(ProtectNative.T == null);
        Assert.False(Gameplay.HostDenied(new EntityId(2), Chest, GameplayActions.Station, out var obj, out var zone));
        Assert.Equal((0u, 0u), (obj, zone));
        Assert.Equal(GameplayActions.None, Gameplay.ProtectionDenies(GameplayActions.Station));
    }

    [Fact]
    public void ProtectObject_refuses_players_nothing_and_actions_an_object_cannot_deny()
    {
        Assert.Throws<ArgumentException>(() => Gameplay.ProtectObject(new ProtectedObject { Entity = new EntityId(3) }));
        Assert.Throws<ArgumentException>(() => Gameplay.ProtectObject(new ProtectedObject { Entity = EntityId.None }));
        Assert.Throws<ArgumentException>(() => Gameplay.ProtectObject(new ProtectedObject { Entity = Chest, Deny = GameplayActions.Spawn }));
        Assert.Throws<ArgumentException>(() => Gameplay.ProtectObject(new ProtectedObject { Entity = Chest, Deny = GameplayActions.None }));
        Assert.Throws<ArgumentException>(() => Gameplay.ProtectObject(new ProtectedObject { Entity = Chest, Slots = [200] }));
        Assert.Empty(Calls);
        _addRc = ProtectNative.ErrNotFound;
        Assert.Contains("no entity", Assert.Throws<ArgumentException>(() => Gameplay.ProtectObject(new ProtectedObject { Entity = Chest })).Message);
        _addRc = ProtectNative.ErrUnavailable;  // Break denied, building hooks not in
        Assert.Equal("gameplay.build_hooks", Assert.Throws<KilnUnavailableException>(() => Gameplay.ProtectObject(new ProtectedObject { Entity = Chest })).Capability);
        Assert.Empty(Gameplay.ProtectedObjects);
    }

    [Fact]
    public void Without_kiln_gameplay_protect_the_new_parts_name_their_rows()
    {
        Swap(typeof(ProtectNative), "_t", Box<ProtectNative.Table>(null));
        Backend.Tables.Remove("kiln.gameplay.protect");
        Assert.Equal("gameplay.objects", Assert.Throws<KilnUnavailableException>(() => Gameplay.ProtectObject(new ProtectedObject { Entity = Chest })).Capability);
        Assert.Equal("gameplay.objects", Assert.Throws<KilnUnavailableException>(() => Gameplay.KindOf(Chest)).Capability);
        Assert.Equal("gameplay.transfer", Assert.Throws<KilnUnavailableException>(() =>
            Gameplay.Protect(new ProtectionZone { Deny = GameplayActions.Transfer })).Capability);
        Assert.Equal("gameplay.kinds", Assert.Throws<KilnUnavailableException>(() =>
            Gameplay.Protect(new ProtectionZone { Deny = GameplayActions.Interact, Kinds = InteractionKinds.Door })).Capability);
        Assert.DoesNotContain(Calls, c => c.StartsWith("zone", StringComparison.Ordinal));
    }

    [Fact]
    public void A_mod_s_unload_removes_its_protections_only()
    {
        HostAccess.Current = _other;
        var theirs = Gameplay.ProtectObject(new ProtectedObject { Entity = Chest });
        HostAccess.Current = Mod;
        var mine = Gameplay.ProtectObject(new ProtectedObject { Entity = new EntityId(4001) });
        Calls.Clear();
        HostAccess.Current = null;
        _other.Retire();
        Assert.Equal([$"remove {theirs.Id}"], Calls);
        Assert.Same(mine, Assert.Single(Gameplay.ProtectedObjects));
    }

    [Fact]
    public void KindOf_and_zone_kinds()
    {
        Assert.Equal(InteractionKinds.Station, Gameplay.KindOf(Chest));
        Assert.Equal(InteractionKinds.None, Gameplay.KindOf(EntityId.None));
        var z = Gameplay.Protect(new ProtectionZone { Deny = GameplayActions.Interact | GameplayActions.Transfer, Kinds = InteractionKinds.Door | InteractionKinds.Container });
        Assert.Equal(["zone 0x88", "kinds 9 0x3"], Calls);
        z.Update(z.Zone with { Kinds = InteractionKinds.All });
        Assert.Equal("kinds 9 0xffffffff", Calls[^1]);
        Calls.Clear();
        z.Update(z.Zone with { Radius = 20 });  // the kinds unchanged: not sent again
        Assert.Empty(Calls);
        z.Dispose();
        _parts = 0;
        Assert.Equal("gameplay.kinds", Assert.Throws<KilnUnavailableException>(() => Gameplay.KindOf(Chest)).Capability);
    }

    private uint Send(GameplayNative.Event e)
    {
        Gameplay.Enable();
        Assert.NotEqual(0, _listener);
        return ((delegate* unmanaged[Cdecl]<GameplayNative.Event*, void*, uint>)_listener)(&e, null);
    }

    private static GameplayNative.Event Ev(uint kind, uint flags = GameplayNative.FCancelable) =>
        new() { Size = GameplayNative.EventSizeV2, Kind = kind, Flags = flags, Step = 12 };

    [Fact]
    public void A_transfer_is_read_from_the_native_event_and_a_cancel_is_the_verdict()
    {
        var h = Gameplay.ProtectObject(new ProtectedObject { Entity = Chest, Name = "vault" });
        ContainerTransferEvent? seen = null;
        using var sub = Events.On<ContainerTransferEvent>(e => { seen = e; e.Canceled = false; }, receiveCanceled: true);
        var e = Ev(GameplayNative.Transfer, GameplayNative.FCancelable | GameplayNative.FCanceled | GameplayNative.FDenied);
        e.Actor = 2; e.Target = 4000; e.Extra = 2; e.Id = 0xabc; e.Amount = 4; e.Op = 1; e.Id2 = 26; e.Result = -1;
        e.HostKind = 1; e.Object = h.Id;
        Assert.Equal(GameplayNative.Allow, Send(e));  // the handler overrode the object
        Assert.NotNull(seen);
        Assert.Equal((new EntityId(2), Chest, new EntityId(2), 26, -1, 0xabcu, 4, ContainerTransferHow.Half, InteractionKinds.Container),
            (seen!.Player, seen.From, seen.To, seen.FromSlot, seen.ToSlot, seen.ItemId, seen.Count, seen.How, seen.Kind));
        Assert.Equal((h.Id, "vault", 0u), (seen.DeniedByObject, seen.ObjectName, seen.DeniedByZone));
        var none = Ev(GameplayNative.Transfer);
        none.Id2 = ProtectNative.NoSlot;
        none.Result = 5;
        Send(none);
        Assert.Equal((-1, 5), (seen.FromSlot, seen.ToSlot));
    }

    [Fact]
    public void Container_and_altar_actions_and_the_kind_of_an_interaction()
    {
        ContainerActionEvent? op = null;
        AltarActionEvent? altar = null;
        InteractEvent? interact = null;
        using var a = Events.On<ContainerActionEvent>(e => op = e);
        using var b = Events.On<AltarActionEvent>(e => { altar = e; e.Canceled = true; });
        using var c = Events.On<InteractEvent>(e => interact = e);
        var e1 = Ev(GameplayNative.ContainerOp);
        e1.Actor = 3; e1.Target = 4000; e1.Op = 1; e1.Amount = 1;
        Assert.Equal(GameplayNative.Keep, Send(e1));
        Assert.Equal((new EntityId(3), Chest, ContainerActionKind.AreaDeposit, true), (op!.Player, op.Container, op.Action, op.Enable));
        var e2 = Ev(GameplayNative.Altar);
        e2.Actor = 3; e2.Target = 4100; e2.Op = 0; e2.Position = new GameplayNative.Vec3 { X = 1, Y = 2, Z = 3 };
        Assert.Equal(GameplayNative.Cancel, Send(e2));
        Assert.Equal((new EntityId(4100), AltarAction.Abandon, new WorldPosition(1, 2, 3)), (altar!.Altar, altar.Action, altar.Position));
        var e3 = Ev(GameplayNative.Interact);
        e3.Actor = 3; e3.Target = 4000; e3.HostKind = 2; e3.Object = 0;
        Send(e3);
        Assert.Equal(InteractionKinds.Door, interact!.Kind);
        // an older kiln-gameplay.dll's event (0xC0 bytes): no kind, no object, whatever follows the struct
        var old = Ev(GameplayNative.Interact);
        old.Size = 0xC0;
        old.HostKind = 2;
        old.Object = 77;
        Send(old);
        Assert.Equal((InteractionKinds.None, 0u), (interact!.Kind, interact.DeniedByObject));
    }
}

/// <summary>No kiln.gameplay.protect (an older or unrecognised build): Kiln.Blocks' station filter asks Kiln.Gameplay
/// whether anything denies Station, gets "nothing", and Kiln.Players' pump keeps posting player-state events (a fake
/// kiln.playerstate table with one player who jumps). The same with a client action filter that throws.</summary>
[Collection("gameplay protect")]
public sealed unsafe class PlayerStateWithoutProtectTests : FakeTableTest
{
    private static long _jump;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeStatus(PlayerStates.Native.Status* s) => PlayerStates.Native.Ok;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeSourceInfo(uint source, PlayerStates.Native.SourceInfo* info) => PlayerStates.Native.NotFound;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeScan(uint* ids, uint n, uint want, PlayerStates.Native.Snapshot* cur)
    {
        for (var i = 0; i < n; i++)
        {
            cur[i].Entity = ids[i];
            cur[i].Known = 1;
            cur[i].HasJump = 1;
            cur[i].JumpCount = 1;
            cur[i].LastJumpTime = _jump;
        }
        return PlayerStates.Native.Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static uint FakeLocalPlayer() => 2;

    private sealed class Broken(string action, bool onThrows, bool decideThrows) : ClientActionFilters.IFilter
    {
        public int Decided;
        public string Action => action;
        public bool On => onThrows ? throw new InvalidOperationException("broken filter") : true;
        public bool Decide(uint entity, uint version, byte[] payload, bool canceled)
        {
            Decided++;
            return decideThrows ? throw new InvalidOperationException("broken verdict") : true;
        }
    }

    private sealed class Intake : ClientActionDecisions.IIntake
    {
        public void Start() { }
        public string? WhyNotSelective() => null;
        public string? WhyNotHeld(string action) => null;
    }

    private static readonly System.Collections.IList Slots =
        (System.Collections.IList)typeof(PlayerStateWatch).GetField("Slots", BindingFlags.NonPublic | BindingFlags.Static)!.GetValue(null)!;
    private readonly ClientActionDecisions.IIntake? _intake = ClientActionDecisions.Intake;

    public PlayerStateWithoutProtectTests()
    {
        _jump = 0;
        var t = Alloc<PlayerStates.Native.Table>();
        t->Header = new ServiceHeader { Size = (uint)sizeof(PlayerStates.Native.Table), Version = 1 };
        t->GetStatus = &FakeStatus;
        t->GetSourceInfo = &FakeSourceInfo;
        t->Scan = &FakeScan;
        t->LocalPlayer = &FakeLocalPlayer;
        Serve("kiln.playerstate", t, typeof(PlayerStates), "_table");
        Swap(typeof(PlayerStates), "_looked", false);
        foreach (var f in new[] { "_all", "_byId", "_rawOf", "_idOf", "_kinds" }) Swap(typeof(PlayerStates), f, null);  // read again from this table
        Swap(typeof(ProtectNative), "_t", Box<ProtectNative.Table>(null));
        Backend.Tables.Remove("kiln.gameplay.protect");
        Swap(typeof(PlayerStateWatch), "_tick", null);
        Swap(typeof(PlayerStateWatch), "_rosterSeq", ulong.MaxValue);
        Swap(typeof(PlayerStateWatch), "_cancelSupported", null);
        Slots.Clear();
        ClientActionFilters.ResetForTests();
        ClientActionDecisions.SetIntake(new Intake());
    }

    public override void Dispose()
    {
        Slots.Clear();
        ClientActionFilters.ResetForTests();
        ClientActionDecisions.SetIntake(_intake);
        base.Dispose();
    }

    [Fact]
    public void Player_state_events_keep_coming_while_the_station_filter_finds_no_protect_table()
    {
        var station = (ClientActionFilters.IFilter)typeof(Blocks).Assembly.GetType("Kiln.StationGuard", throwOnError: true)!
            .GetField("Instance", BindingFlags.NonPublic | BindingFlags.Static)!.GetValue(null)!;
        ClientActionFilters.Add(station);
        Assert.True(ProtectNative.T == null);
        var jumps = 0;
        using var sub = Events.On<PlayerJumpEvent>(_ => jumps++);
        PlayerStateWatch.Start();
        Step();  // the player's first state
        _jump = 100;
        Step();  // a jump
        Assert.Equal(1, jumps);
        Assert.False(station.On);  // nothing denies Station and nobody listens: nothing is held
        Assert.DoesNotContain(Backend.Lines, l => l.Contains("service tick", StringComparison.Ordinal));
    }

    [Fact]
    public void A_filter_that_throws_is_logged_once_changes_nothing_and_stops_no_player_state_event()
    {
        var off = new Broken("inventoryTransferAction", onThrows: true, decideThrows: false);
        var mute = new Broken("sortInventoryAction", onThrows: false, decideThrows: true);
        var good = new Broken("sortInventoryAction", onThrows: false, decideThrows: false);
        ClientActionFilters.Add(off);
        ClientActionFilters.Add(mute);
        ClientActionFilters.Add(good);
        // a throwing On reads as off: its action is not held for it; the other filters' are
        Assert.Equal(["sortInventoryAction"], ClientActionFilters.Wanted());
        Assert.Equal(["sortInventoryAction"], ClientActionFilters.Wanted());
        // it is not asked either; a throwing Decide keeps the verdict it was given, and the next filter still decides
        Assert.False(ClientActionFilters.Decide("inventoryTransferAction", 2, 7, new byte[12], false));
        Assert.Equal(0, off.Decided);
        Assert.True(ClientActionFilters.Decide("sortInventoryAction", 2, 8, new byte[12], false));
        Assert.Equal((1, 1), (mute.Decided, good.Decided));
        Assert.True(ClientActionFilters.Decide("sortInventoryAction", 2, 9, new byte[12], false));
        // logged once per filter
        Assert.Single(Backend.Lines, l => l.Contains("(inventoryTransferAction) threw in On", StringComparison.Ordinal));
        Assert.Single(Backend.Lines, l => l.Contains("(sortInventoryAction) threw in Decide", StringComparison.Ordinal));
        // Kiln.Players' pump reads the filters every Pre and keeps posting player-state events
        var jumps = 0;
        using var sub = Events.On<PlayerJumpEvent>(_ => jumps++);
        PlayerStateWatch.Start();
        Step();  // the player's first state
        _jump = 100;
        Step();  // a jump
        Assert.Equal(1, jumps);
        Assert.DoesNotContain(Backend.Lines, l => l.Contains("service tick", StringComparison.Ordinal));
        Assert.Single(Backend.Lines, l => l.Contains("(inventoryTransferAction) threw in On", StringComparison.Ordinal));
    }
}
