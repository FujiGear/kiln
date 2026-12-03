// SPDX-License-Identifier: MIT
// A chat line's choices (GitHub #44 phase 3, DESIGN 4.2; 0.2.0-dev.32.13 owner: "click for choices, really?"): while the
// pointer is over a Kiln line with click actions, its choices are shown at once beside it, one row each ("[< prev]",
// "[next >]", "[browse]", with what each does), in the game look's drop-down list (Kiln's tokens: the field ground and
// edge, the hover and selected rows, the gold of a chosen one, the game's font): no "Click for N choices" hint. The list
// touches the line (right above it, or right below when the chat has no room above), stays inside the line's own width
// (the chat's text column: never over the chat's scroll bar, never past the chat's frame at the side) and is sized to its
// rows (never empty, never cut).
// A line with one choice only shows it (what a click on the line does), like a tooltip in the game's look: it takes no
// mouse, so the pointer moves on to the next line as ever. With several, a row runs its action (ChatLineActions.Activate).
// A click on the line itself runs a single action at once; with several
// the list stays open and takes the keyboard of the focused chat field (kiln.ui's chat key router, list_open 2): Up/Down
// and Tab/Shift+Tab move, Enter (pad A) runs, Esc (pad B) closes; none of these reach the game's field meanwhile (Enter
// does not send the line, not even its held auto-repeat after the pick). Typing in the field closes it: the player moved
// on, and their Enter sends what they typed. The list follows its line as the log scrolls. The shown list closes when the
// pointer leaves the line and the list, or its line leaves the chat; an open one with a pick, Esc, typing, its line gone
// from the chat, a closed chat, a new server link, Ctrl+R or 15 seconds unused. It takes the mouse while hovered, as the
// completion list does.
namespace Kiln;

/// <summary>Where a chat line's choices go and how big they are (pure; Kiln.Ui.Tests). Sizes are UI units times the
/// look's scale.</summary>
internal static class ChatChoiceLayout
{
    internal const float PadX = 12f, PadY = 4f, MinRowHeight = 30f, MinWidth = 220f, MaxWidth = 560f, DetailGap = 24f,
                         SelectedBar = 3f, PointerLead = 24f, Edge = 4f;

    /// <summary>A row: 30 units, or the measured text and a margin when the look's text is larger.</summary>
    internal static float RowHeight(float scale, float textHeight) =>
        MathF.Ceiling(MathF.Max(MinRowHeight * scale, textHeight + 10f * scale));

    /// <summary>The whole list: every row (none is ever cut or scrolled away), the footer and the padding above and below.</summary>
    internal static float Height(float scale, float rowHeight, int rows, float footer) =>
        MathF.Ceiling(2f * PadY * scale + Math.Max(1, rows) * rowHeight + footer);

    /// <summary>The list's width: its content, at least <see cref="MinWidth"/>, at most <see cref="MaxWidth"/>, and never
    /// wider than the line (the chat's text column, which ends before the chat's scroll bar).</summary>
    internal static float Width(float scale, float content, float lineWidth) =>
        MathF.Max(1f, MathF.Min(lineWidth, MathF.Min(MaxWidth * scale, MathF.Max(MinWidth * scale, MathF.Ceiling(content)))));

    /// <summary>The list's left edge: a little left of where the pointer was when it first showed (so the pointer goes
    /// straight up into it), inside the line's span.</summary>
    internal static float X(ChatLineRect line, float anchorX, float width, float scale) =>
        Math.Clamp(anchorX - PointerLead * scale, line.X, MathF.Max(line.X, line.X + line.Width - width));

    /// <summary>The list's top: right above the line (touching it) when that stays below <paramref name="top"/> (the top
    /// of the chat as far as its published lines show it); else right below the line when that stays above <paramref
    /// name="bottom"/> (the bottom of its published lines, which end above the chat field); else above the line, kept on the
    /// screen.</summary>
    internal static float Y(ChatLineRect line, float height, float top, float bottom, float screenHeight)
    {
        var above = line.Y - height;
        if (above >= top) return above;
        var below = line.Y + line.Height;
        if (below + height <= bottom) return below;
        return Math.Clamp(above, Edge, MathF.Max(Edge, screenHeight - height - Edge));
    }

