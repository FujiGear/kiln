// SPDX-License-Identifier: MIT
// Kiln's server windows end to end without a game (Kiln.Blocks ServerUi/, docs/kiln/services/server-ui.md): the server's
// host and real clients over a fake transport that sends every message through its JSON, on a fake clock. What the spec's
// gates name: List filtering by Visible, a page and a submit with a sealed secret, replay and id order, a stale revision,
// a wrong button and wrong values, oversize values, a refused viewer (also one refused between page and submit), a moved or
// changed seal, the per-player limits, secrets and sensitive links never in a log or in clear on the wire, the player's off
// switch, a withdrawn window, Hint's pace, the key file, ServerUiSecret's guarantees and the page rules.
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Xunit;

namespace Kiln.BlockTests;

[Collection("ui blocks")]
public sealed class ServerUiHostTests
{
    private long _now = 1_000_000;
    private readonly ServerUiHost _host;
    private readonly List<(LogLevel Level, string Text)> _log = [];
    private readonly List<string> _wire = [];  // every message's JSON, both ways
    private readonly Dictionary<object, Peer> _peers = new(ReferenceEqualityComparer.Instance);
    private readonly List<ServerUiSubmit> _submits = [];
    private readonly List<(string Row, string Secret, int Length)> _opened = [];
    private Func<ServerUiViewer, bool> _visible = _ => true;
    private Func<ServerUiSubmit, ValueTask<ServerUiReply>>? _onSubmit;
    private ServerPage _page;
    private readonly ServerUiHost.Entry _entry;
    private int _lostHellos, _lostAcks;  // messages that "went out" (Send said true) and never arrived
    private readonly List<ServerUiWire.HelloAck> _acks = [];

    private sealed class Peer(string name, uint entity, ulong steam)
    {
        public readonly string Name = name;
        public readonly EntityId Player = new(entity);
        public readonly ulong Steam = steam;
        public ServerUiClient Client = null!;
        public readonly List<object> FromServer = [];
        public override string ToString() => Name;
    }

    private static readonly byte[] ServerKey = Convert.FromHexString("8057991eef8f1f1af18f4a9491d16a1ce333f695d4db8e38da75975c4478e0fb");

    public ServerUiHostTests()
    {
        _host = new ServerUiHost(ServerKey)
        {
            Clock = () => _now,
            Log = (l, t) => _log.Add((l, t)),
            CurrentPlayer = c => _peers.TryGetValue(c, out var p) ? p.Player : EntityId.None,
            ViewerOf = (c, player) => _peers[c] is var p ? new ServerUiViewer(player, p.Name, p.Steam, 7000 + player.Value, false) : null!,
        };
        _host.Send = (conn, msg) =>
        {
            if (msg is ServerUiWire.Hello && _lostHellos > 0)
            {
                _lostHellos--;
                return true;
            }
            var p = _peers[conn];
            var bytes = ServerUiWire.Encode(msg);
            _wire.Add(Encoding.UTF8.GetString(bytes));
            object back = msg switch
            {
                ServerUiWire.Hello => ServerUiWire.Decode<ServerUiWire.Hello>(bytes),
                ServerUiWire.List => ServerUiWire.Decode<ServerUiWire.List>(bytes),
                ServerUiWire.Page => ServerUiWire.Decode<ServerUiWire.Page>(bytes),
                ServerUiWire.Reply => ServerUiWire.Decode<ServerUiWire.Reply>(bytes),
                ServerUiWire.Hint => ServerUiWire.Decode<ServerUiWire.Hint>(bytes),
                _ => throw new InvalidOperationException(msg.GetType().Name),
            };
            p.FromServer.Add(back);
            switch (back)
            {
                case ServerUiWire.Hello h: p.Client.OnHello(h); break;
                case ServerUiWire.List l: p.Client.OnList(l); break;
                case ServerUiWire.Page pg: p.Client.OnPage(pg); break;
                case ServerUiWire.Reply r: p.Client.OnReply(r); break;
                case ServerUiWire.Hint hi: p.Client.OnHint(hi); break;
            }
            return true;
        };
        _page = Form();
        _entry = _host.Add("kilnwarden", null, new ServerWindow
        {
            Id = "pairing",
            Title = "Kilnwarden",
            Visible = v => _visible(v),
            Page = _ => _page,
            Submit = s =>
            {
                _submits.Add(s);
                if (s.Secret("password") is { } secret)
                {
                    var b = new byte[secret.ByteLength];
                    secret.CopyUtf8To(b);
                    _opened.Add(("password", Encoding.UTF8.GetString(b), secret.ByteLength));
                }
                return _onSubmit?.Invoke(s) ?? ValueTask.FromResult(ServerUiReply.Done("Saved."));
            },
        });
    }

    private static ServerPage Form() => new([
        new ServerTextRow { Id = "intro", Text = "Create the owner account." },
        new ServerFieldRow { Id = "name", Label = "Name", MaxBytes = 40 },
        new ServerFieldRow { Id = "password", Label = "Password", Kind = ServerFieldKind.Secret, MaxBytes = 128 },
        new ServerFieldRow { Id = "count", Label = "Count", Kind = ServerFieldKind.Number },
        new ServerChoiceRow { Id = "role", Label = "Role", Options = [new("admin", "Admin"), new("moderator", "Moderator")] },
        new ServerToggleRow { Id = "link", Label = "Link Steam", Value = true },
        new ServerButtonRow { Id = "create", Label = "Create", Sends = ["name", "password", "role", "link"] },
        new ServerButtonRow { Id = "plain", Label = "Plain", Sends = ["name"] },
        new ServerLinkRow { Id = "claim", Label = "Claim", Url = "https://example.kiln.nexus/claim?t=one-time-token-123", Sensitive = true },
    ]);

    // ---- helpers ------------------------------------------------------------------------------------------------------

