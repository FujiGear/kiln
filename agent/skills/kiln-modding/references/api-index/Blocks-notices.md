# Blocks (Kiln.Blocks): notices

## NoticeDelivery `0.2.30` — How a `Notices.Show` reached the player.
enum: None, Shown, Sent, Chat

## NoticePlace `0.2.31` — Where on the player's screen a notice shows (`Notices.ShowAt`).
enum: BottomRight, BottomLeft, TopRight, TopLeft, TopCenter, GameLine `0.2.32`, Banner `0.2.32`

## NoticeResult `0.2.30` — The answer to `Notices.Show`: `NoticeResult.Ok` when the notice was shown, sent or said in chat.
- `Delivery { get; } -> NoticeDelivery` — How it went.
- `Ok { get; } -> bool` — True when the notice was shown, sent or said in chat.
- `Player { get; } -> EntityId` — The player.
- `Reason { get; } -> string?` — Why it was not delivered; null when `NoticeResult.Ok`.

## Notices `0.2.30` — Short messages on a player's screen from the server (Kiln's toast): the one thing a solo player sees for sure, where `Chat.Tell` is not shown.
- `static CanShow(EntityId player) -> bool` — The player's game draws notices: it is the host's own player with Kiln's overlay, or a joined player whose game has...
- `const Capability = "ui.notices" -> string` — The capability: the server half (a server world runs here and kiln.net is up).
- `const MaxTextBytes = 512 -> int` — The most UTF-8 bytes of a notice's text.
- `const PerPlayerBurst = 4 -> int` — How many notices one player may get in `Notices.PerPlayerWindow`.
- `static readonly PerPlayerWindow -> TimeSpan` — The window of `Notices.PerPlayerBurst`.
- `static Show(EntityId player, string text, ToastKind kind = ToastKind.Info, double seconds = 5, bool chatFallback = true) -> NoticeResult` — Shows `text` on `player`'s screen for `seconds` (1 to 30).
- `static ShowAll(string text, ToastKind kind = ToastKind.Info, double seconds = 5, bool chatFallback = true) -> int` — `Notices.Show` to every player in the world.
- `static ShowAllAt(string text, NoticePlace place, ToastKind kind = ToastKind.Info, double seconds = 5, bool chatFallback = true) -> int` `0.2.31` — `Notices.ShowAll` at `place` on each player's screen (as `Notices.ShowAt`).
- `static ShowAt(EntityId player, string text, NoticePlace place, ToastKind kind = ToastKind.Info, double seconds = 5, bool chatFallback = true) -> NoticeResult` `0.2.31` — `Notices.Show` at `place` on the player's screen (Living Legends #33); a name of its own, not a Show overload (a...