    /// <summary>The top of <paramref name="line"/>'s chat as its published lines show it (the highest one of that chat).</summary>
    internal static float Top(IReadOnlyList<ChatLineRect> lines, ChatLineRect line)
    {
        var top = line.Y;
        foreach (var l in lines)
            if (l.Surface == line.Surface && float.IsFinite(l.Y) && l.Y < top) top = l.Y;
        return top;
    }

    /// <summary>The bottom of <paramref name="line"/>'s chat as its published lines show it (kiln.ui clips them above the
    /// chat field).</summary>
    internal static float Bottom(IReadOnlyList<ChatLineRect> lines, ChatLineRect line)
    {
        var bottom = line.Y + line.Height;
        foreach (var l in lines)
            if (l.Surface == line.Surface && float.IsFinite(l.Y + l.Height) && l.Y + l.Height > bottom) bottom = l.Y + l.Height;
        return bottom;
    }

    /// <summary>The row <paramref name="by"/> steps from <paramref name="selected"/>, round the list; -1 for no rows.</summary>
    internal static int Step(int selected, int count, int by) =>
        count <= 0 ? -1 : (((Math.Max(0, selected) + by) % count) + count) % count;
}

/// <summary>The choices' and the hovered line's colours and text: Kiln's game-look tokens (the player's theme included) and
/// the game's font through kiln.ui.theme; plain colours and the overlay font where kiln.ui.theme is not there.</summary>
internal static class ChatChoiceLook
{
    internal static readonly Color Clear = new(0, 0, 0, 0);

    // a faint wash and a gold underline: the line's own text stays readable under the pointer
    internal static void LineHighlight(UiDraw ui, ChatLineRect line)
    {
        var t = UiGameLook.Tokens;
        var s = ui.Scale > 0 ? ui.Scale : 1f;
        ui.DrawRect(UiLayer.Window, line.X, line.Y, line.X + line.Width, line.Y + line.Height, Or(t[UiToken.Hover], 0x393e50ffu).WithAlpha(56));
        var u = MathF.Max(1f, MathF.Round(2f * s));
        ui.DrawRect(UiLayer.Window, line.X, line.Y + line.Height - u, line.X + line.Width, line.Y + line.Height, Or(t[UiToken.Gold], 0xf5c558ffu).WithAlpha(200));
    }

    internal static Color Or(Color c, uint fallback) => c.A == 0 ? Color.FromRgba(fallback) : c;

    private static readonly Dictionary<(GameTextStyle, UiToken), UiTokenOverride> Inks = [];
    private static uint _inksRevision = uint.MaxValue;

    internal static (float W, float H) Measure(UiDraw ui, string text, GameTextStyle style, float fallbackSize)
    {
        if (text.Length == 0) return (0, 0);
        if (UiGameLook.Available && ui.MeasureStyledText(text, style) is var m && m.Width > 0) return m;
        return ui.MeasureText(text, fallbackSize, 0);
    }

    // text in a style of the game look, in another colour token than the style's own
    internal static void Text(UiDraw ui, float x, float y, string text, GameTextStyle style, UiToken ink, uint fallback, float fallbackSize)
    {
        if (text.Length == 0) return;
        if (!UiGameLook.Available)
        {
            ui.DrawText(UiLayer.Window, x, y, text, Color.FromRgba(fallback), fallbackSize);
            return;
        }
        var tokens = UiGameLook.Tokens;
        var type = tokens.TypeOf(style);
        if (type.Color == ink)
        {
            ui.StyledText(x, y, text, style);
            return;
        }
        if (tokens.Revision != _inksRevision)
        {
            Inks.Clear();
            _inksRevision = tokens.Revision;
        }
        if (!Inks.TryGetValue((style, ink), out var o)) Inks[(style, ink)] = o = new UiTokenOverride().SetType(style, type with { Color = ink });
        using (ui.TokenOverride(o)) ui.StyledText(x, y, text, style);
    }
}

