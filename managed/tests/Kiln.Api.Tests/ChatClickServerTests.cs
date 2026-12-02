// SPDX-License-Identifier: MIT
// Clickable rich lines, the server's half (GitHub #44 phase 3; WIRE-DECISIONS.md "Phase 3"): a rich send issues its run and
// callback actions to that reader only; a Click runs only what was issued to that connection (a run line as typed by the
// clicking player, a callback once per use in its mod's context), expired or used-up buttons say so, other connections'
// ids, client-only kinds and floods are dropped; the Click codec; ClickAction.Callback's rules; the hosted player's click.
using Xunit;

namespace Kiln.Api.Tests;

public sealed class ChatClickServerTests : KilnTest
{
    private sealed class FakeActions : ChatClickServer.IActions
    {
        public readonly List<(EntityId Player, string Line)> Ran = [];
        public readonly List<(EntityId Player, string Text)> Told = [];
        public ChatPlayer? Find(EntityId player) => player.IsNone ? null : new ChatPlayer(player, "P" + player.Value, (uint)player.Value + 100, 0, 0, ChatPermissions.None);
        public void RunAsTyped(ChatPlayer player, string line) => Ran.Add((player.Entity, line));
        public void Tell(ChatPlayer player, string text) => Told.Add((player.Entity, text));
    }

    private sealed class Lines : ChatRichSend.ILineOut
    {
        public bool CanTag => true;
        public int Send(uint to, string line, out uint delivered) { delivered = 1; return 0; }
        public int SendTagged(uint to, string line, uint tag2, out uint delivered) { delivered = 1; return 0; }
    }

    private sealed class Net : ChatRichSend.IRichOut
    {
        public readonly List<(EntityId To, uint Id, ClickAction[] Actions)> Given = [];
        public readonly HashSet<EntityId> Rich = [];
        private uint _n;
        public ChatClientFeatures Features(EntityId p) => Rich.Contains(p) ? ChatClientFeatures.Rich | ChatClientFeatures.Click : 0;
        public bool Deliver(EntityId player, byte[] body) => true;
        public uint NextId() => 0x80000000u | ++_n;
        public void Issued(EntityId player, uint id, IReadOnlyList<ClickAction> actions) => Given.Add((player, id, actions.ToArray()));
    }

    private static readonly EntityId A = new(21), B = new(22);
    private static readonly object KeyA = new(), KeyB = new();
    private readonly FakeActions _actions = new();
    private long _now = 1_000_000;

    public ChatClickServerTests()
    {
        ChatClickServer.ResetForTests();
        ChatClickServer.Actions = _actions;
        ChatClickTokens.Now = () => _now;
        ChatConfig.ResetForTests();
        Chat.ResetRichForTests();
        Chat.ServerPrefix = "";
    }

    public override void Dispose()
    {
        ChatClickServer.ResetForTests();
        ChatLinesNetwork.ResetForTests();
        Chat.ResetRichForTests();
        ChatConfig.ResetForTests();
        base.Dispose();
    }

    private static ChatLinesClick Click(uint id, int index) => new(id, (byte)index);

    // ---- issue: only to the reader the line went to, only its run and callback actions ----

    [Fact]
    public void A_rich_send_issues_its_actions_in_wire_order_to_that_reader_only_and_a_vanilla_send_issues_none()
    {
        var net = new Net();
        net.Rich.Add(A);
        var cb = ClickAction.Callback(_ => { });
        var text = ChatText.Parse("<click:copy:'x'>c</click> <click:run:'/home'>home</click> ").Append(ChatText.Of("cb").OnClick(cb));
        ChatRichSend.Tell(new Lines(), net, A, text, ChatLineCategory.Mod, "m", rich: true);
        ChatRichSend.Tell(new Lines(), net, B, text, ChatLineCategory.Mod, "m", rich: true);  // B: a vanilla reader
        var (to, id, actions) = Assert.Single(net.Given);
        Assert.Equal(A, to);
        Assert.Equal(0x80000001u, id);
        Assert.Equal(new byte[] { 2, 0, 4 }, actions.Select(a => a.WireKind));
        Assert.Same(cb, actions[2]);
    }

