// SPDX-License-Identifier: MIT
// Kiln's own confirmation (the in-game UI redesign, 0.2.0-dev.32.2; lane C5; out/ui-foundation/PLAN.md section 5.2; DESIGN.md
// "Buttons" and "Motion and sound"; plate 11): a scrim over the shell, the framed panel with Kiln's mark and a caption, the
// crest, the question's title and words, then the safe choice (focused when it appears) and the action (the red stone for a
// destructive one, the gold-trimmed stone for a main one). Drawn with the widget set inside Kiln's surfaces, where the game's
// own dialog would be hidden under the overlay: the shell (KilnShell's ShellModal hook) and a full-screen Kiln screen
// (UiEngine calls Frame after the screens). Enter / A take the focused choice, Esc / B / the close box / the Back hint the
// safe one; while it is up nothing behind it takes input (its window covers the shell and keeps the focus).
//
// For the other page lanes (C2 Mods, C3 Settings): ONE helper asks a question in the shell.
//
//     internal static ConfirmRequest? ConfirmPanel.Ask(ConfirmQuestion question, Action<bool> answered)
//
//   answered(true): the player chose the action; answered(false): the safe choice, Esc / B, the close box, or the shell closed
//   while it was up. Called exactly once, on the render thread, after the shell's frame (never inside the caller's draw);
//   null when no Kiln surface is open (then nothing is asked and answered is never called). The returned request's
//   Withdraw() takes the question away without an answer (the page that asked went away).
//   Ready-made questions (Kiln's own words, localized): ConfirmQuestion.ResetSettings(ownerName),
//   ConfirmQuestion.DisableMod(modName), ConfirmQuestion.RemoveMod(modName); or new ConfirmQuestion(title, body, safe, act, tone).
//   Example (Settings "Reset to defaults"):
//     if (ui.ActionButton(KilnText.T(...), UiButtonKind.Secondary))
//         ConfirmPanel.Ask(ConfirmQuestion.ResetSettings(owner.Name), reset => { if (reset) ResetOwner(owner); });
//
// For Ui.Confirm (UiConfirm.cs, work-69's; its routing branch: out/ui-c5/uiconfirm-routing.patch): TryPresent(request) hands
// a mod's question to this panel when a Kiln surface is open at that moment, else returns false and the caller asks the
// game's dialog. One presenter per request, decided once; a request handed here is answered here exactly once.
// Threads: Ask, TryPresent, SurfaceOpen and ConfirmRequest.Withdraw on any thread; KeyBack on the window thread; the rest on
// the render thread.
#pragma warning disable KILNX033 // the redesign's own use of its experimental surface (widgets, tokens, art, styled text)

namespace Kiln;

/// <summary>What the action of a confirmation is (which stone it gets).</summary>
internal enum ConfirmTone
{
    /// <summary>A destructive action (Reset, Remove): the red stone, the crest above the title.</summary>
    Destructive = 0,
    /// <summary>A main, non-destructive action: the gold-trimmed stone.</summary>
    Main = 1,
    /// <summary>Neither: both choices are plain stones.</summary>
    Plain = 2,
}

/// <summary>A confirmation's words: <paramref name="Title"/> (the question), <paramref name="Body"/> (what happens),
/// <paramref name="Safe"/> (the safe choice: the answer false), <paramref name="Act"/> (the action: the answer true). Player
/// words only: no ids. <paramref name="Kicker"/>: the caption beside Kiln's mark (null: "Confirm changes").</summary>
internal sealed record ConfirmQuestion(string Title, string Body, string Safe, string Act, ConfirmTone Tone = ConfirmTone.Destructive,
    string? Kicker = null)
{
    /// <summary>Settings' "Reset to defaults" for an owner (plate 11's words).</summary>
    public static ConfirmQuestion ResetSettings(string ownerName) => new(
        KilnText.T("shell.confirm.reset.title", ("owner", ownerName)), KilnText.T("shell.confirm.reset.body", ("owner", ownerName)),
        KilnText.T("shell.confirm.reset.safe"), KilnText.T("shell.confirm.reset.act"));

    /// <summary>Mods: turning a mod off.</summary>
    public static ConfirmQuestion DisableMod(string modName) => new(
        KilnText.T("shell.confirm.disable.title", ("mod", modName)), KilnText.T("shell.confirm.disable.body", ("mod", modName)),
        KilnText.T("shell.confirm.disable.safe"), KilnText.T("shell.confirm.disable.act"));

    /// <summary>Mods: removing a mod from the profile.</summary>
    public static ConfirmQuestion RemoveMod(string modName) => new(
        KilnText.T("shell.confirm.remove.title", ("mod", modName)), KilnText.T("shell.confirm.remove.body", ("mod", modName)),
        KilnText.T("shell.confirm.remove.safe"), KilnText.T("shell.confirm.remove.act"));

    /// <summary>A mod's question from Ui.Confirm: <paramref name="yes"/> is the action, <paramref name="no"/> the safe choice;
    /// the caption names the mod when it has a display name.</summary>
    public static ConfirmQuestion FromMod(string title, string body, string yes, string no, string? modName) => new(
        title, body, no, yes, ConfirmTone.Destructive,
        string.IsNullOrWhiteSpace(modName) ? KilnText.T("shell.confirm.question") : KilnText.T("shell.confirm.question_from", ("mod", modName)));
}