internal static class ChatActionPopup
{
    /// <summary>An open list (the player clicked its line) closes after this long unused.</summary>
    internal const long OpenMs = 15_000;

    /// <summary>A shown list stays this long after the pointer left its line and itself (crossing a pixel's gap).</summary>
    internal const long HoverGraceMs = 150;

    private const float RowFont = 22f, DetailFont = 18f;

    // Render thread, except Close (any thread: a new server link). One instance per shown line: refreshed in place, so the
    // drawn rectangle below keeps belonging to it.
    private sealed class State(uint tag2, IReadOnlyList<ChatLineAction> actions, ChatLineRect line, float anchorX, float top,
                               float bottom, bool open, long now)
    {
        public readonly uint Tag2 = tag2;
        public IReadOnlyList<ChatLineAction> Actions = actions;
        public ChatLineRect Line = line;  // Width 0: opened without a known line (at the click)
        public float AnchorX = anchorX, Top = top, Bottom = bottom;
        public bool Open = open;          // clicked open: stays without the pointer, has the keyboard
        public int Selected = open ? 0 : -1;
        public long Seen = now;           // the pointer over the line or the list, or the player's last key
        public bool Keys;                 // kiln.ui gave the list the field's keys this frame
        public uint KeysField;            // the field (and its text) when the list first had its keys: an edit closes it
        public string? KeysText;

        // A list to point into (several choices, or clicked open). A line's single choice is only shown, like a tooltip in
        // the game's look: it never takes the mouse, so the pointer moves on to the line above as ever.
        public bool Interactive => Open || Actions.Count > 1;
    }

    private static State? _state;

    // where the list was drawn last (overlay pixels), for the chat line overlay drawn after it
    private sealed record Drawn(State Of, float X0, float Y0, float X1, float Y1);

    private static Drawn? _drawn;

    // the line the pointer showed last, with its chat's extent (render thread): a click on another line while one list is
    // open opens that line's list on it (Open)
    private static (ChatLineRect Line, float Top, float Bottom)? _hovered;

    // kiln.ui's chat key router gives the field's keys to an open list (UiNative.ChatChoices); handed back once it closes
    private static bool _keysHeld;

    /// <summary>The rows' labels while shown or open (tests).</summary>
    internal static IReadOnlyList<string>? Rows => Volatile.Read(ref _state)?.Actions.Select(a => a.Label).ToList();

    /// <summary>Open (clicked): it has the keyboard; the completion list stands aside meanwhile.</summary>
    internal static bool IsOpen => Volatile.Read(ref _state) is { Open: true };

    /// <summary>The line the shown or open list belongs to and sits on (tests).</summary>
    internal static ChatLineRect? ShownLine => Volatile.Read(ref _state)?.Line;

    /// <summary>The row the keyboard is on (an open list), else -1 (tests).</summary>
    internal static int Selected => Volatile.Read(ref _state) is { Open: true } s ? s.Selected : -1;

    /// <summary>A chat that frees the mouse is open (tests replace it).</summary>
    internal static Func<bool> ChatOpen = NativeChatOpen;

    private static readonly List<ChatLineRect> OpenLines = [];

    // Social frees the mouse without typing focus. Use the same native surface checks as the line overlay, not the
    // focused-field-only completion snapshot (which would dismiss a Social popup on its first drawn frame).
    internal static bool NativeChatOpen() =>
        UiNativeChatLineRects.Read(OpenLines, out var surfaces, out _) && surfaces != 0;

    /// <summary>The pointer is over <paramref name="line"/>, which offers <paramref name="actions"/>: its choices are shown
    /// (from the next frame; the same line's list is kept and follows the line). An open list of another line stays as it
    /// is. Render thread (the chat line overlay).</summary>
    internal static void Show(ChatLineRect line, IReadOnlyList<ChatLineAction> actions, float pointerX, float top, float bottom)
    {
        var now = ChatLineActions.Now();
        _hovered = (line, top, bottom);
        var s = Volatile.Read(ref _state);
        if (s is not null && s.Tag2 == line.Id)
        {
            s.Line = line;
            s.Top = top;
            s.Bottom = bottom;
            s.Actions = actions;
            if (!s.Open) s.Seen = now;
            if (s.Selected >= actions.Count) s.Selected = actions.Count - 1;
            return;
        }
        if (s is { Open: true }) return;
        Volatile.Write(ref _state, new State(line.Id, actions.ToArray(), line, pointerX, top, bottom, false, now));
        Volatile.Write(ref _drawn, null);
    }

