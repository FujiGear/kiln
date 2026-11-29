// SPDX-License-Identifier: MIT
// Client.OpenUrl (Kiln.Client Client.OpenUrl.cs, mod API 0.2.30) without a game: the URL rules (https only, http only for
// 127.0.0.1, ::1 and localhost, 2048 characters, no user info, no spaces or control characters), the host the dialog shows
// (ASCII, so look-alike letters cannot pass for another site), and the steps on fakes: refused before any dialog, no
// dialog without an overlay or without the focus, each answer's result, and a refusal's log line never quoting the URL.
using Xunit;

namespace Kiln.BlockTests;

[Collection("ui blocks")]
public sealed class ClientOpenUrlTests : IDisposable
{
    private readonly List<string> _warnings = [];
    private readonly List<(string Url, string Host)> _asked = [];
    private readonly List<string> _launched = [], _copied = [];
    private UrlPromptAnswer _answer = UrlPromptAnswer.Open;
    private bool _focus = true, _client = true;

    public ClientOpenUrlTests()
    {
        UrlOpener.ResetForTests();
        UrlOpener.Warn = _warnings.Add;
        UrlOpener.Prompt = (url, host) =>
        {
            _asked.Add((url, host));
            return Task.FromResult(_answer);
        };
        UrlOpener.HasFocus = () => _focus;
        UrlOpener.IsGameClient = () => _client;
        UrlOpener.Launch = u => { _launched.Add(u); return true; };
        UrlOpener.Copy = u => { _copied.Add(u); return true; };
    }

    public void Dispose()
    {
        UrlOpener.Prompt = null;
        UrlOpener.ResetForTests();
    }

    [Theory]
    [InlineData("https://example.kiln.nexus/claim?t=abc")]
    [InlineData("https://example.com:8443/")]
    [InlineData("http://127.0.0.1:8790/")]
    [InlineData("http://localhost:8790/setup")]
    [InlineData("http://[::1]:8790/")]
    public void Allowed_links(string url) => Assert.Null(UrlRules.Problem(url));

    [Theory]
    [InlineData(null)]
    [InlineData("")]
    [InlineData("example.com")]
    [InlineData("/relative/path")]
    [InlineData("http://example.com/")]
    [InlineData("http://192.168.1.2/")]
    [InlineData("http://127.0.0.2/")]
    [InlineData("ftp://example.com/")]
    [InlineData("file:///C:/Windows/system32/calc")]
    [InlineData("javascript:alert(1)")]
    [InlineData("https://user:pass@example.com/")]
    [InlineData("https://example.com@evil.example/")]
    [InlineData("https://exa mple.com/")]
    [InlineData("https://example.com/\nhttps://evil.example/")]
    [InlineData("https://example.com\\@evil.example/")]
    public void Refused_links(string? url) => Assert.NotNull(UrlRules.Problem(url));

    [Fact]
    public void A_link_is_at_most_2048_characters()
    {
        var head = "https://example.com/";
        Assert.Null(UrlRules.Problem(head + new string('a', 2048 - head.Length)));
        Assert.NotNull(UrlRules.Problem(head + new string('a', 2049 - head.Length)));
    }

    [Fact]
    public void The_dialog_shows_the_ASCII_host_and_a_port_that_is_not_the_default()
    {
        Assert.Equal("example.kiln.nexus", UrlRules.HostOf("https://example.kiln.nexus/claim?t=1"));
        Assert.Equal("xn--pple-43d.com", UrlRules.HostOf("https://аpple.com/"));  // a Cyrillic а
        Assert.Equal("127.0.0.1:8790", UrlRules.HostOf("http://127.0.0.1:8790/"));
        Assert.Equal("[::1]:8790", UrlRules.HostOf("http://[::1]:8790/"));
    }

    [Fact]
    public async Task Open_asks_first_then_launches_and_Cancel_and_Copy_never_launch()
    {
        const string url = "https://example.kiln.nexus/claim?t=secret-token";
        Assert.Equal(UrlOpenResult.Opened, await Client.OpenUrl(url));
        Assert.Equal([(url, "example.kiln.nexus")], _asked);
        Assert.Equal([url], _launched);
        _answer = UrlPromptAnswer.Cancel;
        Assert.Equal(UrlOpenResult.Declined, await Client.OpenUrl(url));
        _answer = UrlPromptAnswer.Copy;
        Assert.Equal(UrlOpenResult.Declined, await Client.OpenUrl(url));
        Assert.Equal([url], _copied);
        Assert.Single(_launched);
        _answer = UrlPromptAnswer.Unavailable;
        Assert.Equal(UrlOpenResult.Unavailable, await Client.OpenUrl(url));
        Assert.Empty(_warnings);
    }

    [Fact]
    public async Task A_bad_link_is_refused_before_any_dialog_with_one_warning_that_never_quotes_it()
    {
        const string bad = "http://evil.example/claim?t=secret-token";
        Assert.Equal(UrlOpenResult.Refused, await Client.OpenUrl(bad));
        Assert.Equal(UrlOpenResult.Refused, await Client.OpenUrl(bad));
        Assert.Empty(_asked);
        Assert.Empty(_launched);
        var w = Assert.Single(_warnings);  // once per reason
        Assert.DoesNotContain("secret-token", w);
        Assert.DoesNotContain("evil.example", w);
    }

    [Fact]
    public async Task No_focus_refuses_and_no_overlay_or_a_server_is_unavailable()
    {
        const string url = "https://example.kiln.nexus/";
        _focus = false;
        Assert.Equal(UrlOpenResult.Refused, await Client.OpenUrl(url));
        Assert.Empty(_asked);
        _focus = true;
        _client = false;
        Assert.Equal(UrlOpenResult.Unavailable, await Client.OpenUrl(url));
        _client = true;
        UrlOpener.Prompt = null;
        Assert.Equal(UrlOpenResult.Unavailable, await Client.OpenUrl(url));
        Assert.Empty(_launched);
    }
}
