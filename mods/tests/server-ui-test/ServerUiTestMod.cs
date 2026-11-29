// SPDX-License-Identifier: MIT
// Kiln's server windows on a dedicated server (docs/kiln/services/server-ui.md), driven by uisrvnet.py: lines
// "server-ui-test: PASS|FAIL|INFO ..." in kiln.log. A lab transport peer has no player (tools/nettest), so over
// "server-ui-test:ctl" the fake client asks to be bound to a synthetic entity and a Steam id, and the channel's player and
// viewer lookups (Kiln.ServerUiChannel.PlayerOf / ViewerOf, internal, set by reflection here) return them for that lab peer
// only: they stand in for the game's own connection and player records; nothing a message of kiln:server-ui carries can
// choose them. The window "lab" is visible to entity 900 only; its Submit checks the opened secret against the SHA-256 the
// fake client sent over the control channel (never the secret itself), and the test never logs a secret.
using System.Collections.Concurrent;
using System.Reflection;
using System.Security.Cryptography;
using Kiln;

namespace ServerUiTest;

public sealed record SuiCtl(int Id, string Op, uint Entity, ulong Steam, string Tag);

public sealed record SuiCtlReply(int Id, bool Ok, int Submits, string Text);

public sealed class ServerUiTestMod : Mod
{
    private int _pass, _fail, _submits;
    private readonly ConcurrentDictionary<uint, (uint Entity, ulong Steam)> _bound = new();
    private string _expectSecretSha = "";
    private string _lastResult = "";
    private IDisposable? _window;

    private void Info(string s) => Log.Info($"server-ui-test: INFO {s}");

    private void Check(bool ok, string what)
    {
        if (ok) { _pass++; Log.Info($"server-ui-test: PASS {what}"); }
        else { _fail++; Log.Error($"server-ui-test: FAIL {what}"); }
    }

    public override void OnLoad()
    {
        Check(ServerUi.Available, "ServerUi.Available on a dedicated server with kiln.net");
        var channel = typeof(ServerUi).Assembly.GetType("Kiln.ServerUiChannel", throwOnError: true)!;
        var playerOf = channel.GetField("PlayerOf", BindingFlags.NonPublic | BindingFlags.Static)!;
        var realPlayer = (Func<NetPeer, EntityId>)playerOf.GetValue(null)!;
        playerOf.SetValue(null, (Func<NetPeer, EntityId>)(p => p.IsLab && _bound.TryGetValue(p.Id, out var b) ? new EntityId(b.Entity) : realPlayer(p)));
        var viewerOf = channel.GetField("ViewerOf", BindingFlags.NonPublic | BindingFlags.Static)!;
        var realViewer = (Func<object, EntityId, ServerUiViewer>)viewerOf.GetValue(null)!;
        viewerOf.SetValue(null, (Func<object, EntityId, ServerUiViewer>)((c, e) =>
            c is NetPeer { IsLab: true } p && _bound.TryGetValue(p.Id, out var b) ? new ServerUiViewer(e, $"Lab{b.Entity}", b.Steam, 0, false) : realViewer(c, e)));
        try
        {
            ServerUi.Register(new ServerWindow { Id = "Bad Id", Title = "x", Visible = _ => true, Page = _ => new ServerPage([]), Submit = _ => ValueTask.FromResult(ServerUiReply.Done()) });
            Check(false, "a bad window id is refused");
        }
        catch (ArgumentException) { Check(true, "a bad window id is refused"); }
        _window = ServerUi.Register(new ServerWindow
        {
            Id = "lab",
            Title = "Lab window",
            Visible = v => v.Player.Value == 900,
            Page = v => new ServerPage([
                new ServerTextRow { Id = "hello", Text = $"Hello {v.Name}" },
                new ServerFieldRow { Id = "name", Label = "Name", MaxBytes = 40 },
                new ServerFieldRow { Id = "password", Label = "Password", Kind = ServerFieldKind.Secret, MaxBytes = 256 },
                new ServerChoiceRow { Id = "role", Label = "Role", Options = [new("admin", "Admin"), new("guest", "Guest")] },
                new ServerToggleRow { Id = "link", Label = "Link", Value = true },
                new ServerButtonRow { Id = "save", Label = "Save", Sends = ["name", "password", "role", "link"] },
                new ServerLinkRow { Id = "claim", Label = "Claim", Url = "https://lab.kiln.nexus/claim?t=lab-sensitive-token", Sensitive = true },
            ]),
            Submit = s =>
            {
                _submits++;
                using var secret = s.Secret("password");
                var sha = "";
                if (secret is not null)
                {
                    var b = new byte[secret.ByteLength];
                    secret.CopyUtf8To(b);
                    sha = Convert.ToHexStringLower(SHA256.HashData(b));
                    CryptographicOperations.ZeroMemory(b);
                }
                _lastResult = $"name={s.Text("name")} role={s.Text("role")} link={s.Toggle("link")} secretMatches={sha == _expectSecretSha} viewer={s.Viewer.SteamId}";
                return ValueTask.FromResult(ServerUiReply.Done("saved"));
            },
        });
        Network.Channel("server-ui-test:ctl", "1", required: false, maxMessageBytes: 4096)
            .RegisterJson<SuiCtl>(Receive, NetDirection.ToServer)
            .RegisterJson<SuiCtlReply>(null, NetDirection.ToClient);
        Info("ready: window lab (visible to entity 900), control channel server-ui-test:ctl");
    }

    private void Receive(SuiCtl m, NetContext ctx)
    {
        var p = ctx.Sender;
        var text = "";
        switch (m.Op)
        {
            case "bind" when p.IsLab && m.Entity != 0:
                _bound[p.Id] = (m.Entity, m.Steam);
                text = $"lab peer 0x{p.Id:x} stands for entity {m.Entity}";
                break;
            case "expect":
                _expectSecretSha = m.Tag;  // the SHA-256 of the secret the fake client will send, never the secret
                break;
            case "result":
                text = _lastResult;
                break;
            case "check":
                Check(m.Entity == 1, m.Tag);
                break;
            case "done":
                Info($"done: {_pass} passed, {_fail} failed");
                break;
        }
        ctx.Reply(new SuiCtlReply(m.Id, true, _submits, text));
    }

    public override void OnUnload() => _window?.Dispose();
}