    /// <summary>The pointer is over neither a line with actions nor the list: a shown list goes (after <see
    /// cref="HoverGraceMs"/>); an open one stays. Render thread.</summary>
    internal static void PointerAway()
    {
        if (Volatile.Read(ref _state) is { Open: false } s && ChatLineActions.Now() - s.Seen >= HoverGraceMs) Close();
    }

    /// <summary>The player clicked line <paramref name="tag2"/> (at <paramref name="x"/>, <paramref name="y"/>), which has
    /// several actions: its list stays open, with the keyboard on its first row. On the line the pointer showed (<see
    /// cref="Show"/>, also while another line's list was open), else at the click.</summary>
    internal static void Open(uint tag2, IReadOnlyList<ChatLineAction> actions, float x, float y)
    {
        var now = ChatLineActions.Now();
        if (Volatile.Read(ref _state) is { } s && s.Tag2 == tag2)
        {
            s.Actions = actions.ToArray();
            if (!s.Open) s.Selected = 0;
            s.Open = true;
            s.Seen = now;
            return;
        }
        var (line, top, bottom) = _hovered is { } h && h.Line.Id == tag2 && h.Line.Width > 0
            ? h
            : (new ChatLineRect(x, y, 0, 0, tag2, 0), 0f, 0f);
        Volatile.Write(ref _state, new State(tag2, actions.ToArray(), line, x, top, bottom, true, now));
        Volatile.Write(ref _drawn, null);
    }

    /// <summary>The chat's clickable lines kiln.ui published for the last UI frame (the chat line overlay reads them each
    /// frame): the list follows its line as the log scrolls, and goes when its line has left the chat (new lines pushed it
    /// out, or it is no longer clickable) while that chat still publishes others, so an open list never keeps the field's
    /// keys for a line the player no longer sees. A frame with nothing published for its chat (kiln.ui refused that
    /// frame's layout; the chat open) keeps it as it is, as <see cref="Live"/> does. Render thread.</summary>
    internal static void Track(IReadOnlyList<ChatLineRect> lines)
    {
        if (Volatile.Read(ref _state) is not { } s || s.Line.Width <= 0) return;  // opened at a click, its line unknown
        var others = false;
        foreach (var l in lines)
        {
            if (l.Surface != s.Line.Surface) continue;
            if (l.Id != s.Tag2)
            {
                others = true;
                continue;
            }
            s.Line = l;
            s.Top = ChatChoiceLayout.Top(lines, l);
            s.Bottom = ChatChoiceLayout.Bottom(lines, l);
            return;
        }
        if (others) Close();
    }

    internal static void Close()
    {
        Volatile.Write(ref _state, null);
        Volatile.Write(ref _drawn, null);
    }

    /// <summary>The list, as drawn this frame, covers (<paramref name="x"/>, <paramref name="y"/>): the chat line overlay
    /// (drawn after it) leaves the mouse to the list there, so a click on a row never lands on a line under it.</summary>
    internal static bool Covers(float x, float y) =>
        Volatile.Read(ref _drawn) is { } d && ReferenceEquals(d.Of, Volatile.Read(ref _state)) && d.Of.Interactive &&
        x >= d.X0 && y >= d.Y0 && x < d.X1 && y < d.Y1;

    /// <summary>Tests: the list as drawn at (<paramref name="x"/>, <paramref name="y"/>), <paramref name="width"/> x
    /// <paramref name="height"/>.</summary>
    internal static void DrawnAt(float x, float y, float width, float height)
    {
        if (Volatile.Read(ref _state) is { } s) Volatile.Write(ref _drawn, new Drawn(s, x, y, x + width, y + height));
    }

