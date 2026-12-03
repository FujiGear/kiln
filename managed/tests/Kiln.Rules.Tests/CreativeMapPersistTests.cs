// SPDX-License-Identifier: MIT
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Rules.Tests;

/// <summary>Map reveal as its own setting, like Creative Mode's (docs/re/creative-mode-146.md section 8): kept per world
/// and character in the game client's config folder, used again at every load of that world and character with creative
/// mode on or off, gated by the creative menu's rule at each load, after a one-time warning.</summary>
[Collection(nameof(CreativeFlameTests))]
public sealed class CreativeMapPersistTests : IDisposable
{
    private static readonly CreativePlace A1 = new("0f6c1d2e-world-a", Guid.Parse("11111111-1111-1111-1111-111111111111"));
    private static readonly CreativePlace A2 = A1 with { Character = Guid.Parse("22222222-2222-2222-2222-222222222222") };
    private static readonly CreativePlace B1 = A1 with { World = "7a9e0000-world-b" };

    private readonly string _dir = Path.Combine(Path.GetTempPath(), "kiln-map-" + Guid.NewGuid().ToString("N"));
    private readonly List<(uint Mode, float Radius)> _calls = new();
    private readonly List<string> _notes = new();
    private readonly List<(int Kept, int Applied)> _reports = new();

    private string File => Path.Combine(_dir, CreativeMapBook.FileName);

    public CreativeMapPersistTests()
    {
        CreativeFlame.Reset();
        CreativeFlame.Probe = () => false;
        CreativeMap.Reset();
        CreativeMap.Book = new CreativeMapBook(() => File);
        CreativeMap.HookProbe = () => true;
        CreativeMap.HookCall = (m, r) =>
        {
            _calls.Add((m, r));
            return 0;
        };
        CreativeMap.NoteSink = _notes.Add;
        CreativeMap.ReportSink = (k, a) => _reports.Add((k, a));
    }

    public void Dispose()
    {
        CreativeMap.Reset();
        CreativeMap.HookProbe = null;
        CreativeMap.HookCall = null;
        CreativeMap.NoteSink = null;
        CreativeMap.ReportSink = null;
        CreativeMap.Book = new CreativeMapBook(() => null);
        CreativeFlame.Probe = null;
        CreativeFlame.Reset();
        try { Directory.Delete(_dir, true); } catch (IOException) { }
    }

    private void Load(CreativePlace place, bool allowed)
    {
        CreativeMap.OnPlace(place);
        CreativeMap.OnAccess(allowed);
    }

    private void Warned() => Assert.Null(CreativeMap.Book.MarkWarned());

    [Fact]
    public void TheChoiceIsKeptPerWorldAndPerCharacterInTheClientsConfigFile()
    {
        Warned();
        Load(A1, true);
        Assert.Null(CreativeMap.Set(2));
        CreativeMap.Reset();
        Load(A2, true);
        Assert.Equal(0, CreativeMap.Kept);  // another character in the same world keeps its own
        Assert.Null(CreativeMap.Set(3));
        CreativeMap.Reset();
        Load(B1, true);
        Assert.Equal(0, CreativeMap.Kept);  // the same character in another world too
        CreativeMap.Reset();

        var root = JsonNode.Parse(System.IO.File.ReadAllText(File))!;
        Assert.True(root["warned"]!.GetValue<bool>());
        Assert.Equal("r400", root["worlds"]![A1.World]![A1.CharacterKey]!.GetValue<string>());
        Assert.Equal("whole", root["worlds"]![A2.World]![A2.CharacterKey]!.GetValue<string>());
        Assert.Null(root["worlds"]![B1.World]);

        var again = new CreativeMapBook(() => File);  // a new game start reads the same
        Assert.Equal(2, again.Get(A1));
        Assert.Equal(3, again.Get(A2));
        Assert.Equal(0, again.Get(B1));
        Assert.Equal(0, again.Get(A1 with { Character = Guid.Empty }));
    }

    [Fact]
    public void AWorldLoadPutsTheKeptRevealBackWithCreativeModeOff()
    {
        Warned();
        Assert.Null(CreativeMap.Book.Put(A1, 2));
        Load(A1, true);
        Assert.Equal(2, CreativeMap.Choice);
        Assert.Equal((RulesNative.MapRadius, 400f), _calls[^1]);
        Assert.Equal((2, 2), _reports[^1]);  // told to the server for /creative status
    }

    [Fact]
    public void CreativeModeOffKeepsItAndLeavingTheWorldOnlyPausesIt()
    {
        Warned();
        Load(A1, true);
        Assert.Null(CreativeMap.Set(3));
        Assert.Equal(RulesNative.MapWhole, _calls[^1].Mode);

        // the server's state with creative mode off, the permission still held: nothing changes
        CreativeMenu.OnState(new CreativeStateMsg(CreativeAccess.Admin, TimeCycle.Normal, -1, "", ""));
        Assert.Equal(3, CreativeMap.Choice);

        // the world left: the game's range until the next load, the choice still kept
        CreativeMenu.OnDisconnected();
        Assert.Equal(0, CreativeMap.Choice);
        Assert.Equal((RulesNative.MapDefault, 0f), _calls[^1]);
        Assert.Equal(3, CreativeMap.Book.Get(A1));

        Load(A1, true);
        Assert.Equal(3, CreativeMap.Choice);
        Assert.Equal(RulesNative.MapWhole, _calls[^1].Mode);
    }

