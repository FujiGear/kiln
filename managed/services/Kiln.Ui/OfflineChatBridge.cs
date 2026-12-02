// SPDX-License-Identifier: MIT
// The game's own chat in an offline world (lane chat-offline, 0.2.0-dev.32.11): kiln.ui's offline chat (native,
// chat_offline.h) and Kiln.Chat (OfflineChat), on the world's tick. kiln.ui opens the game's chat offline only while
// Kiln.Chat can take a line; the lines the player sends there come here and go to OfflineChat.Submit. No game pointers.
namespace Kiln;

internal static class OfflineChatBridge
{
    internal delegate bool TakeLine(out string text);

    // Native and Kiln.Chat, replaced by tests.
    internal static Func<bool, UiNative.ChatOfflineState?> SetReady = UiNative.ChatOfflineReady;
    internal static TakeLine Take = UiNative.ChatOfflineTake;
    internal static Func<bool> Ready = static () => OfflineChat.Ready;
    internal static Func<string, OfflineChat.Outcome> Submit = OfflineChat.Submit;
    internal static Func<long> Now = static () => Environment.TickCount64;

    /// <summary>Lines handed over per tick at most (kiln.ui holds 16; one step drains them all).</summary>
    internal const int MaxPerTick = 16;
    /// <summary>How often Kiln.Chat's readiness is looked at again (it reads the world's chat players).</summary>
    internal const long ReadyEveryMs = 250;

    private static int _started;
    private static bool? _told;         // what kiln.ui was last told
    private static bool _absent;        // kiln.ui has no offline chat here: nothing to do for the process
    private static long _nextReady = long.MinValue;
    private static int _warned;

    /// <summary>The game said "offline session" at the last readiness look (kiln.ui sees it while the HUD runs the
    /// chat's test). Any thread; for later chat phases (issue #44) beside <see cref="Client.State"/>.</summary>
    internal static bool OfflineSession { get; private set; }

    internal static void Start()
    {
        if (Interlocked.Exchange(ref _started, 1) != 0) return;
        ServiceTick.Add("kiln offline chat", static (in TickInfo _) => Tick());
    }

    /// <summary>One look: readiness to kiln.ui when it changed (or every <see cref="ReadyEveryMs"/>), then the waiting
    /// lines to Kiln.Chat. Tick thread.</summary>
    internal static void Tick()
    {
        if (_absent) return;
        var now = Now();
        if (now >= _nextReady || _told is null)
        {
            _nextReady = now + ReadyEveryMs;
            var ready = Ready();
            var state = SetReady(ready);
            if (state is null)
            {
                _absent = true;
                Backend.Current.Log(0, LogLevel.Info, "ui: offline chat: kiln.ui has none on this game build (or it is switched off)");
                return;
            }
            OfflineSession = state.Value.OfflineSession;
            if (_told != ready)
                Backend.Current.Log(0, LogLevel.Info, ready
                    ? "ui: offline chat: Kiln.Chat can take lines (an offline world opens the game's chat on its key)"
                    : "ui: offline chat: Kiln.Chat cannot take lines now (no hosted local player in the world's chat)");
            _told = ready;
        }
        for (var i = 0; i < MaxPerTick && Take(out var text); i++)
        {
            var outcome = Submit(text);
            if (outcome is OfflineChat.Outcome.Command or OfflineChat.Outcome.Shown) continue;
            if (Interlocked.Increment(ref _warned) <= 8)
                Backend.Current.Log(0, LogLevel.Warn, $"ui: offline chat: a line was not handled ({outcome}; no text logged)");
        }
    }

    internal static void ResetForTests()
    {
        SetReady = UiNative.ChatOfflineReady;
        Take = UiNative.ChatOfflineTake;
        Ready = static () => OfflineChat.Ready;
        Submit = OfflineChat.Submit;
        Now = static () => Environment.TickCount64;
        _told = null;
        _absent = false;
        _nextReady = long.MinValue;
        _warned = 0;
        OfflineSession = false;
    }
}
