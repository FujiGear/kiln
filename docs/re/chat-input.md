# The game's chat field (kiln.ui chat history)

Client build 26430625 (`enshrouded.exe` sha256 `5d9ef2f140b8ed49…`). Static analysis of the exe (capstone, read as a
file), and in-game traces by bisdat (GitHub issue 44, fork `bisdat/kiln` pull request 2, Proton, 17 Nov 2026) for
what only a running game shows. Definitions: `sigdb/symbols/client.d/chatui.json` (feature `chat.ui.input`). Code:
`native/services/ui/chat_input_probe.cpp`. Player page: [docs/kiln/chat-history.md](../kiln/chat-history.md). The
server's side of chat: [chat.md](chat.md).

## Where the field is processed
```
GameUiFrame (UI thread, once per UI frame)
  HudChatWindow 0xcdc320       the HUD chat (HUD screen 43); its input only while the chat is open
    0xcdd674 call TextInputProcess(widget = rbp+0x100, &result = rbp+0x25b0, &"Send to chat", 0)   ret 0xcdd679
    result.event 1 (Enter) and length > 0: QueueChatMessage 0xd72d90(UiApp, &caller string, 0, 0, 0), then the clear
    either event: toggleHudScreen 0xd74850(UiApp, 1)       Enter sends and closes; Escape closes
  SocialChat 0xcbe6d0          the in-game menu's Social tab
    0xcc0777 call TextInputProcess(widget = rbp+0x890, &result = rbp+0x83f8, &"Send to chat", 0)   ret 0xcc077c
```
`TextInputProcess` 0xd2a170 serves every text field of the game: 14 direct calls in the exe. None of the callers reads
the returned `rax` (it is `&result`); each reads `result` again. Kiln acts only on the two chat calls, told apart by
the return address.

## TextInputProcess(widget, &result, const GameText* label, u8 mode) -> &result
- `result` is 8 bytes: `u32 event` (0 nothing, 1 Enter, 2 Escape) and a `u8` at +4. The editing callee
  `TextInputEdit` 0xd4ae60 zeroes both on entry and, on Enter or Escape, writes the event (`neg; sbb; add 2`) and
  clears the field's editing byte in the same place. The callers compare the whole dword (HUD: `test eax, eax`,
  `cmp eax, 1`; Social: `cmp dword [rbp+0x83f8], 1`).
- The widget: `TextInputCtor` 0xb232c0(widget, &buffer, style, mode) stores `widget+0x150 = &buffer` and
  `widget+0x158 = buffer.capacity`; `widget+8` is its layout node. The chat's buffer is a `StringHead`
  `{char* data, u64 length, u64 capacity}` of UTF-8 on the caller's stack (capacity 0x400), and it is exactly what the
  caller sends on Enter (`QueueChatMessage` gets `{data, length}` of it).
- `TextInputEdit` passes the caller's string, its capacity and the byte at widget+0x160 to the field each frame
  (`0xd28050(state, *(widget+0x150), *(widget+0x158), *(u8*)(widget+0x160))`). In the fork's traces the caller's
  string read before `TextInputProcess` could still be the previous frame's (an empty draft), and was current after
  it: Kiln reads it after the call.

## The field's state block
`TextInputState` 0xb09760(widget, 0x72615e88968a8b89, 1) returns it: the UI's hash-keyed state store (0x11a06e0,
keyed by the node `widget+8` and the hash, 0x1990 bytes, created and initialised on first use, touched every frame,
freed when the field is not drawn for a frame; closing the chat loses the typed text, as in vanilla).
`TextInputProcess` and `TextInputEdit` ask for it with the same arguments every frame.

| Offset | What |
|---|---|
| state+0x10 | the editor (below) |
| state+0x1980 | f32 horizontal scroll; the HUD chat sets it to 0 after its clear |
| state+0x1988 | u8 editing: set while the field has typing focus; cleared with an Enter/Escape event |

