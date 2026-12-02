// SPDX-License-Identifier: MIT
// The game's own chat in an offline world (lane chat-offline): what a line the player sends there does, with Kiln.Chat's
// own code on the kit's recording fake of kiln.chat. Fake session states: a game hosting its world (offline, or a co-op
// host: Kiln.Chat sees no difference, kiln.ui only hands lines over offline) with its local player in the world's chat,
// a joined game or the main menu (no hosted local player), and a local player the world's chat does not know yet.
using TkFakes;
using Xunit;

namespace Kiln.TestKit.Tests;

public sealed class OfflineChatTests : IDisposable
{
    private const ulong AdaSteam = 76561198000000701, BoSteam = 76561198000000702;

    public void Dispose() => ConsoleControl.ResetForTests();

    private static string[] Texts(FakePlayer p) => [.. p.Chat.Select(l => l.Text)];

    // A game hosting its world: Ada is its local player. Bo is there only to show that nothing reaches anyone else (an
    // offline world has no one else).
    private static (KilnHarness Kiln, FakePlayer Ada, FakePlayer Bo) Hosting()
    {
        var kiln = new KilnHarness();
        kiln.Load<TkFakesMod>();
        var ada = kiln.Players.Join("Ada", AdaSteam, PlayerPermissions.KickBan);
        var bo = kiln.Players.Join("Bo", BoSteam);
        kiln.Step(2);
        ConsoleControl.LocalHost = () => ada.Entity;
        return (kiln, ada, bo);
    }

    [Fact]
    public void ACommandRunsAsIfTheLocalPlayerTypedIt()
    {
        var (kiln, ada, bo) = Hosting();
        using var _ = kiln;
        Assert.True(kiln.Run(() => OfflineChat.Ready));
        Assert.Equal(OfflineChat.Outcome.Command, kiln.Run(() => OfflineChat.Submit("/tkf-broadcast the storm comes")));
        Assert.Empty(kiln.Chat.Typed);  // queued in the world's chat, delivered at the next step like a typed line
        kiln.Step();
        // Chat.Received saw it from Ada, the command ran as Ada, the line itself is shown to nobody
        var typed = Assert.Single(kiln.Chat.Typed);
        Assert.Equal(("/tkf-broadcast the storm comes", ada, true), (typed.Text, typed.Player, typed.Consumed));
        Assert.Single(kiln.Lines("tk-fakes", "chat received:"), l => l.EndsWith("Ada (1): /tkf-broadcast the storm comes command True", StringComparison.Ordinal));
        Assert.Equal(["[Server] the storm comes", "[Server] broadcast to 2"], Texts(ada));  // the reply goes to Ada
        Assert.Equal(["[Server] the storm comes"], Texts(bo));

        // a handler may still cancel it, exactly as on a server
        Assert.Equal(OfflineChat.Outcome.Command, kiln.Run(() => OfflineChat.Submit("/tkf-broadcast my secret")));
        kiln.Step();
        Assert.True(kiln.Chat.Typed[^1].Consumed);
        Assert.Equal(2, Texts(ada).Length);

        // a slash line naming no Kiln command passes on to the game untouched, as typed (other loaders see it there)
        Assert.Equal(OfflineChat.Outcome.Command, kiln.Run(() => OfflineChat.Submit("/lua print(1)")));
        kiln.Step();
        Assert.Equal(("/lua print(1)", ada, false), (kiln.Chat.Typed[^1].Text, kiln.Chat.Typed[^1].Player, kiln.Chat.Typed[^1].Consumed));
    }

    [Fact]
    public void TextIsShownToTheLocalPlayerOnlyAndNeverSent()
    {
        var (kiln, ada, bo) = Hosting();
        using var _ = kiln;
        Assert.Equal(OfflineChat.Outcome.Shown, kiln.Run(() => OfflineChat.Submit("hello there")));
        // at once, as a notice "Name: text" (the game shows notices offline, not typed lines), without "[Server] "
        Assert.Equal(["Ada: hello there"], Texts(ada));
        Assert.Null(ada.Chat[^1].Speaker);
        Assert.Same(ada, kiln.Chat.Sent[^1].To);
        Assert.Empty(Texts(bo));
        kiln.Step();
        // never a typed line: no handler saw it, no command ran, nothing for the game to send
        Assert.Empty(kiln.Chat.Typed);
        Assert.Empty(kiln.Lines("tk-fakes", "chat received:"));
        // a line is the line as typed, up to the chat's 1024 bytes
        var longest = new string('x', OfflineChat.MaxBytes - "Ada: ".Length);
        Assert.Equal(OfflineChat.Outcome.Shown, kiln.Run(() => OfflineChat.Submit(longest)));
        Assert.Equal("Ada: " + longest, Texts(ada)[^1]);
    }

    [Fact]
    public void WithoutAHostedLocalPlayerInTheWorldsChatNothingHappens()
    {
        var (kiln, ada, bo) = Hosting();
        using var _ = kiln;
        // a joined game, the main menu, a dedicated server: no hosted local player
        ConsoleControl.LocalHost = () => EntityId.None;
        Assert.False(kiln.Run(() => OfflineChat.Ready));
        Assert.Equal(OfflineChat.Outcome.NotReady, kiln.Run(() => OfflineChat.Submit("/tkf-broadcast hi")));
        Assert.Equal(OfflineChat.Outcome.NotReady, kiln.Run(() => OfflineChat.Submit("hi")));
        // the local player is not in the world's chat yet (still loading)
        ConsoleControl.LocalHost = () => new EntityId(77);
        Assert.False(kiln.Run(() => OfflineChat.Ready));
        Assert.Equal(OfflineChat.Outcome.NotReady, kiln.Run(() => OfflineChat.Submit("hi")));
        // kiln.chat is not on this game build
        ConsoleControl.LocalHost = () => ada.Entity;
        kiln.Capabilities.Override("kiln.chat", false);
        Assert.False(kiln.Run(() => OfflineChat.Ready));
        Assert.Equal(OfflineChat.Outcome.NotReady, kiln.Run(() => OfflineChat.Submit("hi")));
        kiln.Capabilities.ClearOverride("kiln.chat");
        kiln.Step();
        Assert.Empty(kiln.Chat.Typed);
        Assert.Empty(kiln.Chat.Sent);
        Assert.Empty(Texts(ada));
        Assert.Empty(Texts(bo));
    }

    [Fact]
    public void OnlyChatLinesAreTaken()
    {
        var (kiln, ada, _) = Hosting();
        using var _k = kiln;
        foreach (var bad in new[] { "", "   ", "a\tb", "line\nbreak", "\u0085", "x\uD800y", new string('y', OfflineChat.MaxBytes + 1) })
            Assert.Equal(OfflineChat.Outcome.Refused, kiln.Run(() => OfflineChat.Submit(bad)));
        Assert.True(OfflineChat.ValidLine(new string('y', OfflineChat.MaxBytes)));
        Assert.True(OfflineChat.ValidLine("grüße ✓ \U0001F525"));
        Assert.False(OfflineChat.ValidLine(new string('é', OfflineChat.MaxBytes / 2 + 1)));  // 2 bytes each in UTF-8
        kiln.Step();
        Assert.Empty(kiln.Chat.Typed);
        Assert.Empty(Texts(ada));
    }
}
