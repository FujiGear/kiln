// SPDX-License-Identifier: MIT
// /help in pages (GitHub #44 phase 3, DESIGN 4.2): a player whose Kiln client draws and clicks rich lines gets a header, 8
// commands per page and [< prev] [next >] [browse]; everyone else (and "/help 2" for them) gets today's /help unchanged.
using Xunit;

namespace Kiln.Api.Tests;

public sealed class HelpPagesTests : KilnTest
{
    private static readonly EntityId A = new(21);

    public HelpPagesTests() => HelpPages.ResetForTests();

    public override void Dispose()
    {
        HelpPages.ResetForTests();
        base.Dispose();
    }

    private void Many(int n)
    {
        for (var i = 0; i < n; i++) Commands.Register($"zz{i:D2}", _ => { }, CommandPermission.Everyone, "", $"command {i}");
    }

    [Fact]
    public void Help_pages_have_a_header_8_commands_and_prev_next_browse()
    {
        Many(20);
        var list = Commands.List(CommandSource.ForPlayer(A, "a"));
        var pages = HelpPages.PageCount(list.Count);
        var first = HelpPages.Lines(list, 1);
        Assert.Equal($"Commands (page 1 of {pages}):", first[0].Plain);
        Assert.Equal(8 + 2, first.Count);
        var cmd = first[1];
        Assert.StartsWith("/" + list[0].Name, cmd.Plain);
        var suggest = cmd.Children[0].Click!;
        Assert.Equal((ClickKind.Suggest, "/" + list[0].Name + " "), (suggest.Kind, suggest.Value));
        var nav = first[^1];
        var clicks = Actions(nav).ToList();
        Assert.Equal(new[] { (byte)0, (byte)5 }, clicks.Select(c => c.WireKind));  // page 1: no prev; next; browse
        Assert.Equal("/help 2", clicks[0].Value);
        Assert.Equal("commands", clicks[1].Value);
        Assert.StartsWith("[< prev] [next >] [browse]", nav.Plain);

        var last = HelpPages.Lines(list, 999);  // past the end: the last page
        Assert.Equal($"Commands (page {pages} of {pages}):", last[0].Plain);
        Assert.Equal(new[] { $"/help {pages - 1}", "commands" }, Actions(last[^1]).Select(c => c.Value));
        Assert.All(first.Concat(last), l => ChatLinesCodec.Write(new ChatRichLine(0x80000001, ChatLineCategory.CommandReply, "kiln", l)));
    }

    private static IEnumerable<ClickAction> Actions(ChatText t)
    {
        if (t.Click is { } c) yield return c;
        foreach (var k in t.Children)
            foreach (var a in Actions(k)) yield return a;
    }

    [Theory]
    [InlineData(ChatClientFeatures.None, false)]
    [InlineData(ChatClientFeatures.Rich, false)]
    [InlineData(ChatClientFeatures.Click, false)]
    [InlineData(ChatClientFeatures.Rich | ChatClientFeatures.Click, true)]
    public void Only_a_player_whose_client_draws_and_clicks_rich_lines_gets_pages(ChatClientFeatures features, bool paged)
    {
        HelpPages.Features = _ => features;
        Assert.Equal(paged, HelpPages.Paged(CommandSource.ForPlayer(A, "a")));
        Assert.False(HelpPages.Paged(CommandSource.Console));
    }

    [Fact]
    public void Help_for_everyone_else_is_unchanged_and_help_2_stays_an_unknown_command_for_them()
    {
        Many(20);
        var who = new Player { Entity = A, Name = "a", SteamId = 76561190000000021, State = PlayerState.InGame,
            Permissions = PlayerPermissions.EditWorld, PermissionsKnown = true };
        Permissions.FindPlayer = id => id == A ? who : null;
        Permissions.FindPlayerBySteamId = id => id == who.SteamId ? who : null;
        Permissions.Register(Commands.Find("help")!.PermissionNode, PermissionLevel.Everyone);  // the reset store forgot the built-in node
        var player = CommandSource.ForPlayer(A, "a");
        HelpPages.Features = _ => ChatClientFeatures.None;
        var plain = Commands.Execute(player, "help");
        Assert.True(plain.Ok, plain.Error);
        Assert.StartsWith("Commands: /", plain.Output[0]);
        Assert.Equal("/help <command> explains one.", plain.Output[^1]);
        Assert.False(Commands.Execute(player, "help 2").Ok);

        HelpPages.Features = _ => ChatClientFeatures.Rich | ChatClientFeatures.Click;
        var paged = Commands.Execute(player, "help 2");
        Assert.True(paged.Ok);
        Assert.StartsWith("Commands (page 2 of ", paged.Output[0]);
        Assert.StartsWith("Commands (page 1 of ", Commands.Execute(player, "help").Output[0]);
        Assert.StartsWith("/help", Commands.Execute(player, "help help").Output[0]);  // a command name still explains it
    }
}
