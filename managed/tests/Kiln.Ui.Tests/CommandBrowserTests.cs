// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.UiTests;

public sealed class CommandBrowserTests
{
    private static readonly CommandIndexEntry One = new("zone", ["area"], "Create a region", "hidden.id", "Garden Tools", ["zone create <name>"], []);
    private static CommandIndexReply Reply(uint id = 1) => new(id, false, "/", [One,
        One with { Name = "heal", Aliases = [], ModId = "another.hidden.id", ModName = "Health Tools" }]);
    [Theory]
    [InlineData("zone")] [InlineData("AREA")] [InlineData("region")] [InlineData("garden")]
    [InlineData("garden create")]
    public void Search_checks_names_aliases_descriptions_and_display_names(string query) =>
        Assert.True(CommandBrowserModel.Matches(One, query));
    [Fact]
    public void Grouping_counts_and_rows_do_not_expose_ids()
    {
        Assert.False(CommandBrowserModel.Matches(One, "hidden.id"));
        var groups = CommandBrowserModel.Groups(Reply());
        Assert.Equal(2, groups.Length); Assert.Equal("Garden Tools", groups[0].Name); Assert.Equal(1, groups[0].Count);
        Assert.Single(CommandBrowserModel.Rows(Reply(), "hidden.id", ""));
        Assert.Empty(CommandBrowserModel.Rows(Reply(), "hidden.id", "missing"));
        Assert.Equal("/zone", CommandBrowserModel.RowText(One, "/"));
        Assert.Equal("commands.empty.world", CommandBrowserModel.EmptyKey(CommandIndexStatus.NoWorld));
        Assert.Equal("commands.empty.unsupported", CommandBrowserModel.EmptyKey(CommandIndexStatus.Unsupported));
        Assert.Equal("commands.empty.waiting", CommandBrowserModel.EmptyKey(CommandIndexStatus.Waiting));
        Assert.Equal("commands.empty.answer", CommandBrowserModel.EmptyKey(CommandIndexStatus.NoAnswer));
        Assert.Equal("commands.empty.matches", CommandBrowserModel.EmptyKey(CommandIndexStatus.Ready));
    }
    [Fact]
    public void Copy_passes_the_exact_shown_usage_to_the_clipboard()
    {
        var old = CommandBrowser.CopyText;
        string? copied = null;
        try
        {
            CommandBrowser.CopyText = s => { copied = s; return true; };
            Assert.True(CommandBrowser.Copy("/", "zone create <name>"));
            Assert.Equal("/zone create <name>", copied);
            CommandBrowser.CopyText = _ => false;
            Assert.False(CommandBrowser.Copy("/", "zone"));
        }
        finally { CommandBrowser.CopyText = old; }
    }
    [Theory]
    [InlineData("zone create <name>", "/zone create ")]
    [InlineData("zone [name]", "/zone ")]
    [InlineData("help", "/help ")]
    [InlineData("<name>", "")]
    public void Use_prepares_only_literal_words(string usage, string expected) =>
        Assert.Equal(expected, PendingCommandUse.LiteralPrefix("/", usage));
    [Fact]
    public void Use_needs_completion_and_slash_and_never_overwrites_a_draft()
    {
        var pending = new PendingCommandUse();
        Assert.False(pending.Prepare("/", "help", false, 0));
        Assert.False(pending.Prepare("!", "help", true, 0));
        Assert.True(pending.Prepare("/", "help", true, 0));
        Assert.Null(pending.Take(1, true, false, false, "")); // no validated focus
        Assert.True(pending.Active);
        Assert.Null(pending.Take(2, true, true, false, "unsent draft"));
        Assert.False(pending.Active);
        Assert.Null(pending.Take(3, true, true, false, ""));
    }
    [Fact]
    public void Pending_use_expires_clears_and_is_consumed_once()
    {
        var p = new PendingCommandUse();
        p.Prepare("/", "help", true, 100);
        Assert.Null(p.Take(30099, true, true, true, "")); // Ctrl+R owns the editor
        Assert.Equal("/help ", p.Take(30099, true, true, false, ""));
        Assert.Null(p.Take(30099, true, true, false, ""));
        p.Prepare("/", "help", true, 100);
        Assert.Null(p.Take(30100, true, true, false, ""));
        p.Prepare("/", "help", true, 100); p.Clear();
        Assert.Null(p.Take(101, true, true, false, ""));
        p.Prepare("/", "help", true, 100);
        Assert.Null(p.Take(101, false, true, false, ""));
        Assert.False(p.Active);
    }
    [Fact]
    public void Completion_panel_uses_the_snapshot_once_and_drops_drafts_at_any_cursor()
    {
        var replace = ChatCompletionPanel.Replace;
        var calls = 0;
        try
        {
            ChatCompletionPanel.Replace = (in UiNative.ChatCompletion snapshot, string expected, string value) => {
                calls++;
                Assert.Equal(19u, snapshot.Revision); Assert.Equal(2u, snapshot.Field);
                Assert.Equal("", expected); Assert.Equal("/zone create ", value);
                return false; // even a native refusal must not retry insertion
            };
            var input = new UiNative.ChatCompletion { Focused = 1, Width = 300, Height = 30, Revision = 19, Field = 2 };
            CommandBrowser.Pending.Prepare("/", "zone create <name>", true, 0);
            Assert.False(ChatCompletionPanel.TryUse(input, "", 1, searching: true));
            var unfocused = input; unfocused.Focused = 0;
            Assert.False(ChatCompletionPanel.TryUse(unfocused, "", 1)); Assert.Equal(0, calls);
            Assert.True(ChatCompletionPanel.TryUse(input, "", 2)); Assert.Equal(1, calls);
            Assert.False(ChatCompletionPanel.TryUse(input, "", 3)); Assert.Equal(1, calls);
            CommandBrowser.Pending.Prepare("/", "zone create <name>", true, 4);
            input.Cursor = 2;
            Assert.False(ChatCompletionPanel.TryUse(input, "unsent draft", 5));
            Assert.False(CommandBrowser.Pending.Active); Assert.Equal(1, calls);
        }
        finally { ChatCompletionPanel.Replace = replace; CommandBrowser.Pending.Clear(); }
    }
    private sealed class CountingBackend : IKilnBackend
    {
        internal int UiQueries;
        public string Version => "test";
        public bool IsTickThread => true;
        public bool HasFeature(string name) => false;
        public void Log(ulong owner, LogLevel level, string text) { }
        public nint Service(string name, uint minVersion)
        {
            if (name == "kiln.ui") UiQueries++;
            return 0;
        }
    }

