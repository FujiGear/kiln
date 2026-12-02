// SPDX-License-Identifier: MIT
// An owner's Settings form that throws while it is drawn (player report 12-02, 0.2.0-dev.32.10, menu-settings-stuck): Mods > a mod
// > Settings, scrolling a mod's long form; the pointer came onto a slider whose range only ends the slider and that has no unit,
// the inspector made its exact-value box and String.Replace("") threw (SettingsInspector.Exact). The throw left PageSettings.Draw,
// the shell gave the Settings section to today's page for the session (KilnShell.PageFault), and every mod's Settings then showed
// Kiln's own old settings page (Look, Language, backdrop-client), the menu closed and opened again too. Here: the page drawn
// through the real UiDraw over fake kiln.ui and kiln.ui.widgets tables, as the shell draws it frame after frame.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using Kiln.FakeUi;
using Kiln.SettingsPageTests;
using Xunit;

#pragma warning disable KILNX033 // the redesign's experimental surface

namespace Kiln.SettingsFormFaultTests;

public sealed class LanternConfig
{
    public bool Lit { get; set; } = true;
}

[Collection(UiSerial.Name)]
public sealed unsafe class SettingsFormFaultTests : IDisposable
{
    private const string Mod = "flame-altars", Other = "lantern-keeper";

    // every text field the page drew this frame: (its id, the text it was given)
    private static readonly List<(string Id, string Text)> Fields = [];

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static uint TextField(NativeStr id, NativeStr label, byte* buf, nuint cap, NativeStr placeholder, uint flags, NativeStr error)
    {
        var len = 0;
        while ((nuint)len < cap && buf[len] != 0) len++;
        lock (Fields) Fields.Add((id.ToString(), Encoding.UTF8.GetString(buf, len)));
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static byte PanelBegin(NativeStr id, uint style, float w, float h) => 1;

    // every other slot: does nothing and answers 0 (x64: the caller cleans up any arguments it passed)
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static nint Zero() => 0;

    private readonly IKilnBackend _previous = Backend.Current;
    private readonly FakeUiTable.Backend _backend = new();
    private readonly string _previousRoot = KilnPaths.Root;
    private readonly string _root = Path.Combine(Path.GetTempPath(), "kiln-settingsfault-" + Guid.NewGuid().ToString("N"));
    private readonly WidgetsNative.Table* _table;
    private readonly UiDraw _ui = new();
    private readonly ModContext _mod, _other;
    private readonly ConfigFile _file;

    public SettingsFormFaultTests()
    {
        FakeUiTable.Install();
        var size = sizeof(WidgetsNative.Table2);
        _table = (WidgetsNative.Table*)NativeMemory.AllocZeroed((nuint)size);
        _table->Header = new ServiceHeader { Size = (uint)size, Version = 1 };
        var slots = (nint*)((byte*)_table + sizeof(ServiceHeader));
        for (var i = 0; i < (size - sizeof(ServiceHeader)) / sizeof(nint); i++) slots[i] = (nint)(delegate* unmanaged[Cdecl]<nint>)&Zero;
        _table->PanelBegin = &PanelBegin;
        _table->TextField = &TextField;
        FakeUiTable.Other[WidgetsNative.Service] = (nint)_table;
        Backend.Current = _backend;
        UiNative.ResetForTests();
        ThemeNative.ResetForTests();
        WidgetsNative.ResetForTests();
        _ui.Frame.Number = 7000;  // past any frame another test noted widgets in
        lock (Fields) Fields.Clear();

        Directory.CreateDirectory(Path.Combine(_root, "config"));
        KilnPaths.Root = _root;
        KilnPaths.Config = null!;
        Config.Reset();
        ConfigScreens.ResetForTests();
        SettingsOwners.ResetForTests();
        SettingsActions.ResetForTests();
        PlayerLook.ResetForTests();
        PlayerLook.PathOverride = Path.Combine(_root, "kiln.json");
        _mod = Register<AltarConfig>(Mod, "Flame Altars", 0);
        _other = Register<LanternConfig>(Other, "Lantern Keeper", 1);
        _file = Config.All.Single(f => f.ModId == Mod);
    }

    private ModContext Register<T>(string id, string name, ulong owner) where T : class, new()
    {
        var mod = HostAccess.CreateContext(new ModInfo(id, name, "1.0.0", _root), owner, _root);
        var previous = HostAccess.Current;
        HostAccess.Current = mod;
        try { Config.Register<T>(); }
        finally { HostAccess.Current = previous; }
        return mod;
    }

    public void Dispose()
    {
        ConfigScreens.ResetForTests();
        SettingsOwners.ResetForTests();
        SettingsActions.ResetForTests();
        PlayerLook.ResetForTests();
        _mod.Retire();
        _other.Retire();
        Config.Reset();
        KilnPaths.Root = _previousRoot;
        KilnPaths.Config = null!;
        Backend.Current = _previous;
        UiNative.ResetForTests();
        ThemeNative.ResetForTests();
        WidgetsNative.ResetForTests();
        FakeUiTable.Free();
        NativeMemory.Free(_table);
        try { Directory.Delete(_root, true); }
        catch (IOException) { }
    }

    private static (ShellNav Nav, ShellPageContext Ctx) Shell()
    {
        var nav = new ShellNav();
        nav.Open(ShellSection.Settings);
        return (nav, new ShellPageContext(nav) { Content = new PageRect(356, 154, 1492, 804) });
    }

    // One frame of the shell's Settings section: the page draws what its route says (KilnShell.DrawPage: a throw out of here is
    // what hands the section to today's page for the session)
    private void Frame(PageSettings page, ShellPageContext ctx, double nowMs)
    {
        _ui.Frame.Number++;
        lock (Fields) Fields.Clear();
        ctx.NowMs = nowMs;
        ctx.BeginFrame(ShellEntry.None);
        page.Draw(_ui, ctx);
    }

    private static string? Exact()
    {
        lock (Fields) return Fields.Where(f => f.Id == "##exact").Select(f => f.Text).Cast<string?>().FirstOrDefault();
    }

    private int Logged(string what)
    {
        lock (_backend.Logs) return _backend.Logs.Count(l => l.Contains(what, StringComparison.Ordinal));
    }

    [Fact]
    public void A_slider_without_a_unit_whose_range_only_ends_the_slider_shows_its_exact_value_box()
    {
        // [Range(1, 10, SoftMax = true)] int LedgerPages: no unit (the field's Unit is ""), as a slider of the player's mod had
        var (_, ctx) = Shell();
        var page = new PageSettings();
        Assert.True(page.Open("owner:" + Mod, ctx));
        var key = _file.Id + "/ledgerPages";
        Assert.Equal("", SettingsOwners.Source(Mod)!.Owner().Fields.Single(f => f.Key == key).Unit);
        page.Inspected = key;  // the pointer came onto its row while the form scrolled
        Frame(page, ctx, 1000);
        Assert.Equal("3", Exact());
        Assert.Equal(0, Logged("threw"));
    }

    [Fact]
    public void An_exact_value_is_the_number_without_its_unit()
    {
        var f = new SettingField { Key = "r", Label = "Radius", Kind = SettingControl.Slider, Min = 40, Max = 240, SoftMax = true };
        Assert.Equal("3", SettingsText.Exact(f, 3.0));
        Assert.Equal("180", SettingsText.Exact(f with { Unit = " m" }, 180.0));
        Assert.Equal("85.5", SettingsText.Exact(f with { Unit = "%", Digits = 1 }, 85.5));
        Assert.Equal("", SettingsText.Exact(f, null));
    }

}
