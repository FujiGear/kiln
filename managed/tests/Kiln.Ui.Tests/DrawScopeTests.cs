// SPDX-License-Identifier: MIT
// kiln.ui's draw scopes (0.2.0-dev.32.17, kiln_ui.h draw_scope_begin / draw_scope_end; native/services/ui/imgui_errors.h):
// the slots' place after chat_lines, and UiModCalls.Invoke beginning the mod's scope with its owner around each call and
// ending it after (also when the call throws), none for Kiln's own calls or an older kiln.ui. No game: a fake kiln.ui table.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln.FakeUi;
using Xunit;

namespace Kiln.DrawScopeTests;

[Collection(UiSerial.Name)]
public sealed unsafe class DrawScopeTests : IDisposable
{
    private readonly IKilnBackend _previous;
    private static readonly List<string> Calls = [];
    private static ulong _next;

    public DrawScopeTests()
    {
        _previous = Backend.Current;
        FakeUiTable.Install();
        Backend.Current = new FakeUiTable.Backend();
        UiNative.ResetForTests();
        Calls.Clear();
        _next = 100;
    }

    public void Dispose()
    {
        Backend.Current = _previous;
        UiNative.ResetForTests();
        FakeUiTable.Free();
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static ulong Begin(ulong owner)
    {
        var token = ++_next;
        Calls.Add($"begin {owner} -> {token}");
        return token;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void End(ulong token) => Calls.Add($"end {token}");

    private static ModContext Mod(string id, ulong owner) =>
        HostAccess.CreateContext(new ModInfo(id, id, "1.0.0", Path.GetTempPath()), owner, Path.GetTempPath());

    [Fact]
    public void The_draw_scope_slots_follow_chat_lines()
    {
        Assert.Equal(1128, sizeof(UiNativeDrawScope.TableDrawScope));
        Assert.Equal(1112, (int)Marshal.OffsetOf<UiNativeDrawScope.TableDrawScope>(nameof(UiNativeDrawScope.TableDrawScope.BeginFn)));
        Assert.Equal(1120, (int)Marshal.OffsetOf<UiNativeDrawScope.TableDrawScope>(nameof(UiNativeDrawScope.TableDrawScope.EndFn)));
    }

    [Fact]
    public void A_mods_call_is_its_draw_scope_ended_after_it()
    {
        UiNativeDrawScope.BeginOverride = &Begin;
        UiNativeDrawScope.EndOverride = &End;
        var mod = Mod("shaper", 42);
        var ran = UiModCalls.Invoke(mod, static (List<string> c) => c.Add("draw"), Calls, "window 'Shaper'");
        Assert.True(ran);
        Assert.Equal(["begin 42 -> 101", "draw", "end 101"], Calls);
    }

    [Fact]
    public void A_call_that_throws_still_ends_its_scope()
    {
        UiNativeDrawScope.BeginOverride = &Begin;
        UiNativeDrawScope.EndOverride = &End;
        var mod = Mod("shaper", 7);
        var ran = UiModCalls.Invoke(mod, static (List<string> c) =>
        {
            c.Add("draw");
            throw new InvalidOperationException("a mod's mistake");
        }, Calls, "window 'Shaper'");
        Assert.False(ran);
        Assert.Equal(["begin 7 -> 101", "draw", "end 101"], Calls);
    }

    [Fact]
    public void Nested_mod_calls_end_innermost_first()
    {
        UiNativeDrawScope.BeginOverride = &Begin;
        UiNativeDrawScope.EndOverride = &End;
        var outer = Mod("outer", 1);
        var inner = Mod("inner", 2);
        UiModCalls.Invoke(outer, c =>
        {
            c.Add("outer");
            UiModCalls.Invoke(inner, static (List<string> c2) => c2.Add("inner"), c, "inner");
        }, Calls, "outer");
        Assert.Equal(["begin 1 -> 101", "outer", "begin 2 -> 102", "inner", "end 102", "end 101"], Calls);
    }

    [Fact]
    public void Kilns_own_calls_and_owner_0_have_no_scope()
    {
        UiNativeDrawScope.BeginOverride = &Begin;
        UiNativeDrawScope.EndOverride = &End;
        UiModCalls.Invoke(null, static (List<string> c) => c.Add("kiln"), Calls, "Kiln's own");
        UiModCalls.Invoke(Mod("test", 0), static (List<string> c) => c.Add("owner 0"), Calls, "no owner");
        Assert.Equal(["kiln", "owner 0"], Calls);
    }

    [Fact]
    public void An_older_kiln_ui_has_no_draw_scopes()
    {
        // the fake table is kiln.ui v4's size: no draw_scope slots
        Assert.Equal(0ul, UiNativeDrawScope.Begin(5));
        UiNativeDrawScope.End(0);
        Assert.True(UiModCalls.Invoke(Mod("test", 5), static (List<string> c) => c.Add("draw"), Calls, "window"));
        Assert.Equal(["draw"], Calls);
    }
}
