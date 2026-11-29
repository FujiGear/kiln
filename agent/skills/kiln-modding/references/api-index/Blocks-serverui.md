# Blocks (Kiln.Blocks): serverui

## ServerButtonRow `0.2.30` — A button.
- `Confirm { get; init; } -> string?` — A question the player confirms before anything is sent, or null.
- `Danger { get; init; } -> bool` — Drawn as a dangerous action.
- `Label { get; init; } -> string` — The button's text (1 to 64 characters).
- `Sends { get; init; } -> IReadOnlyList<string>` — The ids of the field, choice and toggle rows of this page whose values the button sends (at most 32).

## ServerCheck `0.2.30` — One line of a checklist: a mark, a label and an optional detail line.
- `ServerCheck(string Label, ServerCheckState State, string? Detail = null)`
- `Detail { get; init; } -> string?` — A grey line under it (at most 512 characters), or null.
- `Label { get; init; } -> string` — The line's label (1 to 256 characters).
- `State { get; init; } -> ServerCheckState` — Its mark.

## ServerChecklistRow `0.2.30` — A checklist (1 to 16 lines).
- `Items { get; init; } -> IReadOnlyList<ServerCheck>` — The lines, 1 to 16.

## ServerCheckState `0.2.30` — The state of one line of a `ServerChecklistRow`.
enum: Done, Working, Waiting, Failed

## ServerChoice `0.2.30` — One option of a `ServerChoiceRow`.
- `ServerChoice(string Value, string Label)`
- `Label { get; init; } -> string` — What the player sees (1 to 128 characters).
- `Value { get; init; } -> string` — What a submit carries when it is chosen (1 to 128 characters, unique in the row).

