// SPDX-License-Identifier: MIT
// kiln#185: the Server page's dialog (a server window, PageServer.cs) can be resized by the player. First use: plate 14's
// 635 units wide and as tall as its rows, inside the screen; after a drag: the player's size, kept for that window; on a
// smaller screen: clamped back inside it. No game: ServerDialogSize's arithmetic.
using Xunit;

namespace Kiln.ServerDialogSizeTests;

[Collection(Kiln.FakeUi.UiSerial.Name)]
public sealed class ServerDialogSizeTests : IDisposable
{
    private const float U = 1.5f;  // pixels per unit
    private readonly string _previousRoot = KilnPaths.Root;
    private readonly string _root = Path.Combine(Path.GetTempPath(), "kiln-sdsize-" + Guid.NewGuid().ToString("N"));

    public ServerDialogSizeTests()
    {
        Directory.CreateDirectory(Path.Combine(_root, "config"));
        KilnPaths.Root = _root;
        KilnPaths.Config = null!;
        UiPlacements.ResetForTests();
        UiPlacements.Debounce = TimeSpan.FromHours(1);
    }

    public void Dispose()
    {
        UiPlacements.ResetForTests();
        KilnPaths.Root = _previousRoot;
        KilnPaths.Config = null!;
        try { Directory.Delete(_root, true); }
        catch (IOException) { }
    }

    [Fact]
    public void The_size_the_player_gave_is_remembered_per_window_across_starts()
    {
        Assert.Null(ServerDialogSize.Remembered("setup"));
        ServerDialogSize.Remember("setup", (900, 700));
        ServerDialogSize.Remember("admins", (500, 300));
        UiPlacements.Flush();
        UiPlacements.Forget();  // a new start reads the file again
        Assert.Equal((900f, 700f), ServerDialogSize.Remembered("setup"));
        Assert.Equal((500f, 300f), ServerDialogSize.Remembered("admins"));
        Assert.Null(ServerDialogSize.Remembered("other"));
        // Kiln's own entries in ui-placement.json, apart from any window a mod remembers
        Assert.NotNull(UiPlacements.Get("kiln", true, ServerDialogSize.PlacementPrefix + "setup"));
    }

    [Fact]
    public void The_dialog_has_resize_grips_on_its_right_edge_bottom_edge_and_corner()
    {
        Assert.Equal(new[] { ServerDialogSize.Edge.Right, ServerDialogSize.Edge.Bottom, ServerDialogSize.Edge.Corner }, ServerDialogSize.Grips);
        // the corner beats either edge; inside the panel past the grip's half, outside past its width: nothing
        float x0 = 100, y0 = 100, x1 = 900, y1 = 700, g = 20;
        Assert.Equal(ServerDialogSize.Edge.Corner, ServerDialogSize.EdgeAt(x1 + 5, y1 + 5, x0, y0, x1, y1, g));
        Assert.Equal(ServerDialogSize.Edge.Right, ServerDialogSize.EdgeAt(x1 + 5, 400, x0, y0, x1, y1, g));
        Assert.Equal(ServerDialogSize.Edge.Right, ServerDialogSize.EdgeAt(x1 - 5, 400, x0, y0, x1, y1, g));
        Assert.Equal(ServerDialogSize.Edge.Bottom, ServerDialogSize.EdgeAt(500, y1 + 5, x0, y0, x1, y1, g));
        Assert.Equal(ServerDialogSize.Edge.None, ServerDialogSize.EdgeAt(500, 400, x0, y0, x1, y1, g));
        Assert.Equal(ServerDialogSize.Edge.None, ServerDialogSize.EdgeAt(x1 + 30, 400, x0, y0, x1, y1, g));
    }

    [Fact]
    public void First_use_is_the_default_size_clamped_to_the_screen()
    {
        // a big screen: the default as it is
        Assert.Equal((635 * U, 400f), ServerDialogSize.Fit(null, 635 * U, 400, 3840, 2160, U));
        // a small one: at most the screen less the margins (80 units across, 160 down)
        var (w, h) = ServerDialogSize.Fit(null, 635 * U, 2000, 900, 700, U);
        Assert.Equal(900 - 80 * U, w);
        Assert.Equal(700 - 160 * U, h);
        // a short page: at least the minimum height
        Assert.Equal(ServerDialogSize.MinH * U, ServerDialogSize.Fit(null, 635 * U, 10, 3840, 2160, U).H);
    }

    [Fact]
    public void A_size_the_player_dragged_is_kept_and_clamped_back_inside_a_smaller_screen()
    {
        (float W, float H) player = (1000, 900);  // units
        Assert.Equal((1000 * U, 900 * U), ServerDialogSize.Fit(player, 635 * U, 400, 3840, 2160, U));
        // the screen got smaller: inside it again
        Assert.Equal((1280 - 80 * U, 720 - 160 * U), ServerDialogSize.Fit(player, 635 * U, 400, 1280, 720, U));
        // a screen smaller than the minimum: the screen wins, never a size under 1 pixel
        var (w, h) = ServerDialogSize.Fit(player, 635 * U, 400, 100, 100, U);
        Assert.True(w is >= 1 and <= 100 && h is >= 1 and <= 100);
    }