    [Fact]
    public void Lines_without_a_run_or_callback_keep_nothing_and_ids_of_one_reader_are_not_anothers()
    {
        ChatClickTokens.Issue(KeyA, 0x80000001, [ClickAction.Copy("x"), ClickAction.Suggest("/y")]);
        Assert.Equal(0, ChatClickTokens.CountForTests(KeyA));
        ChatClickTokens.Issue(KeyA, 0x80000002, [ClickAction.Run("/home")]);
        Assert.Equal(ChatClickOutcome.Unknown, ChatClickServer.OnClick(KeyB, B, Click(0x80000002, 0)));
        Assert.Empty(_actions.Ran);
        Assert.Empty(_actions.Told);  // nothing said to someone who was never given the button
    }

    // ---- run ----

    [Fact]
    public void A_run_click_queues_exactly_the_issued_line_as_typed_by_the_clicking_player_any_number_of_times_for_10_minutes()
    {
        ChatClickTokens.Issue(KeyA, 0x80000005, [ClickAction.Copy("c"), ClickAction.Run("/tp home")]);
        Assert.Equal(ChatClickOutcome.Run, ChatClickServer.OnClick(KeyA, A, Click(0x80000005, 1)));
        _now += 2000;
        Assert.Equal(ChatClickOutcome.Run, ChatClickServer.OnClick(KeyA, A, Click(0x80000005, 1)));
        Assert.Equal(new[] { (A, "/tp home"), (A, "/tp home") }, _actions.Ran);
        _now += (long)ChatClickTokens.RunTtl.TotalMilliseconds;
        Assert.Equal(ChatClickOutcome.Expired, ChatClickServer.OnClick(KeyA, A, Click(0x80000005, 1)));
        Assert.Equal(new[] { (A, ChatClickServer.ExpiredText) }, _actions.Told);
        Assert.Equal(2, _actions.Ran.Count);
    }

    [Fact]
    public void Client_only_kinds_and_indexes_past_the_list_are_dropped_without_a_word()
    {
        ChatClickTokens.Issue(KeyA, 0x80000006, [ClickAction.Copy("c"), ClickAction.Run("/a")]);
        Assert.Equal(ChatClickOutcome.NotServerAction, ChatClickServer.OnClick(KeyA, A, Click(0x80000006, 0)));
        Assert.Equal(ChatClickOutcome.Unknown, ChatClickServer.OnClick(KeyA, A, Click(0x80000006, 2)));
        Assert.Equal(ChatClickOutcome.Unknown, ChatClickServer.OnClick(KeyA, A, Click(0x80000099, 0)));
        Assert.Empty(_actions.Ran);
        Assert.Empty(_actions.Told);
    }

    // ---- callbacks ----

    [Fact]
    public void A_callback_runs_once_on_its_click_in_its_mods_context_and_the_second_click_is_told_it_expired()
    {
        var mod = NewMod("cb-mod");
        var calls = new List<(ChatClick Click, ModContext? Mod)>();
        var cb = As(mod, () => ClickAction.Callback(c => calls.Add((c, ModContext.CurrentMod))));
        Assert.Equal((ClickKind.Callback, "", (ushort)600), (cb.Kind, cb.Value, cb.TtlSeconds));
        ChatClickTokens.Issue(KeyA, 0x80000010, [cb]);
        Assert.Equal(ChatClickOutcome.Run, ChatClickServer.OnClick(KeyA, A, Click(0x80000010, 0)));
        var (click, ctx) = Assert.Single(calls);
        Assert.Same(mod, ctx);
        Assert.Equal((A, "P21", 0), (click.Player.Entity, click.PlayerName, click.UsesLeft));
        Assert.Equal(ChatClickOutcome.Expired, ChatClickServer.OnClick(KeyA, A, Click(0x80000010, 0)));
        Assert.Single(calls);
        Assert.Equal(new[] { (A, "This button has expired.") }, _actions.Told);
    }

    [Fact]
    public void Each_reader_of_a_broadcast_has_their_own_uses_and_the_ttl_ends_them()
    {
        var n = 0;
        var cb = ClickAction.Callback(_ => n++, uses: 2, ttl: TimeSpan.FromSeconds(5));
        ChatClickTokens.Issue(KeyA, 0x80000011, [cb]);
        ChatClickTokens.Issue(KeyB, 0x80000012, [cb]);
        Assert.Equal(ChatClickOutcome.Run, ChatClickServer.OnClick(KeyA, A, Click(0x80000011, 0)));
        _now += 1000;
        Assert.Equal(ChatClickOutcome.Run, ChatClickServer.OnClick(KeyA, A, Click(0x80000011, 0)));
        Assert.Equal(ChatClickOutcome.Expired, ChatClickServer.OnClick(KeyA, A, Click(0x80000011, 0)));
        Assert.Equal(ChatClickOutcome.Run, ChatClickServer.OnClick(KeyB, B, Click(0x80000012, 0)));  // B's own uses
        _now += 5000;
        Assert.Equal(ChatClickOutcome.Expired, ChatClickServer.OnClick(KeyB, B, Click(0x80000012, 0)));  // past its 5 s
        Assert.Equal(3, n);
    }