    private Peer Join(string name, uint entity, ulong steam, bool allowed = true)
    {
        var p = new Peer(name, entity, steam);
        p.Client = new ServerUiClient { Clock = () => _now, OwnSteamId = () => steam, Allowed = () => allowed };
        p.Client.Send = msg =>
        {
            var bytes = ServerUiWire.Encode(msg);
            _wire.Add(Encoding.UTF8.GetString(bytes));
            switch (msg)
            {
                case ServerUiWire.HelloAck ack when _lostAcks > 0: _acks.Add(ack); _lostAcks--; break;  // went out, never reached the server
                case ServerUiWire.HelloAck ack: _acks.Add(ack); _host.OnHelloAck(p, ServerUiWire.Decode<ServerUiWire.HelloAck>(bytes)); break;
                case ServerUiWire.Open: _host.OnOpen(p, ServerUiWire.Decode<ServerUiWire.Open>(bytes)); break;
                case ServerUiWire.Close: _host.OnClose(p, ServerUiWire.Decode<ServerUiWire.Close>(bytes)); break;
                case ServerUiWire.Submit: _host.OnSubmit(p, ServerUiWire.Decode<ServerUiWire.Submit>(bytes)); break;
            }
            return true;
        };
        _peers[p] = p;
        _host.Associate(p, p.Player);  // the Hello; the client answers at its pump
        p.Client.Pump();
        return p;
    }

    private const string Key = "kilnwarden/pairing";

    private ServerUiClient.Shown Open(Peer p)
    {
        p.Client.Open(Key);
        p.Client.Pump();
        return p.Client.Get(Key)!;
    }

    private static Dictionary<string, ReadOnlyMemory<byte>> Secret(string s) => new() { ["password"] = Encoding.UTF8.GetBytes(s) };

    private bool Submit(Peer p, string button, Dictionary<string, string>? texts = null, Dictionary<string, bool>? toggles = null, Dictionary<string, ReadOnlyMemory<byte>>? secrets = null)
    {
        var ok = p.Client.Submit(Key, button, texts ?? new(), toggles ?? new(), secrets ?? new(), out _);
        p.Client.Pump();
        return ok;
    }

    private bool CreateWith(Peer p, string password) =>
        Submit(p, "create", new() { ["name"] = "Owner", ["role"] = "admin" }, new() { ["link"] = true }, Secret(password));

    private List<ServerUiWire.Reply> Replies(Peer p) => [.. p.FromServer.OfType<ServerUiWire.Reply>()];
    private ServerUiWire.Reply LastReply(Peer p) => Replies(p).Last();

    private ServerUiWire.Submit Raw(Peer p, ulong id, ulong revision, string button, Dictionary<string, JsonElement>? values = null, Dictionary<string, string>? secrets = null) =>
        new(_host.NonceOf(p), id.ToString(), Key, revision.ToString(), button, values, secrets);

    private static JsonElement J(object v) => JsonSerializer.SerializeToElement(v);

    // ---- List, Open, Page --------------------------------------------------------------------------------------------

    [Fact]
    public void Only_viewers_that_Visible_lets_see_the_window_get_it_in_their_List()
    {
        _visible = v => v.SteamId == 76561198000000001;
        var admin = Join("Admin", 1, 76561198000000001);
        var guest = Join("Guest", 2, 76561198000000002);
        Assert.Equal(["kilnwarden/pairing"], admin.Client.Windows.Select(w => w.Key));
        Assert.Empty(guest.Client.Windows);
        // the guest opens it anyway (a modified client): a closed page, and nothing of the form
        guest.Client.Open(Key);  // refused here: not listed
        guest.Client.Pump();
        _host.OnOpen(guest, new ServerUiWire.Open(_host.NonceOf(guest), Key));
        var closed = guest.FromServer.OfType<ServerUiWire.Page>().Single();
        Assert.True(closed.Closed);
        Assert.Null(closed.Body);
        Assert.True(_host.CanShow(admin.Player));
    }

    [Fact]
    public void A_page_carries_the_rows_and_a_sensitive_link_only_sealed_to_that_client()
    {
        var a = Join("A", 1, 76561198000000001);
        var shown = Open(a);
        Assert.Equal(1ul, shown.Revision);
        Assert.Equal(["intro", "name", "password", "count", "role", "link", "create", "plain", "claim"], shown.Rows.Select(r => r.Id));
        Assert.DoesNotContain(_wire, w => w.Contains("one-time-token-123"));  // never in clear on the wire
        Assert.True(a.Client.WithLink(Key, "claim", b => Assert.Equal("https://example.kiln.nexus/claim?t=one-time-token-123", Encoding.UTF8.GetString(b))));
        // the same sealed link given to another connection does not open there
        var b2 = Join("B", 2, 76561198000000002);
        var sealedPage = a.FromServer.OfType<ServerUiWire.Page>().Last();
        b2.Client.Open(Key);
        b2.Client.Pump();
        var before = b2.Client.Get(Key)!.Revision;
        b2.Client.OnPage(sealedPage with { Nonce = _host.NonceOf(b2), Revision = (before + 1).ToString() });
        Assert.False(b2.Client.WithLink(Key, "claim", _ => { }));
        Assert.DoesNotContain(_log, l => l.Text.Contains("one-time-token"));
    }

    [Fact]
    public void A_client_takes_no_page_for_a_window_it_did_not_open()
    {
        var a = Join("A", 1, 76561198000000001);
        a.Client.OnPage(new ServerUiWire.Page(_host.NonceOf(a), Key, "1", new ServerUiWire.PageBody(null, [new ServerUiWire.Row { Type = "text", Id = "x", Text = "pop" }]), false, null));
        Assert.Null(a.Client.Get(Key));
    }

    // ---- submits -----------------------------------------------------------------------------------------------------

