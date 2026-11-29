# Notices: short messages on a player's screen from the server (since 0.2.0-dev.31.33)

Mod API 0.2.30, `Notices` in Kiln.Blocks (namespace `Kiln`). A server mod shows a line on one player's screen (or on
everyone's) as Kiln's toast, the corner message Kiln's overlay draws. It is the one thing a solo player sees for sure:
`Chat.Tell` goes to the chat window, which a solo world does not show. Asked for by Living Legends.

| Layer | Where |
|---|---|
| Managed | `managed/services/Kiln.Blocks/Notices/Notices.cs` (`Notices`, `NoticeResult`, `NoticeDelivery`, the channel) |
| Channel | `kiln:notice` v1, optional: a vanilla or older peer is never sent a frame |
| Tests | `managed/tests/Kiln.Blocks.Tests/NoticesTests.cs`; lab `mods/tests/ll-api-test` (no client: refusals only) |
| Capability | `ui.notices` |

```csharp
var r = Notices.Show(player, "Cade is waiting at the saw.", ToastKind.Info, seconds: 6);
if (!r.Ok) Log.Info(r.Reason);           // NotInGame, Throttled, NoNoticeClient, NotDelivered
Notices.ShowAll("The Shroud thickens tonight.", ToastKind.Warning);
bool draws = Notices.CanShow(player);    // the host's own player with Kiln's overlay, or a joined Kiln 0.2.0-dev.31.33+ game

// since 0.2.0-dev.31.34 (mod API 0.2.31): where on the screen
Notices.ShowAt(player, "Rooms ready in Fernshade.", NoticePlace.TopCenter, ToastKind.Success);
Notices.ShowAllAt("Raid on the north wall!", NoticePlace.TopLeft, ToastKind.Warning);
```

## Where on the screen (since 0.2.0-dev.31.34)

`Notices.ShowAt(player, text, place, kind, seconds, chatFallback)` and `ShowAllAt(text, place, ...)` take a
`NoticePlace` (Living Legends #33; names of their own: a method group of mod API 0.2.0-dev.26 takes no new overload): `BottomRight` (Kiln's toast corner, and what a notice given no place uses), `BottomLeft`,
`TopRight`, `TopLeft` or `TopCenter`. Each place stacks its own notices, the newest nearest its edge: a new one pushes the
older ones up at the bottom and down at the top. A joined player whose game has Kiln 0.2.0-dev.31.33 shows it in the bottom right corner (see the
wire below); chat has no place.

Not the game's own spot: Marshall asked for the place where the game shows its +XP and reward lines. Kiln draws notices
in its overlay; the game's lines are its own HUD (gameui), and where it puts them on each screen size, and drawing
into that, would need client RE of the HUD. The top middle is the nearest Kiln can offer without it.

## Where a notice goes

| The player | What happens | `Delivery` |
|---|---|---|
| The host's own (a solo world, or the host of a co-op world) with Kiln's overlay | drawn at once, in this process | `Shown` |
| Joined, with Kiln 0.2.0-dev.31.33 or later | one `kiln:notice` message; their Kiln draws it when it arrives | `Sent` |
| Joined without Kiln, with an older Kiln, or a host without Kiln's overlay | chat (`Chat.Tell`, one line) when `chatFallback` is true (the default) | `Chat` |
| the same, with `chatFallback: false` | nothing (`NoNoticeClient`) | `None` |
| not in the world | nothing (`NotInGame`) | `None` |

So: a dedicated server reaches every player with Kiln and, through chat, every other one; a co-op world reaches its
host and its joined players the same way; a solo world reaches its one player on screen.

## Rules
- Text: 1 to 512 UTF-8 bytes; `\n` breaks a line (at most 4 lines); other control characters are dropped. Kiln's
  toasts do not wrap, so keep a line short. `seconds`: 1 to 30. `kind`: `ToastKind` (Info, Success, Warning, Error).
- At most 4 notices to one player in 5 s: more answer `Throttled` and show nothing. A refused one does not count.
- A client draws at most 6 notices from its server in 10 s, whatever the server sends: a server cannot flood a
  player's screen (the rest are counted in kiln.log).
- A notice opens nothing and asks nothing. Windows of the server's own, with fields and buttons, are `ServerUi`
  (`kiln:server-ui`); `ServerUi.Hint` is that window's own toast. The two do not share a name or a channel.
- Server side, tick thread (`[ServerOnly]`, `[TickThreadOnly]`). No server world runs here (a joined client, the
  menu): `KilnUnavailableException` naming `ui.notices`. Without kiln.net the calls still run: the host's own player
  sees the toast, everyone else gets chat (or nothing). A bad text or time: `ArgumentException` / `ArgumentOutOfRangeException`. What
  the world decides comes back as `NoticeResult` (`IKilnResult`): `Ok`, `Delivery`, `Reason`.

## The wire
`kiln:notice` v1, message 1 `Notice` (server to client): `string text` (UTF-8, at most 512 bytes), `u8 kind`
(`ToastKind`), `u16` tenths of a second, then since 0.2.0-dev.31.34 `u8 place` (`NoticePlace`). The channel stays
version 1 so that older players keep their notices: a 0.2.0-dev.31.33 client reads the first three fields and leaves
the byte (Kiln's readers ignore what follows a message's fields), so it draws in its corner; a frame from a
0.2.0-dev.31.33 server has no place, which reads as `BottomRight`, and so does a place value this Kiln does not know.
Nothing names a player: the server sends to the player's own connection.

A notice looks like Kiln's own toasts and names no sender: a server's mods can put any short text in the corner of a
joined player's screen (6 in 10 s at most), as they can say anything in chat. Players cannot turn notices off; Kiln's
server windows (`ServerUi`) have that setting.

## Not seen in a real game
Every path but the lab's refusals: the host's own toast in a solo and a co-op world, a joined Kiln player's toast, the
chat fallback for a vanilla player. The places (0.2.0-dev.31.34) are drawn by Kiln's overlay code, not seen on a screen:
that the top stacks clear the game's compass and quest lines is a guess.
