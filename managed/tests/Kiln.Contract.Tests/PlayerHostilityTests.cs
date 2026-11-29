// SPDX-License-Identifier: MIT
// Kiln.PlayerHostility (kiln.combat.hostility, mod API 0.2.30) on a fake native table: the arguments' checks, the mod's
// owner on every call, the joined client's refusal, the capability when the service is off, a mod's unload.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln;
using Xunit;

namespace Kiln.Contract.Tests;

[Collection("player hostility")]
public sealed unsafe class PlayerHostilityTests : FakeTableTest
{
    private static readonly List<string> Calls = [];
    private static byte _natives = 1;
    private static string _reason = "";
    private static readonly Dictionary<(ulong, uint), uint> Groups = new();

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeSetGroup(ulong owner, uint player, uint group)
    {
        Calls.Add($"group {owner} {player} {group}");
        if (group == 0) Groups.Remove((owner, player));
        else Groups[(owner, player)] = group;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeSetHostile(ulong owner, uint a, uint b, byte on)
    {
        Calls.Add($"hostile {owner} {a} {b} {on}");
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeClear(ulong owner)
    {
        Calls.Add($"clear {owner}");
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static byte FakeIsHostile(uint a, uint b)
    {
        Calls.Add($"is {a} {b}");
        return a == 1 && b == 2 ? (byte)1 : (byte)0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static uint FakeGroupOf(ulong owner, uint player) => Groups.TryGetValue((owner, player), out var g) ? g : 0;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeStatus(HostilityNative.Status* s)
    {
        s->Natives = _natives;
        s->Masks = _natives;
        s->HostilePairs = 3;
        s->HitsMade = 9;
        var text = System.Text.Encoding.UTF8.GetBytes(_reason);
        for (var i = 0; i < text.Length && i < 255; i++) s->Reason[i] = text[i];
        return 0;
    }

    private bool _joined;
    private readonly ModContext _other;

    public PlayerHostilityTests()
    {
        Calls.Clear();
        Groups.Clear();
        _natives = 1;
        _reason = "";
        var t = Alloc<HostilityNative.Table>();
        t->Header = new ServiceHeader { Size = (uint)sizeof(HostilityNative.Table), Version = 1 };
        t->SetGroup = &FakeSetGroup;
        t->SetHostile = &FakeSetHostile;
        t->ClearOwner = &FakeClear;
        t->IsHostile = &FakeIsHostile;
        t->GetStatus = &FakeStatus;
        t->GroupOf = &FakeGroupOf;
        Serve("kiln.combat.hostility", t, typeof(HostilityNative), "_t");
        Swap(typeof(ActionSpeedState), nameof(ActionSpeedState.IsJoinedClient), (Func<bool>)(() => _joined));
        _other = HostAccess.CreateContext(new ModInfo("other", "Other", "1.0.0", "."), 78, ".");
    }

    private static readonly EntityId Alice = new(1), Bob = new(2);

    [Fact]
    public void The_limits_and_the_status_follow_the_spec()
    {
        Assert.Equal(4095, PlayerHostility.MaxGroup);
        Assert.True(PlayerHostility.Available);
        var s = PlayerHostility.Status;
        Assert.True(s.Natives && s.Masks);
        Assert.False(s.AreaQueries);  // deferred in 0.2.30, with its reason
        Assert.Equal(3, s.HostilePairs);
        Assert.Equal(9ul, s.HitsMade);
        Assert.Contains("area spells", s.Reason);
    }

    [Fact]
    public void Groups_and_pairs_go_to_the_native_table_under_the_calling_mod()
    {
        HostAccess.Current = Mod;
        PlayerHostility.SetGroup(Alice, 1);
        PlayerHostility.SetGroup(Bob, 2);
        PlayerHostility.SetHostile(1, 2);
        PlayerHostility.SetHostile(2, 2, hostile: false);
        Assert.Equal(1, PlayerHostility.GroupOf(Alice));
        Assert.Equal(0, PlayerHostility.GroupOf(new EntityId(3)));
        PlayerHostility.ClearGroup(Bob);
        Assert.Equal(0, PlayerHostility.GroupOf(Bob));
        HostAccess.Current = _other;
        Assert.Equal(0, PlayerHostility.GroupOf(Alice));  // another mod's groups are its own
        PlayerHostility.Clear();
        Assert.Equal(["group 77 1 1", "group 77 2 2", "hostile 77 1 2 1", "hostile 77 2 2 0", "group 77 2 0", "clear 78"], Calls);
    }

    [Theory]
    [InlineData(-1)]
    [InlineData(4096)]
    public void A_group_out_of_range_throws_and_calls_nothing(int bad)
    {
        Assert.Throws<ArgumentOutOfRangeException>(() => PlayerHostility.SetGroup(Alice, bad));
        Assert.Throws<ArgumentOutOfRangeException>(() => PlayerHostility.SetHostile(bad, 1));
        Assert.Throws<ArgumentOutOfRangeException>(() => PlayerHostility.SetHostile(1, bad));
        Assert.Throws<ArgumentOutOfRangeException>(() => PlayerHostility.SetHostile(0, 1));  // group 0 is never hostile
        Assert.Empty(Calls);
    }

    [Fact]
    public void Players_only()
    {
        Assert.Contains("not a player", Assert.Throws<ArgumentException>(() => PlayerHostility.SetGroup(new EntityId(5000), 1)).Message);
        Assert.Throws<ArgumentException>(() => PlayerHostility.SetGroup(EntityId.None, 1));
        Assert.Throws<ArgumentException>(() => PlayerHostility.ClearGroup(new EntityId(5000)));
        Assert.False(PlayerHostility.IsHostile(new EntityId(5000), Bob));  // no native call for a non-player
        Assert.True(PlayerHostility.IsHostile(Alice, Bob));
        Assert.False(PlayerHostility.IsHostile(Bob, Alice));
        Assert.Equal(["is 1 2", "is 2 1"], Calls);
    }

    [Fact]
    public void A_joined_client_cannot_change_hostility()
    {
        _joined = true;
        foreach (var call in new Action[]
                 {
                     () => PlayerHostility.SetGroup(Alice, 1), () => PlayerHostility.ClearGroup(Alice),
                     () => PlayerHostility.SetHostile(1, 2), () => PlayerHostility.Clear(),
                 })
            Assert.Contains("joined client", Assert.Throws<InvalidOperationException>(call).Message);
        Assert.Empty(Calls);
    }

    [Fact]
    public void Off_on_this_build_a_declaration_throws_naming_combat_pvp_and_a_withdrawal_does_not()
    {
        _natives = 0;
        _reason = "sigdb feature combat.pvp did not resolve on this game build";
        Assert.False(PlayerHostility.Available);
        var e = Assert.Throws<KilnUnavailableException>(() => PlayerHostility.SetHostile(1, 2));
        Assert.Equal("combat.pvp", e.Capability);
        Assert.Contains("did not resolve", e.Message);
        Assert.Equal("combat.pvp", Assert.Throws<KilnUnavailableException>(() => PlayerHostility.SetGroup(Alice, 1)).Capability);
        PlayerHostility.SetHostile(1, 2, hostile: false);  // nothing to refuse: withdrawals always work
        PlayerHostility.ClearGroup(Alice);
        Assert.Equal(["hostile 77 1 2 0", "group 77 1 0"], Calls);
        Assert.Contains("did not resolve", PlayerHostility.Status.Reason);
    }

    [Fact]
    public void A_mod_s_unload_withdraws_its_groups_and_pairs()
    {
        HostAccess.Current = _other;
        PlayerHostility.SetGroup(Alice, 4);
        Calls.Clear();
        HostAccess.Current = null;
        _other.Retire();
        Assert.Equal(["clear 78"], Calls);
    }

    [Fact]
    public void Without_the_service_reads_are_empty_and_a_declaration_names_the_row()
    {
        Swap(typeof(HostilityNative), "_t", Box<HostilityNative.Table>(null));
        Backend.Tables.Remove("kiln.combat.hostility");
        Assert.False(PlayerHostility.Available);
        Assert.False(PlayerHostility.Status.Natives);
        Assert.Contains("not loaded", PlayerHostility.Status.Reason);
        Assert.Equal(0, PlayerHostility.GroupOf(Alice));
        Assert.False(PlayerHostility.IsHostile(Alice, Bob));
        PlayerHostility.Clear();
        Assert.Equal("combat.pvp", Assert.Throws<KilnUnavailableException>(() => PlayerHostility.SetHostile(1, 2)).Capability);
    }
}
