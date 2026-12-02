// SPDX-License-Identifier: MIT
// The game's own chat in an offline world (lane chat-offline): Kiln.Ui's bridge between kiln.ui's offline chat (native)
// and Kiln.Chat, with both faked. kiln.ui opens the chat offline only while Kiln.Chat says it can take lines; the lines
// sent there reach Kiln.Chat in order, a bounded number per tick; a kiln.ui without offline chat leaves the bridge idle.
using Xunit;

namespace Kiln.UiTests;

public sealed class OfflineChatBridgeTests : IDisposable
{
    private readonly List<bool> _told = new();
    private readonly Queue<string> _native = new();
    private readonly List<string> _submitted = new();
    private bool _ready, _installed = true, _offline;
    private long _now = 1000;
    private OfflineChat.Outcome _outcome = OfflineChat.Outcome.Command;

    public OfflineChatBridgeTests()
    {
        OfflineChatBridge.ResetForTests();
        OfflineChatBridge.SetReady = ready =>
        {
            if (!_installed) return null;
            _told.Add(ready);
            return new UiNative.ChatOfflineState(_offline, (uint)_native.Count);
        };
        OfflineChatBridge.Take = (out string text) => _native.TryDequeue(out text!);
        OfflineChatBridge.Ready = () => _ready;
        OfflineChatBridge.Submit = text =>
        {
            _submitted.Add(text);
            return _outcome;
        };
        OfflineChatBridge.Now = () => _now;
    }

    public void Dispose() => OfflineChatBridge.ResetForTests();

    [Fact]
    public void KilnUiIsToldWhetherKilnChatCanTakeLines()
    {
        // the main menu or a joined game: not ready (kiln.ui keeps the game's own chat)
        OfflineChatBridge.Tick();
        Assert.Equal([false], _told);
        // within the look interval nothing is asked again
        _now += OfflineChatBridge.ReadyEveryMs - 1;
        OfflineChatBridge.Tick();
        Assert.Equal([false], _told);
        // an offline world with its local player in the world's chat: ready, and the session flag rides along
        _ready = _offline = true;
        _now += 1;
        OfflineChatBridge.Tick();
        Assert.Equal([false, true], _told);
        Assert.True(OfflineChatBridge.OfflineSession);
        // told again at every look (a kiln.ui that restarted its state hears it), back to false when the world goes
        _now += OfflineChatBridge.ReadyEveryMs;
        OfflineChatBridge.Tick();
        _ready = _offline = false;
        _now += OfflineChatBridge.ReadyEveryMs;
        OfflineChatBridge.Tick();
        Assert.Equal([false, true, true, false], _told);
        Assert.False(OfflineChatBridge.OfflineSession);
    }

    [Fact]
    public void LinesReachKilnChatInOrderABoundedNumberPerTick()
    {
        _ready = true;
        for (var i = 0; i < OfflineChatBridge.MaxPerTick + 3; i++) _native.Enqueue($"/line {i}");
        OfflineChatBridge.Tick();
        Assert.Equal(Enumerable.Range(0, OfflineChatBridge.MaxPerTick).Select(i => $"/line {i}"), _submitted);
        OfflineChatBridge.Tick();  // the rest at the next tick, still in order
        Assert.Equal(Enumerable.Range(0, OfflineChatBridge.MaxPerTick + 3).Select(i => $"/line {i}"), _submitted);
        Assert.Empty(_native);
        // a line Kiln.Chat could not handle is not retried (offline the game would not have sent it either)
        _outcome = OfflineChat.Outcome.NotReady;
        _native.Enqueue("hello");
        OfflineChatBridge.Tick();
        Assert.Equal("hello", _submitted[^1]);
        OfflineChatBridge.Tick();
        Assert.Single(_submitted, "hello");
    }

    [Fact]
    public void EveryUnhandledLineIsLoggedEvenAfterEightFailures()
    {
        var previous = Backend.Current;
        var backend = new FakeUi.FakeUiTable.Backend();
        Backend.Current = backend;
        try
        {
            _ready = true;
            _outcome = OfflineChat.Outcome.NotReady;
            for (var i = 0; i < OfflineChatBridge.MaxPerTick; i++) _native.Enqueue($"private line {i}");
            OfflineChatBridge.Tick();
            var warnings = backend.Logs.Where(l => l.Contains("a line was not handled", StringComparison.Ordinal)).ToArray();
            Assert.Equal(OfflineChatBridge.MaxPerTick, warnings.Length);
            Assert.DoesNotContain(backend.Logs, l => l.Contains("private line", StringComparison.Ordinal));
        }
        finally { Backend.Current = previous; }
    }

    [Fact]
    public void WithoutKilnUisOfflineChatTheBridgeStaysIdle()
    {
        // an older kiln.ui, a game build chat.ui.offline was not measured on, or ui.offlineChat false
        _installed = false;
        _ready = true;
        _native.Enqueue("/never");
        OfflineChatBridge.Tick();
        _now += OfflineChatBridge.ReadyEveryMs * 10;
        _installed = true;
        OfflineChatBridge.Tick();
        Assert.Empty(_told);
        Assert.Empty(_submitted);
        Assert.Single(_native);
    }

    [Fact]
    public void TheNativeOpsAreOnTheChatSearchSlotWithTheirOwnNumbers()
    {
        // ops 4 and 5 of kiln.ui's private chat_search slot (chat_offline.h); 1-3 stay the search's
        Assert.Equal(10572, System.Runtime.CompilerServices.Unsafe.SizeOf<UiNative.ChatSearch>());
        var source = File.ReadAllText(Path.Combine(RepoRoot(), "managed/services/Kiln.Ui/UiNative.cs"));
        Assert.Contains("Operation = 4, Active = ready ? 1u : 0u", source);
        Assert.Contains("Operation = 5 }", source);
        var native = File.ReadAllText(Path.Combine(RepoRoot(), "native/services/ui/chat_offline.h"));
        Assert.Contains("inline bool is_offline_op(uint32_t op) { return op == 4 || op == 5; }", native);
    }

    private static string RepoRoot([System.Runtime.CompilerServices.CallerFilePath] string source = "")
    {
        var d = Path.GetDirectoryName(source);
        while (d is not null && !File.Exists(Path.Combine(d, "VERSION"))) d = Path.GetDirectoryName(d);
        return d ?? throw new InvalidOperationException("no repository above " + source);
    }
}