    /// <summary>Picks row <paramref name="row"/> (what a click on it, or Enter on it, does): runs its action and closes.</summary>
    internal static bool Pick(int row)
    {
        var s = Volatile.Read(ref _state);
        Close();
        return s is not null && row >= 0 && row < s.Actions.Count && ChatLineActions.Activate(s.Tag2, s.Actions[row].Index);
    }

    /// <summary>Still to be drawn: shown or open, the open one used in the last <see cref="OpenMs"/>, the chat still open.</summary>
    internal static bool Live()
    {
        var s = Volatile.Read(ref _state);
        if (s is null) return false;
        if ((s.Open && ChatLineActions.Now() - s.Seen >= OpenMs) || !ChatOpen())
        {
            Close();
            return false;
        }
        return true;
    }

    /// <summary>An open list's keys this frame (kiln.ui's chat key router, through the field's snapshot): moves the
    /// selection, picks or closes. False when the list is gone (a pick or Esc) or never had the keys. Render thread.</summary>
    internal static bool Keyboard(int action)
    {
        if (Volatile.Read(ref _state) is not { Open: true } s || s.Actions.Count == 0) return false;
        switch (action)
        {
            case 3 or 6:  // Tab, Down
                s.Selected = ChatChoiceLayout.Step(s.Selected, s.Actions.Count, 1);
                break;
            case 4 or 5:  // Shift+Tab, Up
                s.Selected = ChatChoiceLayout.Step(s.Selected, s.Actions.Count, -1);
                break;
            case 7:  // Esc
                Close();
                return false;
            case (int)UiNative.ChatActionChoose:  // Enter
                Pick(s.Selected);
                return false;
            default:
                return true;
        }
        s.Seen = ChatLineActions.Now();
        return true;
    }

    // the field's keys: taken while a list is open (every frame, on the field's current snapshot), handed back once
    private static bool HoldKeys(State? s)
    {
        if (s is { Open: true } && UiNative.ChatInput() is { } field)
        {
            // The player typed (or the field changed otherwise: a history recall, another field): they moved on from the
            // list, which closes, and the field's keys are the game's again, so their Enter sends what they typed. A key
            // that came with the edit is dropped: an Enter right after typing was meant for the line, never for a choice.
            var text = UiNative.ChatText(field);
            if (s.KeysText is null)
            {
                s.KeysField = field.Field;
                s.KeysText = text;
            }
            else if (s.KeysField != field.Field || !string.Equals(s.KeysText, text, StringComparison.Ordinal))
            {
                Close();
                s = null;
            }
            if (s is not null && field.Action != 0 && !Keyboard((int)field.Action)) s = Volatile.Read(ref _state);
            if (s is { Open: true } && ReferenceEquals(s, Volatile.Read(ref _state)) && UiNative.ChatChoices(field.Field, field.Revision))
            {
                _keysHeld = true;
                return true;
            }
        }
        if (_keysHeld)
        {
            _keysHeld = false;
            UiNative.ChatCandidates(false, false);
        }
        return false;
    }

