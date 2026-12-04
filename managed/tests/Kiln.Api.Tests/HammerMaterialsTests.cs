// SPDX-License-Identifier: MIT
// Kiln.HammerMaterials (Kiln.Gameplay, since 0.2.0-dev.32.16) against a fake kiln.gameplay.hammer v1 table: the binding is
// kiln_gameplay_hammer.h byte for byte, the checks that refuse or throw run before any native call (the cell id, the
// game's material catalog: a test's own here), a set sends the calling mod's owner, the player and the material, the
// native answers become the documented reasons, and a player who leaves loses the material whichever mod set it. No game:
// the substitution itself is native/services/gameplay/tests/hammer_test.cpp's.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Xunit;

namespace Kiln.Api.Tests;

public sealed unsafe class HammerMaterialsTests : IDisposable
{
    private static readonly EntityId Player = new(17);
    private readonly IKilnBackend _previous = Backend.Current;
    private readonly BuildingInputTests.FakeBackend _backend = new();
    private readonly ModContext _mod;
    private readonly ModContext? _outerMod = ModContext.CurrentMod;

    public HammerMaterialsTests()
    {
        Backend.Current = _backend;
        FakeHammerTable.Reset();
        _backend.Tables[HammerNative.Name] = FakeHammerTable.Table;
        _backend.Features.Add(HammerMaterials.Capability);
        HammerMaterials.ResetForTests(id => id == 99 ? "the game defines no voxel material 99" : null);
        _mod = HostAccess.CreateContext(new ModInfo("hm-test", "hm-test", "1.0.0", Path.GetTempPath()), 4242, Path.GetTempPath());
        ModContext.CurrentMod = _mod;
    }

    public void Dispose()
    {
        HammerMaterials.ResetForTests(null);
        ModContext.CurrentMod = _outerMod;
        Backend.Current = _previous;
    }

    private static int Offset<T>(T* start, void* field) where T : unmanaged => (int)((byte*)field - (byte*)start);

    [Fact]
    public void The_binding_is_kiln_gameplay_hammer_h_byte_for_byte()
    {
        Assert.Equal(24, sizeof(HammerNative.Status));
        Assert.Equal(40, sizeof(HammerNative.Table));
        var s = default(HammerNative.Status);
        Assert.Equal(4, Offset(&s, &s.Players));
        Assert.Equal(8, Offset(&s, &s.Installed));
        Assert.Equal(12, Offset(&s, &s.Reserved));
        Assert.Equal(16, Offset(&s, &s.Applied));
        var t = default(HammerNative.Table);
        Assert.Equal(8, Offset(&t, &t.Set));
        Assert.Equal(16, Offset(&t, &t.Clear));
        Assert.Equal(24, Offset(&t, &t.Get));
        Assert.Equal(32, Offset(&t, &t.GetStatus));
        Assert.Equal(("kiln.gameplay.hammer", 1u, 200, 64u), (HammerNative.Name, HammerNative.Version, HammerNative.NoWorld, HammerNative.MaxPlayers));
    }

    [Fact]
    public void The_class_is_server_side_and_set_names_its_row()
    {
        Assert.NotNull(typeof(HammerMaterials).GetCustomAttributes(typeof(ServerOnlyAttribute), false).SingleOrDefault());
        var set = typeof(HammerMaterials).GetMethod(nameof(HammerMaterials.Set))!;
        Assert.Equal(HammerMaterials.Capability,
            set.GetCustomAttributes(typeof(RequiresCapabilityAttribute), false).Cast<RequiresCapabilityAttribute>().Single().Name);
        Assert.Equal("gameplay.hammer_material", HammerMaterials.Capability);
    }

    [Fact]
    public void A_set_sends_the_mods_owner_the_player_and_the_material()
    {
        Assert.True(HammerMaterials.Available);
        var r = HammerMaterials.Set(Player, 3);
        Assert.True(r.Ok, r.Reason);
        Assert.Null(r.Reason);
        Assert.Equal([(4242ul, 17u, 3u)], FakeHammerTable.Sets);
        Assert.Equal(3, HammerMaterials.MaterialOf(Player));
        Assert.True(HammerMaterials.Set(Player, 200).Ok, "a building material as well");
        Assert.Equal(200, HammerMaterials.MaterialOf(Player));
        Assert.Null(HammerMaterials.MaterialOf(new EntityId(18)));
        Assert.Null(HammerMaterials.MaterialOf(EntityId.None));

        Assert.True(HammerMaterials.Clear(Player));
        Assert.Equal([(4242ul, 17u)], FakeHammerTable.Clears);
        Assert.Null(HammerMaterials.MaterialOf(Player));
        Assert.False(HammerMaterials.Clear(Player), "none left to clear");
        Assert.False(HammerMaterials.Clear(EntityId.None));
    }

    [Fact]
    public void What_is_no_material_is_refused_with_its_reason_before_any_native_call()
    {
        foreach (var id in new[] { 0, -1, 256, int.MaxValue })
            Assert.Equal($"{id} is no voxel material cell id (1..255)", HammerMaterials.Set(Player, id).Reason);
        var r = HammerMaterials.Set(Player, 99);
        Assert.False(r.Ok);
        Assert.Equal("the game defines no voxel material 99", r.Reason);
        Assert.Throws<ArgumentException>(() => HammerMaterials.Set(EntityId.None, 3));
        Assert.Empty(FakeHammerTable.Sets);
    }