    [Fact]
    public void A_submit_hands_the_values_and_the_opened_secret_to_the_mod_and_logs_only_counts()
    {
        var a = Join("Alice", 1, 76561198000000001);
        Open(a);
        Assert.True(CreateWith(a, "correct horse battery staple"));
        _host.Drain();
        var s = Assert.Single(_submits);
        Assert.Equal(("pairing", "create"), (s.Window, s.Button));
        Assert.Equal("Owner", s.Text("name"));
        Assert.Equal("admin", s.Text("role"));
        Assert.True(s.Toggle("link"));
        Assert.Null(s.Text("count"));  // not sent by this button
        Assert.Equal(("password", "correct horse battery staple", 28), _opened.Single());
        Assert.Equal(76561198000000001ul, s.Viewer.SteamId);
        // the secret was disposed when the task completed
        Assert.Throws<ObjectDisposedException>(() => s.Secret("password")!.CopyUtf8To(new byte[64]));
        Assert.True(LastReply(a).Ok);
        Assert.Equal("Saved.", LastReply(a).Message);
        Assert.Equal(2ul, a.Client.Get(Key)!.Revision);  // the page was rebuilt after the submit
        var line = Assert.Single(_log, l => l.Text.StartsWith("server-ui: kilnwarden/pairing/create", StringComparison.Ordinal));
        Assert.Equal("server-ui: kilnwarden/pairing/create from Alice (steam 76561198000000001): 3 value(s), 1 secret(s)", line.Text);
        Assert.DoesNotContain(_log, l => l.Text.Contains("correct horse"));
        Assert.DoesNotContain(_wire, w => w.Contains("correct horse"));
    }

    [Fact]
    public void A_repeated_or_smaller_id_is_refused_and_never_runs()
    {
        var a = Join("A", 1, 76561198000000001);
        Open(a);
        var rev = a.Client.Get(Key)!.Revision;
        _host.OnSubmit(a, Raw(a, 5, rev, "plain", new() { ["name"] = J("x") }));
        _host.Drain();
        Assert.Single(_submits);
        rev = a.Client.Get(Key)!.Revision;
        _host.OnSubmit(a, Raw(a, 5, rev, "plain", new() { ["name"] = J("x") }));  // the same id again
        _host.OnSubmit(a, Raw(a, 3, rev, "plain", new() { ["name"] = J("x") }));  // a smaller one
        _now += 5000;
        _host.Drain();
        Assert.Single(_submits);
        Assert.All(Replies(a).Skip(1), r => Assert.False(r.Ok));
        Assert.Contains("used before", LastReply(a).Message);
        // a frame from another connection's nonce never runs either
        _host.OnSubmit(a, Raw(a, 9, rev, "plain", new() { ["name"] = J("x") }) with { Nonce = new string('0', 32) });
        _host.Drain();
        Assert.Single(_submits);
    }

    [Fact]
    public void A_submit_against_an_older_page_is_refused_the_page_changed_and_the_new_page_is_sent()
    {
        var a = Join("A", 1, 76561198000000001);
        Open(a);
        _now += 1000;
        _host.Refresh(_entry, null);  // revision 2
        Assert.Equal(2ul, a.Client.Get(Key)!.Revision);
        _host.OnSubmit(a, Raw(a, 1, 1, "plain", new() { ["name"] = J("x") }));
        _host.Drain();
        Assert.Empty(_submits);
        Assert.Contains("page changed", LastReply(a).Message);
        Assert.Equal(3ul, a.Client.Get(Key)!.Revision);
    }

    [Theory]
    [InlineData("nosuchbutton", "name", "\"x\"")]   // no such button
    [InlineData("intro", "name", "\"x\"")]          // a text row is no button
    [InlineData("plain", "role", "\"admin\"")]      // not the rows it sends
    [InlineData("plain", "name", "true")]           // a text field's value is text
    public void A_wrong_button_or_wrong_values_are_refused(string button, string row, string json)
    {
        var a = Join("A", 1, 76561198000000001);
        var rev = Open(a).Revision;
        _host.OnSubmit(a, Raw(a, 1, rev, button, new() { [row] = JsonDocument.Parse(json).RootElement.Clone() }));
        _host.Drain();
        Assert.Empty(_submits);
        Assert.False(LastReply(a).Ok);
    }

    [Fact]
    public void Values_must_be_exactly_the_buttons_sends_and_each_must_fit_its_row()
    {
        var a = Join("A", 1, 76561198000000001);
        var rev = Open(a).Revision;
        ulong id = 0;
        void Try(Dictionary<string, JsonElement> values, Dictionary<string, string>? secrets = null)
        {
            _now += 1000;
            _host.OnSubmit(a, Raw(a, ++id, rev, "create", values, secrets));
            _host.Drain();
        }
        var good = a.Client.Binding()!.Value;
        Try(new() { ["name"] = J("x"), ["role"] = J("admin"), ["link"] = J(true) });  // the secret is missing
        Try(new() { ["name"] = J("x"), ["role"] = J("admin"), ["link"] = J(true), ["password"] = J("in clear") });  // a secret in clear
        Try(new() { ["name"] = J(new string('n', 41)), ["role"] = J("admin"), ["link"] = J(true) }, new() { ["password"] = "AAAA" });  // 41 bytes > 40
        Try(new() { ["name"] = J("x"), ["role"] = J("owner"), ["link"] = J(true) }, new() { ["password"] = "AAAA" });  // not an option
        Try(new() { ["name"] = J("a\nb"), ["role"] = J("admin"), ["link"] = J(true) }, new() { ["password"] = "AAAA" });  // one line only
        Try(new() { ["name"] = J("x"), ["role"] = J("admin"), ["link"] = J(true), ["count"] = J("3") }, new() { ["password"] = "AAAA" });  // one too many
        Try(new() { ["name"] = J("x"), ["role"] = J("admin"), ["link"] = J(true) }, new() { ["password"] = new string('A', 4000) });  // longer than its field
        Assert.Empty(_submits);
        Assert.Equal(7, Replies(a).Count(r => !r.Ok));
        Assert.NotNull(good.Nonce);
    }

