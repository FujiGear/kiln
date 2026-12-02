// SPDX-License-Identifier: MIT
// The toast at the first main menu when mods did not start (ModStartNotice): its words (the count, at most three names, where to
// look), and when it is armed.
using System.Reflection;
using Xunit;

namespace Kiln.ModStartNoticeTests;

public sealed class ModStartNoticeTests
{
    private const string Where = "See Mods in the Kiln menu, or the launcher's Play page.";

    [Fact]
    public void One_toast_says_how_many_and_where_to_look()
    {
        Assert.Null(ModStartNotice.Text([]));
        Assert.Equal("Kiln: 1 mod did not start.\nHollow Halls Progression\n" + Where, ModStartNotice.Text(["Hollow Halls Progression"]));
    }

    /// <summary>(notice-dup, 32.11: the player asked, the owner OK'd) at most three names, then "and N more"; the whole
    /// list stays on the Mods page.</summary>
    [Fact]
    public void The_toast_names_at_most_three_mods_then_how_many_more()
    {
        Assert.Equal("Kiln: 3 mods did not start.\nHollow Halls Progression, Find, Unlock Map Markers\n" + Where,
            ModStartNotice.Text(["Hollow Halls Progression", "Find", "Unlock Map Markers"]));
        Assert.Equal("Kiln: 5 mods did not start.\nHollow Halls Progression, Find, Unlock Map Markers and 2 more\n" + Where,
            ModStartNotice.Text(["Hollow Halls Progression", "Find", "Unlock Map Markers", "Vein Mining", "Auto Loot"]));
        Assert.Equal("Kiln: 4 mods did not start.\nA, B, C and 1 more\n" + Where, ModStartNotice.Text(["A", "B", "C", "D"]));
    }

    /// <summary>The names are under the title, in the toast's body: kiln.ui.chrome draws the body a size smaller than the
    /// title (window_skin.h kToastBody 18 under kToastTitle 24, the UI_SECONDARY text style); the title is the count.</summary>
    [Fact]
    public void The_names_are_the_toasts_body_a_size_under_its_title()
    {
        var text = ModStartNotice.Text(["Hollow Halls Progression", "Find", "Unlock Map Markers", "Vein Mining", "Auto Loot"])!;
        var (title, body) = UiToastsLook.Split(text);
        Assert.Equal("Kiln: 5 mods did not start.", title);
        Assert.StartsWith("Hollow Halls Progression, Find, Unlock Map Markers and 2 more\n", body);
        var item = new ToastItem(text, ToastKind.Warning, ModStartNotice.Seconds, HudAnchor.BottomRight, DateTime.UtcNow);
        Assert.Equal(title, item.Title);
        Assert.Equal(body, item.Body);
    }

    /// <summary>A row's name, else its id; the rows that need attention, in the Mods page's order.</summary>
    [Fact]
    public void The_names_are_the_rows_that_need_attention()
    {
        CatalogMod Row(string id, string name, ModRunState state, bool missing = false) =>
            new() { Engine = "greeneye", Id = id, Name = name, State = state, Missing = missing };
        var names = ModStartNotice.Names([Row("ok", "Fine", ModRunState.Loaded), Row("find", "Find", ModRunState.Failed),
            Row("hhp", "", ModRunState.Failed), Row("gone", "Gone", ModRunState.Loaded, missing: true)]);
        Assert.Equal(["Find", "hhp", "Gone"], names);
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