/// <summary>One question handed to <see cref="ConfirmPanel"/>: answered once, or withdrawn.</summary>
internal sealed class ConfirmRequest
{
    private const int Waiting = 0, Answered = 1, Withdrawn = 2;
    private readonly Action<bool> _answered;
    private int _state;

    public ConfirmRequest(ConfirmQuestion question, Action<bool> answered)
    {
        ArgumentNullException.ThrowIfNull(question);
        ArgumentNullException.ThrowIfNull(answered);
        Question = question;
        _answered = answered;
    }

    /// <summary>The words.</summary>
    public ConfirmQuestion Question { get; }

    /// <summary>Answered or withdrawn.</summary>
    public bool Done => Volatile.Read(ref _state) != Waiting;

    /// <summary>Takes the question away without an answer. False when it was answered (or withdrawn) first: an answer that
    /// came first wins. Any thread.</summary>
    public bool Withdraw() => Interlocked.CompareExchange(ref _state, Withdrawn, Waiting) == Waiting;

    /// <summary>The player's answer (true: the action). Delivered once; false when it was answered or withdrawn before.</summary>
    internal bool Answer(bool act)
    {
        if (Interlocked.CompareExchange(ref _state, Answered, Waiting) != Waiting) return false;
        try { _answered(act); }
        catch (Exception e) { UiEngine.Log(LogLevel.Error, "a confirmation's answer threw: " + e); }
        return true;
    }
}

/// <summary>Which Kiln surface shows the confirmation.</summary>
internal enum ConfirmHost
{
    /// <summary>No Kiln surface: questions go to the game's dialog.</summary>
    None = 0,
    /// <summary>The Kiln menu (KilnShell): drawn by its modal layer.</summary>
    Shell = 1,
    /// <summary>A full-screen Kiln screen: drawn over the screens.</summary>
    Screens = 2,
}

/// <summary>The redesign's confirmation (plate 11) and the presenter seam of <c>Ui.Confirm</c>.</summary>
internal static class ConfirmPanel
{
    private static readonly object Lock = new();
    private static readonly Queue<ConfirmRequest> Waiting = new();
    private static ConfirmRequest? _current;    // render thread
    private static volatile ConfirmHost _host;  // written under Lock by the render thread
    private static volatile bool _backKey;      // Escape from the window thread (the screens host)
    private static volatile bool _showing;      // a question is on screen (the window thread's view)
    private static int _shown;                  // questions shown: alternates the window, so each one appears (default focus)
    private static bool _scrolls;               // the current question's words scroll (the Scroll hint)

    /// <summary>A Kiln surface that shows confirmations is open: <c>Ui.Confirm</c> goes to this panel now. Any thread.</summary>
    internal static bool SurfaceOpen => _host != ConfirmHost.None;

    /// <summary>The surface showing confirmations (tests, the drawing).</summary>
    internal static ConfirmHost Host => _host;

    /// <summary>Hands <paramref name="request"/> to this panel when a Kiln surface is open now; it is then answered here exactly
    /// once (the shell closing first answers it with the safe choice) unless it is withdrawn. False: no Kiln surface, the
    /// caller presents it (the game's dialog); nothing of it stays here. Any thread.</summary>
    internal static bool TryPresent(ConfirmRequest request)
    {
        ArgumentNullException.ThrowIfNull(request);
        lock (Lock)
        {
            if (_host == ConfirmHost.None || request.Done) return false;
            Waiting.Enqueue(request);
            return true;
        }
    }

