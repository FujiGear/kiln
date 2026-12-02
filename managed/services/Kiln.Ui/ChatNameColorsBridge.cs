// SPDX-License-Identifier: MIT
// GitHub #44 phase 5 (lane chat-colors): Kiln.Ui's end of players' name colours. kiln:chatlines' client code (Kiln.Chat,
// ChatLinesClient.NameColors) hands each name colour table here; it goes unchanged to kiln.ui's chat_lines slot (op 8,
// native/services/ui/chat_colors.cpp), which checks it and draws the listed speakers' names in the nearest of the game's
// styles. A connect or disconnect clears the table (the next server sends its own). Nothing is kept or logged here.
namespace Kiln;

internal sealed class ChatNameColorsBridge : ChatLinesClient.INameSink
{
    internal static readonly ChatNameColorsBridge Instance = new();
    internal const uint OpNames = 8;  // KILN_UI_CHAT_LINES_NAMES
    private int _refused;

    /// <summary>Client start (ChatLinesBridge.Start): the sink, and a clear on every connect and disconnect.</summary>
    internal static void Start()
    {
        ChatLinesClient.NameSink = Instance;
        if (!Network.Available) return;
        Network.ServerReady += static _ => Instance.Clear();
        Network.Disconnected += static _ => Instance.Clear();
    }

    public bool NameColors(ReadOnlySpan<byte> body)
    {
        var rc = Put(body, out var reason);
        if (rc == UiNativeChatLines.Refused && Interlocked.Increment(ref _refused) <= 4)
            Backend.Current.Log(0, LogLevel.Warn, $"chat: a name colour table was refused by kiln.ui (reason {reason})");
        return rc == UiNative.Ok;
    }

    internal void Clear() => Put([], out _);

    /// <summary>kiln.ui's op 8: the table (empty: clear). Unavailable without the slot.</summary>
    internal static unsafe int Put(ReadOnlySpan<byte> body, out uint reason)
    {
        reason = 0;
        var f = UiNativeChatLines.Slot;
        if (f == null) return UiNativeChatLines.Unavailable;
        fixed (byte* p = body)
        {
            var io = new UiNativeChatLines.ChatLines
            {
                Size = (uint)sizeof(UiNativeChatLines.ChatLines), Operation = OpNames, DataLen = (uint)body.Length, Data = p,
            };
            var rc = f(&io);
            reason = io.Reason;
            return rc;
        }
    }

    internal void ResetForTests() => _refused = 0;
}
