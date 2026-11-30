// SPDX-License-Identifier: MIT
// The Kiln menu's config page and entries marked [RequiresRestart] (AlphaNovaLight, 11-29): Apply saves such an entry
// in the file only, its running value stays until the mod loads again. The row went back to the running value once
// the tick saved it, so a ticked box came back unticked and the change looked thrown away. The row now shows the
// saved value and says it applies at the next start. No game: a fake kiln.ui table, a config registered by a test mod,
// and the tick's save called by hand.
using Kiln.FakeUi;
using Xunit;

namespace Kiln.ConfigScreensRestartTests;

public sealed class RestartConfig
{
    [RequiresRestart]
    public bool BeyondSixteen { get; set; }

    [Range(1, 128), RequiresRestart]
    public int Altars { get; set; } = 16;
}

[Collection(UiSerial.Name)]
public sealed class ConfigScreensRestartTests : IDisposable
{
    private const string Mod = "restartmod";
    private readonly IKilnBackend _previous = Backend.Current;
    private readonly string _previousRoot = KilnPaths.Root;
    private readonly string _root = Path.Combine(Path.GetTempPath(), "kiln-configrestart-" + Guid.NewGuid().ToString("N"));
    private readonly UiDraw _ui = new();
    private readonly ModContext _mod;
    private readonly ConfigFile _file;

    public ConfigScreensRestartTests()
    {
        FakeUiTable.Install();
        Backend.Current = new FakeUiTable.Backend();
        UiNative.ResetForTests();
        Directory.CreateDirectory(Path.Combine(_root, "config"));
        KilnPaths.Root = _root;
        KilnPaths.Config = null!;
        Config.Reset();
        ConfigScreens.ResetForTests();
        _mod = HostAccess.CreateContext(new ModInfo(Mod, Mod, "1.0.0", _root), 0, _root);
        var previous = HostAccess.Current;
        HostAccess.Current = _mod;
        try { Config.Register<RestartConfig>(); }
        finally { HostAccess.Current = previous; }
        _file = Config.All.Single(f => f.ModId == Mod);
        FakeUiTable.OpenTables = true;
    }

    public void Dispose()
    {
        ConfigScreens.ResetForTests();
        _mod.Retire();
        Config.Reset();
        KilnPaths.Root = _previousRoot;
        KilnPaths.Config = null!;
        Backend.Current = _previous;
        UiNative.ResetForTests();
        FakeUiTable.Free();
        try { Directory.Delete(_root, true); }
        catch (IOException) { }
    }

    // one frame of the page; -> what the value widgets were given (beyondSixteen, altars)
    private double[] Draw()
    {
        FakeUiTable.Values.Clear();
        lock (FakeUiTable.Texts) FakeUiTable.Texts.Clear();
        FakeUiTable.Fields.Clear();
        ConfigScreens.Draw(_ui, Mod);
        return [.. FakeUiTable.Values];
    }

    private static bool Says(string part)
    {
        lock (FakeUiTable.Texts) return FakeUiTable.Texts.Any(t => t.Contains(part, StringComparison.Ordinal));
    }

    private static bool Shows(string text)
    {
        lock (FakeUiTable.Texts) return FakeUiTable.Texts.Contains(text);
    }

    [Fact]
    public void A_restart_entry_keeps_showing_the_saved_value_after_the_tick_and_says_when_it_applies()
    {
        Assert.Equal([0, 16], Draw());
        FakeUiTable.Set = (0, 1);                       // beyondSixteen is ticked
        Draw();
        FakeUiTable.Click = "Apply";
        Draw();
        ConfigScreens.RunCommits();                     // the tick saves it

        // the file holds it, the running value waits for the next start
        Assert.Equal(false, _file.Get("beyondSixteen"));
        Assert.Equal(true, _file.Entries.Single(e => e.Path == "beyondSixteen").FileValue);
        Assert.Contains("true", File.ReadAllText(_file.FilePath), StringComparison.Ordinal);

        // the box stays ticked (before: it showed the running value again, unticked), and the row says why
        Assert.Equal([1, 16], Draw());
        Assert.True(Says("next start"));
        Assert.False(Says("* beyondSixteen"));
        Assert.True(Shows("default"));                  // the saved value is not the default: the row offers it back
    }

    [Fact]
    public void Setting_a_restart_entry_back_to_its_running_value_clears_the_note()
    {
        ConfigScreens.Stage(_file, "altars", 40);
        FakeUiTable.Click = "Apply";
        Draw();
        ConfigScreens.RunCommits();
        Assert.Equal([0, 40], Draw());
        Assert.True(Says("next start"));

        FakeUiTable.Click = "All to defaults";          // the defaults are the running values here
        Draw();
        FakeUiTable.Click = "Apply";
        Draw();
        ConfigScreens.RunCommits();
        Assert.Equal(16, _file.Entries.Single(e => e.Path == "altars").FileValue);
        Assert.Equal([0, 16], Draw());
        Assert.False(Says("next start"));
    }
}