    /// <summary>Kiln's own question in the shell (the helper of the page lanes; the file's header). Null when no Kiln surface
    /// is open: nothing is asked. Any thread.</summary>
    internal static ConfirmRequest? Ask(ConfirmQuestion question, Action<bool> answered)
    {
        var r = new ConfirmRequest(question, answered);
        return TryPresent(r) ? r : null;
    }

    /// <summary>The render thread's view of the Kiln surfaces this frame. When none is open any more, every question waiting
    /// or shown is answered with the safe choice (as the game's dialog's back / close answers).</summary>
    internal static void Observe(ConfirmHost host)
    {
        List<ConfirmRequest>? gone = null;
        lock (Lock)
        {
            _host = host;
            if (host == ConfirmHost.None)
            {
                if (_current is { } c) (gone ??= []).Add(c);
                _current = null;
                while (Waiting.TryDequeue(out var r)) (gone ??= []).Add(r);
            }
        }
        if (host == ConfirmHost.None) _showing = _backKey = false;
        if (gone is null) return;
        foreach (var r in gone) r.Answer(false);
    }

    /// <summary>The question shown now (render thread): the current one, else the next waiting one not withdrawn.</summary>
    internal static ConfirmRequest? Current
    {
        get
        {
            if (_current is { Done: false } c)
            {
                _showing = true;
                return c;
            }
            lock (Lock)
            {
                _current = null;
                while (Waiting.TryDequeue(out var r))
                {
                    if (r.Done) continue;
                    _current = r;
                    _shown++;
                    _scrolls = false;
                    UiGameLook.PlaySound(UiSound.Pane);
                    break;
                }
                _showing = _current is not null;
                return _current;
            }
        }
    }

    /// <summary>The shown question's answer from the panel (a choice, Back, the close box). Render thread.</summary>
    internal static void Choose(bool act)
    {
        var c = _current;
        if (c is null) return;
        _current = null;
        _showing = false;
        c.Answer(act);
    }

    /// <summary>Escape on the window thread: true when it is the confirmation's (shown over a full-screen Kiln screen); the
    /// render thread answers with the safe choice. (In the shell Esc / B reach the panel through the shell's Back.)</summary>
    internal static bool KeyBack()
    {
        if (_host != ConfirmHost.Screens || !_showing) return false;
        _backKey = true;
        return true;
    }

    /// <summary>The Escape <see cref="KeyBack"/> took since the last frame, once (render thread).</summary>
    internal static bool TakeBack()
    {
        var b = _backKey;
        _backKey = false;
        return b;
    }

    /// <summary>The buttons of a question, left to right: the safe choice first, focused when it appears; the action in its
    /// tone's stone.</summary>
    internal static (string Label, UiButtonKind Kind, bool Act, bool DefaultFocus)[] Buttons(ConfirmQuestion q) =>
    [
        (q.Safe, UiButtonKind.Secondary, false, true),
        (q.Act, q.Tone switch { ConfirmTone.Destructive => UiButtonKind.Destructive, ConfirmTone.Main => UiButtonKind.Primary, _ => UiButtonKind.Secondary },
            true, false),
    ];

    /// <summary>The height of the words' view (units) for words <paramref name="wordsH"/> tall in a panel that would be
    /// <paramref name="panelH"/> tall with <paramref name="maxH"/> room: the whole words, or less (they scroll; at least
    /// <paramref name="minView"/>).</summary>
    internal static (float View, bool Scrolls) WordsView(float wordsH, float panelH, float maxH, float minView = 80)
    {
        if (panelH <= maxH) return (wordsH, false);
        var view = Math.Max(Math.Min(minView, wordsH), wordsH - (panelH - maxH));
        return (view, view < wordsH);
    }

    /// <summary>Tests: nothing waiting or shown, no surface.</summary>
    internal static void ResetForTests()
    {
        lock (Lock)
        {
            Waiting.Clear();
            _current = null;
            _host = ConfirmHost.None;
        }
        _showing = _backKey = _scrolls = false;
        _shown = 0;
    }

