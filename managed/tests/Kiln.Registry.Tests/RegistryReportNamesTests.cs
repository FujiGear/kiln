// SPDX-License-Identifier: MIT
// dev.32 (owner 11-29, option A): state/registry.json names its entries. RegistryReportNames hands kiln.registry's set_names (the
// table's tail at 88, kiln_registry.h) its OnName, once, with an owner of its own; OnName gives the name the entry's DisplayName
// gives (Kiln.Api's resolver table; a singleton registry's own name) and its source's number, never throws into native code, and
// says BUFFER_TOO_SMALL with the length when the name does not fit. An older table (88 bytes, no set_names): nothing is set.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using Kiln;
using Kiln.Registry;
using Xunit;

namespace Kiln.RegistryTests;

[Collection("registry views")]
public sealed unsafe class RegistryReportNamesTests : IDisposable
{
    private sealed class FakeBackend(nint table) : IKilnBackend
    {
        public int Owners;
        public string Version => "test";
        public bool IsTickThread => true;
        public bool HasFeature(string name) => false;
        public nint Service(string name, uint minVersion) => name == RegistryReportNames.Service ? table : 0;
        public void Log(ulong owner, LogLevel level, string text) { }
        public ulong OwnerCreate(string id) => id == "kiln.registry.names" ? (ulong)(++Owners + 76) : 0;
    }

    private static int _sets, _rc;
    private static ulong _owner;
    private static nint _fn;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int SetNames(ulong owner, delegate* unmanaged[Cdecl]<NativeStr, NativeStr, byte*, nuint, nuint*, uint*, void*, int> fn, void* user)
    {
        ++_sets;
        _owner = owner;
        _fn = (nint)fn;
        return _rc;
    }

    private static nint Table(uint size)
    {
        var t = (RegistryReportNames.Table*)NativeMemory.AllocZeroed((nuint)sizeof(RegistryReportNames.Table));
        t->Header = new ServiceHeader { Size = size, Version = 1 };
        if (size >= 96) t->SetNames = &SetNames;
        return (nint)t;
    }

    public RegistryReportNamesTests()
    {
        DisplayNames.ResetForTests();
        DisplayNames.EnglishOverride = _ => null;
        DisplayNames.EntryProvidersEnabled = false;
        RegistryReportNames.ResetForTests();
        _sets = 0;
        _rc = 0;
        _owner = 0;
        _fn = 0;
    }

    public void Dispose()
    {
        DisplayNames.ResetForTests();
        RegistryReportNames.ResetForTests();
    }

    // OnName through the pointer set_names got, as kiln.content's report writer calls it
    private static (int Rc, string Name, uint Source, nuint Length) Ask(string registry, string id, int cap = 256)
    {
        var fn = (delegate* unmanaged[Cdecl]<NativeStr, NativeStr, byte*, nuint, nuint*, uint*, void*, int>)_fn;
        var r = Encoding.UTF8.GetBytes(registry);
        var i = Encoding.UTF8.GetBytes(id);
        var buf = new byte[Math.Max(cap, 1)];
        nuint length = 0;
        uint source = 99;
        int rc;
        fixed (byte* rp = r, ip = i, bp = buf)
            rc = fn(new NativeStr { Ptr = rp, Len = (nuint)r.Length }, new NativeStr { Ptr = ip, Len = (nuint)i.Length }, cap == 0 ? null : bp,
                    (nuint)cap, &length, &source, null);
        var name = rc == 0 ? Encoding.UTF8.GetString(buf, 0, (int)length) : "";
        Assert.True(rc != 0 || buf[(int)length] == 0, "the name ends in a NUL");
        return (rc, name, source, length);
    }

    [Fact]
    public void Register_hands_set_names_its_callback_once_with_an_owner_of_its_own()
    {
        var backend = new FakeBackend(Table(96));
        Assert.True(RegistryReportNames.Register(backend));
        Assert.True(RegistryReportNames.Register(backend));  // once per process
        Assert.Equal(1, _sets);
        Assert.Equal(77ul, _owner);
        Assert.Equal(1, backend.Owners);
        Assert.NotEqual(0, _fn);
    }