    [Fact]
    public void A_callback_that_throws_goes_to_its_mods_log_and_a_mods_unload_expires_its_buttons()
    {
        var mod = NewMod("cb-unload");
        var cb = As(mod, () => ClickAction.Callback(_ => throw new InvalidDataException("boom"), uses: 5));
        ChatClickTokens.Issue(KeyA, 0x80000013, [cb, ClickAction.Run("/still")]);
        Assert.Equal(ChatClickOutcome.Run, ChatClickServer.OnClick(KeyA, A, Click(0x80000013, 0)));  // logged, not thrown
        mod.Retire();
        _now += 1000;
        Assert.Equal(ChatClickOutcome.Expired, ChatClickServer.OnClick(KeyA, A, Click(0x80000013, 0)));
        Assert.Equal(ChatClickOutcome.Run, ChatClickServer.OnClick(KeyA, A, Click(0x80000013, 1)));  // the run beside it stays
    }

    [Theory]
    [InlineData(0, 600)]
    [InlineData(1001, 600)]
    [InlineData(1, 0)]
    [InlineData(1, 65536)]
    public void Callback_refuses_uses_and_ttls_out_of_range(int uses, int ttlSeconds) =>
        Assert.Throws<ArgumentOutOfRangeException>(() => ClickAction.Callback(_ => { }, uses, TimeSpan.FromSeconds(ttlSeconds)));

    // ---- limits ----

    [Fact]
    public void Four_clicks_a_second_per_connection_then_dropped_and_a_left_connection_forgets_its_lines()
    {
        ChatClickTokens.Issue(KeyA, 0x80000020, [ClickAction.Run("/x")]);
        for (var i = 0; i < 4; i++) Assert.Equal(ChatClickOutcome.Run, ChatClickServer.OnClick(KeyA, A, Click(0x80000020, 0)));
        Assert.Equal(ChatClickOutcome.RateLimited, ChatClickServer.OnClick(KeyA, A, Click(0x80000020, 0)));
        Assert.Equal(ChatClickOutcome.Unknown, ChatClickServer.OnClick(KeyB, B, Click(0x80000020, 0)));  // its own budget, not A's line
        _now += 1000;
        Assert.Equal(ChatClickOutcome.Run, ChatClickServer.OnClick(KeyA, A, Click(0x80000020, 0)));
        Assert.Equal(5, _actions.Ran.Count);
        ChatClickServer.Forget(KeyA);
        _now += 1000;
        Assert.Equal(ChatClickOutcome.Unknown, ChatClickServer.OnClick(KeyA, A, Click(0x80000020, 0)));
    }

    [Fact]
    public void A_connection_keeps_the_newest_512_lines()
    {
        for (uint i = 1; i <= 600; i++) ChatClickTokens.Issue(KeyA, 0x80000000u | i, [ClickAction.Run("/x")]);
        Assert.Equal(ChatClickTokens.MaxLines, ChatClickTokens.CountForTests(KeyA));
        Assert.Equal(ChatClickOutcome.Unknown, ChatClickServer.OnClick(KeyA, A, Click(0x80000001, 0)));
        Assert.Equal(ChatClickOutcome.Run, ChatClickServer.OnClick(KeyA, A, Click(0x80000000u | 600, 0)));
    }

    // ---- the Click message ----

