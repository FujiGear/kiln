// SPDX-License-Identifier: MIT
using System.Text;
using Xunit;

namespace Kiln.Api.Tests;

public sealed class CommandIndexServerTests : KilnTest
{
    private static readonly Player Admin = new() { Entity = new(1), Name = "Admin", SteamId = 76561190000000001,
        State = PlayerState.InGame, Permissions = PlayerPermissions.KickBan, PermissionsKnown = true };
    private static readonly Player Guest = new() { Entity = new(2), Name = "Guest", SteamId = 76561190000000002,
        State = PlayerState.InGame, Permissions = PlayerPermissions.EditWorld, PermissionsKnown = true };
    public CommandIndexServerTests()
    {
        Permissions.FindPlayer = id => id == Admin.Entity ? Admin : id == Guest.Entity ? Guest : null;
        Permissions.FindPlayerBySteamId = id => id == Admin.SteamId ? Admin : id == Guest.SteamId ? Guest : null;
        CommandIndexNetwork.ResetForTests();
        Permissions.Register("kiln.command.help", PermissionLevel.Everyone);
    }
    public override void Dispose() { CommandIndexNetwork.ResetForTests(); base.Dispose(); }
    private static CommandIndexReply Ask(Player player, uint peer = 1, long now = 0) =>
        CommandIndexNetwork.Build(player.Entity, new(7), peer, now)!;
    private static byte[] Encode(CommandIndexReply reply)
    {
        var w = new NetWriter(); CommandIndexReply.Encode(reply, w); return w.ToArray();
    }
    [Fact]
    public void Player_permissions_filter_roots_aliases_and_denied_nested_metadata()
    {
        As(NewMod("browser"), () => {
            Commands.Register(Commands.Literal("staff").Alias("secretalias").Executes(_ => { }), CommandPermission.Admin);
            Commands.Register(Commands.Literal("zone")
                .Then(Commands.Literal("create").Then(Commands.Argument("amount", Arg.Int(1, 1000)).Executes(_ => { })))
                .Then(Commands.Literal("delete").Requires(CommandPermission.Console, "browser.hidden.node")
                    .Then(Commands.Literal("deep").Then(Commands.Argument("secretarg", Arg.Word()).Describe("secret description").Executes(_ => { })))), CommandPermission.Everyone);
        });
        var guest = Ask(Guest);
        Assert.DoesNotContain(guest.Commands, c => c.Name == "staff");
        var admin = Ask(Admin, 2);
        Assert.Contains(admin.Commands, c => c.Name == "staff" && c.Aliases.Contains("secretalias"));
        foreach (var reply in new[] { guest, admin })
        {
            var zone = Assert.Single(reply.Commands, c => c.Name == "zone");
            Assert.Equal(["zone create <amount>"], zone.Usage);
            Assert.Equal("amount", Assert.Single(zone.Arguments).Name);
            var text = Encoding.UTF8.GetString(Encode(reply));
            Assert.DoesNotContain("secretarg", text); Assert.DoesNotContain("secret description", text);
            Assert.DoesNotContain("browser.hidden.node", text); Assert.DoesNotContain("Console", text);
            Assert.DoesNotContain("permission", text);
        }
        Permissions.SetPlayerNode(Guest.SteamId, "browser.hidden.node", true);
        var granted = Ask(Guest, 3);
        Assert.Contains(granted.Commands.Single(c => c.Name == "zone").Arguments, a => a.Name == "secretarg");
    }
    [Fact]
    public void Console_root_requires_an_explicit_node_grant_even_for_admin()
    {
        As(NewMod("browser"), () => Commands.Register(Commands.Literal("consoleonly").Executes(_ => { }), CommandPermission.Console));
        Assert.DoesNotContain(Ask(Admin).Commands, c => c.Name == "consoleonly");
        Permissions.SetPlayerNode(Admin.SteamId, "browser.*", true);
        Assert.DoesNotContain(Ask(Admin, 2).Commands, c => c.Name == "consoleonly");
        Permissions.SetPlayerNode(Admin.SteamId, "browser.command.consoleonly", true);
        Assert.Contains(Ask(Admin, 3).Commands, c => c.Name == "consoleonly");
        Assert.DoesNotContain(Ask(Guest, 4).Commands, c => c.Name == "consoleonly");
    }
    [Fact]
    public void Legacy_typed_metadata_display_names_and_unload()
    {
        var mod = NewMod("browser");
        As(mod, () => {
            Commands.Register("legacy", _ => { }, CommandPermission.Everyone, "<text>", "Old style", "old");
            Commands.Register(Commands.Literal("typed").Executes(_ => { })
                .Then(Commands.Argument("value", Arg.Choice("red", "green")).Executes(_ => { })), CommandPermission.Everyone);
        });
        var reply = Ask(Guest);
        var legacy = reply.Commands.Single(c => c.Name == "legacy");
        Assert.Equal("browser", legacy.ModId); Assert.Equal(mod.Info.Name, legacy.ModName);
        Assert.Equal(["legacy <text>"], legacy.Usage); Assert.Equal(["old"], legacy.Aliases); Assert.Empty(legacy.Arguments);
        var arg = Assert.Single(reply.Commands.Single(c => c.Name == "typed").Arguments);
        Assert.Equal(1, arg.Flags); Assert.Equal(["red", "green"], arg.Options);
        Assert.Equal("Kiln", reply.Commands.Single(c => c.Name == "help").ModName);
        mod.Retire();
        Assert.DoesNotContain(Ask(Guest, 2).Commands, c => c.ModId == "browser");
    }
    [Fact]
    public void Server_bounds_metadata_and_reports_all_omissions()
    {
        As(NewMod("browser"), () => {
            var root = Commands.Literal("bounded").Alias(Enumerable.Range(0, 9).Select(i => "alias" + i).ToArray())
                .Describe(new string('é', 200));
            for (var i = 0; i < 17; i++)
                root.Then(Commands.Literal("branch" + i).Then(Commands.Argument("option" + i,
                    Arg.Choice(Enumerable.Range(0, 33).Select(j => "choice" + j).ToArray())).Executes(_ => { })));
            Commands.Register(root, CommandPermission.Everyone);
            Commands.RegisterAll(new AttributeCommands());
            Commands.Register(Commands.Literal("greedy").Then(Commands.Argument("text", Arg.Greedy()).Executes(_ => { })), CommandPermission.Everyone);
        });
        var reply = Ask(Admin);
        Assert.True(reply.Truncated);
        var bounded = reply.Commands.Single(c => c.Name == "bounded");
        Assert.Equal(8, bounded.Aliases.Length); Assert.Equal(12, bounded.Usage.Length);
        Assert.Equal(16, bounded.Arguments.Length); Assert.All(bounded.Arguments, a => Assert.Equal(32, a.Options.Length));
        Assert.Equal(256, Encoding.UTF8.GetByteCount(bounded.Description));
        var amount = reply.Commands.Single(c => c.Name == "heal").Arguments.Single(a => a.Name == "amount");
        Assert.Equal("100", amount.Default); Assert.Equal(1, amount.Flags);
        Assert.Equal("whole number 1..1000", amount.Kind);
        Assert.Equal(2, Assert.Single(reply.Commands.Single(c => c.Name == "greedy").Arguments).Flags);
        Assert.NotEmpty(Encode(reply));
    }
    [Fact]
    public void Display_name_comes_from_the_owner_not_the_mod_id()
    {
        var mod = HostAccess.CreateContext(new ModInfo("internal.id", "Garden Tools", "1.0.0", Root), 999,
            Path.Combine(Root, "data", "internal.id"));
        try
        {
            As(mod, () => Commands.Register("garden", _ => { }));
            var entry = Ask(Guest).Commands.Single(c => c.Name == "garden");
            Assert.Equal("internal.id", entry.ModId); Assert.Equal("Garden Tools", entry.ModName);
        }
        finally { mod.Retire(); }
    }
    [Fact]
    public void Command_count_cap_marks_the_reply_even_below_the_byte_budget()
    {
        As(NewMod("browser"), () => {
            for (var i = 0; i < 513; i++) Commands.Register("c" + i.ToString("D3"), _ => { });
        });
        var reply = Ask(Guest);
        Assert.Equal(512, reply.Commands.Length); Assert.True(reply.Truncated);
        Assert.True(Encode(reply).Length < 65536);
    }

