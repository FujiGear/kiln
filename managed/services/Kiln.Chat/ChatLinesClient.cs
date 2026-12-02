// SPDX-License-Identifier: MIT
// STUB of lane chat-rich-native's client seam (out/chat-design/WIRE-DECISIONS.md, "Client seam"): the same signatures, no
// renderer behind them. Lane chat-rich-native adds the real file at this path; at merge take that file. kiln:chatlines'
// channel code (ChatLinesNetwork) calls only Deliver and Features.
namespace Kiln;

internal static class ChatLinesClient
{
    /// <summary>The link of a line delivered in-process (a hosted world's own player: no network).</summary>
    internal static readonly object Hosted = new();

    /// <summary>A RichLine for this client: <paramref name="richLineBody"/> is the message body as on the wire (from the
    /// RichLine's u32 id on); <paramref name="link"/> is the server's <see cref="NetPeer"/> or <see cref="Hosted"/>.</summary>
    internal static void Deliver(object? link, ReadOnlySpan<byte> richLineBody)
    {
        // no renderer in this build: the line stays plain
    }

    /// <summary>What this client's chat draws now; <paramref name="changes"/> moves whenever that changes.</summary>
    internal static ChatClientFeatures Features(out uint changes)
    {
        changes = 0;
        return ChatClientFeatures.None;
    }
}