The editor (state+0x10): `+0` data, `+8` length **in characters**, `+0x10` capacity, inline storage from `+0x28`;
`+0x128` the undo history (0x1810 bytes); `+0x1938` cursor; `+0x193c` length limit and `+0x1940` its flag (set from the
widget's capacity); `+0x1944`, `+0x1948` the selection; `+0x1962` "changed". **The text is UTF-32**: the UTF-8
decoder 0x88c450 appends one u32 per character (`mov [rax+rcx*4], ebx`). Read as bytes, "/help" shows as `/`, three
zero bytes and `h`: the "3 control bytes" of the fork's traces. Kiln never reads the editor's text.

## EditSetText(&result, editor, const {char* data, u64 bytes}* utf8) -> &result
0x11ce250, the game's own replace-the-text. It sets the word at `+0x1960` to 1, sets "changed" when the cursor or the
length moves, clears the undo history (a 0x1800-byte zeroed block copied into `+0x128`), sets the length to 0, decodes the UTF-8 into the
editor (0x88c450), cuts the length to the limit when the limit flag is set, and puts the cursor and the selection at
the end. 0x1830 bytes of stack (`__chkstk`).
- **Result: 8 bytes**, `{u8 error, u32 at +4}`. On success EditSetText writes `dword [result+4] = 0` and
  `byte [result] = 0`; on a decoder error it copies the decoder's 8-byte result (`qword`, error byte non-zero, for
  example 0x27). The decoder itself writes only `byte [r]` and `dword [r+4]`. The callers' result slots are 8-byte
  class too (HUD reuses the event slot at rbp+0x25b0, next variable at +0x25c8). Kiln passes a 64-byte buffer and
  treats a non-zero error byte as a failed replace.
- The chat's clear after Enter (HUD 0xcdd6f9, Social 0xcc07f9): `length` of the caller string = 0;
  `state = TextInputState(widget, hash, 1)`; `EditSetText(&slot, state+0x10, &{"", 0})`; the HUD also writes
  `state+0x1980 = 0`. Kiln's replace is the same call with a history line, before `TextInputProcess` of that frame,
  so the frame's own processing copies the editor into the caller's string.

