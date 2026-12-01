// SPDX-License-Identifier: MIT
// The toast at the first main menu when mods did not start (ModStartNotice): its words for a count, and when it is armed.
using System.Reflection;
using Xunit;

namespace Kiln.ModStartNoticeTests;

public sealed class ModStartNoticeTests
{
    [Fact]
    public void One_toast_says_how_many_and_where_to_look()
    {
        Assert.Null(ModStartNotice.Text(0));
        Assert.Equal("Kiln: 1 mod did not start. See Mods in the Kiln menu, or the launcher's Play page.", ModStartNotice.Text(1));
        Assert.Equal("Kiln: 4 mods did not start. See Mods in the Kiln menu, or the launcher's Play page.", ModStartNotice.Text(4));
    }

    /// <summary>A client's mods load in the menu and Kiln.Ui may start after the main menu is up: the main menu at Kiln.Ui's
    /// start arms the notice as the arrival there does; a build whose screens Kiln does not read is in the menu too.</summary>
    [Fact]
    public void Armed_at_the_main_menu_whether_kiln_ui_starts_before_or_on_it()
    {
        Assert.True(ModStartNotice.AtStart(true, ScreenKind.MainMenu));
        Assert.False(ModStartNotice.AtStart(true, ScreenKind.Title));
        Assert.True(ModStartNotice.AtStart(false, ScreenKind.None));
        Assert.True(ModStartNotice.Arrives(ScreenKind.Title, ScreenKind.MainMenu));
        Assert.True(ModStartNotice.Arrives(ScreenKind.Loading, ScreenKind.MainMenu));
        Assert.False(ModStartNotice.Arrives(ScreenKind.MainMenu, ScreenKind.MainMenu));
        Assert.False(ModStartNotice.Arrives(ScreenKind.MainMenu, ScreenKind.Loading));
    }

    /// <summary>Kiln.Ui's start (UiEngine.EnsureStarted) calls ModStartNotice.Start right after Ui.Screens.Start, which reads
    /// the screen it starts at. (EnsureStarted itself is not run here: its IL says what it calls.)</summary>
    [Fact]
    public void Kiln_ui_start_checks_the_screen_it_starts_at()
    {
        var ensure = typeof(UiEngine).GetMethod(nameof(UiEngine.EnsureStarted), BindingFlags.Public | BindingFlags.Static)!;
        var il = ensure.GetMethodBody()!.GetILAsByteArray()!;
        var calls = new List<MethodBase>();
        for (var i = 0; i + 4 < il.Length; i++)
        {
            if (il[i] is not (0x28 or 0x6F)) continue;  // call, callvirt
            var token = BitConverter.ToInt32(il, i + 1);
            if ((token >>> 24) is not (0x06 or 0x0A or 0x2B)) continue;
            try { calls.Add(ensure.Module.ResolveMethod(token)!); }
            catch (Exception e) when (e is ArgumentException or BadImageFormatException) { continue; }
            i += 4;
        }
        var screens = calls.FindIndex(m => m.DeclaringType?.FullName == "Kiln.Ui+Screens" && m.Name == "Start");  // Kiln.Ui is also a namespace here
        Assert.True(screens >= 0, "EnsureStarted no longer calls Ui.Screens.Start");
        Assert.True(screens + 1 < calls.Count && calls[screens + 1].DeclaringType == typeof(ModStartNotice) && calls[screens + 1].Name == nameof(ModStartNotice.Start),
            "EnsureStarted does not call ModStartNotice.Start right after Ui.Screens.Start");
    }
}