    /// <summary>Tests: the number of questions waiting (not yet shown).</summary>
    internal static int WaitingForTests { get { lock (Lock) return Waiting.Count; } }

    // ---- the render thread: the hosts ----

    /// <summary>UiEngine, every frame after the screens: which surface is open (answers what waits when none is), and the
    /// panel over a full-screen Kiln screen.</summary>
    internal static void Frame(UiDraw ui)
    {
        try
        {
            var screens = false;
            foreach (var s in UiEngine.OpenScreens()) screens |= s.Options.FullScreen;
            var shell = KilnShell.Usable(ui) && KilnShell.Nav.IsOpen;
            Observe(screens ? ConfirmHost.Screens : shell ? ConfirmHost.Shell : ConfirmHost.None);
            if (!screens || Current is not { } r) return;
            var s0 = ShellLayout.Fit(ui.Width, ui.Height, UiGameLook.Scale.Scale);
            ui.PushStyleRaw(UiStyle.Player);
            try
            {
                using var pad = ui.PushVar(UiStyleVar.WindowPadding, 0, 0);
                using var border = ui.PushVar(UiStyleVar.WindowBorderSize, 0);
                var back = TakeBack() | ui.KeyPressed(UiKey.GamepadB);
                if (back)
                {
                    UiGameLook.PlaySound(UiSound.Back);
                    Choose(false);
                    return;
                }
                Draw(ui, r, s0, ui.Height, hintBar: true);
            }
            finally { ui.PopStyleRaw(); }
        }
        catch (Exception e)
        {
            UiEngine.Log(LogLevel.Error, "the confirmation failed: " + e.Message);
            Choose(false);  // never a question nobody can answer
        }
    }

    /// <summary>The shell's modal layer (KilnShell's ShellModal hook).</summary>
    internal sealed class ShellLayer : IShellModal
    {
        public bool Active => _host == ConfirmHost.Shell && Current is not null;

        public void Draw(UiDraw ui, ShellPageContext ctx)
        {
            if (Current is not { } r) return;
            // the scrim and the panel cover everything but the hint bar (its Back hint answers through the shell's Back)
            var footer = ShellLayout.Compute(ui.Width, ui.Height, UiGameLook.Scale.Scale, UiGameLook.Tokens).Footer;
            ConfirmPanel.Draw(ui, r, ctx.Scale, footer.Y, hintBar: false);
        }

        public bool Back()
        {
            if (Current is null) return false;
            Choose(false);
            return true;
        }

        public void Hints(ShellHintList hints)
        {
            // the shell adds Choose and Back after these (ShellHints.Compose)
            if (_scrolls) hints.Add(ShellHintAction.Scroll, KilnText.T("shell.hints.scroll"));
        }
    }

    // ---- drawing (UI units at s pixels each; DESIGN.md / the mock's .dialog: 635 wide, 24 / 38 / 32 padding) ----

    private const float PanelW = 635, PadX = 38, PadTop = 24, PadBottom = 32, HeadH = 34, CrestGap = 14, CrestH = 64, CrestIcon = 53;
    private const float TitleGap = 22, TitleSize = 38, BodyGap = 12, BodySize = 23, ActionsGap = 24, ActionsPad = 19, ButtonH = 52;
    private const float ButtonMinW = 170, ButtonPadX = 30, ButtonGap = 12, Margin = 40;