## Keys and characters
From the dossier ([dis], the field's key table 0x11db250; keen UI key codes): Enter submits, Escape cancels,
Left/Right move (Ctrl: by word), **Up/Down in a single-line field do what Left/Right do**, Home/End, Backspace,
Delete, Insert combinations, Ctrl+A/C/X/V/Z/Y. Tab is not bound, but the character path 0x11b6cb0 inserts `'\t'`
(it drops the other control characters). Keys reach the game as raw input in its window procedure, characters as
`WM_CHAR` (docs/re/client-render.md); kiln.ui's window procedure sees both first. The exe imports no IMM32: an IME's
composition is Windows' default IME window, and raw input still reports the arrows the IME uses for its candidates.

## What Kiln's sigdb captures (chatui.json)
| Name | 26430625 | Captured in |
|---|---|---|
| `chatui/TextInputProcess`, `TextInputState`, `EditSetText`, `HudChatWindow`, `SocialChat` | 0xd2a170, 0xb09760, 0x11ce250, 0xcdc320, 0xcbe6d0 | prologues |
| `chatui/HudInputReturn`, `SocialInputReturn` | 0xcdd679, 0xcc077c | the call in each scope, followed by the event test |
| `chatui/TextInputEdit` | 0xd4ae60 | rel32 of TextInputProcess's call |
| `chatui/state.hash.lo`, `.hi` | 0x968a8b89, 0x72615e88 | TextInputProcess, TextInputEdit, the HUD clear (3 captures; their rel32 also checks TextInputState) |
| `chatui/state.edit` | 0x10 | the HUD and Social clears (their rel32 also checks EditSetText) |
| `chatui/state.editing` | 0x1988 | TextInputEdit, where the event is written |
| `chatui/widget.buffer` | 0x150 | TextInputEdit's two reads of the widget |


## Tab completion: cursor, node and rectangle
Tab completion (`ui.chatCompletion`, GitHub issue 44, pull request 73; bisdat's captures, checked against 26430625)
reads two more things of the field and one of the UI system, all on the game's UI thread, after `TextInputProcess`:
- **The cursor**, a u32 character index at editor+0x1938 (`chatui/edit.cursor`). It is captured twice from
  `EditSetText` (the read compared with the length before "changed" is set, and the write next to the selection at
  +0x1944), `min_votes` 2. Kiln drops the snapshot when the cursor is past the line's end, and the client asks for
  matches only with the cursor at the end.
- **The layout node**, the pointer at widget+8 (`chatui/widget.node`), captured from `TextInputState`'s
  `mov rcx, [rcx+8]` (the store's key above). Kiln passes it to the game's `ui/UiNodeRect` (ui.json) for the field's
  rectangle in UI units, inside a guard, and keeps only finite values.
- **To screen pixels** with the UI system's viewport and pixels per unit (`ui/sys.viewport`, `ui/sys.px_per_unit`,
  reached from GameUiFrame's argument with `ui/sys.frame_arg`), read in kiln.ui's end-of-frame call. The list is drawn
  above the field (below it when there is no room).
- The replace is the history's own `EditSetText` call, so the cursor ends at the end of the new line.

Feature `chat.ui.completion` (`TextInputState`, `EditSetText` and the two captures above); without it, or without the
`ui/` rectangle names, completion is off and history (`chat.ui.input`) keeps working.

| Name | 26430625 | Captured in |
|---|---|---|
| `chatui/widget.node` | 0x8 | TextInputState's prologue |
| `chatui/edit.cursor` | 0x1938 | EditSetText (2 captures) |

`native/services/ui/tests/chat_sigdb_test.py` checks these against an installed client exe. After a game update,
sigport moves the patterns; if a capture no longer matches, `chat.ui.input` is off and the chat field stays vanilla.
Still to recheck by hand on a new build: the `StringHead` and `TextSlice` shapes, the result layouts above, and that
the editor stays UTF-32.

## What the fork's game tests showed (26430625, Proton)
Both call sites are reached from the HUD chat and the Social tab; the caller's string holds the submitted line
(widget bytes = the command, no control bytes); `EditSetText` followed by `TextInputProcess` shows the new text and
the caller's string reads it back; Up/Down recall and the draft come back in both fields; Enter, Escape, Alt+Tab and
gameplay arrows are unaffected; commands survive a restart.

## The virtual keyboard (a controller in the chat; lane chat-pad, #44 phase 5)
Static reads of clients 26430625 (`5d9ef2f1`), 27054636 (`9dc2f50d`) and 27063612 (`20f1d447`); addresses are
27063612's. [hyp] marks what was not proven.
- **TextInputFocus** (`chatui/TextInputFocus`, 0xda5340; 27054636 0xda5450; 26430625 0xd8bee0, the same bytes apart
  from the state hash) `(widget, u8 focus, const GameText* label)`: `state = TextInputState(widget, hash, 1)`; when the
  field was not editing and `focus` is set it also sets `state+0x198b`; `state+0x1988 = focus`; with `focus`: the UI
  app's frame time into `widget+0x120`, the caller's string synced from the editor (0xd40240, the call TextInputEdit
  makes every frame), and, unless `state+0x1989` (a keyboard request is open), the request: 0xa55430 on the UI app with
  `{the caller's string}`, `label` (the keyboard's description), `widget+0x158` (the capacity) and `widget+0x11b`; on
  success the request's 16-byte handle goes to `state+0` and `state+0x1989 = 1`.
- **The request** (0xa55430 -> 0xfdab90) is queued on the user's platform provider; the Steam provider (0xfdac50) logs
  `[input] Calling ShowGamepadTextInput!` and calls `ISteamUtils011` slot 0x98 (`ShowGamepadTextInput`: normal or
  password from the request, single or multi line, the description, the char max, the existing text); on failure it
  logs `[input] Could not open virtual keyboard.`. That is Steam's full-screen gamepad keyboard: Big Picture and the
  Steam Deck; a plain desktop refuses it.
- **TextInputEdit** reads the keyboard's events while `state+0x1989` is set; an edit ending through them writes the
  result's event (1 Enter, 2 Escape) and sets the result's byte +4; Enter or Escape always close the request (0xfd3b70,
  `[input] closeVirtualKeyboard for user %k`) and clear `+0x1989`. Which event kinds are a confirm is [hyp] (the
  reflection's VirtualKeyboardOpened/Text/Confirmed/Closed/CaretMoved/TextSelected).
- **Callers**: three on every build. The **Social tab's chat** after a sent line (0xcd9c9c, right after
  `SocialInputReturn`): `focus = 1` unless the result's byte +4 is set (the edit did not end in the keyboard), with an
  empty label (an empty text, FNV-1a basis hash). The other two are not chat. **The HUD chat never calls it** and
  never writes `+0x1988` (HudChatWindow 0xcf4ae0): the game asks for no keyboard in the HUD chat.
- **Kiln** (`chat_input_probe.cpp` `pad_keyboard`, feature `chat.ui.padkeyboard`): on the controller's Y in the
  focused HUD or Social field, inside the scoped TextInputProcess hook and before the game's call,
  `TextInputFocus(widget, 1, label)` with the widget the game is processing and the label it passed ("Send to chat").
  No offset or hash is Kiln's: the function does the state work itself. Checked by
  `native/services/ui/tests/chat_pad_sigdb_test.py` (the pattern's TextInputState rel32, three callers, one in Social,
  none in the HUD chat).
- **Controller buttons** reach the chat through kiln.ui's XInput hook (`input.cpp` `pad_key`, `chat_keys.h`
  `Router::pad`): only while Kiln does not have the input, only presses, hidden from the game until their release.

## Offline worlds
Static reads of clients 26430625, 27054636 and 27063612 (capstone over the exe files; lane chat-offline, full notes in
its ROOT-CAUSE.md). Definitions: feature `chat.ui.offline` in `sigdb/symbols/client.d/chatui.json`; code:
`native/services/ui/chat_offline.cpp`; player page: [docs/kiln/chat-history.md](../kiln/chat-history.md#offline-worlds).

In a session of area **Offline** (the session's area enum: 0 Invalid, 1 Offline, 2 Unsupported_Lan, 3 Online; table
`0x2026ad0` on 27063612) the client runs its own server in the process and turns its text chat off in four places:

| Gate | 27063612 | Reads | Offline |
|---|---|---|---|
| the HUD dispatcher's call of HudChatWindow | `0xbf7bfa` `cmp byte [rax+0x467732], bl; je` (rax = play) | `play.online` = GameClient+0x467922, written each client update (`0x88396d`) as `session area != Offline` | the chat window is never drawn |
| the open action (`textChatOpenInput`, Enter) | `0x24b331` `cmp byte [rbp+0xb7], 0; je`, then `mov dl, 0x2b` (HUD screen TextChat) | `CommunicationSetup.isTextChatEnabled` of the GameClient (+0x46a8b2), an argument of the input program | Enter does nothing |
| the GameClient's UI-command processor | `0x8644a8` | the same byte | a typed line (type 0) is dropped, type 4 goes |
| the line rebuild (and the HUD's per-line filter `0xda7870`, play+0x467735, the ServerInfoMessage copy of the same byte) | `0x884ede` | the same byte | only notices (type 4, 5) are listed |

`play` is the GameClient's UI part (GameClient + 0x1f0). The same `play.online` byte gates the Social screen's open
action and other online-only HUD parts, so Kiln never writes it. isTextChatEnabled comes from the server's
ServerInfoMessage; the in-process server's CommunicationSetup starts zeroed and only a server command sets it, and the
hosting options have one per online mode only (`HostingSettings.{inviteOnly,friends,public}Mode.communicationSetup`
[refl]); offline it stays off.

What Kiln does (three kiln.hooks mid hooks, all on the game's main thread, none writing game memory):
- `chatui/HudChatGate` (the dispatcher's `cmp`): when the game's byte is 0 and Kiln.Chat can take lines, execution goes
  on at `chatui/HudChatGateOpen` (the screen test after the `je`): the game draws its chat for its usual screens
  (InGame, TextChat, two more), with its own log, fade and input field. The player's "hide text chat" option is tested
  before and still hides it.
- `chatui/ChatOpenGate` (the open action's `cmp`, reached only when the action was pressed, r15 = current play): when
  Kiln drew the chat in the last 500 ms, execution goes on at `chatui/ChatOpenGateOpen` (`mov dl, 0x2b`), but only after
  re-reading the current play's online byte and HUD screen. The screen must still be one the game's HUD draws chat on;
  opening a menu or switching online between draw and Enter cannot reuse that 500 ms permission. The draw hook also
  records "drew it" only on those screens. `chatui/play.hud_screen` and `chatui/hud.{first,step1,step2,step3}` capture
  the dispatcher's screen-byte offset and subtract/compare chain (the four cumulative sums), with no screen numbers
  compiled in. The open pattern starts at the Social screen's `play.online` test just before, its second capture.
- `chatui/HudSendCall` (HudChatWindow's `call QueueChatMessage`, rdx = `{char* data, u64 length}` of the line, then
  `test al, al` at `chatui/HudSendReturn`): in the chat Kiln drew, the call is skipped; the line goes to Kiln's queue and
  al = 1 (the HUD clears the field with its send sound) or 0 when Kiln refused it. The HUD closes the chat either way.

| Name | 26430625 | 27054636 | 27063612 |
|---|---|---|---|
| `chatui/HudChatGate` / `HudChatGateOpen` | 0xbed44a / 0xbed452 | 0xbf7c5a / 0xbf7c62 | 0xbf7bfa / 0xbf7c02 |
| `chatui/ChatOpenGate` / `ChatOpenGateOpen` | 0x249001 / 0x24900a | 0x24b331 / 0x24b33a | 0x24b331 / 0x24b33a |
| `chatui/HudSendCall` / `HudSendReturn` | 0xcdd6c8 / 0xcdd6cd | 0xcf5ff8 / 0xcf5ffd | 0xcf5e88 / 0xcf5e8d |
| `chatui/play.online` | 0x464162 | 0x467732 | 0x467732 |

The feature has a measured-build qualification (these three exes): Kiln moves the game's code past two of its tests, so
a signature match alone never turns it on. After a game update: sigport moves the patterns; check with
`KILN_CHAT_OFFLINE_EXES=<exe> python3 native/services/ui/tests/chat_offline_sigdb_test.py` that every site is still the
instruction it names, then add the build to the qualification. Not proven without a game: that the in-process server's
chat send step reaches the local client offline as it does for a hosting player (the client's line list is fed only
through it); CLIENT-TEST.md of the lane checks it first.

## Rich lines in the chat's line renderer (GitHub #44 phase 2, kiln.ui chat_rich.cpp)
Static, clients 26430625, 27054636 and 27063612 (exe read as a file; out/chat-rich-native/static-proofs.txt in the dev.32
wave; sigdb `client.d/chatui-rich.json`). The renderer `LineRender(ui, line, age, ...)` (`chatui/LineRender`; HUD and
Social callers) escapes the line's name, then its text, each with `LineEscape(&result, &str)` (`chatui/LineEscape`: the
platform filter, then the UI formatter `%k` with escape character `\` over `<`; about 40 callers in the UI). The result
is `{u8 error; ...; GameText}`: LineRender keeps the text's at `rbp + lr.text_result` (`-0x50`) and reads its GameText at
`rbp + lr.text_result_text` (`-0x48`) only when the error byte is 0, else an empty text. `LineEscape` returns its out
pointer (`mov rbx, rcx` at entry, `mov rax, rbx` before `ret`). For a line of type 4 with tag1 0 that text goes to
`NativeTextLine` as it is; type 0 formats `"<%s>%s:</%s> %s"` around it (the name in `chatNameSelf` / `chatNameOther`).
- **Site 1**, `chatui/LineTextEscapeReturn`: the return point of the text's escape. There `rbx` is the line (`lea rdx,
  [rbx + line.text]` before the call), `rax` the result. Kiln's mid hook writes a Kiln line's markup as the result's
  GameText `{ptr, len, hash}` and error 0. The hash is FNV-1a 64 over the bytes, sign-extended, as the footer's line.
- **Site 2**, `chatui/LineTextReturn`: the return point of the main `NativeTextLine(&object, &text, style, 1)`, object at
  `rbp + lr.textobj` (`0x1c0`; `NativeTextLine` returns it in `rax`). `NativeTextLine` initialises the object's colour at
  `+0xb0` to `0xffffffff`, its flags word at `+0x90` and its bits byte at `+0xd4` to 0 (the main menu footer's
  `footer.text_color / text_flags / text_bits` minus `footer.text`). The footer's own code colours its line with
  `colour = (colour & 0xFFFFFF) | alpha`, `bits |= 1`, `flags |= 0x40` (sigdb `@chatui/TextColorBits` captures the 1 and the
  0x40 from it). LineRender fades a line through calls on the node, not through this colour. Between this point and
  `NativeTextDraw(object)` Kiln sets a Kiln line's own colour (keen::Color, A B G R) the same way.
- Neither function's entry is hooked: NativeTextLine's first 28 bytes are Building Tools' `UiBeginText` signature
  (docs/kiln/engines/README.md), LineEscape has about 40 other callers. The bytes a mid hook rewrites at both sites
  (14 at most) hold no branch target of LineRender; the escape site's third instruction is RIP-relative (relocated).
- **The markup's vocabulary.** The tag parser compares a tag's name against a table of 16 `{name, path}` string views
  (`chatui/MarkupTags`, 0x20 apart, the path at +0x10; `chatui/MarkupTagLookup`'s loop `cmp rdi, 0x10`): `b` -> `bold`,
  `i` -> `italic`, `h1`-`h3`, `warning`, `mutedItalic`, `location`, `npc`, `craftingstation`, `keyitem`, `lorename`,
  `chatNameSelf` -> `namedStyles/textChatSpeakerNameSelf/...`, `chatNameOther`, `upgradeHighlight`, `attribute` ->
  `namedStyles/impactAttribute/...`. A style's colour, size and case are `keen::FbUiBundle.namedStyles.<style>` (kiln.types).
  `<img name>` looks `name` up in 22 `{legacy, new}` pairs (`chatui/MarkupImages`): `arrow_left_right`, `missing`,
  `taming_questionmark`, `taming_exclamation`, `vanity`, the `gemeffect_*` names, `fishingtutorial_fishstamina`,
  `gizmo_rotate_x/y/z`, `external_link`, `info_circle`, `warning_triangle`, `edit`. Kiln reads both tables from the running
  exe at start and emits nothing else.
- Not seen in a real game yet: that the markup draws (bold, the alias colours, images), that the object colour shows and
  fades with the line, and whether the object colour also recolours alias spans inside the line.

## Clickable lines and the chat log (GitHub #44 phases 3 and 4, kiln.ui chat_click.cpp, chat_log.cpp)
Static, clients 26430625, 27054636 and 27063612 (exe read as a file; out/chat-click-native/static-proofs.txt in the dev.32
wave; sigdb `client.d/chatui-rich.json` features `chat.ui.click`, `chat.ui.log`, `chat.ui.lognames`).
- **Which chat drew a line.** LineRender starts `mov rax, rsp; mov [rax + 8], rbx; push` x5; `lea rbp, [rax + lr.entry]`
  (`lr.entry` = `-0x378`, `@chatui/LineRender.entry`, s32): its return address is at `rbp - lr.entry` all through the
  function. LineRender has exactly two callers, the HUD chat's loop (`chatui/HudLineReturn`) and the Social tab's
  (`chatui/SocialLineReturn`); no jump reaches it.
- **At `chatui/LineTextReturn`** (the main NativeTextLine call's return, already phase 2's site 2) `rbx` is still the line:
  LineRender writes `rbx` only in its prologue save and `mov rbx, rdx` (the line, its second argument). The text object's
  node is at `rbp + lr.textobj_node` (`0x1c8`, the object + 8); its laid-out rectangle is `ui/UiNodeRect(node)` (UI
  units, the previous layout), turned into pixels with the UI system's viewport and pixels per unit like the chat
  field's. The GameText LineRender handed NativeTextLine (`lea rdx, [rsp + lr.text_arg]; movaps [rsp + lr.text_arg],
  xmm6`, `lr.text_arg` = `0x60`, `@chatui/LineRender.textarg`) is still there: the text the game drew, its markup
  included (`<chatNameSelf>Name:</chatNameSelf> text` for a player's line, the loca text for a line with tag1).
- **The line's fields** (LineRender's own reads): `+0` own-line byte (`movzx ecx, byte [rbx]` picks `chatNameSelf` /
  `chatNameOther`; sigdb proves the instruction, `chatui/line.own` is fixed 0), `+0x10` the speaker's name and `+0x148` the
  text, each `{char* data, u64 length}` (the platform filter `0xa50170` reads `[r9]` and `[r9 + 8]`), `+0x160` tag1,
  `+0x164` tag2, `+0x178` account, `+0x180` type (byte).
- **The HUD loop culls, loosely.** Before each LineRender call, HudChatWindow reads the line container's previous
  rectangle through `UiNodeRect` and tests it against the log's visible area (27063612: `0xcf58bc`-`0xcf5904`, the visible
  area in xmm10/xmm9/xmm14/xmm13); a line outside it gets only its stored height (`0xcf5924`), no LineRender call,
  **unless its stored height is 0** (`|h| <= 1e-20`, `0xcf5906`-`0xcf5919`: a line never laid out), which is drawn wherever
  it is. So LineRender also draws lines that are not in sight: the first frames of new lines (all ten of a `/help` page
  at once, below the visible area when the log is scrolled up) and, in the frame a burst arrives, the lines that were
  visible before, at their new places pushed up past the log's top and, with a tall burst, past the top of the screen.
  The rectangles Kiln reads at the frame's end are where the game put these lines; kiln.ui clips them to the screen and
  to the space above the chat field (0.2.0-dev.32.12; 32.11 took a line off the screen for a broken build and turned the
  HUD chat's clicks off for the game). The Social tab's loop is not read yet.
- **The client's lines.** `chatui/ClientReceiveAddLine` returns from the client message handler's
  `ChatLogAdd(&result, GameClient + 0xf8 system, type, &text, tag1, tag2, handle, account, &time)` (time present); the
  result's first byte is 0 when the line was taken. kiln.ui's link on ChatLogAdd keeps a line only for that caller (or
  Kiln's own local lines), after the game took it, and runs after every other link (priority -100).
- Not seen in a real game yet: that the node rectangles at the end of the UI frame match the lines on screen (HUD and
  Social, scrolled, a wrapped line, a new line's first frame); that the in-process server's lines (hosted, offline) come
  through ClientReceiveAddLine; that the UI's line text equals ChatLogAdd's (a drawn notice is matched to its line by it;
  names go by account).