    [Fact]
    public void A_refused_viewer_is_never_handed_on_also_when_refused_between_page_and_submit()
    {
        var a = Join("A", 1, 76561198000000001);
        Open(a);
        Assert.True(CreateWith(a, "pw-one"));
        _visible = _ => false;  // the admin right was taken away after the page was sent
        _host.Drain();
        Assert.Empty(_submits);
        Assert.False(LastReply(a).Ok);
        Assert.NotNull(a.Client.Get(Key)!.Closed);  // and the window closed on the player's game
        Assert.Empty(_opened);
    }

    [Fact]
    public void A_seal_moved_to_another_id_connection_or_page_or_changed_by_a_byte_does_not_open()
    {
        var a = Join("A", 1, 76561198000000001);
        Open(a);
        ServerUiWire.Submit LastFrame() => JsonSerializer.Deserialize<ServerUiWire.Submit>(_wire.Last(w => w.Contains("\"secrets\"")))!;
        Assert.True(CreateWith(a, "pw-one"));
        var first = LastFrame();
        _host.Drain();
        _now += 1000;
        Assert.True(CreateWith(a, "pw-two"));
        var second = LastFrame();
        _host.Drain();
        Assert.Equal(2, _submits.Count);  // the genuine ones
        var rev = a.Client.Get(Key)!.Revision;
        // the first sealed value under a new id and the latest revision: its AAD names the old id and revision
        _now += 1000;
        _host.OnSubmit(a, first with { Id = "50", Revision = rev.ToString() });
        _host.Drain();
        Assert.Equal(2, _submits.Count);
        Assert.Contains("could not read the secret", LastReply(a).Message, StringComparison.OrdinalIgnoreCase);
        // a changed byte in the second one's seal
        var raw = Convert.FromBase64String(second.Secrets!["password"]);
        raw[40] ^= 1;
        _now += 1000;
        _host.OnSubmit(a, second with { Id = "60", Revision = rev.ToString(), Secrets = new() { ["password"] = Convert.ToBase64String(raw) } });
        _host.Drain();
        Assert.Equal(2, _submits.Count);
        Assert.Contains("could not read the secret", LastReply(a).Message, StringComparison.OrdinalIgnoreCase);
        // on another connection (another nonce, another Steam id)
        var b = Join("B", 2, 76561198000000002);
        var brev = Open(b).Revision;
        _host.OnSubmit(b, first with { Nonce = _host.NonceOf(b), Id = "1", Revision = brev.ToString() });
        _host.Drain();
        Assert.Equal(2, _submits.Count);
        Assert.False(LastReply(b).Ok);
        Assert.DoesNotContain(_log, l => l.Text.Contains("pw-one") || l.Text.Contains("pw-two"));
    }

    [Fact]
    public void A_player_with_an_unknown_Steam_id_cannot_send_a_secret()
    {
        var a = Join("A", 1, 0);
        Open(a);
        Assert.False(CreateWith(a, "pw"));  // the client cannot seal without its own id
        Assert.Empty(_submits);
    }

    [Fact]
    public void Two_submits_a_second_one_running_per_window_eight_queued_and_five_seconds_at_most()
    {
        var a = Join("A", 1, 76561198000000001);
        var rev = Open(a).Revision;
        var slow = new TaskCompletionSource<ServerUiReply>();
        _onSubmit = _ => new ValueTask<ServerUiReply>(slow.Task);
        _host.OnSubmit(a, Raw(a, 1, rev, "plain", new() { ["name"] = J("1") }));
        _host.OnSubmit(a, Raw(a, 2, rev, "plain", new() { ["name"] = J("2") }));
        _host.OnSubmit(a, Raw(a, 3, rev, "plain", new() { ["name"] = J("3") }));  // the third in the same second
        Assert.Contains("Too many submits", LastReply(a).Message);
        _host.Drain();
        Assert.Single(_submits);  // one running; the second waits behind it
        _now += 5000;
        _host.Drain();
        Assert.Single(_submits);
        Assert.Contains("waited too long", LastReply(a).Message);
        slow.SetResult(ServerUiReply.Done());
        _host.Drain();
        Assert.True(LastReply(a).Ok);
        // eight queued at most
        _onSubmit = _ => new ValueTask<ServerUiReply>(new TaskCompletionSource<ServerUiReply>().Task);
        rev = a.Client.Get(Key)!.Revision;
        _host.OnSubmit(a, Raw(a, 10, rev, "plain", new() { ["name"] = J("r") }));
        _host.Drain();  // running
        for (ulong i = 11; i <= 20; i++)
        {
            _now += 600;
            _host.OnSubmit(a, Raw(a, i, rev, "plain", new() { ["name"] = J("q") }));
        }
        Assert.Contains(Replies(a), r => r.Message?.Contains("waiting") == true);
    }

