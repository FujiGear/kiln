// SPDX-License-Identifier: MIT
// Lane G7 (the Gate's creatureState): Combat.SetHealth, Combat.Heal and Attributes.Set/Add keep their signatures and write at
// once as before; on a runtime with the owner-carrying members (kiln_combat.h set_health_by, heal_by, attribute_set_by,
// attribute_add_by) they pass the calling mod's owner, so the Gate journals the write under that mod. Outside mod code, and
// on an older runtime, the old members are called as before (gen 0 byte for byte).
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Xunit;

namespace Kiln.Contract.Tests;

public sealed unsafe class CombatGateByTests : FakeTableTest
{
    private static readonly List<string> Calls = [];

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeSetHealth(uint e, int value, int* applied)
    {
        Calls.Add($"set_health {e} {value}");
        *applied = value;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeSetHealthBy(ulong owner, uint e, int value, int* applied)
    {
        Calls.Add($"set_health_by {owner} {e} {value}");
        *applied = value;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeHeal(uint e, int amount, int* healed)
    {
        Calls.Add($"heal {e} {amount}");
        *healed = amount;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeHealBy(ulong owner, uint e, int amount, int* healed)
    {
        Calls.Add($"heal_by {owner} {e} {amount}");
        *healed = amount;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeAttrSet(uint e, uint id, int value, CombatNative.AttributeValue* v)
    {
        Calls.Add($"attribute_set {e} 0x{id:X8} {value}");
        v->Current = value;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeAttrAdd(uint e, uint id, int delta, CombatNative.AttributeValue* v)
    {
        Calls.Add($"attribute_add {e} 0x{id:X8} {delta}");
        v->Current = delta;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeAttrSetBy(ulong owner, uint e, uint id, int value, CombatNative.AttributeValue* v)
    {
        Calls.Add($"attribute_set_by {owner} {e} 0x{id:X8} {value}");
        v->Current = value;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeAttrAddBy(ulong owner, uint e, uint id, int delta, CombatNative.AttributeValue* v)
    {
        Calls.Add($"attribute_add_by {owner} {e} 0x{id:X8} {delta}");
        v->Current = delta;
        return 0;
    }

    private void ServeTable(bool withBy)
    {
        Calls.Clear();
        var t = Alloc<CombatNative.TableV4>();
        var size = withBy ? (uint)sizeof(CombatNative.TableV4) : (uint)sizeof(CombatNative.TableV3);  // an older runtime's table ends at V3
        t->V3.V2.V1.Header = new ServiceHeader { Size = size, Version = 1 };
        t->V3.V2.V1.SetHealth = &FakeSetHealth;
        t->V3.V2.V1.Heal = &FakeHeal;
        t->V3.V2.AttributeSet = &FakeAttrSet;
        t->V3.V2.AttributeAdd = &FakeAttrAdd;
        t->SetHealthBy = &FakeSetHealthBy;
        t->HealBy = &FakeHealBy;
        t->AttributeSetBy = &FakeAttrSetBy;
        t->AttributeAddBy = &FakeAttrAddBy;
        Swap(typeof(Combat), "_listening", 1);  // no native listener on a fake table
        Serve("kiln.combat", (CombatNative.Table*)t, typeof(CombatNative), "_t");
    }

    [Fact]
    public void A_mods_writes_carry_its_owner_on_the_Gates_runtime()
    {
        ServeTable(withBy: true);
        var e = new EntityId(7000);
        Assert.Equal(40, Combat.SetHealth(e, 40));
        Assert.Equal(5, Combat.Heal(e, 5));
        Attributes.Set(e, 0x1234u, 12);
        Attributes.Add(e, 0x1234u, 3);
        Assert.Equal(["set_health_by 77 7000 40", "heal_by 77 7000 5", "attribute_set_by 77 7000 0x00001234 12", "attribute_add_by 77 7000 0x00001234 3"], Calls);
    }

    [Fact]
    public void Kilns_own_writes_and_an_older_runtime_call_the_old_members()
    {
        ServeTable(withBy: true);
        var e = new EntityId(7001);
        HostAccess.Current = null;  // not mod code: Kiln's own write is no mod's
        Combat.SetHealth(e, 10);
        Combat.Heal(e, 2);
        Assert.Equal(["set_health 7001 10", "heal 7001 2"], Calls);

        ServeTable(withBy: false);  // a runtime before the Gate's: the table ends before set_health_by
        HostAccess.Current = Mod;
        Combat.SetHealth(e, 11);
        Attributes.Set(e, 0x1234u, 4);
        Assert.Equal(["set_health 7001 11", "attribute_set 7001 0x00001234 4"], Calls);
    }
}