    [Fact]
    public void An_older_table_or_a_refusal_sets_nothing()
    {
        Assert.False(RegistryReportNames.Register(new FakeBackend(Table(88))));  // 0.2.0-dev.31's table: no set_names
        Assert.False(RegistryReportNames.Register(new FakeBackend(0)));          // no kiln.registry here
        Assert.Equal(0, _sets);
        _rc = 6;  // KILN_ERR_REVOKED
        Assert.False(RegistryReportNames.Register(new FakeBackend(Table(96))));
        _rc = 0;
        Assert.True(RegistryReportNames.Register(new FakeBackend(Table(96))));  // asked again after a refusal
        Assert.Equal(2, _sets);
    }

    [Fact]
    public void OnName_gives_the_name_an_entry_s_DisplayName_gives_and_its_source()
    {
        Assert.True(RegistryReportNames.Register(new FakeBackend(Table(96))));
        DisplayNames.RegisterEntries("items", id => id == "game:material_t1_wood_logs" ? ("Wood Logs", DisplayNameSource.Catalog)
            : id == "blades:edge" ? ("Keen Edge", DisplayNameSource.Mod) : id == "game:bad" ? throw new InvalidOperationException("boom") : null);
        Assert.Equal((0, "Wood Logs", (uint)DisplayNameSource.Catalog, (nuint)9), Ask("items", "game:material_t1_wood_logs"));
        Assert.Equal((0, "Keen Edge", 3u, (nuint)9), Ask("items", "blades:edge"));
        // a registry's one entry: named after the registry (as BalanceEntry.DisplayName)
        Assert.Equal((0, "Loot Rules", (uint)DisplayNameSource.Derived, (nuint)10), Ask("lootRules", "game:loot_rules"));
        // nothing knows it, or its resolver throws: the name made from the id, as the entry's DisplayName says
        var made = Ask("items", "game:stout_logs");
        Assert.Equal((0, "Stout Logs", (uint)DisplayNameSource.Derived), (made.Rc, made.Name, made.Source));
        Assert.Equal(0, Ask("items", "game:bad").Rc);
        // an id the C# RegistryId would refuse is still named (the report's id as written)
        Assert.Equal(0, Ask("items", "Game:Odd Id").Rc);
        // the entry's DisplayName is the same text
        Assert.Equal(DisplayNames.Entry("items", "game:material_t1_wood_logs").Name, Ask("items", "game:material_t1_wood_logs").Name);
    }

    [Fact]
    public void OnName_never_throws_into_native_code_and_says_when_a_name_does_not_fit()
    {
        Assert.True(RegistryReportNames.Register(new FakeBackend(Table(96))));
        DisplayNames.RegisterEntries("items", id => (new string('x', 300), DisplayNameSource.Game));
        var tooLong = Ask("items", "game:long");
        Assert.Equal(5, tooLong.Rc);  // KILN_ERR_BUFFER_TOO_SMALL: past KILN_REGISTRY_NAME_MAX (255 bytes)
        Assert.Equal((nuint)300, tooLong.Length);
        DisplayNames.RegisterEntries("items", id => ("Wood Logs", DisplayNameSource.Game));
        Assert.Equal(5, Ask("items", "game:a", cap: 4).Rc);   // a buffer it does not fit in, with its NUL
        Assert.Equal(0, Ask("items", "game:a", cap: 10).Rc);  // 9 bytes and the NUL
        Assert.Equal(1, Ask("items", "game:a", cap: 0).Rc);   // no buffer: KILN_ERR_INVALID_ARGUMENT
        Assert.Equal(1, Ask("", "game:a").Rc);                // no registry
        Assert.Equal(1, Ask("items", "").Rc);                 // no id
    }

    [Fact]
    public void The_table_mirror_has_set_names_at_88_of_96_bytes()
    {
        Assert.Equal(96, Marshal.SizeOf<RegistryReportNames.Table>());
        Assert.Equal(88, (int)Marshal.OffsetOf<RegistryReportNames.Table>(nameof(RegistryReportNames.Table.SetNames)));
        Assert.Equal(80, (int)Marshal.OffsetOf<RegistryReportNames.Table>(nameof(RegistryReportNames.Table.Unsubscribe)));
    }
}
