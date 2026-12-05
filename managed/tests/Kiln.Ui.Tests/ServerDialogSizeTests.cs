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
}