    [Fact]
    public void Closing_and_opening_the_window_again_never_starts_a_second_submit_beside_the_running_one()
    {
        var a = Join("A", 1, 76561198000000001);
        var rev = Open(a).Revision;
        var slow = new TaskCompletionSource<ServerUiReply>();
        _onSubmit = _ => new ValueTask<ServerUiReply>(slow.Task);
        _host.OnSubmit(a, Raw(a, 1, rev, "plain", new() { ["name"] = J("1") }));
        _host.Drain();
        Assert.Single(_submits);  // running
        // a modified client closes and opens the window again: a new page, the first submit still running
        _host.OnClose(a, new ServerUiWire.Close(_host.NonceOf(a), Key));
        _now += 1000;
        _host.OnOpen(a, new ServerUiWire.Open(_host.NonceOf(a), Key));
        var rev2 = a.FromServer.OfType<ServerUiWire.Page>().Last().Revision!;
        _host.OnSubmit(a, Raw(a, 2, ulong.Parse(rev2), "plain", new() { ["name"] = J("2") }));
        _host.Drain();
        Assert.Single(_submits);  // still one running for this player and window
        slow.SetResult(ServerUiReply.Done());
        _host.Drain();  // the first completes (its page is rebuilt); the second, made against the page before, never ran beside it
        _host.Drain();
        Assert.Single(_submits);
        Assert.Contains(Replies(a), r => r.Id == "1" && r.Ok);
        Assert.Contains(Replies(a), r => r.Id == "2" && !r.Ok);
    }

    [Fact]
    public void Opening_windows_is_limited_per_player_so_a_flood_of_opens_builds_no_flood_of_pages()
    {
        var a = Join("A", 1, 76561198000000001);
        Open(a);
        var builds = 0;
        var page = _page;
        _host.Remove(_entry);
        _host.Add("kilnwarden", null, new ServerWindow
        {
            Id = "pairing", Title = "Kilnwarden", Visible = _ => true, Submit = _ => ValueTask.FromResult(ServerUiReply.Done()),
            Page = _ => { builds++; return page; },
        });
        _now += 3000;
        _host.Drain();  // the list again
        // a modified client sends Open 200 times in one second (kiln.net lets 200 messages a second through)
        for (var i = 0; i < 200; i++) _host.OnOpen(a, new ServerUiWire.Open(_host.NonceOf(a), Key));
        Assert.InRange(builds, 1, 8);
        var sealedLinks = a.FromServer.OfType<ServerUiWire.Page>().Count(p => p.Body?.Rows?.Any(r => r.Sealed is { Length: > 0 }) == true);
        Assert.InRange(sealedLinks, 1, 8);
        // a player who opens at a human pace is never refused
        _now += 10_000;
        for (var i = 0; i < 5; i++)
        {
            _now += 1000;
            var before = builds;
            _host.OnOpen(a, new ServerUiWire.Open(_host.NonceOf(a), Key));
            Assert.Equal(before + 1, builds);
        }
    }

    [Fact]
    public void A_mod_that_throws_answers_a_plain_refusal_and_still_disposes_the_secret()
    {
        var a = Join("A", 1, 76561198000000001);
        Open(a);
        ServerUiSubmit? seen = null;
        _onSubmit = s => { seen = s; throw new InvalidOperationException("boom"); };
        Assert.True(CreateWith(a, "pw"));
        _host.Drain();
        Assert.False(LastReply(a).Ok);
        Assert.Throws<ObjectDisposedException>(() => seen!.Secret("password")!.CopyUtf8To(new byte[8]));
        Assert.Contains(_log, l => l.Level == LogLevel.Warn && l.Text.Contains("boom"));
    }

    // ---- the player's switch, withdrawal, hints ----------------------------------------------------------------------

    // The owner's own server, 0.2.0-dev.31.35 (2026-11-30): the Hello went out once, at the join, and never reached the
    // player's game; the connection kept that one association, so the Server section said "no server windows here" for the
    // whole session. A Hello the game did not answer is said again under the same nonce until it answers.
    private void Steps(Peer p, int seconds)
    {
        for (var i = 0; i < seconds; i++)
        {
            _now += 1000;
            _host.Sync([(p, p.Player)]);
            p.Client.Pump();
        }
    }

    private static int Hellos(Peer p) => p.FromServer.Count(m => m is ServerUiWire.Hello);

    [Fact]
    public void A_hello_that_never_reached_the_game_is_said_again_until_the_game_answers()
    {
        _lostHellos = 1;
        var a = Join("A", 1, 76561198000000001);
        Assert.False(a.Client.ServerOffers);
        Assert.False(_host.CanShow(a.Player));
        Steps(a, 1);
        Assert.False(a.Client.ServerOffers);  // not every step: 2 s after the first
        Steps(a, 1);
        Assert.True(a.Client.ServerOffers);
        Assert.True(_host.CanShow(a.Player));
        Assert.Single(a.Client.Windows);
        Assert.Equal(1, Hellos(a));
        Assert.Contains(_log, l => l.Text.Contains("said again", StringComparison.Ordinal));
        Steps(a, 120);
        Assert.Equal(1, Hellos(a));  // answered: never again
        Assert.Equal(_host.NonceOf(a), a.Client.Binding() is { } b ? Convert.ToHexStringLower(b.Nonce) : null);
    }

    [Fact]
    public void A_game_that_does_not_answer_hears_the_same_hello_again_less_and_less_often()
    {
        var off = Join("Off", 1, 76561198000000001, allowed: false);  // server windows off: it never answers
        var nonce = _host.NonceOf(off);
        Steps(off, 120);
        // at 0 s, then 2, 6, 14, 30, 60, 90 and 120 s: every 2 s at first, doubling, at most every 30 s
        Assert.Equal(8, Hellos(off));
        Assert.All(off.FromServer.OfType<ServerUiWire.Hello>(), h => Assert.Equal(nonce, h.Nonce));
        Assert.False(_host.CanShow(off.Player));
        off.Client.Allowed = () => true;  // the player turns them on: its game answers the hello it kept
        off.Client.Pump();
        Assert.True(_host.CanShow(off.Player));
    }