    [Fact]
    public void Dragging_a_grip_resizes_the_centred_dialog_within_its_limits()
    {
        // the dialog stays centred: the corner follows the pointer when the size changes by twice the drag
        Assert.Equal((800 / U + 2 * 50 / U, 600 / U + 2 * 30 / U), ServerDialogSize.Drag(800, 600, ServerDialogSize.Edge.Corner, 50, 30, 3840, 2160, U));
        Assert.Equal((800 / U + 2 * 50 / U, 600 / U), ServerDialogSize.Drag(800, 600, ServerDialogSize.Edge.Right, 50, 30, 3840, 2160, U));
        Assert.Equal((800 / U, 600 / U + 2 * 30 / U), ServerDialogSize.Drag(800, 600, ServerDialogSize.Edge.Bottom, 50, 30, 3840, 2160, U));
        // never under the minimum, never over the screen
        Assert.Equal((ServerDialogSize.MinW, ServerDialogSize.MinH), ServerDialogSize.Drag(800, 600, ServerDialogSize.Edge.Corner, -5000, -5000, 3840, 2160, U));
        Assert.Equal(((1920 - 80 * U) / U, (1080 - 160 * U) / U), ServerDialogSize.Drag(800, 600, ServerDialogSize.Edge.Corner, 5000, 5000, 1920, 1080, U));
    }

    [Fact]
    public void A_click_on_a_grip_is_no_resize_until_the_pointer_moves()
    {
        // (review) a press that does not move would have pinned the window's size: its height no longer followed its rows
        Assert.False(ServerDialogSize.Moved(0, 0));
        Assert.False(ServerDialogSize.Moved(ServerDialogSize.DragStart - 1, -(ServerDialogSize.DragStart - 1)));
        Assert.True(ServerDialogSize.Moved(ServerDialogSize.DragStart, 0));
        Assert.True(ServerDialogSize.Moved(0, -ServerDialogSize.DragStart));
    }

    [Fact]
    public void A_size_the_player_gives_is_never_shorter_than_the_dialogs_own_parts()
    {
        // (review) 240 units is less than the head, a two-line title and the foot: the rows ran under the foot's buttons
        const float least = 500 * U;
        Assert.Equal(least / U, ServerDialogSize.Drag(800, 600, ServerDialogSize.Edge.Bottom, 0, -5000, 3840, 2160, U, least).H);
        Assert.Equal(least, ServerDialogSize.Fit((900, 300), 635 * U, 400, 3840, 2160, U, least).H);
        // the default height is the rows' own (as before); the screen still wins over both
        Assert.Equal(400f, ServerDialogSize.Fit(null, 635 * U, 400, 3840, 2160, U, least).H);
        Assert.Equal(720 - 160 * U, ServerDialogSize.Fit((900, 300), 635 * U, 400, 1280, 720, U, least).H);
    }

    [Fact]
    public void Numbers_that_are_not_numbers_never_reach_the_dialog()
    {
        // a NaN or infinite screen size, unit, default height or least height: a finite size of at least 1 pixel
        foreach (var bad in new[] { float.NaN, float.PositiveInfinity, float.NegativeInfinity })
        {
            var sizes = new[]
            {
                ServerDialogSize.Fit(null, bad, bad, 3840, 2160, U),
                ServerDialogSize.Fit((900, 700), 635 * U, 400, bad, bad, U),
                ServerDialogSize.Fit((900, 700), 635 * U, 400, 3840, 2160, bad, bad),
                ServerDialogSize.Drag(800, 600, ServerDialogSize.Edge.Corner, bad, bad, 3840, 2160, U, bad),
                ServerDialogSize.Drag(bad, bad, ServerDialogSize.Edge.Corner, 10, 10, bad, bad, bad),
            };
            foreach (var (w, h) in sizes) Assert.True(float.IsFinite(w) && float.IsFinite(h) && w >= 1 && h >= 1, $"{bad}: {w} x {h}");
        }
    }

    [Fact]
    public void A_hand_edited_placement_file_gives_no_bad_size()
    {
        // ui-placement.json edited by hand: a negative, zero, text or overflowing size is no size (the default); a huge one
        // is clamped to the screen when drawn
        var p = ServerDialogSize.PlacementPrefix;
        File.WriteAllText(Path.Combine(_root, "config", UiPlacements.FileName), $$"""
            { "version": 1, "mods": { "kiln": { "windows": {
              "{{p}}neg": { "x": 0.5, "y": 0.5, "width": -900, "height": 700 },
              "{{p}}zero": { "x": 0.5, "y": 0.5, "width": 900, "height": 0 },
              "{{p}}text": { "x": 0.5, "y": 0.5, "width": "wide", "height": 700 },
              "{{p}}over": { "x": 0.5, "y": 0.5, "width": 1e39, "height": 700 },
              "{{p}}sum": { "x": 0.5, "y": 0.5, "width": 3e38, "height": 3e38 },
              "{{p}}huge": { "x": 0.5, "y": 0.5, "width": 1e30, "height": 1e30 }
            } } } }
            """);
        UiPlacements.Forget();
        foreach (var k in new[] { "neg", "zero", "text", "over", "sum" }) Assert.Null(ServerDialogSize.Remembered(k));
        var huge = ServerDialogSize.Remembered("huge");
        Assert.NotNull(huge);
        Assert.Equal((1920 - 80 * U, 1080 - 160 * U), ServerDialogSize.Fit(huge, 635 * U, 400, 1920, 1080, U));
    }

    [Fact]
    public void A_window_key_with_odd_characters_is_remembered_as_it_is()
    {
        // a key is the server's mod name (any text up to 64 characters) and the window's id: the file escapes it
        const string odd = "mod \"x\"\\ü\n##/{}:setup";
        ServerDialogSize.Remember(odd, (700, 500));
        UiPlacements.Flush();
        UiPlacements.Forget();
        Assert.Equal((700f, 500f), ServerDialogSize.Remembered(odd));
        Assert.Null(ServerDialogSize.Remembered("mod \"x\""));
    }
}