    [Fact]
    public void Closed_browser_without_pending_use_does_not_recount_ui_demand()
    {
        var previous = Backend.Current;
        var backend = new CountingBackend();
        try
        {
            Backend.Current = backend;
            UiNative.ResetForTests();
            CommandBrowser.Pending.Clear();
            CommandBrowser.Update(false);
            CommandBrowser.Update(false);
            Assert.Equal(0, backend.UiQueries);
        }
        finally { UiNative.ResetForTests(); Backend.Current = previous; }
    }

    [Fact]
    public void Preparing_and_consuming_use_update_render_demand_immediately()
    {
        var previous = Backend.Current;
        var backend = new CountingBackend();
        try
        {
            Backend.Current = backend;
            UiNative.ResetForTests();
            CommandBrowser.Pending.Clear();
            backend.UiQueries = 0;
            Assert.True(CommandBrowser.Pending.Prepare("/", "help", true, 0));
            Assert.Equal(1, backend.UiQueries);
            Assert.Equal("/help ", CommandBrowser.Pending.Take(1, true, true, false, ""));
            Assert.Equal(2, backend.UiQueries);
            CommandBrowser.Pending.Clear();
            Assert.Equal(2, backend.UiQueries);
        }
        finally { CommandBrowser.Pending.Clear(); UiNative.ResetForTests(); Backend.Current = previous; }
    }

    [Fact]
    public void Connection_transition_clears_pending_use_before_requesting_the_new_index()
    {
        var pending = new PendingCommandUse();
        var model = new CommandBrowserModel { ConnectionChanged = pending.Clear };
        var peer = new object();
        model.Update(peer, 1, CommandIndexLink.Available, false, 0, () => 1);
        pending.Prepare("/", "help", true, 0);
        model.Update(peer, 2, CommandIndexLink.Available, true, 1, () => {
            Assert.False(pending.Active); return 2;
        });
        pending.Prepare("/", "help", true, 1);
        model.Update(null, 2, CommandIndexLink.NoWorld, false, 2, () => 3);
        Assert.False(pending.Active);
    }