    [Fact]
    public void A_game_whose_answer_was_lost_answers_the_same_hello_again_with_the_same_key()
    {
        _lostAcks = 1;
        var a = Join("A", 1, 76561198000000001);
        Assert.False(_host.CanShow(a.Player));
        Steps(a, 2);
        Assert.True(_host.CanShow(a.Player));
        Assert.Equal(2, _acks.Count);
        Assert.Equal(_acks[0], _acks[1]);  // the same nonce and key: the server still has the seals' key it will use
        Assert.Single(a.Client.Windows);
        Open(a);
        Assert.True(CreateWith(a, "pw-after-a-lost-answer"));
        _host.Drain();
        Assert.Equal("pw-after-a-lost-answer", Assert.Single(_opened).Secret);
        Steps(a, 120);
        Assert.Equal(2, _acks.Count);  // answered and heard: no more hellos, no more answers
    }

    // Review of the resend: only the same Hello (same nonce AND the key this game took) is answered again. The same nonce
    // with another key is not this server's hello: as before the resend, it changes nothing and gets no answer.
    [Fact]
    public void The_same_nonce_with_another_key_is_not_answered_again_and_the_key_stays()
    {
        var a = Join("A", 1, 76561198000000001);
        Assert.Single(_acks);
        var before = a.Client.Binding()!.Value.KeyId;
        var other = new byte[32];
        X25519.NewPrivateKey(other);
        var otherPublic = new byte[32];
        X25519.PublicKey(other, otherPublic);
        a.Client.OnHello(new ServerUiWire.Hello(_host.NonceOf(a), Convert.ToHexStringLower(otherPublic), Convert.ToHexStringLower(ServerUiWire.KeyId(otherPublic))));
        a.Client.Pump();
        Assert.Single(_acks);
        Assert.Equal(before, a.Client.Binding()!.Value.KeyId);
        Assert.True(a.Client.Available);
    }

    // Review of the resend: a hello line per join must never use up the notes of refused or odd messages (one budget for
    // the server's life), or a busy server stops saying why it refused anything after a few dozen joins.
    [Fact]
    public void Hello_lines_do_not_use_up_the_notes_of_refused_messages()
    {
        _lostHellos = 60;  // every first hello lost: a "said again" and an "answered" line for each of 60 players
        var players = new List<Peer>();
        for (uint i = 1; i <= 60; i++) players.Add(Join("P" + i, i, 76561198000000000UL + i));
        for (var s = 0; s < 3; s++)
        {
            _now += 1000;
            _host.Sync([.. players.Select(p => ((object)p, p.Player))]);
            foreach (var p in players) p.Client.Pump();
        }
        Assert.All(players, p => Assert.True(_host.CanShow(p.Player)));
        _host.OnSubmit(players[0], new ServerUiWire.Submit(_host.NonceOf(players[0]), "not-an-id", _entry.Key, "1", "plain", null, null));
        Assert.Contains(_log, l => l.Text.Contains("a submit with a bad id", StringComparison.Ordinal));
    }

    [Fact]
    public void A_player_with_server_windows_off_never_answers_and_turning_them_off_closes_what_is_open()
    {
        var off = Join("Off", 1, 76561198000000001, allowed: false);
        Assert.False(_host.CanShow(off.Player));
        Assert.Empty(off.Client.Windows);
        Assert.DoesNotContain(off.FromServer, m => m is ServerUiWire.List);
        var allowed = true;
        var a = Join("A", 2, 76561198000000002);
        a.Client.Allowed = () => allowed;
        Open(a);
        Assert.True(_host.CanShow(a.Player));
        allowed = false;
        a.Client.Pump();
        Assert.False(_host.CanShow(a.Player));
        Assert.Null(a.Client.Get(Key));
        Assert.False(CreateWith(a, "pw"));
        allowed = true;
        a.Client.Pump();
        Assert.True(_host.CanShow(a.Player));
        Assert.Single(a.Client.Windows);
    }

    [Fact]
    public void A_withdrawn_window_closes_with_a_notice_and_leaves_the_list()
    {
        var a = Join("A", 1, 76561198000000001);
        Open(a);
        _host.Remove(_entry);
        Assert.Contains("withdrawn", a.Client.Get(Key)!.Closed);
        _now += 3000;
        _host.Drain();
        Assert.Empty(a.Client.Windows);
    }

    [Fact]
    public void Hint_is_a_toast_at_most_once_a_minute_per_window_and_player_and_only_for_who_may_see_it()
    {
        var toasts = new List<string>();
        var a = Join("A", 1, 76561198000000001);
        a.Client.Toast = toasts.Add;
        Assert.True(_host.Hint(_entry, a.Player, "Set up Kilnwarden"));
        Assert.False(_host.Hint(_entry, a.Player, "again"));
        _now += 60_000;
        Assert.True(_host.Hint(_entry, a.Player, "again"));
        Assert.Equal(["Set up Kilnwarden (Kiln menu > Server)", "again (Kiln menu > Server)"], toasts);
        _visible = _ => false;
        _now += 60_000;
        Assert.False(_host.Hint(_entry, a.Player, "hidden"));
        Assert.Null(a.Client.Get(Key));  // a hint never opens a window
    }

    [Fact]
    public void A_new_character_on_the_connection_gets_a_new_nonce_and_never_its_queued_submit()
    {
        var a = Join("A", 1, 76561198000000001);
        var rev = Open(a).Revision;
        var first = _host.NonceOf(a);
        _host.OnSubmit(a, Raw(a, 1, rev, "plain", new() { ["name"] = J("x") }));
        _host.Associate(a, new EntityId(9));  // the slot's player changed before the drain
        _host.Drain();
        Assert.Empty(_submits);
        Assert.NotEqual(first, _host.NonceOf(a));
    }