## ServerChoiceRow `0.2.30` — A drop-down (1 to 64 options).
- `Label { get; init; } -> string` — The label beside it (1 to 128 characters).
- `Options { get; init; } -> IReadOnlyList<ServerChoice>` — The options, 1 to 64.
- `Value { get; init; } -> string?` — The option chosen at first (one of the options' values), or null for the first.

## ServerFieldKind `0.2.30` — What a `ServerFieldRow` takes.
enum: Text, Secret, Number

## ServerFieldRow `0.2.30` — An input field.
- `Hint { get; init; } -> string?` — A grey hint inside the empty field, or null.
- `Kind { get; init; } -> ServerFieldKind` — What it takes.
- `Label { get; init; } -> string` — The label beside the field (1 to 128 characters).
- `MaxBytes { get; init; } -> int` — At most this many UTF-8 bytes (2 to 1024, default 128).
- `Value { get; init; } -> string?` — The text the field starts with; must be null for `ServerFieldKind.Secret` (a page that sets it throws...

## ServerLinkRow `0.2.30` — A link: "Open in browser" (Kiln asks the player first, showing the host) and "Copy".
- `Label { get; init; } -> string` — The link's text (1 to 128 characters).
- `Sensitive { get; init; } -> bool` — The URL is a credential (a one-time link): sealed to the client's per-connection key on the wire, never logged...
- `Url { get; init; } -> string` — An absolute https URL (http only for 127.0.0.1, ::1 or localhost), at most 2048 characters, no user info.

## ServerPage `0.2.30` — One page: rows top to bottom, at most 200 rows and 32 KiB on the wire.
- `ServerPage(IReadOnlyList<ServerRow> Rows)`
- `Notice { get; init; } -> string?` — A line under the title (an answer to the last submit, a warning), or null.
- `Rows { get; init; } -> IReadOnlyList<ServerRow>` — The rows, top to bottom.

## ServerRow `0.2.30` — A row of a server page.
- `ServerRow(ServerRow original)`
- `Id { get; init; } -> string` — The row's id, `[a-z][a-z0-9_-]{0,63}`, unique in the page.

## ServerTableRow `0.2.30` — A read-only table (1 to 8 columns, up to 256 rows of text cells).
- `Columns { get; init; } -> IReadOnlyList<string>` — The column headings, 1 to 8 (each 1 to 64 characters).
- `Rows { get; init; } -> IReadOnlyList<IReadOnlyList<string>>` — The rows, at most 256, each with one cell per column (at most 256 characters each).

## ServerTextRow `0.2.30` — Text (1 to 2048 characters, wrapped).
- `Style { get; init; } -> ServerTextStyle` — How it is drawn.
- `Text { get; init; } -> string` — The text, 1 to 2048 characters, wrapped to the window.

## ServerTextStyle `0.2.30` — How a `ServerTextRow` is drawn.
enum: Normal, Heading, Muted, Success, Warning, Error

## ServerToggleRow `0.2.30` — A switch.
- `Label { get; init; } -> string` — The label beside it (1 to 128 characters).
- `Value { get; init; } -> bool` — Whether it starts on.

## ServerUi `0.2.30` — Server windows.
- `static Available { get; } -> bool` — The server half runs here (capability `ui.server_windows`).
- `static CanShow(EntityId player) -> bool` — The player's game draws server windows: it has Kiln 0.2.0-dev.31.33 or later, the channel is up, and the player did...
- `static Hint(EntityId player, string windowId, string text) -> bool` — A toast on the player's game: "`text` (Kiln menu > Server)".
- `static Refresh(string windowId, EntityId? player = null) -> void` — Rebuilds the open pages of this mod's window, for one player or (null) all.
- `static Register(ServerWindow window) -> IDisposable` — Offers a window.

## ServerUiReply `0.2.30` — A submit's answer: shown as the page's notice; the page is rebuilt after it unless `ServerUiReply.Page` is set.
- `ServerUiReply(bool Ok, string? Message)`
- `static Done(string? message = null) -> ServerUiReply` — It worked; `message` is shown, if any.
- `Message { get; init; } -> string?` — What to tell the player (at most 512 characters), or null.
- `Ok { get; init; } -> bool` — The action worked.
- `Page { get; init; } -> ServerPage?` — The page to show now instead of a rebuilt one, or null.
- `static Refuse(string message) -> ServerUiReply` — It was refused, for the reason in `message`.

## ServerUiSecret `0.2.30` — An opened secret: the UTF-8 bytes in a pinned buffer that Dispose clears.
- `ByteLength { get; } -> int` — How many UTF-8 bytes the secret has (also after Dispose).
- `CopyUtf8To(Span<byte> destination) -> void` — Copies the UTF-8 bytes into `destination`.
- `Dispose() -> void` — Clears the bytes; every later call but ToString and Dispose throws `ObjectDisposedException`.

## ServerUiSubmit `0.2.30` — What a button sent.
- `Button { get; } -> string` — The button's row id.
- `Secret(string rowId) -> ServerUiSecret?` — A Secret field, opened (null when not sent or empty).
- `Text(string rowId) -> string?` — A Text, Number or Choice field's value ("" when empty); null when the button does not send it.
- `Toggle(string rowId) -> bool?` — A toggle's value; null when the button does not send it.
- `Viewer { get; } -> ServerUiViewer` — Who pressed the button: the connection's own player.
- `Window { get; } -> string` — The window's id (`ServerWindow.Id`).

## ServerUiViewer `0.2.30` — The player a page is built for or a submit came from: always the sender's own player, from the connection, never from a message.
- `ServerUiViewer(EntityId Player, string Name, ulong SteamId, ulong AccountId, bool Hosted)`
- `AccountId { get; init; } -> ulong` — The game's account id for the player; 0 when unknown.
- `Hosted { get; init; } -> bool` — The viewer is the host's own character (a game that hosts its world), not a joined player.
- `Name { get; init; } -> string` — The player's name, as the server knows it.
- `Player { get; init; } -> EntityId` — The player's entity on the server.
- `SteamId { get; init; } -> ulong` — The player's SteamID64 as the server knows it; 0 when unknown.

## ServerWindow `0.2.30` — A window a server mod offers to the players of its server.
- `Id { get; init; } -> string` — The window's id, `[a-z][a-z0-9-]{0,63}`, unique within the mod.
- `Page { get; init; } -> Func<ServerUiViewer, ServerPage>` — The page for this viewer now (tick thread): when the player opens the window, after each submit, when the mod calls...
- `RefreshEvery { get; init; } -> TimeSpan?` — Rebuild the page this often while it is open (1 to 60 s), or null for only after submits and `ServerUi.Refresh`.
- `Submit { get; init; } -> Func<ServerUiSubmit, ValueTask<ServerUiReply>>` — A button was pressed (tick thread; the task may continue on the mod's scheduler).
- `Title { get; init; } -> string` — The entry's and the window's title, 1 to 64 characters.
- `Visible { get; init; } -> Func<ServerUiViewer, bool>` — Who sees the entry and may send to it.
