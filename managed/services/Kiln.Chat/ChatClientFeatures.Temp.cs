// SPDX-License-Identifier: MIT
// TEMPORARY (lane chat-rich-native): replace with lane chat-rich-server's public ChatClientFeatures
// (managed/services/Kiln.Chat/ChatLinesProtocol.cs) at merge, and delete this file. Same values (Caps flags,
// out/chat-design/WIRE-DECISIONS.md (c)).
namespace Kiln;

[Flags]
internal enum ChatClientFeatures
{
    None = 0,
    Rich = 1,
    LineColor = 2,
    Click = 4,
    Log = 8,
}