    [Fact]
    public void A_timed_refresh_that_builds_the_same_page_keeps_the_revision_and_sends_nothing()
    {
        var text = "checklist: waiting";
        _host.Add("kilnwarden", null, new ServerWindow
        {
            Id = "status",
            Title = "Status",
            Visible = _ => true,
            Page = _ => new ServerPage([new ServerTextRow { Id = "t", Text = text }, new ServerButtonRow { Id = "b", Label = "B" }]),
            Submit = _ => ValueTask.FromResult(ServerUiReply.Done()),
            RefreshEvery = TimeSpan.FromSeconds(5),
        });
        var a = Join("A", 1, 76561198000000001);
        a.Client.Open("kilnwarden/status");
        a.Client.Pump();
        var pages = a.FromServer.OfType<ServerUiWire.Page>().Count();
        _now += 5000;
        _host.Drain();
        Assert.Equal(pages, a.FromServer.OfType<ServerUiWire.Page>().Count());  // the same page: nothing sent
        Assert.Equal(1ul, a.Client.Get("kilnwarden/status")!.Revision);
        text = "checklist: done";
        _now += 5000;
        _host.Drain();
        Assert.Equal(2ul, a.Client.Get("kilnwarden/status")!.Revision);  // it changed: sent, new revision
        Assert.Equal("checklist: done", a.Client.Get("kilnwarden/status")!.Rows[0].Text);
    }

    // ---- pages, keys, secrets ----------------------------------------------------------------------------------------

    [Fact]
    public void Page_rules_refuse_a_secret_value_unknown_sends_and_too_much()
    {
        Assert.Throws<ArgumentException>(() => ServerUiPagePlan.Of(new ServerPage([new ServerFieldRow { Id = "pw", Label = "P", Kind = ServerFieldKind.Secret, Value = "x" }])));
        Assert.Throws<ArgumentException>(() => ServerUiPagePlan.Of(new ServerPage([new ServerButtonRow { Id = "b", Label = "B", Sends = ["nope"] }])));
        Assert.Throws<ArgumentException>(() => ServerUiPagePlan.Of(new ServerPage([.. Enumerable.Range(0, 201).Select(i => new ServerTextRow { Id = $"t{i}", Text = "x" })])));
        Assert.Throws<ArgumentException>(() => ServerUiPagePlan.Of(new ServerPage([new ServerTextRow { Id = "a", Text = "x" }, new ServerTextRow { Id = "a", Text = "y" }])));
        Assert.Throws<ArgumentException>(() => ServerUiPagePlan.Of(new ServerPage([new ServerLinkRow { Id = "l", Label = "L", Url = "http://evil.example/" }])));
        Assert.Throws<ArgumentException>(() => ServerUiPagePlan.Of(new ServerPage([new ServerFieldRow { Id = "f", Label = "F", MaxBytes = 2048 }])));
        Assert.Throws<ArgumentException>(() => ServerUiPagePlan.Of(new ServerPage([new ServerTableRow { Id = "t", Columns = ["a"], Rows = [["1", "2"]] }])));
        // a page the mod gets wrong is shown as an error, its buttons do nothing
        var a = Join("A", 1, 76561198000000001);
        _page = new ServerPage([new ServerFieldRow { Id = "pw", Label = "P", Kind = ServerFieldKind.Secret, Value = "leak" }]);
        var shown = Open(a);
        Assert.Equal("kiln-error", Assert.Single(shown.Rows).Id);
        Assert.DoesNotContain(_wire, w => w.Contains("leak"));
    }

    [Fact]
    public void The_server_key_file_is_32_bytes_owner_only_and_kept()
    {
        var dir = Path.Combine(Path.GetTempPath(), "kiln-sui-" + Guid.NewGuid().ToString("N"));
        try
        {
            var path = Path.Combine(dir, "kiln-network", "server-ui-key");
            var k1 = ServerUiChannel.LoadOrCreateKey(path, out var made1);
            Assert.True(made1);
            Assert.Equal(32, k1.Length);
            if (!OperatingSystem.IsWindows()) Assert.Equal(UnixFileMode.UserRead | UnixFileMode.UserWrite, File.GetUnixFileMode(path));
            var k2 = ServerUiChannel.LoadOrCreateKey(path, out var made2);
            Assert.False(made2);
            Assert.Equal(k1, k2);
            File.WriteAllBytes(path, [1, 2, 3]);
            var k3 = ServerUiChannel.LoadOrCreateKey(path, out var made3);
            Assert.True(made3);
            Assert.NotEqual(k1, k3);
            if (OperatingSystem.IsWindows()) OwnerOnlyAcl(path);
            else Assert.Equal(UnixFileMode.UserRead | UnixFileMode.UserWrite, File.GetUnixFileMode(path));
        }
        finally
        {
            Directory.Delete(dir, true);
        }
    }

    // Windows: a protected ACL (nothing inherited from the folder) that lets in this user, SYSTEM and Administrators only
    [System.Runtime.Versioning.SupportedOSPlatform("windows")]
    private static void OwnerOnlyAcl(string path)
    {
        var acl = System.IO.FileSystemAclExtensions.GetAccessControl(new FileInfo(path));
        Assert.True(acl.AreAccessRulesProtected);
        var allowed = KeyFileAcl.Allowed(System.Security.Principal.WindowsIdentity.GetCurrent().User!).Select(s => s.Value).ToHashSet();
        var rules = acl.GetAccessRules(true, true, typeof(System.Security.Principal.SecurityIdentifier)).Cast<System.Security.AccessControl.FileSystemAccessRule>().ToList();
        Assert.NotEmpty(rules);
        Assert.All(rules, r =>
        {
            Assert.False(r.IsInherited);
            Assert.Contains(r.IdentityReference.Value, allowed);
        });
        Assert.Contains(rules, r => r.IdentityReference.Value == System.Security.Principal.WindowsIdentity.GetCurrent().User!.Value);
    }