    private const uint WindowFlags = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 7) | (1u << 8);
    private static readonly UiNineSliceOptions Stretched = new() { Stretch = true };
    private static readonly List<UiHint> HintsBuffer = [];

    private static void Draw(UiDraw ui, ConfirmRequest r, float s, float areaH, bool hintBar)
    {
        var t = UiGameLook.Tokens;
        float w = ui.Width;
        ui.NextWindowPos(0, 0, 1);
        ui.NextWindowSize(w, areaH, 1);
        ui.FocusNextWindow();  // the page behind takes no input while the question is up
        var began = ui.BeginWindowNoClose((_shown & 1) == 0 ? "###kiln.confirm.a" : "###kiln.confirm.b", WindowFlags);
        try
        {
            if (!began) return;
            ui.DrawRect(UiLayer.Window, 0, 0, w, areaH, t[UiToken.Scrim]);
            Panel(ui, r.Question, s, w, areaH, t);
            if (hintBar) HintBar(ui, s, areaH);
        }
        finally
        {
            ui.EndWindow();
        }
    }

    private static void Panel(UiDraw ui, ConfirmQuestion q, float s, float w, float areaH, UiTokens t)
    {
        var pw = Math.Min(PanelW, w / s - 2 * Margin);
        var innerW = (pw - 2 * PadX) * s;
        var crest = q.Tone == ConfirmTone.Destructive;
        // the words, wrapped to the panel
        var titleLines = Wrap(ui, q.Title, GameTextStyle.UiWindowTitle, TitleSize, innerW);
        var bodyLines = Wrap(ui, q.Body, GameTextStyle.UiBody, BodySize, innerW);
        var titleLh = LineHeight(ui, GameTextStyle.UiWindowTitle, TitleSize, 1.1f);
        var bodyLh = LineHeight(ui, GameTextStyle.UiBody, BodySize, 1.39f);
        var titleH = titleLines.Count * titleLh;
        var bodyH = bodyLines.Count * bodyLh;
        var wordsH = titleH + (bodyLines.Count > 0 ? BodyGap * s + bodyH : 0);
        // the buttons: side by side when they fit, else one under the other
        var buttons = Buttons(q);
        var bw = new float[buttons.Length];
        for (var i = 0; i < buttons.Length; i++)
            bw[i] = Math.Max(ButtonMinW * s, ui.MeasureStyledText(VisibleText(buttons[i].Label), GameTextStyle.UiButton).Width + 2 * ButtonPadX * s);
        var rowW = bw.Sum() + ButtonGap * s * (bw.Length - 1);
        var stacked = rowW > innerW;
        var buttonsH = stacked ? buttons.Length * ButtonH * s + (buttons.Length - 1) * ButtonGap * s : ButtonH * s;
        var fixedH = (PadTop + HeadH + (crest ? CrestGap + CrestH : 0) + TitleGap + ActionsGap + 1 + ActionsPad + PadBottom) * s + buttonsH;
        var maxH = areaH - 2 * Margin * s;
        var (view, scrolls) = WordsView(wordsH, fixedH + wordsH, maxH, 80 * s);
        _scrolls = scrolls;
        var ph = fixedH + view;
        float x0 = MathF.Round((w - pw * s) / 2), y0 = MathF.Round(Math.Max(Margin * s, (areaH - ph) / 2));
        float x1 = x0 + pw * s, y1 = y0 + ph;
        PanelBack(ui, x0, y0, x1, y1, s, t);
        var lx = x0 + PadX * s;
        var y = y0 + PadTop * s;
        // the head: Kiln's mark, the caption, the close box
        Mark(ui, lx, y + 4 * s, 26 * s);
        var kicker = q.Kicker ?? KilnText.T("shell.confirm.kicker");  // the caption style sets it in letter-spaced caps
        var (_, kh) = ui.MeasureStyledText(kicker, GameTextStyle.UiCaption, 14);
        ui.StyledText(lx + 37 * s, y + (HeadH * s - kh) / 2, kicker, GameTextStyle.UiCaption, 14);
        if (CloseBox(ui, x1 - PadX * s - HeadH * s, y, HeadH * s, s, t))
        {
            UiGameLook.PlaySound(UiSound.Back);
            Choose(false);
            return;
        }
        y += HeadH * s;
        if (crest)
        {
            y += CrestGap * s;
            Crest(ui, lx, y, x1 - PadX * s, CrestH * s, s, t);
            y += CrestH * s;
        }
        y += TitleGap * s;
        // the words: in a scrolling region when they do not fit
        if (scrolls)
        {
            var c = ui.Cursor;
            ui.SetCursor(lx - c.WindowX, y - c.WindowY);
            if (ui.BeginChild("##kiln.confirm.words", innerW, view, UiChildFlags.None, UiWindowFlags.NoBackground))
            {
                var cc = ui.Cursor;
                Words(ui, cc.ScreenX, cc.ScreenY, titleLines, titleLh, bodyLines, bodyLh, s);
                ui.Space(innerW, wordsH);
            }
            ui.EndChild();
        }
        else Words(ui, lx, y, titleLines, titleLh, bodyLines, bodyLh, s);
        y += view + ActionsGap * s;
        ui.DrawRect(UiLayer.Window, lx, y, x1 - PadX * s, y + 1 * s, t[UiToken.Rule]);
        y += (1 + ActionsPad) * s;
        // the choices, right-aligned (the safe one first, focused when the question appears)
        var bx = x1 - PadX * s - (stacked ? innerW : rowW);
        for (var i = 0; i < buttons.Length; i++)
        {
            var (label, kind, act, focus) = buttons[i];
            var width = stacked ? innerW : bw[i];
            if (Button(ui, label + (act ? "###kiln.confirm.act" : "###kiln.confirm.safe"), kind, focus, bx, y, width, ButtonH * s, s))
            {
                Choose(act);
                return;
            }
            if (stacked) y += (ButtonH + ButtonGap) * s;
            else bx += width + ButtonGap * s;
        }
    }

    private static void Words(UiDraw ui, float x, float y, List<string> title, float titleLh, List<string> body, float bodyLh, float s)
    {
        foreach (var line in title)
        {
            ui.StyledText(x, y, line, GameTextStyle.UiWindowTitle, TitleSize);
            y += titleLh;
        }
        if (body.Count == 0) return;
        y += BodyGap * s;
        foreach (var line in body)
        {
            ui.StyledText(x, y, line, GameTextStyle.UiBody, BodySize);
            y += bodyLh;
        }
    }

    private static List<string> Wrap(UiDraw ui, string text, GameTextStyle style, float size, float width)
    {
        if (string.IsNullOrEmpty(text)) return [];
        var lines = text.Replace("\r\n", "\n", StringComparison.Ordinal).Split('\n');
        return UiTooltipWrap.Wrap(lines, width, x => ui.MeasureStyledText(x, style, size).Width);
    }

    private static float LineHeight(UiDraw ui, GameTextStyle style, float size, float leading)
    {
        var (_, h) = ui.MeasureStyledText("Ag", style, size);
        return h > 0 ? h * leading : size * leading * UiGameLook.Scale.Scale;
    }

    // A button label follows Dear ImGui's id rules: a "##" in the question's own words must show as written.
    private static string VisibleText(string label) => label.Replace("##", "#​#", StringComparison.Ordinal);

    private static bool Button(UiDraw ui, string id, UiButtonKind kind, bool focus, float x, float y, float w, float h, float s)
    {
        var cut = id.IndexOf("###", StringComparison.Ordinal);
        var label = VisibleText(id[..cut]) + id[cut..];
        if (UiWidgets.Available)
        {
            ui.PlaceNextWidget(x, y, x + w, y + h);
            return ui.ActionButton(label, kind, new UiWidgetOptions { DefaultFocus = focus, Width = w / s });
        }
        // an older kiln.ui without the widget set: Dear ImGui's button
        var c = ui.Cursor;
        ui.SetCursor(x - c.WindowX, y - c.WindowY);
        var clicked = ui.Button(label, w, h);
        if (focus) ui.DefaultFocus();
        return clicked;
    }

    private static bool CloseBox(UiDraw ui, float x, float y, float size, float s, UiTokens t)
    {
        var c = ui.Cursor;
        ui.SetCursor(x - c.WindowX, y - c.WindowY);
        var clear = Color.Black.WithAlpha(0);
        bool clicked;
        UiItem it;
        using (ui.PushColor(UiColorSlot.Header, clear))
        using (ui.PushColor(UiColorSlot.HeaderHovered, clear))
        using (ui.PushColor(UiColorSlot.HeaderActive, clear))
        {
            clicked = ui.Selectable("##kiln.confirm.close", false, size, size);
            it = ui.LastItem;
        }
        if (it.Hovered) ui.DrawRect(UiLayer.Window, x, y, x + size, y + size, t[UiToken.HoverControl]);
        ui.DrawRect(UiLayer.Window, x, y, x + size, y + size, t[UiToken.Edge], 0, 1 * s);
        var (gw, gh) = ui.MeasureStyledText("×", GameTextStyle.UiControl, 26);
        ui.StyledText(x + (size - gw) / 2, y + (size - gh) / 2, "×", GameTextStyle.UiControl, 26);
        return clicked;
    }

    // The framed reading surface (the game's dialog body and its ornamented frame), or a flat one while the art loads.
    private static void PanelBack(UiDraw ui, float x0, float y0, float x1, float y1, float s, UiTokens t)
    {
        var body = UiGameLook.Art(UiArt.PanelShapeFull);
        if (body is not { State: UiArtState.Ready } || !ui.NineSlice(body, x0, y0, x1, y1, t[UiToken.Panel]))
            ui.DrawRect(UiLayer.Window, x0, y0, x1, y1, t[UiToken.Panel]);
        var frame = UiGameLook.Art(UiArt.FrameFull);
        if (frame is not { State: UiArtState.Ready } || !ui.NineSlice(frame, x0 - 4 * s, y0 - 4 * s, x1 + 4 * s, y1 + 4 * s))
            ui.DrawRect(UiLayer.Window, x0, y0, x1, y1, t[UiToken.Gold], 0, 2 * s);
    }

    // The crest: the panels' ring pattern faintly behind the game's flame altar emblem in the trim colour.
    private static void Crest(UiDraw ui, float x0, float y, float x1, float h, float s, UiTokens t)
    {
        var pattern = UiGameLook.Art(UiArt.PanelPattern);
        if (pattern is { State: UiArtState.Ready })
            ui.NineSlice(pattern, x0, y, x1, y + h, t[UiToken.Pattern], UiLayer.Window, Stretched);
        var size = CrestIcon * s;
        float cx = (x0 + x1) / 2, cy = y + h / 2;
        var art = UiGameLook.ArtAt("icons.baseInfo.iconFlameAltar");
        if (art is { State: UiArtState.Ready } &&
            ui.NineSlice(art, cx - size / 2, cy - size / 2, cx + size / 2, cy + size / 2, t[UiToken.Trim], UiLayer.Window, Stretched)) return;
        var q = size * 0.18f;  // flat fallback: a small diamond-ish square
        ui.DrawRect(UiLayer.Window, cx - q, cy - q, cx + q, cy + q, t[UiToken.Trim]);
    }

    private static UiImage? _mark;
    private static bool _markTried;

    // Kiln's mark (Kiln's own art, shipped in Kiln.Ui as the shell's), or an ember square.
    private static void Mark(UiDraw ui, float x, float y, float size)
    {
        if (!_markTried)
        {
            _markTried = true;
            try
            {
                using var st = typeof(ConfirmPanel).Assembly.GetManifestResourceStream("Kiln.shell.kiln-mark.png");
                if (st is not null)
                {
                    using var ms = new MemoryStream();
                    st.CopyTo(ms);
                    _mark = Ui.LoadImage(ms.ToArray());
                }
            }
            catch (Exception e) { UiEngine.Log(LogLevel.Warn, "Kiln's mark did not load: " + e.Message); }
        }
        if (_mark is { } m && ui.NineSliceImage(m, x, y, x + size, y + size, Stretched)) return;
        ui.DrawRect(UiLayer.Window, x, y, x + size, y + size, UiGameLook.Tokens[UiToken.Ember], 6 * size / 43);
    }

    // Over a full-screen Kiln screen (no shell hint bar there): Choose and Back at the foot of the display.
    private static void HintBar(UiDraw ui, float s, float areaH)
    {
        if (!UiWidgets.Available) return;
        HintsBuffer.Clear();
        if (_scrolls) HintsBuffer.Add(new UiHint(UiHintAction.Scroll, KilnText.T("shell.hints.scroll")));
        HintsBuffer.Add(new UiHint(UiHintAction.Confirm, KilnText.T("shell.hints.choose")));
        HintsBuffer.Add(new UiHint(UiHintAction.Back, KilnText.T("shell.hints.back")));
        var h = UiGameLook.Tokens.Metric(UiMetric.FooterHeight) * s;
        ui.PlaceNextWidget(Margin * s, areaH - h, ui.Width - Margin * s, areaH);
        var k = ui.HintBar(HintsBuffer);
        if (k >= 0 && HintsBuffer[k].Action == UiHintAction.Back)
        {
            UiGameLook.PlaySound(UiSound.Back);
            Choose(false);
        }
    }
}

internal static partial class KilnShell
{
    private static readonly ConfirmPanel.ShellLayer ConfirmLayer = new();

    static partial void ShellModal(ref IShellModal? modal) => modal = ConfirmLayer;
}
