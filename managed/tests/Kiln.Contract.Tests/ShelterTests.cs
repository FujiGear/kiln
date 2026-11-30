// SPDX-License-Identifier: MIT
// Combat.Shelter / Combat.IsSheltered (kiln.combat.shelter, dev.32 next patch) on a fake native table: holds counted per
// call and per mod, a handle that ends once, a mod's unload, the argument and side checks, the capability when the
// service or its hit hook is off.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln;
using Xunit;

namespace Kiln.Contract.Tests;

[Collection("shelter")]
public sealed unsafe class ShelterTests : FakeTableTest
{
    private static readonly List<string> Calls = [];
    private static readonly Dictionary<ulong, (ulong Owner, uint Player)> Holds = new();
    private static ulong _next = 1;
    private static int _holdRc;
    private static uint _hits = 1, _aggro = 1, _buffs = 1;
    private static string _detail = "";

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeHold(ulong owner, uint player, ulong* id)
    {
        Calls.Add($"hold {owner} {player}");
        if (_holdRc != 0) return _holdRc;
        *id = _next++;
        lock (Holds) Holds[*id] = (owner, player);
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeRelease(ulong id)
    {
        lock (Calls) Calls.Add($"release {id}");
        lock (Holds) Holds.Remove(id);
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static uint FakeReleaseOwner(ulong owner)
    {
        Calls.Add($"release owner {owner}");
        lock (Holds)
        {
            var ended = Holds.Where(h => h.Value.Owner == owner).Select(h => h.Key).ToList();
            foreach (var id in ended) Holds.Remove(id);
            return (uint)ended.Count;
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static uint FakeSheltered(uint e)
    {
        lock (Holds) return Holds.Values.Any(h => h.Player == e) ? 1u : 0u;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static uint FakeList(uint* outp, uint cap) => 0;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeStatus(ShelterNative.Status* s)
    {
        s->Hits = _hits;
        s->Aggro = _aggro;
        lock (Holds) s->Holds = (uint)Holds.Count;
        var text = System.Text.Encoding.UTF8.GetBytes(_detail);
        s->Buffs = _buffs;
        for (var i = 0; i < text.Length && i < ShelterNative.DetailSize - 1; i++) s->Detail[i] = text[i];
        return 0;
    }

    private bool _joined;
    private readonly ModContext _other;

    public ShelterTests()
    {
        Calls.Clear();
        lock (Holds) Holds.Clear();
        _holdRc = 0;
        _next = 1;
        _hits = _aggro = _buffs = 1;
        _detail = "";
        var t = Alloc<ShelterNative.Table>();
        t->Header = new ServiceHeader { Size = (uint)sizeof(ShelterNative.Table), Version = 1 };
        t->Hold = &FakeHold;
        t->Release = &FakeRelease;
        t->ReleaseOwner = &FakeReleaseOwner;
        t->Sheltered = &FakeSheltered;
        t->List = &FakeList;
        t->GetStatus = &FakeStatus;
        Serve("kiln.combat.shelter", t, typeof(ShelterNative), "_t");
        Swap(typeof(ActionSpeedState), nameof(ActionSpeedState.IsJoinedClient), (Func<bool>)(() => _joined));
        _other = HostAccess.CreateContext(new ModInfo("other", "Other", "1.0.0", "."), 78, ".");
    }

    private static readonly EntityId Alice = new(1), Bob = new(2), Vukah = new(2023);

    [Fact]
    public void A_hold_shelters_the_player_until_its_handle_is_disposed_once()
    {
        HostAccess.Current = Mod;
        Assert.False(Combat.IsSheltered(Alice));
        var calm = Combat.Shelter(Alice);
        Assert.True(Combat.IsSheltered(Alice));
        Assert.False(Combat.IsSheltered(Bob));
        calm.Dispose();
        Assert.False(Combat.IsSheltered(Alice));
        calm.Dispose();  // a second Dispose does nothing
        Assert.Equal(["hold 77 1", "release 1"], Calls);
        Assert.Contains("(ended)", calm.ToString());
    }

    [Fact]
    public void Holds_count_up_across_calls_and_mods()
    {
        HostAccess.Current = Mod;
        var a = Combat.Shelter(Alice);
        var b = Combat.Shelter(Alice);
        HostAccess.Current = _other;
        var c = Combat.Shelter(Alice);
        a.Dispose();
        Assert.True(Combat.IsSheltered(Alice));
        c.Dispose();
        Assert.True(Combat.IsSheltered(Alice));  // b still holds
        b.Dispose();
        Assert.False(Combat.IsSheltered(Alice));
        Assert.Equal(["hold 77 1", "hold 77 1", "hold 78 1", "release 1", "release 3", "release 2"], Calls);
    }

    [Fact]
    public void A_mod_s_unload_ends_its_holds_and_a_late_dispose_is_harmless()
    {
        HostAccess.Current = _other;
        var mine = Combat.Shelter(Bob);
        HostAccess.Current = Mod;
        var theirs = Combat.Shelter(Bob);
        HostAccess.Current = null;
        _other.Retire();
        Assert.True(Combat.IsSheltered(Bob));  // the writer's hold stands
        mine.Dispose();                        // ended natively already: the native release finds nothing
        Assert.True(Combat.IsSheltered(Bob));
        theirs.Dispose();
        Assert.False(Combat.IsSheltered(Bob));
        Assert.Equal(["hold 78 2", "hold 77 2", "release owner 78", "release 1", "release 2"], Calls);
    }

    [Fact]
    public void A_handle_ends_from_any_thread()
    {
        HostAccess.Current = Mod;
        var calm = Combat.Shelter(Alice);
        var t = new Thread(calm.Dispose);
        t.Start();
        t.Join();
        Assert.False(Combat.IsSheltered(Alice));
    }

    [Fact]
    public void Players_only()
    {
        Assert.Contains("not a player", Assert.Throws<ArgumentException>(() => Combat.Shelter(Vukah)).Message);
        Assert.Throws<ArgumentException>(() => Combat.Shelter(EntityId.None));
        Assert.Throws<ArgumentException>(() => Combat.Shelter(new EntityId(1024)));
        Assert.False(Combat.IsSheltered(Vukah));
        Assert.Empty(Calls);
    }

    [Fact]
    public void A_joined_client_cannot_shelter()
    {
        _joined = true;
        Assert.Contains("joined client", Assert.Throws<InvalidOperationException>(() => Combat.Shelter(Alice)).Message);
        Assert.Empty(Calls);
    }

    [Fact]
    public void A_player_not_in_the_world_is_refused()
    {
        _holdRc = ShelterNative.ErrNotFound;
        Assert.Contains("not in the server world", Assert.Throws<InvalidOperationException>(() => Combat.Shelter(Alice)).Message);
        _holdRc = ShelterNative.ErrBufferTooSmall;
        Assert.Contains("65536", Assert.Throws<InvalidOperationException>(() => Combat.Shelter(Alice)).Message);
        Assert.False(Combat.IsSheltered(Alice));
    }

    [Fact]
    public void Without_the_hit_hook_the_call_names_the_row()
    {
        _hits = 0;
        _detail = "the shelter needs the hit hook: combat.hits did not resolve on this build";
        var e = Assert.Throws<KilnUnavailableException>(() => Combat.Shelter(Alice));
        Assert.Equal("combat.shelter", e.Capability);
        Assert.Contains("combat.hits", e.Message);
        Assert.Empty(Calls);
    }

    [Fact]
    public void Aggro_off_still_shelters_from_hits()
    {
        _aggro = 0;
        _detail = "kiln.npcai is not loaded";
        HostAccess.Current = Mod;
        using var calm = Combat.Shelter(Alice);
        Assert.True(Combat.IsSheltered(Alice));
    }

    [Fact]
    public void Buffs_off_still_shelters_from_hits()
    {
        _buffs = 0;
        _detail = "buffs: sigdb feature combat.shelter.buffs did not resolve on this build";
        HostAccess.Current = Mod;
        using var calm = Combat.Shelter(Alice);
        Assert.True(Combat.IsSheltered(Alice));
        Assert.Equal(0u, ShelterNative.Read()!.Value.Buffs);
        Assert.Contains("combat.shelter.buffs", ShelterNative.Detail(ShelterNative.Read()!.Value));
    }

    [Fact]
    public void Without_the_service_reads_are_false_and_a_call_names_the_row()
    {
        Swap(typeof(ShelterNative), "_t", Box<ShelterNative.Table>(null));
        Backend.Tables.Remove("kiln.combat.shelter");
        Assert.False(Combat.IsSheltered(Alice));
        var e = Assert.Throws<KilnUnavailableException>(() => Combat.Shelter(Alice));
        Assert.Equal("combat.shelter", e.Capability);
        Assert.Contains("not loaded", e.Message);
    }

    [Fact]
    public void The_status_mirror_is_the_native_size()
    {
        Assert.Equal(256, sizeof(ShelterNative.Status));
        // kiln_combat_shelter.h: buffs where reserved was (+20), dropped_buffs after ended (+64), detail[184] last (+72)
        Assert.Equal(20, (int)Marshal.OffsetOf<ShelterNative.Status>(nameof(ShelterNative.Status.Buffs)));
        Assert.Equal(64, (int)Marshal.OffsetOf<ShelterNative.Status>(nameof(ShelterNative.Status.DroppedBuffs)));
        Assert.Equal(72, (int)Marshal.OffsetOf<ShelterNative.Status>(nameof(ShelterNative.Status.Detail)));
        Assert.Equal(8 + 6 * 8, sizeof(ShelterNative.Table));
    }
}