    [Fact]
    public void ALoadWithoutThePermissionUsesNothingAndSaysWhyOnce()
    {
        Warned();
        Assert.Null(CreativeMap.Book.Put(A1, 1));
        Load(A1, false);
        Assert.Equal(0, CreativeMap.Choice);
        Assert.DoesNotContain(_calls, c => c.Mode != RulesNative.MapDefault);
        Assert.Equal(CreativeMap.HeldReason.Permission, CreativeMap.Held);
        Assert.Single(_notes);
        Assert.NotNull(CreativeMap.Set(2));  // and cannot be changed
        Assert.Equal(1, CreativeMap.Book.Get(A1));
        CreativeMap.OnAccess(false);         // another state: no second note
        Assert.Single(_notes);
        Assert.Equal((1, 0), _reports[^1]);

        // creative mode turned on for the player by an admin: the creative menu's rule, so it is used
        CreativeMenu.OnState(new CreativeStateMsg(CreativeAccess.On, TimeCycle.Normal, -1, "", ""));
        Assert.Equal(1, CreativeMap.Choice);
        Assert.Equal((RulesNative.MapRadius, 200f), _calls[^1]);
        // and the permission lost mid-session: back to the game's
        CreativeMenu.OnState(new CreativeStateMsg(CreativeAccess.None, TimeCycle.Normal, -1, "", ""));
        Assert.Equal(0, CreativeMap.Choice);
        Assert.Equal((RulesNative.MapDefault, 0f), _calls[^1]);
    }

    [Fact]
    public void TheFirstRevealWaitsForTheOneTimeWarning()
    {
        Load(A1, true);
        Assert.True(CreativeMap.NeedsWarning(1));
        Assert.False(CreativeMap.NeedsWarning(0));
        Assert.NotNull(CreativeMap.Set(1));
        Assert.Equal(0, CreativeMap.Choice);
        Assert.Empty(_calls);

        CreativeMap.ConfirmWarning();
        Assert.False(CreativeMap.NeedsWarning(3));
        Assert.Null(CreativeMap.Set(1));
        Assert.Equal(1, CreativeMap.Choice);
        Assert.True(new CreativeMapBook(() => File).Warned);  // once for every world and character, across starts
        CreativeMap.Reset();
        Load(B1, true);
        Assert.False(CreativeMap.NeedsWarning(2));

        // a kept reveal whose warning was never confirmed (the file edited by hand) is held until it is
        System.IO.File.WriteAllText(File, $$"""{ "worlds": { "{{A2.World}}": { "{{A2.CharacterKey}}": "whole" } } }""");
        CreativeMap.Book = new CreativeMapBook(() => File);
        CreativeMap.Reset();
        _calls.Clear();
        Load(A2, true);
        Assert.Equal(CreativeMap.HeldReason.Warning, CreativeMap.Held);
        Assert.Empty(_calls);
        CreativeMap.ConfirmWarning();
        Assert.Equal(3, CreativeMap.Choice);
    }

    [Fact]
    public void APickBeforeTheServerSaysWhereIsKeptForThereAndAnOlderServerLeavesItForTheSession()
    {
        Warned();
        CreativeMap.OnAccess(true);
        Assert.Null(CreativeMap.Set(2));
        Assert.False(CreativeMap.KeptHere);
        CreativeMap.OnPlace(A1 with { Character = Guid.Empty });  // not known yet: nothing changes
        Assert.False(CreativeMap.KeptHere);
        CreativeMap.OnPlace(A1);
        Assert.True(CreativeMap.KeptHere);
        Assert.Equal(2, CreativeMap.Book.Get(A1));
        Assert.Equal(2, CreativeMap.Choice);
    }

    [Fact]
    public void ThePlaceTravelsBoundedAndTheMapReportIsValidated()
    {
        var w = new NetWriter();
        CreativeNet.EncodePlace(A1, w);
        var r = new NetReader(w.ToArray());
        Assert.Equal(A1, CreativeNet.DecodePlace(ref r));

        var bad = new NetWriter().String("bad\nworld").Guid(A1.Character).ToArray();
        Assert.Throws<NetFormatException>(() => { var rr = new NetReader(bad); CreativeNet.DecodePlace(ref rr); });

        var inbox = new CreativeInbox();
        Assert.True(inbox.Enqueue(new EntityId(3), new CreativeRequest(CreativeAsk.Map, Item: 3, Count: 0), false, at: 0));
        Assert.False(inbox.Enqueue(new EntityId(3), new CreativeRequest(CreativeAsk.Map, Item: 4), false, at: 0));
        Assert.False(inbox.Enqueue(new EntityId(3), new CreativeRequest(CreativeAsk.Map, Count: -1), false, at: 0));
        Assert.False(inbox.Enqueue(new EntityId(3), new CreativeRequest(CreativeAsk.Map, Item: 1, Options: 1), false, at: 0));
    }

    [Fact]
    public void CreativeStatusHasAMapRevealLine()
    {
        Assert.Equal("Map reveal: nobody's game uses one.", CreativeStatusText.MapLine([]));
        var line = CreativeStatusText.MapLine([("Alice", 2, 2), ("Bob", 3, 0)]);
        Assert.Equal("Map reveal (kept per world and character in each player's game): Alice 400 m and Bob whole map (kept, not in use).", line);
    }
}
