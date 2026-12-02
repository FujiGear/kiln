// SPDX-License-Identifier: MIT
// GitHub #44 phase 2: the client end of kiln:chatlines (out/chat-design/DESIGN.md 3 and 7; WIRE-DECISIONS.md). The channel
// code (lane chat-rich-server, Kiln.Chat) hands every RichLine body it receives here, and asks here which features to
// announce in Caps; Kiln.Ui (lane chat-rich-native) is the sink: it passes the bytes to kiln.ui's native renderer, which
// decodes and checks them itself, and reads the renderer's flags back. Internal only: no mod sees it.
namespace Kiln;

internal static class ChatLinesClient
{
    /// <summary>The link of a hosted world's own lines (Kiln.Chat's server runs in this process: no network peer).</summary>
    internal static readonly object Hosted = new();

    /// <summary>What Kiln.Ui provides (<see cref="Sink"/>).</summary>
    internal interface ISink
    {
        bool Deliver(object? link, ReadOnlySpan<byte> richLineBody);
        ChatClientFeatures Features(out uint changes);
    }

    private static ISink? _sink;

    /// <summary>Set by Kiln.Ui at start (client only); null on a dedicated server or without kiln.ui.</summary>
    internal static ISink? Sink
    {
        get => Volatile.Read(ref _sink);
        set => Volatile.Write(ref _sink, value);
    }

    /// <summary>One RichLine (kiln:chatlines message 2): <paramref name="richLineBody"/> is the message's bytes after the
    /// channel's message id, starting with the line's u32 id, exactly as received; <paramref name="link"/> the server
    /// <see cref="NetPeer"/> it came from, or <see cref="Hosted"/> for in-process delivery. A new link forgets the old one's
    /// lines. False: no renderer, rich lines off, or a body the renderer refused (its line then shows as plain text).
    /// Any thread.</summary>
    internal static bool Deliver(object? link, ReadOnlySpan<byte> richLineBody) => Sink?.Deliver(link, richLineBody) ?? false;

    /// <summary>Where name colour tables go (phase 5): Kiln.Ui's bridge to kiln.ui.</summary>
    internal interface INameSink
    {
        bool NameColors(ReadOnlySpan<byte> body);
    }

    private static INameSink? _names;

    /// <summary>Set by Kiln.Ui at start (client only).</summary>
    internal static INameSink? NameSink
    {
        get => Volatile.Read(ref _names);
        set => Volatile.Write(ref _names, value);
    }

    /// <summary>A name colour table (kiln:chatlines message 5, the bytes after the message id as received, or the hosted
    /// server's own): it replaces the last one. False: no renderer, name colours off, or a table it refused. Any thread.</summary>
    internal static bool NameColors(ReadOnlySpan<byte> body) => NameSink?.NameColors(body) ?? false;

    /// <summary>What this client's chat can show now, for Caps (kiln:chatlines message 1); <paramref name="changes"/>
    /// moves whenever that changes (a fault, the crash guard), so the channel sends Caps again. None without a renderer.
    /// Any thread.</summary>
    internal static ChatClientFeatures Features(out uint changes)
    {
        var sink = Sink;
        if (sink is null)
        {
            changes = 0;
            return ChatClientFeatures.None;
        }
        return sink.Features(out changes);
    }
}