    [Fact]
    public void Joining_does_not_request_until_open_and_refresh_has_a_cooldown()
    {
        var model = new CommandBrowserModel(); var peer = new object(); uint sent = 0;
        uint Ask() => ++sent;
        model.Update(peer, 1, CommandIndexLink.Available, false, 0, Ask); Assert.Equal(0u, sent);
        model.Update(peer, 1, CommandIndexLink.Available, true, 0, Ask); Assert.Equal(1u, sent);
        Assert.False(model.CanRefresh(1999)); model.Refresh(1999, Ask); Assert.Equal(1u, sent);
        Assert.True(model.Receive(Reply(1), 10));
        model.Update(peer, 1, CommandIndexLink.Available, true, 100000, Ask); Assert.Equal(1u, sent); // no periodic refresh
        model.Update(peer, 1, CommandIndexLink.Available, false, 100001, Ask);
        model.Update(peer, 1, CommandIndexLink.Available, true, 100002, Ask); Assert.Equal(2u, sent);
        Assert.True(model.Receive(Reply(2), 100003));
        model.Update(peer, 1, CommandIndexLink.Available, false, 100004, Ask);
        model.Update(peer, 1, CommandIndexLink.Available, true, 100005, Ask); Assert.Equal(2u, sent); // recent cache
        model.Refresh(102002, Ask); Assert.Equal(3u, sent);
    }
    [Fact]
    public void Five_second_timeout_retries_once_with_a_new_id_then_requires_retry()
    {
        var model = new CommandBrowserModel(); var peer = new object(); uint sent = 0;
        uint Ask() => ++sent;
        model.Update(peer, 1, CommandIndexLink.Available, true, 0, Ask);
        model.Update(peer, 1, CommandIndexLink.Available, true, 4999, Ask); Assert.Equal(1u, sent);
        model.Update(peer, 1, CommandIndexLink.Available, true, 5000, Ask); Assert.Equal(2u, sent);
        Assert.False(model.Receive(Reply(1), 5001));
        model.Update(peer, 1, CommandIndexLink.Available, true, 10000, Ask);
        Assert.Equal(CommandIndexStatus.NoAnswer, model.Status);
        Assert.False(model.Receive(Reply(2), 10001));
        model.Update(peer, 1, CommandIndexLink.Available, true, 90000, Ask); Assert.Equal(2u, sent);
        model.Refresh(90000, Ask); Assert.Equal(3u, sent);
    }
    [Fact]
    public void Disconnect_world_and_server_changes_clear_old_answers()
    {
        var model = new CommandBrowserModel(); var peer = new object(); uint sent = 0;
        uint Ask() => ++sent;
        model.Update(peer, 1, CommandIndexLink.Available, true, 0, Ask); model.Receive(Reply(1), 1);
        Assert.True(model.Update(peer, 2, CommandIndexLink.Available, true, 10, Ask));
        Assert.Null(model.Reply); Assert.False(model.Receive(Reply(1), 11)); Assert.Equal(2u, sent);
        model.Update(new object(), 2, CommandIndexLink.Available, true, 12, Ask); Assert.Equal(3u, sent);
        Assert.False(model.Receive(Reply(2), 13));
        model.Update(null, 2, CommandIndexLink.NoWorld, true, 14, Ask);
        Assert.Null(model.Reply); Assert.Equal(CommandIndexStatus.NoWorld, model.Status);
        Assert.False(model.Receive(Reply(3), 15));
        model.Update(peer, 3, CommandIndexLink.Unsupported, true, 16, Ask);
        Assert.Equal(CommandIndexStatus.Unsupported, model.Status); Assert.Equal(3u, sent);
        model.Update(peer, 3, CommandIndexLink.Connecting, true, 17, Ask);
        Assert.Equal(CommandIndexStatus.Waiting, model.Status); Assert.Equal(3u, sent);
        model.Update(peer, 3, CommandIndexLink.Available, true, 18, Ask); Assert.Equal(4u, sent);
    }
}