    [Fact]
    public void A_key_file_whose_ACL_cannot_be_made_is_still_written_with_one_warning()
    {
        var dir = Path.Combine(Path.GetTempPath(), "kiln-sui-" + Guid.NewGuid().ToString("N"));
        var warnings = new List<string>();
        var warn = ServerUiChannel.Warn;
        try
        {
            ServerUiChannel.ResetForTests();
            ServerUiChannel.Warn = warnings.Add;
            ServerUiChannel.RestrictForTests = tmp =>
            {
                File.WriteAllBytes(tmp, [9]);  // a step that failed half way leaves nothing behind either
                throw new UnauthorizedAccessException("no ACL here");
            };
            var k1 = ServerUiChannel.LoadOrCreateKey(Path.Combine(dir, "a", "server-ui-key"), out var made1);
            var k2 = ServerUiChannel.LoadOrCreateKey(Path.Combine(dir, "b", "server-ui-key"), out var made2);
            Assert.True(made1 && made2);
            Assert.Equal(32, File.ReadAllBytes(Path.Combine(dir, "a", "server-ui-key")).Length);
            Assert.Equal(k2, File.ReadAllBytes(Path.Combine(dir, "b", "server-ui-key")));
            var w = Assert.Single(warnings);  // once
            Assert.Contains("could not be limited to this user", w);
            Assert.DoesNotContain(Convert.ToHexString(k1), w, StringComparison.OrdinalIgnoreCase);
            Assert.Single(Directory.GetFiles(Path.Combine(dir, "a")));  // no temporary file left
        }
        finally
        {
            ServerUiChannel.ResetForTests();
            ServerUiChannel.Warn = warn;
            if (Directory.Exists(dir)) Directory.Delete(dir, true);
        }
    }

    [Fact]
    public void A_sensitive_links_host_is_read_when_the_page_comes_and_a_link_the_rules_refuse_is_not_shown()
    {
        var a = Join("A", 1, 76561198000000001);
        Open(a);
        Assert.Equal("example.kiln.nexus", a.Client.LinkHost(Key, "claim"));
        // a hostile server seals a plain-http link to this client's key: it opens, but the row is not shown at all
        var ack = _wire.Select(w => JsonDocument.Parse(w).RootElement).First(e => e.TryGetProperty("clientKey", out _));
        var clientKey = Convert.FromHexString(ack.GetProperty("clientKey").GetString()!);
        var (nonce, _) = a.Client.Binding()!.Value;
        var rev = a.Client.Get(Key)!.Revision + 1;
        var sealedUrl = ServerUiWire.Seal(clientKey, ServerUiWire.LinkInfo("kilnwarden", "pairing", "claim"),
            ServerUiWire.LinkAad(nonce, rev, ServerUiWire.KeyId(clientKey)), Encoding.UTF8.GetBytes("http://evil.example/steal?t=x"));
        a.Client.OnPage(new ServerUiWire.Page(_host.NonceOf(a), Key, rev.ToString(), new ServerUiWire.PageBody(null,
            [new ServerUiWire.Row { Type = "link", Id = "claim", Label = "Claim", Sealed = sealedUrl }]), false, null));
        Assert.Equal(rev, a.Client.Get(Key)!.Revision);
        Assert.Null(a.Client.LinkHost(Key, "claim"));
        Assert.False(a.Client.WithLink(Key, "claim", _ => { }));
        Assert.Empty(a.Client.Get(Key)!.Rows);
    }

    [Fact]
    public void A_secret_is_never_a_string_never_JSON_and_cleared_by_Dispose()
    {
        var bytes = Encoding.UTF8.GetBytes("s3cret");
        var s = new ServerUiSecret(bytes, bytes.Length);
        Assert.Equal("[secret]", s.ToString());
        Assert.Equal("[secret]", $"{s}");
        Assert.Throws<NotSupportedException>(() => JsonSerializer.Serialize(s));
        Assert.Throws<ArgumentException>(() => s.CopyUtf8To(new byte[5]));
        var into = new byte[6];
        s.CopyUtf8To(into);
        Assert.Equal(bytes, into);
        s.Dispose();
        Assert.True(s.Disposed);
        Assert.Throws<ObjectDisposedException>(() => s.CopyUtf8To(into));
        Assert.Equal(6, s.ByteLength);
        s.Dispose();  // twice is fine
    }

    [Fact]
    public void Padding_hides_the_length_in_64_byte_steps()
    {
        Assert.Equal(64, ServerUiWire.PaddedSize(0));
        Assert.Equal(64, ServerUiWire.PaddedSize(63));
        Assert.Equal(128, ServerUiWire.PaddedSize(64));
        var padded = new byte[64];
        ServerUiWire.Pad("abc"u8, padded);
        Assert.Equal(3, ServerUiWire.Unpadded(padded));
        padded[10] = 1;  // a byte after the marker
        Assert.Equal(-1, ServerUiWire.Unpadded(padded));
        Assert.Equal(-1, ServerUiWire.Unpadded(new byte[64]));  // no marker
        // two seals of 1 and 60 bytes are the same size
        var pk = new byte[32];
        X25519.PublicKey(ServerKey, pk);
        Assert.Equal(Convert.FromBase64String(ServerUiWire.Seal(pk, [], [], "a"u8)).Length,
            Convert.FromBase64String(ServerUiWire.Seal(pk, [], [], Encoding.UTF8.GetBytes(new string('a', 60)))).Length);
        Assert.Null(ServerUiWire.Unseal(ServerKey, [], [1], ServerUiWire.Seal(pk, [], [], "abc"u8), 128, out _));  // another aad
        var opened = ServerUiWire.Unseal(ServerKey, [], [], ServerUiWire.Seal(pk, [], [], "abc"u8), 128, out var len);
        Assert.Equal("abc", Encoding.UTF8.GetString(opened!, 0, len));
        Assert.Null(ServerUiWire.Unseal(ServerKey, [], [], ServerUiWire.Seal(pk, [], [], Encoding.UTF8.GetBytes(new string('x', 129))), 128, out _));  // over maxBytes
        CryptographicOperations.ZeroMemory(opened);
    }
}
