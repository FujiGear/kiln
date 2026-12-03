// SPDX-License-Identifier: MIT
// Client.CopyToClipboard (Kiln.Client Client.Clipboard.cs, 0.2.0-dev.32.12) without a game: the defined refusal off a game
// client (Unavailable, nothing written), the text rules (1 to 4096 UTF-8 bytes, well-formed UTF-16, no control characters
// but tab, line feed and carriage return), no copy while the game window has no focus, Busy when the system refuses, a
// null text as a bad argument, and a refusal's log line never quoting the text.
using Xunit;

namespace Kiln.BlockTests;

[Collection("ui blocks")]
public sealed class ClientClipboardTests : IDisposable
{
    private readonly List<string> _warnings = [], _written = [];
    private bool _client = true, _system = true, _focus = true, _writes = true;

    public ClientClipboardTests()
    {
        ClipboardWriter.ResetForTests();
        ClipboardWriter.Warn = _warnings.Add;
        ClipboardWriter.IsGameClient = () => _client;
        ClipboardWriter.SystemClipboard = () => _system;
        ClipboardWriter.HasFocus = () => _focus;
        ClipboardWriter.Write = t =>
        {
            if (!_writes) return false;
            _written.Add(t);
            return true;
        };
    }

    public void Dispose() => ClipboardWriter.ResetForTests();

    [Theory]
    [InlineData("X 3215, Z 2051")]
    [InlineData("two\tcolumns\r\nand lines\n")]
    [InlineData("Flammenhort é 中文 \U0001F525")]
    public void Copies_text_that_keeps_the_rules(string text)
    {
        Assert.Equal(ClipboardResult.Copied, Client.CopyToClipboard(text));
        Assert.Equal([text], _written);
        Assert.Empty(_warnings);
    }

    [Fact]
    public void Off_a_game_client_it_is_unavailable_and_writes_nothing()
    {
        _client = false;
        Assert.False(Client.ClipboardAvailable);
        Assert.Equal(ClipboardResult.Unavailable, Client.CopyToClipboard("X 1, Z 2"));
        Assert.Empty(_written);
    }

    [Fact]
    public void Without_a_system_clipboard_it_is_unavailable()
    {
        _system = false;
        Assert.False(Client.ClipboardAvailable);
        Assert.Equal(ClipboardResult.Unavailable, Client.CopyToClipboard("X 1, Z 2"));
        Assert.Empty(_written);
    }

    [Fact]
    public void Available_on_a_game_client_with_a_clipboard() => Assert.True(Client.ClipboardAvailable);

    [Theory]
    [InlineData("")]
    [InlineData("nul\0inside")]
    [InlineData("bell\a")]
    [InlineData("escape\u001b[2J")]
    [InlineData("c1\u0085")]
    [InlineData("del\u007f")]
    public void Refuses_text_that_breaks_the_rules_and_never_logs_it(string text)
    {
        Assert.Equal(ClipboardResult.Refused, Client.CopyToClipboard(text));
        Assert.Empty(_written);
        var line = Assert.Single(_warnings);
        Assert.StartsWith("Client.CopyToClipboard: a copy was refused: ", line);
        if (text.Length > 3) Assert.DoesNotContain(text, line);
    }

    // Built here, not in [InlineData]: xUnit's theory data round-trips through UTF-8, which turns a lone surrogate into U+FFFD.
    [Fact]
    public void Refuses_lone_surrogates()
    {
        foreach (var text in new[] { "lone " + (char)0xd83d + " high", "lone " + (char)0xde00 + " low", "ends high " + (char)0xd83d })
        {
            Assert.Equal(ClipboardResult.Refused, Client.CopyToClipboard(text));
            Assert.Contains("lone surrogate", Assert.Single(_warnings));
        }
        Assert.Empty(_written);
    }

    [Fact]
    public void Takes_4096_utf8_bytes_and_refuses_one_more()
    {
        var most = new string('a', 4094) + "é";  // 4094 + 2 bytes
        Assert.Equal(4096, System.Text.Encoding.UTF8.GetByteCount(most));
        Assert.Equal(ClipboardResult.Copied, Client.CopyToClipboard(most));
        Assert.Equal(ClipboardResult.Refused, Client.CopyToClipboard(most + "a"));
        Assert.Equal(4096, Client.ClipboardMaxBytes);
        Assert.Single(_written);
    }

    [Fact]
    public void No_copy_while_the_game_window_has_no_focus()
    {
        _focus = false;
        Assert.Equal(ClipboardResult.Refused, Client.CopyToClipboard("X 1, Z 2"));
        Assert.Empty(_written);
        Assert.Contains("focus", Assert.Single(_warnings));
    }

    [Fact]
    public void A_refusal_reason_is_logged_once()
    {
        Assert.Equal(ClipboardResult.Refused, Client.CopyToClipboard("a\0"));
        Assert.Equal(ClipboardResult.Refused, Client.CopyToClipboard("b\0"));
        Assert.Single(_warnings);
    }

    [Fact]
    public void Busy_when_the_system_does_not_take_it()
    {
        _writes = false;
        Assert.Equal(ClipboardResult.Busy, Client.CopyToClipboard("X 1, Z 2"));
        Assert.Empty(_warnings);
    }

    [Fact]
    public void A_null_text_is_a_bad_argument() => Assert.Throws<ArgumentNullException>(() => Client.CopyToClipboard(null!));
}