    [Fact]
    public void The_native_answers_become_reasons()
    {
        (int Rc, string Reason)[] cases =
        [
            (HammerNative.NoWorld, "no server world runs here (a joined client, or no world is loaded)"),
            (HammerNative.BufferTooSmall, "64 other players have a hammer material"),
            (HammerNative.Revoked, "the mod is unloading"),
            (9, "kiln.gameplay.hammer's set answered 9"),
        ];
        foreach (var (rc, reason) in cases)
        {
            FakeHammerTable.SetRc = rc;
            var r = HammerMaterials.Set(Player, 3);
            Assert.False(r.Ok);
            Assert.Equal(reason, r.Reason);
        }
        FakeHammerTable.SetRc = HammerNative.Unavailable;
        Assert.StartsWith("the hammer's material cannot be hooked now (", HammerMaterials.Set(Player, 3).Reason);
        Assert.Null(HammerMaterials.MaterialOf(Player));
    }

    [Fact]
    public void Where_the_row_or_the_table_is_off_set_throws_and_the_rest_answer_nothing()
    {
        _backend.Features.Remove(HammerMaterials.Capability);
        Assert.False(HammerMaterials.Available);
        Assert.Contains(HammerMaterials.Capability, Assert.Throws<KilnUnavailableException>(() => HammerMaterials.Set(Player, 3)).Message);

        var older = new BuildingInputTests.FakeBackend();  // a kiln-gameplay before 0.2.0-dev.32.16: no table
        older.Features.Add(HammerMaterials.Capability);
        Backend.Current = older;
        Assert.False(HammerMaterials.Available);
        Assert.Contains("kiln.gameplay.hammer is not here", Assert.Throws<KilnUnavailableException>(() => HammerMaterials.Set(Player, 3)).Message);
        Assert.False(HammerMaterials.Clear(Player));
        Assert.Null(HammerMaterials.MaterialOf(Player));
        HammerMaterials.Forget(Player);
        Assert.Empty(FakeHammerTable.Sets);
        Assert.Empty(FakeHammerTable.Clears);
    }

    [Fact]
    public void A_player_who_leaves_loses_the_material_whichever_mod_set_it_and_a_mod_clears_only_its_own()
    {
        Assert.True(HammerMaterials.Set(Player, 3).Ok);
        var other = HostAccess.CreateContext(new ModInfo("hm-other", "hm-other", "1.0.0", Path.GetTempPath()), 4343, Path.GetTempPath());
        ModContext.CurrentMod = other;
        Assert.False(HammerMaterials.Clear(Player), "another mod's material stays");
        Assert.Equal(3, HammerMaterials.MaterialOf(Player));
        ModContext.CurrentMod = null;
        HammerMaterials.Forget(Player);  // Kiln's PlayerLeftEvent handler
        Assert.Equal([(4343ul, 17u), (4242ul, 17u)], FakeHammerTable.Clears);
        Assert.Null(HammerMaterials.MaterialOf(Player));
    }
}

/// <summary>A fake kiln.gameplay.hammer v1 table: one material per player with its owner, set's answer scripted.</summary>
internal static unsafe class FakeHammerTable
{
    public static readonly nint Table = Create();
    public static int SetRc;
    public static readonly List<(ulong Owner, uint Player, uint Material)> Sets = [];
    public static readonly List<(ulong Owner, uint Player)> Clears = [];
    private static readonly Dictionary<uint, (uint Material, ulong Owner)> Materials = [];

    public static void Reset()
    {
        SetRc = 0;
        Sets.Clear();
        Clears.Clear();
        Materials.Clear();
    }

    private static nint Create()
    {
        var t = (HammerNative.Table*)NativeMemory.AllocZeroed((nuint)sizeof(HammerNative.Table));
        t->Header.Size = (uint)sizeof(HammerNative.Table);
        t->Header.Version = 1;
        t->Set = &Set;
        t->Clear = &Clear;
        t->Get = &Get;
        t->GetStatus = &GetStatus;
        return (nint)t;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Set(ulong owner, uint player, uint material)
    {
        Sets.Add((owner, player, material));
        if (SetRc == 0) Materials[player] = (material, owner);
        return SetRc;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Clear(ulong owner, uint player)
    {
        Clears.Add((owner, player));
        if (!Materials.TryGetValue(player, out var m) || m.Owner != owner) return HammerNative.NotFound;
        Materials.Remove(player);
        return HammerNative.Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Get(uint player, uint* material, ulong* owner)
    {
        if (!Materials.TryGetValue(player, out var m)) return HammerNative.NotFound;
        if (material != null) *material = m.Material;
        if (owner != null) *owner = m.Owner;
        return HammerNative.Ok;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int GetStatus(HammerNative.Status* s)
    {
        s->Players = (uint)Materials.Count;
        return HammerNative.Ok;
    }
}
