// SPDX-License-Identifier: MIT
// (0.2.0-dev.32.11, notice-dup) the mods-did-not-start toast is one the player clicks away (UiEngine.AddToast's dismiss,
// ToastItem.Dismiss): no timer; a click on it, a click anywhere on a game screen where the pointer is free (the main menu,
// the pause menu...), or the Kiln menu opening dismisses it. A click in the play view (mouse look) does not, and no click
// is ever taken: toasts capture no input. Everyday toasts keep their timer. No game: kiln.ui is not here (UiNative off).
using Kiln.FakeUi;
using Xunit;

namespace Kiln.StickyToastTests;

[Collection(UiSerial.Name)]
public sealed class StickyToastTests : IDisposable
{
    private static readonly DateTime T0 = new(2026, 12, 2, 18, 0, 0, DateTimeKind.Utc);

    public StickyToastTests()
    {
        UiEngine.ClearToasts();
        UiEngine.ToastFrame(false, false, ScreenKind.None, T0);  // no button held from an earlier test
    }

    public void Dispose() => UiEngine.ClearToasts();

    private static (ToastItem Sticky, ToastItem Everyday) Both()
    {
        UiEngine.AddToast("Kiln: 3 mods did not start.\nA, B, C\nSee Mods.", ToastKind.Warning, ModStartNotice.Seconds, HudAnchor.BottomRight, dismiss: true);
        UiEngine.AddToast("Altar pinned", ToastKind.Success, 3);
        var all = UiEngine.ToastsNow();
        return (Assert.Single(all, t => t.Dismiss), Assert.Single(all, t => !t.Dismiss));
    }

    [Fact]
    public void It_does_not_expire_on_its_timer_while_everyday_toasts_do()
    {
        var (sticky, everyday) = Both();
        Assert.Equal(DateTime.MaxValue, sticky.Until);
        Assert.True(sticky.HoldMs(T0.AddHours(1)) >= TimeSpan.FromDays(1).TotalMilliseconds);
        Assert.Equal(everyday.Start.AddSeconds(3), everyday.Until);
        Assert.Equal(3000, everyday.HoldMs(T0));
        // nothing dismisses an everyday toast; it ends on its timer
        Assert.False(everyday.DismissAt(T0));
        Assert.Equal(1, UiEngine.DismissToasts(T0));
        Assert.Null(everyday.DismissedAt);
        Assert.Equal(everyday.Start.AddSeconds(3), everyday.Until);
    }

    [Fact]
    public void The_native_hold_cannot_expire_after_a_day_without_a_click()
    {
        var item = new ToastItem("Mods did not start", ToastKind.Warning, 12, HudAnchor.BottomRight, T0, dismiss: true);
        foreach (var now in new[] { T0, T0.AddHours(25), T0.AddDays(7) })
            Assert.True(item.HoldMs(now) > (now - item.Start).TotalMilliseconds, "the native phase would finish an undismissed toast");
        Assert.Equal(DateTime.MaxValue, item.Until);
        Assert.Null(item.DismissedAt);
    }

    [Fact]
    public void Opening_the_Kiln_menu_dismisses_it()
    {
        var (sticky, everyday) = Both();
        UiEngine.ToastFrame(false, false, ScreenKind.InGame, T0);
        Assert.Null(sticky.DismissedAt);
        UiEngine.ToastFrame(true, false, ScreenKind.InGame, T0.AddSeconds(30));
        Assert.Equal(T0.AddSeconds(30), sticky.DismissedAt);
        Assert.Equal(T0.AddSeconds(30 + ToastItem.LeaveSeconds), sticky.Until);  // it leaves from there
        Assert.Null(everyday.DismissedAt);
        Assert.True(UiEngine.DismissesToasts(true, false, ScreenKind.None));
    }

    [Fact]
    public void A_click_anywhere_on_the_main_menu_or_another_free_pointer_screen_dismisses_it()
    {
        var (sticky, _) = Both();
        UiEngine.ToastFrame(false, true, ScreenKind.MainMenu, T0.AddSeconds(2));
        Assert.Equal(T0.AddSeconds(2), sticky.DismissedAt);
        foreach (var k in new[] { ScreenKind.MainMenu, ScreenKind.PauseMenu, ScreenKind.Settings, ScreenKind.Inventory, ScreenKind.Map,
                     ScreenKind.Journal, ScreenKind.Character, ScreenKind.Crafting, ScreenKind.SkillTree, ScreenKind.Storage, ScreenKind.Dialog })
            Assert.True(UiEngine.DismissesToasts(false, true, k), k.ToString());
    }

    [Fact]
    public void A_click_in_the_world_does_not_dismiss_it_and_a_held_button_is_one_click()
    {
        var (sticky, _) = Both();
        foreach (var k in new[] { ScreenKind.InGame, ScreenKind.Loading, ScreenKind.Cinematic, ScreenKind.Title, ScreenKind.Credits,
                     ScreenKind.Chat, ScreenKind.None })
        {
            Assert.False(UiEngine.DismissesToasts(false, true, k), k.ToString());
            UiEngine.ToastFrame(false, true, k, T0);
            UiEngine.ToastFrame(false, false, k, T0);
        }
        Assert.Null(sticky.DismissedAt);
        // held down in the world (an attack) and still held when the pause menu opens: no new press, no dismissal
        UiEngine.ToastFrame(false, true, ScreenKind.InGame, T0);
        UiEngine.ToastFrame(false, true, ScreenKind.PauseMenu, T0.AddSeconds(1));
        Assert.Null(sticky.DismissedAt);
        UiEngine.ToastFrame(false, false, ScreenKind.PauseMenu, T0.AddSeconds(2));
        UiEngine.ToastFrame(false, true, ScreenKind.PauseMenu, T0.AddSeconds(3));
        Assert.Equal(T0.AddSeconds(3), sticky.DismissedAt);
    }

    [Fact]
    public void It_captures_no_input()
    {
        var before = UiEngine.CaptureWanted();
        Both();
        Assert.Equal(before, UiEngine.CaptureWanted());
        UiEngine.ToastFrame(false, true, ScreenKind.MainMenu, T0);
        Assert.Equal(before, UiEngine.CaptureWanted());
    }

    [Fact]
    public void Everyday_toasts_past_eight_never_push_it_out()
    {
        var (sticky, _) = Both();
        for (var i = 0; i < 12; i++) UiEngine.AddToast("t" + i, ToastKind.Info, 3);
        var all = UiEngine.ToastsNow();
        Assert.Equal(8, all.Length);
        Assert.Contains(sticky, all);
    }

    [Fact]
    public void The_mods_did_not_start_notice_is_one_the_player_clicks_away()
    {
        var src = File.ReadAllText(Path.Combine(Root(), "managed", "services", "Kiln.Ui", "ModStartNotice.cs"));
        Assert.Contains("UiEngine.AddToast(text, ToastKind.Warning, Seconds, HudAnchor.BottomRight, dismiss: true);", src);
    }

    private static string Root([System.Runtime.CompilerServices.CallerFilePath] string source = "")
    {
        var d = Path.GetDirectoryName(source);
        while (d is not null && !File.Exists(Path.Combine(d, "VERSION"))) d = Path.GetDirectoryName(d);
        return d ?? throw new InvalidOperationException("no repository above " + source);
    }
}