    [Fact]
    public void Oversized_usage_is_omitted_rather_than_changed_into_actionable_syntax()
    {
        As(NewMod("browser"), () => Commands.Register("longusage", _ => { },
            CommandPermission.Everyone, new string('x', 260)));
        var reply = Ask(Guest);
        Assert.True(reply.Truncated);
        Assert.Empty(reply.Commands.Single(c => c.Name == "longusage").Usage);
    }

    [Fact]
    public void No_player_and_rate_limit_and_expired_buckets()
    {
        Assert.Null(CommandIndexNetwork.Build(EntityId.None, new(1), 1, 0));
        Assert.NotNull(Ask(Guest));
        Assert.Null(CommandIndexNetwork.Build(Guest.Entity, new(2), 1, 1999));
        Assert.NotNull(Ask(Guest, 2, 1999)); Assert.NotNull(Ask(Guest, 1, 2000));
        for (uint i = 10; i < 300; i++) CommandIndexNetwork.Build(Guest.Entity, new(i), i, 2000);
        Assert.NotNull(Ask(Guest, 999, 4000)); // stale peers cannot exhaust the bounded map forever
    }
    [Fact]
    public void Hosted_requests_wait_for_tick_use_player_permissions_and_reject_old_worlds()
    {
        As(NewMod("browser"), () => Commands.Register(Commands.Literal("staff").Executes(_ => { }), CommandPermission.Admin));
        CommandIndexNetwork.LocalState = () => (true, Guest.Entity, 1);
        var id = CommandIndexNetwork.Ask(); Assert.NotEqual(0u, id);
        Assert.False(CommandIndexNetwork.TakeReply(out _));
        CommandIndexNetwork.DrainLocal();
        Assert.True(CommandIndexNetwork.TakeReply(out var reply)); Assert.Equal(id, reply.Id);
        Assert.DoesNotContain(reply.Commands, c => c.Name == "staff");
        Assert.False(CommandIndexNetwork.TakeReply(out _));
        CommandIndexNetwork.Ask();
        CommandIndexNetwork.LocalState = () => (true, Guest.Entity, 2);
        CommandIndexNetwork.DrainLocal(); Assert.False(CommandIndexNetwork.TakeReply(out _));
        CommandIndexNetwork.Ask(); CommandIndexNetwork.Clear(); CommandIndexNetwork.DrainLocal();
        Assert.False(CommandIndexNetwork.TakeReply(out _));
        CommandIndexNetwork.LocalState = () => (true, EntityId.None, 2);
        Assert.Equal(0u, CommandIndexNetwork.Ask());
    }
    [Fact]
    public void Stale_ids_cannot_overwrite_the_expected_reply()
    {
        CommandIndexNetwork.LocalState = () => (true, Guest.Entity, 1);
        var old = CommandIndexNetwork.Ask(); var current = CommandIndexNetwork.Ask();
        CommandIndexNetwork.Receive(new(current, false, "/", []), null);
        CommandIndexNetwork.Receive(new(old, false, "/", []), null);
        Assert.True(CommandIndexNetwork.TakeReply(out var reply)); Assert.Equal(current, reply.Id);
        CommandIndexNetwork.Receive(new(current, false, "/", []), null);
        Assert.False(CommandIndexNetwork.TakeReply(out _));
    }
    [Fact]
    public void Index_stops_before_next_command_exceeds_budget_and_marks_truncation()
    {
        As(NewMod("browser"), () => {
            for (var i = 0; i < 512; i++) Commands.Register("cmd" + i.ToString("D3"), _ => { }, CommandPermission.Everyone, "<value>", new string('x', 256));
        });
        var reply = Ask(Guest);
        Assert.True(reply.Truncated); Assert.True(reply.Commands.Length < 512);
        var bytes = Encode(reply);
        Assert.InRange(bytes.Length, 64000, 65536);
        var cut = false;
        var next = CommandIndexNetwork.Entry(Commands.Find("cmd" + reply.Commands.Length.ToString("D3"))!, CommandSource.ForPlayer(Guest.Entity), ref cut);
        Assert.True(bytes.Length + CommandIndexProtocol.Size(next) > 65536);
        Assert.Equal(reply.Commands.Select(c => c.Name).Order(StringComparer.Ordinal), reply.Commands.Select(c => c.Name));
    }
}