    [Fact]
    public void Click_round_trips_and_refuses_bad_ids_indexes_and_trailing_bytes()
    {
        var w = new NetWriter();
        ChatLinesClick.Encode(new ChatLinesClick(0x80000042, 3), w);
        var bytes = w.ToArray();
        Assert.Equal(5, bytes.Length);
        Assert.Equal(new ChatLinesClick(0x80000042, 3), Decode(bytes));
        Assert.Equal(new ChatLinesClick(0x80000042, 3), Decode([.. bytes, 0, 0, 0]));  // the transport's frame padding
        Assert.Throws<NetFormatException>(() => Decode([.. bytes, 0, 0, 0, 0]));
        Assert.Throws<NetFormatException>(() => Decode([.. bytes, 1]));
        Assert.Throws<NetFormatException>(() => Decode([0x42, 0, 0, 0, 3]));  // no Kiln bit
        Assert.Throws<NetFormatException>(() => Decode([0x42, 0, 0, 0x80, 16]));  // index past 15
        Assert.ThrowsAny<Exception>(() => Decode([0x42, 0, 0, 0x80]));  // short
    }

    private static ChatLinesClick Decode(byte[] b)
    {
        var r = new NetReader(b);
        return ChatLinesClick.Decode(ref r);
    }

    [Fact]
    public void A_callback_goes_on_the_wire_as_kind_4_with_its_ttl_and_no_value_and_reads_back_without_code()
    {
        var line = new ChatRichLine(0x80000001, ChatLineCategory.Mod, "m",
            ChatText.Of("x").OnClick(ClickAction.Callback(_ => { }, ttl: TimeSpan.FromSeconds(90))));
        var body = ChatLinesCodec.Write(line, out var actions);
        Assert.Single(actions);
        ChatLinesCodec.Read(body, out var read);
        var a = Assert.Single(read);
        Assert.Equal((ClickKind.Callback, "", (ushort)90), (a.Kind, a.Value, a.TtlSeconds));
        Assert.Null(a.OnClick);
    }

    // ---- hosted: the local player's click through the same handler ----

    [Fact]
    public void Leaving_a_hosted_world_drops_its_tokens_even_without_a_waiting_click()
    {
        ChatLinesNetwork.LocalState = () => (true, A);
        ChatLinesNetwork.Issued(A, 0x80000031, [ClickAction.Run("/old-world")]);
        Assert.Equal(1, ChatClickTokens.CountForTests(ChatClickTokens.Local));

        ChatLinesNetwork.LocalState = () => (false, EntityId.None);
        ChatLinesNetwork.DrainLocalClicks();
        Assert.Equal(0, ChatClickTokens.CountForTests(ChatClickTokens.Local));

        ChatLinesNetwork.LocalState = () => (true, B);
        Assert.True(ChatLinesNetwork.SendClick(ChatLinesClient.Hosted, 0x80000031, 0));
        ChatLinesNetwork.DrainLocalClicks();
        Assert.Empty(_actions.Ran);
    }

    [Fact]
    public void A_new_hosted_world_with_the_same_player_id_drops_old_tokens_and_queued_clicks()
    {
        uint world = 1;
        ChatLinesNetwork.LocalWorld = () => world;
        ChatLinesNetwork.LocalState = () => (true, A);
        ChatLinesNetwork.Issued(A, 0x80000032, [ClickAction.Run("/old-world")]);
        Assert.True(ChatLinesNetwork.SendClick(ChatLinesClient.Hosted, 0x80000032, 0));

        world = 2;  // no intervening menu tick, and the new world reuses A's numeric entity id
        ChatLinesNetwork.DrainLocalClicks();
        Assert.Empty(_actions.Ran);
        Assert.Equal(0, ChatClickTokens.CountForTests(ChatClickTokens.Local));

        ChatLinesNetwork.Issued(A, 0x80000033, [ClickAction.Run("/new-world")]);
        Assert.True(ChatLinesNetwork.SendClick(ChatLinesClient.Hosted, 0x80000033, 0));
        ChatLinesNetwork.DrainLocalClicks();
        Assert.Equal(new[] { (A, "/new-world") }, _actions.Ran);
    }

    [Fact]
    public void A_hosted_players_click_waits_for_the_service_tick_and_runs_under_the_local_key()
    {
        ChatLinesNetwork.LocalState = () => (true, A);
        ChatLinesNetwork.Issued(A, 0x80000030, [ClickAction.Run("/local")]);
        Assert.True(ChatLinesNetwork.SendClick(ChatLinesClient.Hosted, 0x80000030, 0));
        Assert.Empty(_actions.Ran);
        ChatLinesNetwork.DrainLocalClicks();
        Assert.Equal(new[] { (A, "/local") }, _actions.Ran);
        Assert.False(ChatLinesNetwork.SendClick(new object(), 0x80000030, 0));  // not a link this client has
    }
}