    /// <summary>UiEngine's frame, after the completion list and before the chat line overlay (it says ChatHover(true) while
    /// hovered; UiEngine's frame decides the chat panels' capture once, after the overlay).</summary>
    internal static void Draw(UiDraw ui)
    {
        var live = Live();
        var s = live ? Volatile.Read(ref _state) : null;
        if (s is { Open: true } && UiNative.ChatSearchInput() is { Active: not 0 })
        {
            Close();  // Ctrl+R took the field's keys
            s = null;
        }
        var keys = HoldKeys(s);  // also hands the keys back once the list is gone
        s = Volatile.Read(ref _state);
        if (!live || s is null) return;
        s.Keys = keys;
        if (s.Actions.Count == 0)
        {
            Close();  // never an empty list
            return;
        }
        const uint flags = ImGuiFlags.NoTitleBar | ImGuiFlags.NoResize | ImGuiFlags.NoMove | ImGuiFlags.NoScrollbar |
                           ImGuiFlags.NoScrollWithMouse | ImGuiFlags.NoBackground | ImGuiFlags.NoSavedSettings |
                           ImGuiFlags.NoFocusOnAppearing | ImGuiFlags.NoNav;
        var hovered = false;
        var picked = -1;
        ui.PushStyleRaw(UiStyle.Player);  // first: the sizes below are at the look's scale, as its text
        try
        {
            var sc = ui.Scale > 0 ? ui.Scale : 1f;
            var t = UiGameLook.Tokens;
            var n = s.Actions.Count;
            // measure every row: the list is as big as its rows, never cut
            float labelW = 0, detailW = 0, textH = 0;
            var details = new string[n];
            for (var i = 0; i < n; i++)
            {
                var (lw, lh) = ChatChoiceLook.Measure(ui, s.Actions[i].Label, GameTextStyle.UiControl, RowFont);
                details[i] = s.Actions[i].Hint;
                var (dw, dh) = ChatChoiceLook.Measure(ui, details[i], GameTextStyle.UiSecondary, DetailFont);
                labelW = MathF.Max(labelW, lw);
                detailW = MathF.Max(detailW, dw);
                textH = MathF.Max(textH, MathF.Max(lh, dh));
            }
            var keysHint = s.Keys ? ChatPadHints.Choices(UiWidgets.Input) : "";
            var (hintW, hintH) = ChatChoiceLook.Measure(ui, keysHint, GameTextStyle.UiSecondary, DetailFont);
            var rowH = ChatChoiceLayout.RowHeight(sc, textH);
            var footer = keysHint.Length > 0 ? MathF.Ceiling(hintH + 2f * ChatChoiceLayout.PadY * sc) : 0f;
            var inset = (ChatChoiceLayout.PadX + ChatChoiceLayout.SelectedBar) * sc;
            var content = MathF.Max(inset + labelW + (detailW > 0 ? ChatChoiceLayout.DetailGap * sc + detailW : 0),
                                    hintW) + ChatChoiceLayout.PadX * sc;
            var line = s.Line.Width > 0
                ? s.Line
                : new ChatLineRect(Math.Clamp(s.AnchorX - ChatChoiceLayout.MaxWidth * sc / 2, ChatChoiceLayout.Edge, MathF.Max(ChatChoiceLayout.Edge, ui.Width - ChatChoiceLayout.MaxWidth * sc - ChatChoiceLayout.Edge)),
                                   s.Line.Y, MathF.Min(ChatChoiceLayout.MaxWidth * sc, MathF.Max(1, ui.Width - 2 * ChatChoiceLayout.Edge)), 0, s.Tag2, 0);
            var width = ChatChoiceLayout.Width(sc, content, line.Width);
            var height = ChatChoiceLayout.Height(sc, rowH, n, footer);
            var x = ChatChoiceLayout.X(line, s.AnchorX, width, sc);
            var y = ChatChoiceLayout.Y(line, height, s.Line.Width > 0 ? s.Top : 0, s.Line.Width > 0 ? s.Bottom : 0, ui.Height);
            DrawnAt(x, y, width, height);
            var interactive = s.Interactive;
            var pointer = interactive ? ui.Pointer : null;
            if (pointer is { } p && p.X >= x && p.Y >= y && p.X < x + width && p.Y < y + height) s.Seen = ChatLineActions.Now();
            using var pad = ui.PushVar(UiStyleVar.WindowPadding, 0, 0);
            using var gap = ui.PushVar(UiStyleVar.ItemSpacing, 0, 0);
            using var border = ui.PushVar(UiStyleVar.WindowBorderSize, 0);  // the look's would clip the edge drawn below
            using var c1 = ui.PushColor(UiColorSlot.Header, ChatChoiceLook.Clear);  // the rows' colours are drawn below
            using var c2 = ui.PushColor(UiColorSlot.HeaderHovered, ChatChoiceLook.Clear);
            using var c3 = ui.PushColor(UiColorSlot.HeaderActive, ChatChoiceLook.Clear);
            ui.NextWindowPos(x, y, 1);
            ui.NextWindowSize(width, height, 1);
            if (ui.BeginWindowNoClose("###kiln.chat.actions", interactive ? flags : flags | ImGuiFlags.NoInputs))
            {
                // the game look's drop-down list: the sunken field's ground and its hairline edge
                var hair = MathF.Max(1f, MathF.Round(sc));
                ui.DrawRect(UiLayer.Window, x, y, x + width, y + height, ChatChoiceLook.Or(t[UiToken.Field], 0x202431ffu));
                ui.DrawRect(UiLayer.Window, x, y, x + width, y + height, ChatChoiceLook.Or(t[UiToken.FieldEdge], 0x636575ffu), 0, hair);
                ui.Space(width, ChatChoiceLayout.PadY * sc);
                for (var i = 0; i < n; i++)
                {
                    var ry = y + ChatChoiceLayout.PadY * sc + i * rowH;
                    var over = false;
                    if (interactive)
                    {
                        if (ui.Selectable("##kiln.chat.choice." + i, false, width, rowH) && picked < 0) picked = i;
                        over = ui.ItemHovered && pointer is { } q && q.Y >= ry && q.Y < ry + rowH && q.X >= x && q.X < x + width;
                    }
                    hovered |= over;
                    var chosen = i == s.Selected;
                    if (chosen)
                    {
                        ui.DrawRect(UiLayer.Window, x + hair, ry, x + width - hair, ry + rowH, ChatChoiceLook.Or(t[UiToken.Selected], 0x424454ffu));
                        ui.DrawRect(UiLayer.Window, x + hair, ry, x + hair + ChatChoiceLayout.SelectedBar * sc, ry + rowH,
                            ChatChoiceLook.Or(t[UiToken.SelectedBar], 0xcfb481ffu));
                    }
                    else if (over)
                        ui.DrawRect(UiLayer.Window, x + hair, ry, x + width - hair, ry + rowH, ChatChoiceLook.Or(t[UiToken.Hover], 0x393e50ffu));
                    var a = s.Actions[i];
                    var (lw, lh) = ChatChoiceLook.Measure(ui, a.Label, GameTextStyle.UiControl, RowFont);
                    ChatChoiceLook.Text(ui, x + inset, ry + (rowH - lh) / 2, a.Label, GameTextStyle.UiControl,
                        chosen || over ? UiToken.CaptionGold : UiToken.Ink, chosen || over ? 0xd9bc8affu : 0xfffbecffu, RowFont);
                    // what it does, right-aligned in the muted ink, when the row has the room
                    var (dw, dh) = ChatChoiceLook.Measure(ui, details[i], GameTextStyle.UiSecondary, DetailFont);
                    var dx = x + width - ChatChoiceLayout.PadX * sc - dw;
                    if (dw > 0 && dx >= x + inset + lw + ChatChoiceLayout.DetailGap * sc)
                        ChatChoiceLook.Text(ui, dx, ry + (rowH - dh) / 2, details[i], GameTextStyle.UiSecondary, UiToken.Sub, 0xc0cdd5ffu, DetailFont);
                }
                if (footer > 0)
                {
                    var fy = y + ChatChoiceLayout.PadY * sc + n * rowH;
                    ui.DrawRect(UiLayer.Window, x + inset, fy, x + width - ChatChoiceLayout.PadX * sc, fy + hair,
                        ChatChoiceLook.Or(t[UiToken.Rule], 0x5c5d6affu));
                    ChatChoiceLook.Text(ui, x + inset, fy + (footer - hintH) / 2, keysHint, GameTextStyle.UiSecondary, UiToken.Muted,
                        0xa8b2c2ffu, DetailFont);
                }
                if (!s.Keys && s.Open && ui.KeyPressed(UiKey.Escape, claim: true)) Close();  // no field keys (Social, unfocused)
            }
            ui.EndWindow();
        }
        finally
        {
            if (hovered) UiNative.ChatHover(true);
            ui.PopStyleRaw();
        }
        if (picked >= 0) Pick(picked);
    }

    internal static void ResetForTests()
    {
        Close();
        _hovered = null;
        _keysHeld = false;
    }
}
